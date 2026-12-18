#include "trace.hpp"
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/random.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <system_error>

namespace {
using namespace sil;
volatile std::sig_atomic_t stopping = 0;
void shutdown_signal(int) { stopping = 1; }

int checked(int result, const char *operation) {
    if (result < 0) throw std::system_error(errno, std::generic_category(), operation);
    return result;
}
Time clock_us() {
    timespec ts{};
    checked(clock_gettime(CLOCK_MONOTONIC, &ts), "clock");
    return static_cast<Time>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}
int endpoint(int kind, std::uint16_t port) {
    int fd = checked(socket(AF_INET, kind | SOCK_NONBLOCK | SOCK_CLOEXEC, 0), "socket");
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = htons(port);
    if (kind == SOCK_STREAM) {
        const int yes = 1;
        checked(setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)), "reuseaddr");
    }
    checked(bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local)), "bind");
    if (kind == SOCK_STREAM) checked(listen(fd, 32), "listen");
    return fd;
}

using Packet = std::array<std::uint8_t, max_packet + 1>;
struct Reply {
    char bytes[640]{};
    std::size_t size{};
};
struct Client {
    int fd = -1;
    Time end{};
    std::size_t used = 0, sent = 0;
    Packet packet{};
    Reply reply{};
    void release() {
        if (fd >= 0) close(fd);
        fd = -1;
    }
};

class Server {
    const Time epoch;
    Trace trace;
    const int poller, timer, udp, tcp;
    std::array<Machine, platforms> machines{};
    std::array<Client, 32> clients{};
    Time rejected = 0, busy = 0, missed = 0, max_jitter = 0, next_tick = 0;

    void observe(int fd, bool sending = false) const {
        epoll_event item{};
        item.events = sending ? EPOLLOUT : EPOLLIN;
        item.data.fd = fd;
        checked(epoll_ctl(poller, sending ? EPOLL_CTL_MOD : EPOLL_CTL_ADD, fd, &item), "epoll_ctl");
    }

    void expire(Time now) {
        for (std::size_t i = 0; i < platforms; ++i) {
            auto &m = machines[i];
            if (m.deadline() && now >= m.deadline()) {
                Event e{Kind::Tick, i};
                State before = m.state;
                auto result = m.step(now, e);
                trace.append(now, e, before, m, result, nullptr, 0);
            }
        }
    }

    Reply process(const Packet &packet, std::size_t size) {
        auto e = decode(packet.data(), size, epoch);
        const auto now = clock_us(); // include parsing time in freshness checks
        expire(now);
        Reply r;
        if (e.id >= platforms) {
            ++rejected;
            r.size = std::snprintf(r.bytes, sizeof(r.bytes), "{\"result\":\"%s\"}\n", e.error);
            return r;
        }
        auto &m = machines[e.id];
        State before = m.state;
        auto result = m.step(now, e);
        if (e.kind != Kind::Status) {
            trace.append(now, e, before, m, result, packet.data(), size);
            if (std::strcmp(result, "OK") != 0) ++rejected;
        }
        const auto n = std::snprintf(r.bytes, sizeof(r.bytes),
            "{\"epoch\":%lu,\"id\":%zu,\"seq\":%lu,\"state\":\"%s\",\"reason\":\"%s\","
            "\"result\":\"%s\",\"hardware_io_enabled\":false,\"virtual_control_enabled\":%s,"
            "\"expiries\":%lu,\"late_us\":%lu,\"queue_peak\":%zu,\"trace_lost\":%s,"
            "\"rejected\":%lu,\"busy\":%lu,\"missed_ticks\":%lu,\"jitter_max_us\":%lu}\n",
            epoch, e.id, m.seq, name(m.state), m.reason, result,
            m.state == State::Normal ? "true" : "false", m.expiries, m.late_us,
            trace.peak(), trace.lost() ? "true" : "false", rejected, busy, missed, max_jitter);
        if (n < 0 || static_cast<std::size_t>(n) >= sizeof(r.bytes))
            throw std::runtime_error("response overflow");
        r.size = static_cast<std::size_t>(n);
        return r;
    }

    void datagrams() {
        Packet p{};
        // Revisit timers and TCP even if UDP never goes idle.
        for (int i = 0; i < 16; ++i) {
            sockaddr_in src{};
            socklen_t len = sizeof(src);
            auto addr = reinterpret_cast<sockaddr *>(&src);
            auto n = recvfrom(udp, p.data(), p.size(), 0, addr, &len);
            if (n < 0) return;
            auto r = process(p, static_cast<std::size_t>(n));
            if (sendto(udp, r.bytes, r.size, 0, addr, len) < 0) ++busy;
        }
    }

    void connect_one() {
        const int fd = accept4(tcp, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) return;
        for (auto &c : clients) {
            if (c.fd >= 0) continue;
            c = Client{};
            c.fd = fd;
            c.end = clock_us() + 1000000;
            observe(fd);
            return;
        }
        ++busy;
        close(fd);
    }

    void serve(Client &c) {
        if (clock_us() >= c.end) return c.release();
        if (!c.reply.size) {
            auto n = recv(c.fd, c.packet.data() + c.used, c.packet.size() - c.used, 0);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
            if (n <= 0) return c.release();
            c.used += static_cast<std::size_t>(n);
            if (c.used < header) return;
            const std::size_t total = header + c.packet[34] * 256U + c.packet[35];
            if (total <= max_packet && c.used < total) return;
            c.reply = process(c.packet, c.used);
            observe(c.fd, true);
        }
        auto n = send(c.fd, c.reply.bytes + c.sent, c.reply.size - c.sent, MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) return c.release();
        c.sent += static_cast<std::size_t>(n);
        if (c.sent == c.reply.size) c.release();
    }

    void tick() {
        Time ticks{};
        if (read(timer, &ticks, sizeof(ticks)) != sizeof(ticks)) return;
        const auto now = clock_us();
        max_jitter = std::max(max_jitter, now > next_tick ? now - next_tick : 0);
        missed += ticks - 1;
        next_tick += ticks * 10000;
        expire(now);
        for (auto &c : clients) if (c.fd >= 0 && now >= c.end) c.release();
    }
public:
    Server(Time session, std::uint16_t port, const char *path)
        : epoch(session), trace(path, epoch), poller(checked(epoll_create1(EPOLL_CLOEXEC), "epoll")),
          timer(checked(timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC), "timer")),
          udp(endpoint(SOCK_DGRAM, port)), tcp(endpoint(SOCK_STREAM, port)) {
        observe(udp);
        observe(tcp);
        observe(timer);
        next_tick = clock_us() + 10000;
        itimerspec spec{{0, 10000000}, {static_cast<time_t>(next_tick / 1000000),
                                        static_cast<long>((next_tick % 1000000) * 1000)}};
        checked(timerfd_settime(timer, TFD_TIMER_ABSTIME, &spec, nullptr), "timer_set");
    }
    ~Server() {
        for (auto &c : clients) c.release();
        for (int fd : {udp, tcp, timer, poller}) close(fd);
    }
    void run() {
        std::array<epoll_event, 40> items{};
        std::cout << "SIL ready" << std::endl;
        while (!stopping) {
            const int n = epoll_wait(poller, items.data(), items.size(), 100);
            if (n < 0 && errno == EINTR) continue;
            checked(n, "epoll_wait");
            for (int i = 0; i < n; ++i) {
                int fd = items[i].data.fd;
                if (fd == timer) tick();
                else if (fd == udp) datagrams();
                else if (fd == tcp) connect_one();
                else for (auto &c : clients) if (c.fd == fd) {
                    serve(c);
                    break;
                }
            }
        }
    }
};
} // namespace

int main(int argc, char **argv) try {
    if (argc == 3 && std::string_view(argv[1]) == "--replay") return sil::replay(argv[2]);
    if (argc < 2 || argc > 3) throw std::runtime_error("usage: dahd PORT [TRACE] | --replay TRACE");
    std::string_view arg(argv[1]);
    std::uint16_t port{};
    const auto end = arg.data() + arg.size();
    auto parsed = std::from_chars(arg.data(), end, port);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !port)
        throw std::runtime_error("invalid port");
    sil::Time epoch = 0;
    if (getrandom(&epoch, sizeof(epoch), 0) != sizeof(epoch) || !epoch)
        throw std::runtime_error("no session entropy");
    std::signal(SIGTERM, shutdown_signal);
    std::signal(SIGINT, shutdown_signal);
    auto server = std::make_unique<Server>(epoch, port, argc == 3 ? argv[2] : nullptr);
    server->run();
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
