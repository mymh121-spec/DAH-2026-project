#pragma once
#include "safety.hpp"
#include <atomic>
#include <fstream>
#include <thread>

namespace sil {
// Exactly one producer and one consumer. Neither waits for the other.
template<class T, std::size_t N> class Ring {
    std::array<T, N> slots{};
    std::atomic<std::size_t> read{0}, written{0};
public:
    std::size_t peak = 0; // producer-only metric
    bool push(const T &item) {
        auto w = written.load(std::memory_order_relaxed);
        auto used = w - read.load(std::memory_order_acquire);
        if (used == N) return false;
        slots[w % N] = item;
        if (used + 1 > peak) peak = used + 1;
        written.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(T &item) {
        auto r = read.load(std::memory_order_relaxed);
        if (r == written.load(std::memory_order_acquire)) return false;
        item = slots[r % N];
        read.store(r + 1, std::memory_order_release);
        return true;
    }
};

struct Record {
    Time now{};
    std::size_t id{}, size{};
    bool tick{};
    State before{};
    Machine after{};
    const char *result{};
    std::array<std::uint8_t, max_packet + 1> bytes{};
};

class Trace {
    std::ofstream out;
    Ring<Record, 256> queue;
    std::atomic<bool> stop{false}, failed{false};
    std::thread writer;
    void write();
public:
    Trace(const char *path, Time epoch);
    ~Trace();
    void append(Time now, const Event &e, State before, const Machine &after,
                const char *result, const std::uint8_t *bytes, std::size_t size);
    std::size_t peak() const { return queue.peak; }
    bool lost() const { return failed.load(); }
};
int replay(const char *path);
} // namespace sil
