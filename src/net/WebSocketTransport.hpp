#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>

#include "net/Transport.hpp"
#include "net/WebSocket.hpp"

// Online play through a WebSocket relay (docs/ONLINE.md "A Cloudflare relay"): the same relay packets
// as UDP, one per binary WebSocket message, over TCP, with TLS (Mbed TLS) for wss://.
//
// A worker thread owns the connection, so the game never waits on DNS, TCP or TLS. The packets
// choose the connection: CREATE opens <path>/v1/create, JOIN opens <path>/v1/room/<code>, and once
// the relay answered with the room's code a dropped connection comes back on <path>/v1/rejoin/<code>,
// where the player's token puts it back in its seat. Everything else goes over the open connection.
// server/cloudflare is the relay on the other end.
namespace spindle::net {

// Where a WebSocket relay's packets come from and go to (WebSocketTransport ignores the address).
Endpoint webSocketRelayEndpoint();

// How many of the built-in root certificates (data/certs/cacert.pem) Mbed TLS loads; 0 when none do.
std::size_t builtInRootCount();

struct WebSocketOptions {
    WsUrl url;
    std::string caFile;            // more trusted roots (PEM) besides the built-in ones; tests use it
    std::string userAgent = "spindle";
};

// One timed visit to a WebSocket relay that stops after its HTTP answer (the service menu's network
// check, docs/SERVICE_MENU.md): TCP, then TLS for wss://, then a plain GET of the relay's address.
// Blocks for up to the connect timeout: call it on a worker thread (net/RelayProbe does).
struct WsProbeTimes {
    bool ok = false;        // the relay answered with HTTP (any status)
    double connectMs = 0.0; // the TCP connection, including the lookup it starts with
    double tlsMs = 0.0;     // the TLS handshake (0 for ws://)
    double replyMs = 0.0;   // the GET, until the end of the answer's headers
    int status = 0;         // the HTTP status the relay answered with
    std::string error;
};
WsProbeTimes probeWebSocketRelay(const WebSocketOptions& options, const std::atomic<bool>& stop);

class WebSocketTransport final : public Transport {
public:
    explicit WebSocketTransport(WebSocketOptions options);
    ~WebSocketTransport() override;
    WebSocketTransport(const WebSocketTransport&) = delete;
    WebSocketTransport& operator=(const WebSocketTransport&) = delete;

    // Queues one relay packet; `to` is ignored. False when the queue is full.
    bool send(const Endpoint& to, std::span<const std::uint8_t> data) override;
    std::optional<Datagram> receive() override;
    // The last connection problem, for the log ("" when none).
    std::string lastError() const;
    // The connection monitor: a connection is open now, and how many times it came back into a room.
    bool connected() const;
    int reconnects() const;

    struct Shared;

private:
    std::shared_ptr<Shared> shared_;
    std::thread thread_;
};

} // namespace spindle::net
