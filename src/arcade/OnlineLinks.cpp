#include "arcade/OnlineLinks.hpp"

#include <utility>

#include "engine/Log.hpp"
#include "gameplay/StateHash.hpp"
#include "spindle/Version.hpp"

namespace spindle::arcade {

// ------------------------------------------------------------------ UDP

UdpLink::UdpLink(net::HostPort where) : where_(std::move(where)) { resolver_.start(where_.host, where_.port); }

std::uint64_t UdpLink::pump(std::uint64_t wallUs) {
    if (!transport_ && !failed_ && !resolver_.pending()) {
        const net::ResolveResult r = resolver_.result();
        if (!r.ok || r.endpoints.empty()) {
            log::warn("online: cannot look up the relay {}: {}", where_.host, r.error);
            failed_ = true;
        } else {
            relay_ = r.endpoints.front();
            net::UdpSocket socket;
            if (!socket.open(relay_.kind)) {
                log::warn("online: cannot open a socket: {}", socket.error());
                failed_ = true;
            } else {
                log::info("online: relay {} is {}", where_.host, relay_.toString());
                transport_ = std::make_unique<net::UdpTransport>(std::move(socket));
            }
        }
    }
    return wallUs;
}

LinkStatus UdpLink::status() const {
    LinkStatus s;
    s.kind = "udp";
    s.connected = transport_ != nullptr;
    if (failed_) s.lastError = "can't reach " + where_.host;
    return s;
}

// ------------------------------------------------------------------ WebSocket

namespace {
net::WebSocketOptions wsOptions(net::WsUrl url) {
    net::WebSocketOptions o;
    o.url = std::move(url);
    o.userAgent = "spindle/" SPINDLE_VERSION_STRING;
    return o;
}
} // namespace

WsLink::WsLink(net::WsUrl url) : tls_(url.tls), transport_(wsOptions(url)) { log::info("online: relay {}", url.toString()); }

LinkStatus WsLink::status() const {
    LinkStatus s;
    s.kind = tls_ ? "wss" : "ws";
    s.connected = transport_.connected();
    s.reconnects = transport_.reconnects();
    s.lastError = transport_.lastError();
    return s;
}

// ------------------------------------------------------------------ loopback

namespace {
constexpr std::uint32_t kOwnId = 1;
constexpr std::uint32_t kFriendId = 2;
} // namespace

LoopbackLink::LoopbackLink(Options options, gameplay::LevelProvider& levels)
    : options_(std::move(options)), levels_(levels), net_(options_.seed), relay_(net_, kRelayId, options_.seed) {
    net_.setConditions(options_.conditions);
    own_ = net_.open(kOwnId);
    if (options_.role == FriendRole::None) return;
    friendTransport_ = net_.open(kFriendId);
    net::ClientConfig c;
    c.relay = relay_.endpoint();
    c.build = options_.build;
    c.name = options_.friendName;
    c.seed = options_.seed * 31 + 7;
    friend_ = std::make_unique<net::OnlineClient>(*friendTransport_, c);
    if (options_.role == FriendRole::Host) friend_->host(net_.timeUs());
}

LoopbackLink::~LoopbackLink() = default;

void LoopbackLink::roomOpened(const std::string& code) {
    if (options_.role == FriendRole::Join && friend_ && friend_->state() == net::ClientState::Idle) joinCode_ = code;
}

std::uint64_t LoopbackLink::pump(std::uint64_t /*wallUs*/) {
    net_.advanceUs(kTickUs);
    relay_.pump();
    if (friend_) stepFriend(net_.timeUs());
    return net_.timeUs();
}

void LoopbackLink::stepFriend(std::uint64_t now) {
    net::OnlineClient& f = *friend_;
    if (joinCode_ && f.state() == net::ClientState::Idle) {
        f.join(*joinCode_, now);
        joinCode_.reset();
    }
    f.update(now);
    for (const net::ClientEvent& e : f.takeEvents()) {
        switch (e.type) {
        case net::ClientEventType::MatchStarted:
            friendOver_ = false;
            friendHash_.reset();
            emoted_ = false;
            ++friendMatches_;
            break;
        case net::ClientEventType::BackInLobby: voted_ = false; break;
        default: break;
        }
    }
    const net::ClientState st = f.state();
    if (st == net::ClientState::Lobby && f.localStation() && !voted_) {
        f.vote(static_cast<int>(options_.hostMode));
        f.setReady(true);
        voted_ = true;
    }
    if (st == net::ClientState::Lobby && f.isHost() && options_.hostCpu && f.roster().seats[1].kind == net::SeatKind::Empty)
        f.setCpuSeat(1, true, *options_.hostCpu);
    if (st == net::ClientState::Lobby && f.isHost() && f.roster().occupied() >= 2 && f.roster().allReady()) {
        net::MatchSpec spec;
        spec.mode = options_.hostMode;
        spec.config = options_.hostConfig;
        f.startMatch(spec, levels_);
    }
    if (st == net::ClientState::Starting) f.acceptStart(levels_);
    if (f.state() != net::ClientState::InMatch || !f.session()) return;
    const net::RollbackSession& s = *f.session();
    const gameplay::Match& m = s.match();
    std::array<int, gameplay::kMaxStations> presses{};
    if (const auto me = f.localStation()) {
        const std::uint64_t t = m.tickCount();
        // A press every pressEvery ticks, offset by the station so two friends never press together.
        if (options_.pressEvery > 0 && (t + static_cast<std::uint64_t>(*me) * 17) % static_cast<std::uint64_t>(options_.pressEvery) == 0)
            presses[static_cast<std::size_t>(*me)] = 1;
        if (options_.emote && !emoted_ && m.phase() == gameplay::MatchPhase::Ready && m.round() >= 1) {
            f.emote(net::Emote::GoodGame);
            emoted_ = true;
        }
    }
    // Its CPU seat presses on a pattern of its own (the host plays its CPUs' input).
    for (int st2 = 0; st2 < gameplay::kMaxStations; ++st2)
        if (options_.hostCpu && s.isLocal(st2) && f.localStation() != std::optional<int>(st2) && options_.pressEvery > 0 &&
            (m.tickCount() + static_cast<std::uint64_t>(st2) * 29) % static_cast<std::uint64_t>(options_.pressEvery) == 0)
            presses[static_cast<std::size_t>(st2)] = 1;
    const net::StepResult r = f.stepMatch(presses);
    if (r == net::StepResult::Over && !friendOver_) {
        friendOver_ = true;
        friendHash_ = gameplay::stateHash(f.session()->match());
    }
}

} // namespace spindle::arcade
