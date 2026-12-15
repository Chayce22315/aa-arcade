#pragma once

#include <optional>
#include <string_view>

#include "net/UdpSocket.hpp"
#include "net/WebSocket.hpp"

// Where online play's relay is (docs/ONLINE.md "Pointing the game at it"): the [Online] server
// setting, else the address built into this build. Either a UDP relay (host, host:port, [v6]:port)
// or a WebSocket relay (ws:// or wss://, such as a Cloudflare Worker).
namespace spindle::net {

struct RelayTarget {
    std::optional<HostPort> udp; // exactly one of the two is set
    std::optional<WsUrl> ws;
};

// nullopt when the text is empty or not a valid address of either kind.
std::optional<RelayTarget> relayTarget(std::string_view setting, std::string_view builtIn);

} // namespace spindle::net
