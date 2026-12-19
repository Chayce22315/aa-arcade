#pragma once

#include <memory>
#include <optional>
#include <string>

#include "net/RelayAddress.hpp"

// The service menu's network check (docs/SERVICE_MENU.md "Network diagnostics"): how long the relay's
// name takes to look up, then a UDP ping (a UDP relay) or a timed connection (a ws:// or wss:// relay).
// It runs on its own thread when asked, so the game's frames never wait on the network.
namespace spindle::net {

struct RelayCheck {
    enum class State { Idle, Running, Done };
    State state = State::Idle;
    bool ok = false;
    bool webSocket = false;
    std::string relay;                 // what is checked: "udp host:port" or the ws(s):// address
    std::optional<double> dnsMs;
    std::optional<double> pingMs;      // UDP: the best round trip of kRelayPings
    int pingReplies = 0;
    std::optional<double> handshakeMs; // ws/wss: TCP + TLS + the relay's HTTP answer
    int httpStatus = 0;
    std::string error;                 // this check's
    std::string lastError;             // the last check that failed (kept through later good ones)
};

inline constexpr int kRelayPings = 3;
inline constexpr int kRelayPingTimeoutMs = 1500;

// "udp relay.example.com:47100" or the ws(s):// address.
std::string describeRelay(const RelayTarget& target);

class RelayProbe {
public:
    RelayProbe() = default;
    ~RelayProbe(); // asks a running check to stop; never waits for it
    RelayProbe(const RelayProbe&) = delete;
    RelayProbe& operator=(const RelayProbe&) = delete;

    // Starts a check (ignored while one runs).
    void start(const RelayTarget& target, std::string userAgent);
    RelayCheck check() const;
    bool running() const;

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
    std::string lastError_;
};

} // namespace spindle::net
