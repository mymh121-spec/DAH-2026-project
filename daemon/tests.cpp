#include "trace.hpp"
#include <gtest/gtest.h>

using namespace sil;

namespace {
Event hb(Time n, Time now) { return {Kind::Heartbeat, 0, n, now, 100}; }
Event decision(Time n, Time now, bool ok = true) { return {Kind::Decision, 0, n, now, 200, ok}; }
Event review(Time n, Time now) { return {Kind::Review, 0, n, now, 50}; }
Machine active() {
    Machine m;
    m.step(1, hb(1, 1));
    m.step(2, decision(2, 2));
    m.step(3, review(3, 3));
    return m;
}

TEST(Safety, BootAndReview) {
    Machine m;
    EXPECT_EQ(m.state, State::Init);
    EXPECT_STREQ(m.step(1, review(1, 1)), "REVIEW_DENIED");
    m.step(2, decision(2, 2));
    m.step(3, hb(3, 3));
    EXPECT_EQ(m.state, State::Ready);
    EXPECT_EQ(active().state, State::Normal);
}
TEST(Safety, DeadlineWinsTies) {
    auto m = active();
    m.step(100, {Kind::Tick, 0});
    EXPECT_EQ(m.state, State::Normal);
    m.step(101, hb(4, 101));
    EXPECT_EQ(m.state, State::Fallback);
    EXPECT_EQ(m.heartbeat, 0U);
    EXPECT_STREQ(m.reason, "HEARTBEAT_TIMEOUT");
    EXPECT_EQ(m.late_us, 0U);
    EXPECT_EQ(m.expiries, 1U);
}
TEST(Safety, LateReviewCannotResume) {
    auto m = active();
    m.step(102, {Kind::Tick, 0});
    EXPECT_EQ(m.late_us, 1U);
    m.step(103, hb(4, 103));
    m.step(104, decision(5, 104));
    EXPECT_EQ(m.state, State::Fallback);
    EXPECT_STREQ(m.step(105, review(6, 103)), "REVIEW_DENIED");
    m.step(106, review(7, 106));
    EXPECT_EQ(m.state, State::Normal);
}
TEST(Safety, IndependentDecisionExpiry) {
    auto m = active();
    m.step(90, hb(4, 90));
    m.step(180, hb(5, 180));
    m.step(202, {Kind::Tick, 0});
    EXPECT_STREQ(m.reason, "DECISION_EXPIRED");
    EXPECT_EQ(m.state, State::Fallback);
}
TEST(Safety, HoldAndStale) {
    auto m = active();
    EXPECT_STREQ(m.step(4, decision(4, 4, false)), "POLICY_HOLD");
    EXPECT_EQ(m.state, State::Fallback);
    EXPECT_STREQ(m.step(5, decision(5, 2)), "PRE_FAULT");
    EXPECT_STREQ(m.step(6, hb(6, 10)), "STALE_OR_FUTURE");
}
TEST(Safety, DuplicatesDoNotRefresh) {
    auto m = active();
    for (Time i = 4; i < 101; ++i) m.step(i, hb(2, i));
    EXPECT_EQ(m.deadline(), 101U);
    m.step(101, {Kind::Tick, 0});
    EXPECT_EQ(m.state, State::Fallback);
}
TEST(Safety, PreFaultPacketCannotEraseNewEvidence) {
    auto m = active();
    m.step(5, {Kind::Invalid, 0});
    m.step(6, hb(4, 6));
    EXPECT_STREQ(m.step(7, decision(5, 4)), "PRE_FAULT");
    EXPECT_EQ(m.heartbeat, 106U);
    EXPECT_STREQ(m.reason, "INVALID_FRAME");
    EXPECT_EQ(m.state, State::Fallback);
}
TEST(Safety, EnumeratedEventSequences) {
    // All sequences of length six over this seven-event abstraction.
    for (unsigned code = 0; code < 117649; ++code) {
        Machine m;
        unsigned choices = code;
        Time now = 1;
        for (Time seq = 1; seq <= 6; ++seq, choices /= 7) {
            Event events[] = {hb(seq, now), decision(seq, now), decision(seq, now, false),
                              review(seq, now), {Kind::Invalid, 0}, {Kind::Tick, 0}, hb(1, 1)};
            const auto &e = events[choices % 7];
            auto before = m.state;
            if (e.kind == Kind::Tick) now += 100;
            m.step(now, e);
            if (m.state == State::Normal) {
                ASSERT_GT(m.decision, now);
                ASSERT_GT(m.heartbeat, now);
                ASSERT_GT(m.reviewed, m.barrier);
                if (before != State::Normal) {
                    ASSERT_EQ(e.kind, Kind::Review);
                }
            }
            ++now;
        }
    }
}
TEST(Safety, Attribution) {
    std::array<std::uint8_t, max_packet + 1> data{};
    for (std::size_t n = 0; n <= data.size(); ++n)
        EXPECT_EQ(decode(data.data(), n, 5).id, platforms);
}
TEST(Queue, CapacityAndWrap) {
    Ring<unsigned, 4> q;
    unsigned n{};
    for (unsigned i = 0; i < 4; ++i) ASSERT_TRUE(q.push(i));
    EXPECT_FALSE(q.push(99));
    EXPECT_TRUE(q.pop(n));
    EXPECT_TRUE(q.push(4));
    for (unsigned i = 1; i <= 4; ++i) {
        ASSERT_TRUE(q.pop(n));
        EXPECT_EQ(n, i);
    }
    EXPECT_EQ(q.peak, 4U);
    EXPECT_FALSE(q.pop(n));
}
TEST(Queue, ConcurrentOrder) {
    Ring<unsigned, 16> q;
    std::thread writer([&] {
        for (unsigned i = 0; i < 50000; ++i)
            while (!q.push(i)) std::this_thread::yield();
    });
    for (unsigned i = 0; i < 50000; ++i) {
        unsigned n{};
        while (!q.pop(n)) std::this_thread::yield();
        EXPECT_EQ(n, i);
    }
    writer.join();
}
} // namespace
