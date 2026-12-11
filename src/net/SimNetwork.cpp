#include "net/SimNetwork.hpp"

#include <algorithm>
#include <cmath>

namespace spindle::net {

namespace {
std::uint32_t memoryId(const Endpoint& e) {
    return static_cast<std::uint32_t>(e.addr[0]) | (static_cast<std::uint32_t>(e.addr[1]) << 8) | (static_cast<std::uint32_t>(e.addr[2]) << 16) |
           (static_cast<std::uint32_t>(e.addr[3]) << 24);
}
} // namespace

SimNetwork::SimNetwork(std::uint64_t seed) : rng_(seed, 0x51A9u) {}

std::unique_ptr<MemoryTransport> SimNetwork::open(std::uint32_t id) {
    queues_[id] = Queue{};
    return std::make_unique<MemoryTransport>(*this, id);
}

void SimNetwork::post(const Endpoint& from, const Endpoint& to, std::span<const std::uint8_t> data) {
    ++stats_.sent;
    if (to.kind != Endpoint::Kind::Memory || data.size() > kMaxDatagram) {
        ++stats_.lost;
        return;
    }
    const auto it = queues_.find(memoryId(to));
    if (it == queues_.end()) {
        ++stats_.lost;
        return;
    }
    const auto over = from_.find(memoryId(from));
    const LinkConditions& c = over != from_.end() ? over->second : global_;
    if (c.loss > 0.0 && rng_.nextDouble() < c.loss) {
        ++stats_.lost;
        return;
    }
    const int copies = c.duplicate > 0.0 && rng_.nextDouble() < c.duplicate ? 2 : 1;
    if (copies == 2) ++stats_.duplicated;
    for (int k = 0; k < copies; ++k) {
        double ms = c.latencyMs + (c.jitterMs > 0.0 ? rng_.nextDouble() * c.jitterMs : 0.0);
        if (c.reorder > 0.0 && rng_.nextDouble() < c.reorder) ms += std::max(1.0, c.latencyMs);
        InFlight f;
        f.at = now_ + static_cast<std::uint64_t>(std::llround(ms * 1000.0));
        f.seq = seq_++;
        f.from = from;
        f.data.assign(data.begin(), data.end());
        it->second.push(std::move(f));
    }
}

std::optional<Datagram> SimNetwork::take(std::uint32_t to) {
    const auto it = queues_.find(to);
    if (it == queues_.end() || it->second.empty() || it->second.top().at > now_) return std::nullopt;
    InFlight f = it->second.top();
    it->second.pop();
    ++stats_.delivered;
    return Datagram{f.from, std::move(f.data)};
}

bool MemoryTransport::send(const Endpoint& to, std::span<const std::uint8_t> data) {
    net_->post(endpoint(), to, data);
    return true;
}

} // namespace spindle::net
