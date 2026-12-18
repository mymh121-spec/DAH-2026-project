#include "safety.hpp"
#include <cstring>

extern "C" std::uint8_t sil_evaluate(std::uint8_t, const std::uint8_t *, std::size_t);

namespace sil {
static Time read_be(const std::uint8_t *p, unsigned count) {
    Time n = 0;
    for (unsigned i = 0; i < count; ++i) n = (n << 8) | p[i];
    return n;
}

std::uint32_t checksum(const std::uint8_t *p, std::size_t size) {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < size; ++i) {
        if (i >= 36 && i < header) continue;
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    return ~crc;
}

Event decode(const std::uint8_t *p, std::size_t size, Time session) {
    Event e;
    if (size < 16 || std::memcmp(p, "DSIL", 4) || p[6] >= platforms) return e;
    const auto epoch = read_be(p + 8, 8);
    const bool query = p[5] == 0 && epoch == 0;
    if (!query && epoch != session) {
        e.error = "UNKNOWN_SESSION";
        return e;
    }
    if (!query) e.id = p[6]; // only attributable errors affect an existing machine
    if (size < header || size > max_packet || p[4] != 1 || p[5] > 3 || p[7] != 0 ||
        read_be(p + 34, 2) != size - header || read_be(p + 36, 4) != checksum(p, size))
        return e;
    e.seq = read_be(p + 16, 8);
    e.sent = read_be(p + 24, 8);
    e.ttl = read_be(p + 32, 2) * 1000;
    const auto kind = static_cast<Kind>(p[5]);
    if (kind == Kind::Status) {
        if (!query || e.seq || e.ttl || e.sent || size != header) return e;
        e.id = p[6];
    } else {
        const Time limit = kind == Kind::Decision ? decision_window : heartbeat_window;
        if (!e.seq || !e.sent || !e.ttl || e.ttl > limit || e.sent > UINT64_MAX - limit)
            return e;
        if (kind == Kind::Decision) {
            const auto verdict = sil_evaluate(p[6], p + header, size - header);
            if (!verdict) {
                e.error = "INVALID_DECISION";
                return e;
            }
            e.permit = verdict == 2;
        } else if (size != header) return e;
    }
    e.kind = kind;
    return e;
}
} // namespace sil
