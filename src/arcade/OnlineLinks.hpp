#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "gameplay/LevelDef.hpp"
#include "net/OnlineClient.hpp"
#include "net/SimNetwork.hpp"
#include "net/Transport.hpp"
#include "net/UdpSocket.hpp"
#include "net/WebSocket.hpp"
#include "net/WebSocketTransport.hpp"
#include "relay/InProcessRelay.hpp"

// The ways online play reaches a relay (docs/ONLINE.md "Playing online"): a real UDP socket to the
// [Online] server (or the relay built into this build), a WebSocket to a ws:// or wss:// relay (a
// Cloudflare Worker), or a relay running inside the process over a simulated network with a scripted
// second player, which the self-test and the tests play against.
namespace spindle::arcade {

// What the connection monitor shows of the way to the relay.
struct LinkStatus {
    std::string kind = "udp"; // "udp", "ws", "wss" or "loopback"
    bool connected = true;    // UDP has no connection: true once the socket is open
    int reconnects = 0;       // a WebSocket that came back into the room
    std::string lastError;    // "" when none
};

class OnlineLink {
public:
    virtual ~OnlineLink() = default;
    // Once per simulation tick, before the client runs. Returns the clock the client runs on (µs).
    virtual std::uint64_t pump(std::uint64_t wallUs) = 0;
    // Null while the relay's address is still being looked up.
    virtual net::Transport* transport() = 0;
    virtual net::Endpoint relay() const = 0;
    // The lookup or the socket failed: nothing can reach the relay.
    virtual bool failed() const = 0;
    // This device opened a room (the loopback's second player joins it).
    virtual void roomOpened(const std::string& /*code*/) {}
    // How often match input goes out (net::ClientConfig::inputSendUs).
    virtual std::uint64_t inputSendUs() const { return net::kInputSendUs; }
    virtual LinkStatus status() const = 0;
};

// A UDP socket to a relay at host:port, looked up on a worker thread.
class UdpLink final : public OnlineLink {
public:
    explicit UdpLink(net::HostPort where);
    std::uint64_t pump(std::uint64_t wallUs) override;
    net::Transport* transport() override { return transport_.get(); }
    net::Endpoint relay() const override { return relay_; }
    bool failed() const override { return failed_; }
    LinkStatus status() const override;

private:
    net::HostPort where_;
    net::Resolver resolver_;
    std::unique_ptr<net::UdpTransport> transport_;
    net::Endpoint relay_;
    bool failed_ = false;
};

// A WebSocket relay (ws:// or wss://): the connection runs on its own thread, so there is nothing to
// look up first and nothing fails up front; an unreachable relay shows as the room never opening.
class WsLink final : public OnlineLink {
public:
    explicit WsLink(net::WsUrl url);
    LinkStatus status() const override;
    std::uint64_t pump(std::uint64_t wallUs) override { return wallUs; }
    net::Transport* transport() override { return &transport_; }
    net::Endpoint relay() const override { return net::webSocketRelayEndpoint(); }
    bool failed() const override { return false; }
    std::uint64_t inputSendUs() const override { return net::kWebSocketInputSendUs; }

private:
    bool tls_ = true;
    net::WebSocketTransport transport_;
};

// The relay in this process over a SimNetwork, and a second device on it (the "friend") that plays a
// scripted match: it joins the room this device opens (Join), or opens one this device joins (Host).
// Time is the simulation's: one tick moves the network on kTickUs, however fast the ticks run.
class LoopbackLink final : public OnlineLink {
public:
    enum class FriendRole { Join, Host, None };
    static constexpr std::uint64_t kTickUs = 4167;
    static constexpr std::uint32_t kRelayId = 1000;

    struct Options {
        net::LinkConditions conditions{};
        FriendRole role = FriendRole::Join;
        std::string build;
        std::string friendName = "FRIEND";
        std::uint64_t seed = 1;
        int pressEvery = 53; // the friend presses fire once in this many ticks (a busy, careless player)
        bool emote = true;   // the friend says "gg" when its first round starts
        // Host role: what it starts once everyone in the room is ready.
        gameplay::ModeId hostMode = gameplay::ModeId::Battle;
        gameplay::MatchConfig hostConfig{};
        // Host role: a CPU of this level in seat 2, played by the friend (a room with one human, to watch).
        std::optional<std::uint8_t> hostCpu;
    };

    LoopbackLink(Options options, gameplay::LevelProvider& levels);
    ~LoopbackLink() override;

    std::uint64_t pump(std::uint64_t wallUs) override;
    net::Transport* transport() override { return own_.get(); }
    net::Endpoint relay() const override { return relay_.endpoint(); }
    bool failed() const override { return false; }
    void roomOpened(const std::string& code) override;
    LinkStatus status() const override { return {"loopback", true, 0, {}}; }

    net::SimNetwork& network() { return net_; }
    const net::OnlineClient& friendClient() const { return *friend_; }
    net::OnlineClient& friendClient() { return *friend_; }
    // Host role: the friend's room code once its room is open.
    const std::string& friendCode() const { return friend_->code(); }
    // The friend's match ended with every input in, and its state hash then.
    bool friendOver() const { return friendOver_; }
    std::optional<std::uint64_t> friendHash() const { return friendHash_; }
    int friendMatches() const { return friendMatches_; }

private:
    void stepFriend(std::uint64_t now);

    Options options_;
    gameplay::LevelProvider& levels_;
    net::SimNetwork net_;
    relay::InProcessRelay relay_;
    std::unique_ptr<net::MemoryTransport> own_;
    std::unique_ptr<net::MemoryTransport> friendTransport_;
    std::unique_ptr<net::OnlineClient> friend_;
    std::optional<std::string> joinCode_;
    bool voted_ = false;
    bool emoted_ = false;
    bool friendOver_ = false;
    std::optional<std::uint64_t> friendHash_;
    int friendMatches_ = 0;
};

} // namespace spindle::arcade
