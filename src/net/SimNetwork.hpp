#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <span>
#include <vector>

#include "net/Transport.hpp"
#include "scripting/LuaSandbox.hpp"

// An in-memory network for tests and the headless self-test: endpoints are numbered, time is whatever
// the owner sets, and every datagram can be delayed, jittered, reordered, duplicated or lost with
// seeded randomness, so a run is exactly repeatable.
namespace spindle::net {

struct LinkConditions {
    double latencyMs = 0.0; // one way
    double jitterMs = 0.0;  // plus a uniform 0..jitter
    double loss = 0.0;      // chance a datagram vanishes (0..1)
    double reorder = 0.0;   // chance it is held back one more latency, so later ones overtake it
    double duplicate = 0.0; // chance it arrives twice
};

class MemoryTransport;

class SimNetwork {
public:
    explicit SimNetwork(std::uint64_t seed = 1);
    SimNetwork(const SimNetwork&) = delete;
    SimNetwork& operator=(const SimNetwork&) = delete;

    void setConditions(const LinkConditions& c) { global_ = c; }
    // Overrides the conditions of everything one endpoint sends.
    void setConditionsFrom(std::uint32_t id, const LinkConditions& c) { from_[id] = c; }
    void setTimeUs(std::uint64_t now) { now_ = now; }
    void advanceUs(std::uint64_t us) { now_ += us; }
    std::uint64_t timeUs() const { return now_; }

    // A transport at Endpoint::memory(id). Datagrams sent to an id nobody holds are lost.
    std::unique_ptr<MemoryTransport> open(std::uint32_t id);

    struct Stats {
        std::uint64_t sent = 0, lost = 0, delivered = 0, duplicated = 0;
    };
    const Stats& stats() const { return stats_; }

private:
    friend class MemoryTransport;
    struct InFlight {
        std::uint64_t at = 0;
        std::uint64_t seq = 0;
        Endpoint from;
        std::vector<std::uint8_t> data;
        bool operator>(const InFlight& o) const { return at != o.at ? at > o.at : seq > o.seq; }
    };
    using Queue = std::priority_queue<InFlight, std::vector<InFlight>, std::greater<>>;

    void post(const Endpoint& from, const Endpoint& to, std::span<const std::uint8_t> data);
    std::optional<Datagram> take(std::uint32_t to);
    void closed(std::uint32_t id) { queues_.erase(id); }

    scripting::Pcg32 rng_;
    std::uint64_t now_ = 0;
    std::uint64_t seq_ = 0;
    LinkConditions global_{};
    std::map<std::uint32_t, LinkConditions> from_;
    std::map<std::uint32_t, Queue> queues_; // one per open endpoint
    Stats stats_{};
};

class MemoryTransport final : public Transport {
public:
    MemoryTransport(SimNetwork& net, std::uint32_t id) : net_(&net), id_(id) {}
    ~MemoryTransport() override { net_->closed(id_); }
    MemoryTransport(const MemoryTransport&) = delete;
    MemoryTransport& operator=(const MemoryTransport&) = delete;

    bool send(const Endpoint& to, std::span<const std::uint8_t> data) override;
    std::optional<Datagram> receive() override { return net_->take(id_); }
    Endpoint endpoint() const { return Endpoint::memory(id_); }

private:
    SimNetwork* net_;
    std::uint32_t id_;
};

} // namespace spindle::net
