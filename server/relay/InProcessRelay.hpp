#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "net/SimNetwork.hpp"
#include "relay/RelayRooms.hpp"
#include "scripting/LuaSandbox.hpp"

// The relay running inside the process over the in-memory network: the online tests and the headless
// self-test play whole online matches without a socket.
namespace spindle::relay {

class InProcessRelay {
public:
    InProcessRelay(net::SimNetwork& net, std::uint32_t id, std::uint64_t seed = 1, RelayLimits limits = {});
    InProcessRelay(const InProcessRelay&) = delete;
    InProcessRelay& operator=(const InProcessRelay&) = delete;

    net::Endpoint endpoint() const { return transport_->endpoint(); }
    // Handles everything that has arrived by the network's current time and sends the replies.
    void pump();
    RelayRooms& rooms() { return rooms_; }

private:
    static constexpr std::uint64_t kTickUs = 250'000;
    net::SimNetwork& net_;
    std::unique_ptr<net::MemoryTransport> transport_;
    scripting::Pcg32 rng_;
    RelayRooms rooms_;
    std::uint64_t lastTickUs_ = 0;
    std::vector<Outgoing> out_;
};

} // namespace spindle::relay
