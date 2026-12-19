#include "Test.hpp"

#include <cstdint>
#include <deque>
#include <optional>

#include "net/NetMonitor.hpp"

using namespace spindle::net;

namespace {
MonitorSample withPeer(int slot, std::optional<std::uint32_t> ping) {
    MonitorSample s;
    s.present[static_cast<std::size_t>(slot)] = true;
    s.pingMs[static_cast<std::size_t>(slot)] = ping;
    return s;
}
} // namespace

TEST_CASE(net_monitor_grades_by_the_worst_measure) {
    QualityInputs in;
    CHECK(classifyQuality(in) == LinkQuality::Unknown); // nothing measured yet
    in.worstPingMs = 40;
    CHECK(classifyQuality(in) == LinkQuality::Good);
    in.worstPingMs = kGoodPingMs;
    CHECK(classifyQuality(in) == LinkQuality::Fair); // the limit itself is the next grade
    in.worstPingMs = kFairPingMs - 1;
    CHECK(classifyQuality(in) == LinkQuality::Fair);
    in.worstPingMs = kFairPingMs;
    CHECK(classifyQuality(in) == LinkQuality::Poor);

    in.worstPingMs = 30;
    in.worstJitterMs = kGoodJitterMs + 1.0;
    CHECK(classifyQuality(in) == LinkQuality::Fair);
    in.worstJitterMs = kFairJitterMs;
    CHECK(classifyQuality(in) == LinkQuality::Poor);

    in.worstJitterMs = 0.0;
    in.rollbacksPerSecond = kGoodRollbacksPerSecond;
    CHECK(classifyQuality(in) == LinkQuality::Fair);
    in.rollbacksPerSecond = kFairRollbacksPerSecond + 0.5;
    CHECK(classifyQuality(in) == LinkQuality::Poor);

    in.rollbacksPerSecond = 0.0;
    in.relayConnected = false;
    CHECK(classifyQuality(in) == LinkQuality::Poor); // a lost relay is poor whatever the pings say
    in.worstPingMs.reset();
    CHECK(classifyQuality(in) == LinkQuality::Poor);

    CHECK_EQ(qualityName(LinkQuality::Good), std::string_view("good"));
    CHECK_EQ(qualityName(LinkQuality::Unknown), std::string_view("?"));
}

TEST_CASE(net_monitor_ping_spread) {
    std::deque<std::optional<std::uint32_t>> h;
    CHECK_EQ(pingSpread(h), 0.0);
    h.push_back(50);
    CHECK_EQ(pingSpread(h), 0.0); // one ping has no spread
    h.push_back(std::nullopt);
    h.push_back(80);
    h.push_back(65);
    CHECK_EQ(pingSpread(h), 30.0);
}

TEST_CASE(net_monitor_keeps_short_histories) {
    NetMonitor m;
    std::uint64_t t = 0;
    for (int i = 0; i < 100; ++i, t += NetMonitor::kSampleUs) m.sample(t, withPeer(1, static_cast<std::uint32_t>(40 + i % 3)));
    CHECK_EQ(m.history(1).size(), NetMonitor::kHistory);
    CHECK(m.history(0).empty());
    CHECK_EQ(m.samples(), 100);
    CHECK(m.quality() == LinkQuality::Good);

    // Samples come no faster than kSampleUs, however often the app asks.
    m.sample(t - NetMonitor::kSampleUs + 1, withPeer(1, 999));
    CHECK_EQ(m.samples(), 100);
    CHECK_EQ(*m.latest().pingMs[1], 999u); // but the latest numbers are always the newest

    // A device that leaves forgets its history; the one that takes its place starts afresh.
    m.sample(t += NetMonitor::kSampleUs, MonitorSample{});
    CHECK(m.history(1).empty());
    m.sample(t += NetMonitor::kSampleUs, withPeer(1, 200));
    CHECK_EQ(m.history(1).size(), 1u);
    CHECK(m.quality() == LinkQuality::Poor);
}

TEST_CASE(net_monitor_alone_grades_the_relay) {
    NetMonitor m;
    MonitorSample s;
    s.relayPingMs = 30;
    m.sample(0, s);
    CHECK(m.quality() == LinkQuality::Good);
    s.relayPingMs = 250;
    m.sample(NetMonitor::kSampleUs, s);
    CHECK(m.quality() == LinkQuality::Poor);
    s.relayConnected = false;
    s.relayPingMs = 20;
    m.sample(2 * NetMonitor::kSampleUs, s);
    CHECK(m.quality() == LinkQuality::Poor);
    CHECK_EQ(m.relayHistory().size(), 3u);
}

TEST_CASE(net_monitor_counts_rollbacks_per_second) {
    NetMonitor m;
    MonitorSample s = withPeer(2, 40);
    s.inMatch = true;
    std::uint64_t t = 0;
    for (int i = 0; i <= 20; ++i, t += NetMonitor::kSampleUs) {
        s.rollbacks = static_cast<std::uint64_t>(i) * 2; // 8 a second
        m.sample(t, s);
    }
    CHECK(m.rollbacksPerSecond() > 7.9 && m.rollbacksPerSecond() < 8.1);
    CHECK(m.quality() == LinkQuality::Fair);
    // A new match starts its totals at zero: the rate starts again rather than going negative.
    s.rollbacks = 0;
    m.sample(t, s);
    CHECK_EQ(m.rollbacksPerSecond(), 0.0);
    // Out of a match there is no rate.
    s.inMatch = false;
    s.rollbacks = 50;
    m.sample(t + NetMonitor::kSampleUs, s);
    CHECK_EQ(m.rollbacksPerSecond(), 0.0);
    m.reset();
    CHECK_EQ(m.samples(), 0);
}
