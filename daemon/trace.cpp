#include "trace.hpp"
#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace sil {
namespace {
constexpr std::string_view version = "DSIL-1-policy-1";
constexpr std::size_t limit = 64 * 1024 * 1024;
constexpr std::string_view digits = "0123456789abcdef";

std::string row(const Record &r, Time index) {
    std::ostringstream s;
    const auto &m = r.after;
    s << index << ' ' << r.now << ' ' << r.id << ' ' << (r.tick ? "tick" : "rx");
    for (std::size_t i = 0; i < r.size; ++i)
        s << digits[r.bytes[i] >> 4] << digits[r.bytes[i] & 15];
    s << ' ' << name(r.before) << ' ' << name(m.state) << ' ' << r.result << ' '
      << m.reason << ' ' << m.seq << ' ' << m.heartbeat << ' ' << m.decision << ' '
      << m.barrier << ' ' << m.reviewed << ' ' << m.late_us << ' ' << m.expiries;
    return s.str();
}
} // namespace

Trace::Trace(const char *path, Time epoch) {
    if (!path) return;
    out.open(path, std::ios::trunc);
    if (!out) throw std::runtime_error("cannot open trace");
    out << version << ' ' << epoch << '\n';
    writer = std::thread(&Trace::write, this);
}

void Trace::append(Time now, const Event &e, State before, const Machine &after,
                   const char *result, const std::uint8_t *bytes, std::size_t size) {
    if (!writer.joinable() || failed.load()) return;
    Record r{now, e.id, size, e.kind == Kind::Tick, before, after, result};
    if (size) std::copy_n(bytes, size, r.bytes.begin());
    if (!queue.push(r)) failed = true;
}

Trace::~Trace() {
    if (writer.joinable()) {
        stop = true;
        writer.join();
    }
}

void Trace::write() {
    Record rec;
    Time n = 0;
    std::size_t count = 128;
    for (;;) {
        const bool finishing = stop.load();
        if (!queue.pop(rec)) {
            if (finishing) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        const auto line = row(rec, ++n);
        count += line.size() + 1;
        if (count > limit || !(out << line << '\n')) {
            failed = true;
            break;
        }
        if (n % 64 == 0) out.flush();
    }
    out << (failed ? "INCOMPLETE " : "END ") << n << std::endl;
    if (!out || failed) std::cerr << "trace incomplete\n";
}

int replay(const char *path) {
    std::ifstream in(path);
    std::string line, tag;
    Time epoch = 0, prev = 0, index = 0;
    if (!(in >> tag >> epoch) || tag != version || !epoch)
        throw std::runtime_error("bad trace header");
    std::getline(in, line);
    std::array<Machine, platforms> machines{};
    while (std::getline(in, line)) {
        if (line == "END " + std::to_string(index) && in.peek() == EOF) {
            std::cout << "matched " << index << " events\n";
            return 0;
        }
        Record rec;
        Time number = 0;
        std::string data;
        std::istringstream parser(line);
        if (!(parser >> number >> rec.now >> rec.id >> data) || number != ++index ||
            rec.now < prev || rec.id >= platforms)
            throw std::runtime_error("trace order or footer error");
        prev = rec.now;
        Event e;
        rec.tick = data == "tick";
        if (rec.tick) {
            e = {Kind::Tick, rec.id};
        } else {
            if (data.substr(0, 2) != "rx" || data.size() % 2 || data.size() > 2 + rec.bytes.size() * 2)
                throw std::runtime_error("invalid trace payload");
            for (std::size_t i = 2; i < data.size(); i += 2) {
                auto hi = digits.find(data[i]), lo = digits.find(data[i+1]);
                if (hi > 15 || lo > 15) throw std::runtime_error("bad hex");
                rec.bytes[rec.size++] = static_cast<std::uint8_t>(16 * hi + lo);
            }
            e = decode(rec.bytes.data(), rec.size, epoch);
            if (e.id != rec.id) throw std::runtime_error("platform or session mismatch");
        }
        auto &machine = machines[rec.id];
        rec.before = machine.state;
        rec.result = machine.step(rec.now, e);
        rec.after = machine;
        if (row(rec, index) != line)
            throw std::runtime_error("replay mismatch at event " + std::to_string(index));
    }
    throw std::runtime_error("incomplete trace");
}
} // namespace sil
