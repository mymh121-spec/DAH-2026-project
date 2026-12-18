#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sil {
using Time = std::uint64_t; // CLOCK_MONOTONIC microseconds on one host
constexpr std::size_t platforms = 5, header = 40, max_packet = header + 4096;
constexpr Time heartbeat_window = 500000, decision_window = 2000000;
enum class Kind : std::uint8_t { Status, Heartbeat, Decision, Review, Invalid, Tick };
enum class State { Init, Ready, Normal, Fallback };
constexpr const char *name(State s) {
    constexpr const char *names[] = {"INIT", "READY", "NORMAL", "SAFE_FALLBACK"};
    return names[static_cast<unsigned>(s)];
}
struct Event {
    Kind kind = Kind::Invalid;
    std::size_t id = platforms;
    Time seq = 0, sent = 0, ttl = 0;
    bool permit = false;
    const char *error = "INVALID_FRAME";
};

struct Machine {
    State state = State::Init;
    Time seq = 0, heartbeat = 0, decision = 0, barrier = 0, reviewed = 0;
    Time last_hb = 0, last_decision = 0, late_us = 0, expiries = 0;
    const char *reason = "BOOT";

    Time deadline() const {
        if (!heartbeat) return decision;
        if (!decision) return heartbeat;
        return heartbeat < decision ? heartbeat : decision;
    }

    const char *fail(Time now, const char *why) {
        state = State::Fallback;
        heartbeat = decision = reviewed = 0;
        barrier = now;
        reason = why;
        return why;
    }

    // A clock tick wins ties. Recovery evidence must originate after the fault.
    const char *step(Time now, const Event &e) {
        const auto due = deadline();
        if (due && now >= due) {
            late_us = now - due;
            ++expiries;
            fail(now, due == heartbeat ? "HEARTBEAT_TIMEOUT" : "DECISION_EXPIRED");
        }
        if (e.kind == Kind::Tick) return reason;
        if (e.kind == Kind::Status) return "STATUS";
        if (e.kind == Kind::Invalid) return fail(now, e.error);
        if (e.seq <= seq) return "DUPLICATE_OR_REORDERED";
        if (e.sent <= barrier && barrier) return "PRE_FAULT";
        if (e.sent > now || now - e.sent >= e.ttl)
            return fail(now, "STALE_OR_FUTURE");
        seq = e.seq;
        if (e.kind == Kind::Heartbeat) {
            if (e.sent <= last_hb) return "OLD_HEARTBEAT";
            last_hb = e.sent;
            heartbeat = e.sent + e.ttl;
        } else if (e.kind == Kind::Decision) {
            if (!e.permit) return fail(now, "POLICY_HOLD");
            if (e.sent <= last_decision) return "OLD_DECISION";
            last_decision = e.sent;
            decision = e.sent + e.ttl;
        } else if (e.kind == Kind::Review) {
            if (!heartbeat || !decision || e.sent < last_hb || e.sent < last_decision)
                return "REVIEW_DENIED";
            state = State::Normal;
            reason = "REVIEWED";
            reviewed = now;
        }
        if (state == State::Init && heartbeat && decision) {
            state = State::Ready;
            reason = "AWAITING_REVIEW";
        }
        return "OK";
    }
};

std::uint32_t checksum(const std::uint8_t *p, std::size_t size);
Event decode(const std::uint8_t *p, std::size_t size, Time session);
} // namespace sil
