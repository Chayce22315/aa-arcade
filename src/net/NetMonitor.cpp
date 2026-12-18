#include "net/NetMonitor.hpp"

#include <algorithm>

namespace spindle::net {

std::string_view qualityName(LinkQuality q) {
    switch (q) {
    case LinkQuality::Unknown: return "?";
    case LinkQuality::Good: return "good";
    case LinkQuality::Fair: return "fair";
    case LinkQuality::Poor: return "poor";
    }
    return "?";
}

namespace {
LinkQuality grade(double value, double good, double fair) {
    if (value < good) return LinkQuality::Good;
    if (value < fair) return LinkQuality::Fair;
    return LinkQuality::Poor;
}
LinkQuality worse(LinkQuality a, LinkQuality b) { return static_cast<int>(a) > static_cast<int>(b) ? a : b; }
} // namespace

LinkQuality classifyQuality(const QualityInputs& in) {
    if (!in.relayConnected) return LinkQuality::Poor;
    if (!in.worstPingMs) return LinkQuality::Unknown;
    LinkQuality q = grade(static_cast<double>(*in.worstPingMs), kGoodPingMs, kFairPingMs);
    q = worse(q, grade(in.worstJitterMs, kGoodJitterMs, kFairJitterMs));
    q = worse(q, grade(in.rollbacksPerSecond, kGoodRollbacksPerSecond, kFairRollbacksPerSecond));
    return q;
}

double pingSpread(const std::deque<std::optional<std::uint32_t>>& history) {
    std::optional<std::uint32_t> lo, hi;
    int n = 0;
    for (const auto& p : history) {
        if (!p) continue;
        lo = lo ? std::min(*lo, *p) : *p;
        hi = hi ? std::max(*hi, *p) : *p;
        ++n;
    }
    return n >= 2 ? static_cast<double>(*hi - *lo) : 0.0;
}

void NetMonitor::reset() { *this = NetMonitor{}; }

void NetMonitor::sample(std::uint64_t nowUs, const MonitorSample& s) {
    // A new match starts its totals again: the rate starts again with it.
    if (!s.inMatch || s.rollbacks < latest_.rollbacks) rollbackTimes_.clear();
    latest_ = s;
    if (lastSampleUs_ && nowUs < *lastSampleUs_ + kSampleUs) return;
    lastSampleUs_ = nowUs;
    ++samples_;
    const auto push = [](std::deque<std::optional<std::uint32_t>>& h, std::optional<std::uint32_t> v) {
        h.push_back(v);
        while (h.size() > kHistory) h.pop_front();
    };
    for (std::size_t i = 0; i < history_.size(); ++i) {
        if (!s.present[i]) {
            history_[i].clear(); // a device that left (or a new one in its slot) starts afresh
            continue;
        }
        push(history_[i], s.pingMs[i]);
    }
    push(relayHistory_, s.relayPingMs);
    if (s.inMatch) {
        rollbackTimes_.emplace_back(nowUs, s.rollbacks);
        while (rollbackTimes_.size() > 2 && rollbackTimes_.front().first + kRateWindowUs < nowUs) rollbackTimes_.pop_front();
    }
}

double NetMonitor::rollbacksPerSecond() const {
    if (rollbackTimes_.size() < 2) return 0.0;
    const auto& [t0, r0] = rollbackTimes_.front();
    const auto& [t1, r1] = rollbackTimes_.back();
    if (t1 <= t0 || r1 < r0) return 0.0;
    return static_cast<double>(r1 - r0) / (static_cast<double>(t1 - t0) / 1e6);
}

LinkQuality NetMonitor::quality() const {
    QualityInputs in;
    in.relayConnected = latest_.relayConnected;
    bool anyPeer = false;
    for (std::size_t i = 0; i < history_.size(); ++i) {
        if (!latest_.present[i]) continue;
        anyPeer = true;
        if (latest_.pingMs[i]) in.worstPingMs = std::max(in.worstPingMs.value_or(0), *latest_.pingMs[i]);
        in.worstJitterMs = std::max(in.worstJitterMs, pingSpread(history_[i]));
    }
    if (!anyPeer) { // alone in the room: the way to the relay is all there is
        in.worstPingMs = latest_.relayPingMs;
        in.worstJitterMs = pingSpread(relayHistory_);
    }
    in.rollbacksPerSecond = rollbacksPerSecond();
    return classifyQuality(in);
}

} // namespace spindle::net
