#include "net/OnlineClient.hpp"

#include <algorithm>
#include <limits>

#include "gameplay/Geometry.hpp"

namespace spindle::net {

using gameplay::kMaxStations;

namespace {
constexpr std::size_t kMaxQueuedEvents = 256;
constexpr std::uint64_t kHeardRecentlyUs = 1'000'000; // input this fresh counts for time sync

bool anyNameChar(std::string_view raw) {
    return std::any_of(raw.begin(), raw.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
}

CloseReason fromError(RelayError e) {
    switch (e) {
    case RelayError::NoSuchRoom: return CloseReason::NoSuchRoom;
    case RelayError::RoomFull: return CloseReason::RoomFull;
    case RelayError::RateLimited: return CloseReason::RateLimited;
    case RelayError::ServerFull: return CloseReason::ServerFull;
    case RelayError::BadVersion: return CloseReason::BadVersion;
    case RelayError::BadToken: return CloseReason::HostLeft;
    case RelayError::None: break;
    }
    return CloseReason::ProtocolError;
}
} // namespace

int watchSteps(std::uint64_t tick, std::uint64_t frontier, bool& buffering) {
    if (frontier <= tick) { // nothing known to play: wait until a little is in hand again
        buffering = true;
        return 0;
    }
    const std::uint64_t ahead = frontier - tick;
    if (buffering) {
        if (ahead < kWatchDelayTicks) return 0;
        buffering = false;
    }
    if (ahead > kWatchCatchUpTicks) return static_cast<int>(std::min<std::uint64_t>(ahead - kWatchDelayTicks, kWatchMaxStepsPerTick));
    if (ahead > 2 * kWatchDelayTicks) return 2; // fell behind (a stall): a little faster until back in step
    return 1;
}

OnlineClient::OnlineClient(Transport& transport, ClientConfig config)
    : transport_(transport), config_(std::move(config)), rng_(config_.seed, 0xC11E47u) {}

OnlineClient::~OnlineClient() { leave(); }

void OnlineClient::event(ClientEventType type, int station, Emote e) {
    if (events_.size() >= kMaxQueuedEvents) events_.erase(events_.begin());
    events_.push_back({type, station, e});
}

std::vector<ClientEvent> OnlineClient::takeEvents() {
    std::vector<ClientEvent> out;
    out.swap(events_);
    return out;
}

void OnlineClient::sendRelay(const RelayPacket& p) { transport_.send(config_.relay, encodeRelay(p)); }

void OnlineClient::sendPeer(std::uint8_t toMask, const PeerPacket& p) {
    if (toMask == 0 || token_ == 0) return;
    RelayPacket d;
    d.type = RelayType::Data;
    d.token = token_;
    d.toMask = toMask;
    d.payload = encodePeer(p);
    if (d.payload.size() <= kMaxPayload) sendRelay(d);
}

void OnlineClient::sendLobby(int slot, const LobbyMessage& m) {
    if (slot < 0 || slot >= kMaxPeers || slot == slot_) return;
    PeerState& ps = peer(slot);
    if (!ps.channel) ps.channel = std::make_unique<ReliableChannel>();
    ps.channel->send(encodeLobby(m));
}

void OnlineClient::broadcastLobby(const LobbyMessage& m, bool watchers) {
    for (int s = 0; s < kMaxPeers; ++s)
        if (s != slot_ && peer(s).present && (watchers || !peer(s).watching)) sendLobby(s, m);
}

void OnlineClient::broadcastRoster() {
    LobbyMessage m;
    m.type = LobbyType::RosterSync;
    m.roster = roster_;
    broadcastLobby(m);
    event(ClientEventType::RosterChanged);
}

void OnlineClient::close(CloseReason why) {
    if (state_ == ClientState::Closed) return;
    if (token_ != 0) {
        RelayPacket p;
        p.type = RelayType::Leave;
        p.token = token_;
        sendRelay(p);
    }
    token_ = 0;
    state_ = ClientState::Closed;
    closeReason_ = why;
    event(ClientEventType::Closed);
}

void OnlineClient::host(std::uint64_t nowUs) {
    if (state_ != ClientState::Idle) return;
    nowUs_ = nowUs;
    hosting_ = true;
    watching_ = false;
    nonce_ = rng_.next();
    state_ = ClientState::Connecting;
    requestStartUs_ = requestSentUs_ = nowUs;
    RelayPacket p;
    p.type = RelayType::Create;
    p.nonce = nonce_;
    sendRelay(p);
}

void OnlineClient::watch(const std::string& code, std::uint64_t nowUs) {
    if (state_ != ClientState::Idle) return;
    join(code, nowUs);
    watching_ = true;
}

void OnlineClient::join(const std::string& code, std::uint64_t nowUs) {
    if (state_ != ClientState::Idle) return;
    nowUs_ = nowUs;
    hosting_ = false;
    watching_ = false;
    code_ = normalizeRoomCode(code);
    state_ = ClientState::Connecting;
    if (code_.empty()) return close(CloseReason::NoSuchRoom);
    nonce_ = rng_.next();
    requestStartUs_ = requestSentUs_ = nowUs;
    RelayPacket p;
    p.type = RelayType::Join;
    p.nonce = nonce_;
    p.code = code_;
    sendRelay(p);
}

void OnlineClient::leave() {
    if (state_ == ClientState::Idle || state_ == ClientState::Closed) return;
    close(CloseReason::Left);
}

std::optional<std::uint32_t> OnlineClient::pingMs(int station) const {
    if (station < 0 || station >= kMaxStations) return std::nullopt;
    const auto i = static_cast<std::size_t>(station);
    const std::uint8_t slot = session_ && state_ == ClientState::InMatch ? owners_[i] : roster_.seats[i].slot;
    if (slot >= kMaxPeers || static_cast<int>(slot) == slot_) return std::nullopt;
    return peers_[slot].rttMs;
}

std::optional<std::uint32_t> OnlineClient::peerPingMs(int slot) const {
    if (slot < 0 || slot >= kMaxPeers || slot == slot_) return std::nullopt;
    return peers_[static_cast<std::size_t>(slot)].rttMs;
}

bool OnlineClient::catchingUp() const {
    if (!watching_ || !session_ || state_ != ClientState::InMatch) return false;
    const std::uint64_t f = session_->inputFrontier();
    return f != ~0ull && f > session_->tick() && f - session_->tick() > kWatchCatchUpTicks;
}

void OnlineClient::update(std::uint64_t nowUs) {
    nowUs_ = std::max(nowUs_, nowUs);
    for (int guard = 0; guard < 4096; ++guard) {
        auto d = transport_.receive();
        if (!d) break;
        if (!(d->from == config_.relay)) continue; // only the relay talks to us
        if (const auto p = decodeRelay(d->data)) onRelay(*p);
    }
    if (state_ == ClientState::Idle || state_ == ClientState::Closed) return;
    if (state_ == ClientState::Connecting) {
        if (nowUs_ - requestStartUs_ > kHandshakeTimeoutUs) return close(CloseReason::RelayUnreachable);
        if (nowUs_ - requestSentUs_ >= kHandshakeRetryUs) {
            RelayPacket p;
            p.type = hosting_ ? RelayType::Create : RelayType::Join;
            p.nonce = nonce_;
            p.code = code_;
            sendRelay(p);
            requestSentUs_ = nowUs_;
        }
        return;
    }

    // Lobby messages that arrived.
    for (int s = 0; s < kMaxPeers && state_ != ClientState::Closed; ++s) {
        PeerState& ps = peer(s);
        if (!ps.channel) continue;
        if (ps.channel->failed()) {
            if (!isHost()) return close(CloseReason::ProtocolError);
            ps.channel.reset();
            freeSeatsOf(s);
            continue;
        }
        while (ps.channel && state_ != ClientState::Closed) {
            const auto raw = ps.channel->receive();
            if (!raw) break;
            if (const auto m = decodeLobby(*raw)) onLobby(s, *m);
            else if (!isHost()) return close(CloseReason::ProtocolError);
        }
    }
    if (state_ == ClientState::Closed) return;

    if (nowUs_ - lastRelayPingUs_ >= kRelayPingUs) {
        RelayPacket p;
        p.type = RelayType::Ping;
        p.token = token_;
        p.stamp = nowMs();
        sendRelay(p);
        lastRelayPingUs_ = nowUs_;
    }
    if (nowUs_ - relayHeardUs_ > kRelaySilenceUs) return close(CloseReason::RelayUnreachable);
    // A host of another build ignores the question altogether.
    if (watching_ && !watchAccepted_ && nowUs_ - watchAskedUs_ > kWatchAnswerUs) return close(CloseReason::BuildMismatch);
    if (nowUs_ - lastLobbyPingUs_ >= kLobbyPingUs && state_ != ClientState::InMatch) {
        std::uint8_t mask = 0;
        for (int s = 0; s < kMaxPeers; ++s)
            if (s != slot_ && peer(s).present) mask = static_cast<std::uint8_t>(mask | (1u << s));
        PeerPacket p;
        p.type = PeerType::Ping;
        p.stamp = std::max<std::uint32_t>(1, nowMs());
        sendPeer(mask, p);
        lastLobbyPingUs_ = nowUs_;
    }

    if (session_) {
        if (state_ == ClientState::InMatch) {
            if (isHost())
                hostDrops();
            else if (nowUs_ - peer(hostSlot_).lastHeardUs > kHostSilenceUs)
                return close(CloseReason::HostSilent);
        }
        const bool lingering = nowUs_ < lingerUntilUs_;
        if ((state_ == ClientState::InMatch || lingering) && nowUs_ - lastInputSendUs_ >= config_.inputSendUs) {
            bool delivered = sendInputs();
            if (isHost()) {
                sendWatcherDrops();
                delivered = sendWatcherInputs() && delivered;
            }
            if (delivered && session_->confirmedOver()) lingerUntilUs_ = 0; // nothing left to deliver
            lastInputSendUs_ = nowUs_;
        }
    }

    for (int s = 0; s < kMaxPeers; ++s) {
        PeerState& ps = peer(s);
        if (!ps.channel) continue;
        std::vector<PeerPacket> out;
        ps.channel->poll(nowUs_, out);
        for (const PeerPacket& p : out) sendPeer(static_cast<std::uint8_t>(1u << s), p);
    }
}

void OnlineClient::onRelay(const RelayPacket& p) {
    switch (p.type) {
    case RelayType::Created:
    case RelayType::Joined: {
        if (state_ != ClientState::Connecting || p.nonce != nonce_ || hosting_ != (p.type == RelayType::Created)) return;
        token_ = p.token;
        slot_ = p.index;
        hostSlot_ = p.host;
        code_ = p.code;
        relayHeardUs_ = lastRelayPingUs_ = nowUs_;
        state_ = ClientState::Lobby;
        onPeers(p.peers, p.host);
        event(ClientEventType::RoomReady);
        if (hosting_) {
            roster_ = Roster{};
            roster_.seats[0] = Seat{SeatKind::Human, static_cast<std::uint8_t>(slot_), sanitizeName(config_.name, 0), false, -1, 0};
            localStation_ = 0;
            broadcastRoster();
        } else if (watching_) {
            LobbyMessage ask;
            ask.type = LobbyType::Watch;
            ask.build = config_.build.substr(0, kMaxBuildLength);
            ask.name = anyNameChar(config_.name) ? sanitizeName(config_.name, 0) : std::string();
            sendLobby(hostSlot_, ask);
            watchAskedUs_ = nowUs_;
        } else {
            LobbyMessage hello;
            hello.type = LobbyType::Hello;
            hello.build = config_.build.substr(0, kMaxBuildLength);
            hello.name = anyNameChar(config_.name) ? sanitizeName(config_.name, 0) : std::string();
            sendLobby(hostSlot_, hello);
        }
        break;
    }
    case RelayType::Error:
        if (state_ == ClientState::Connecting && p.nonce == nonce_) close(fromError(p.error));
        else if (state_ != ClientState::Connecting && p.error == RelayError::BadToken) close(CloseReason::HostLeft);
        break;
    case RelayType::Pong:
        if (state_ == ClientState::Connecting) return;
        relayHeardUs_ = nowUs_;
        if (p.stamp != 0 && nowMs() >= p.stamp && nowMs() - p.stamp < 60'000) relayRttMs_ = nowMs() - p.stamp;
        onPeers(p.peers, p.host);
        break;
    case RelayType::RoomUpdate:
        if (state_ == ClientState::Connecting) return;
        relayHeardUs_ = nowUs_;
        if (p.closed == RoomClose::HostLeft) return close(CloseReason::HostLeft);
        if (p.closed == RoomClose::Expired) return close(CloseReason::RoomExpired);
        if (p.closed == RoomClose::Shutdown) return close(CloseReason::RelayShutdown);
        onPeers(p.peers, p.host);
        break;
    case RelayType::Relayed:
        if (state_ == ClientState::Connecting || state_ == ClientState::Idle || state_ == ClientState::Closed) return;
        if (const auto pp = decodePeer(p.payload)) onPeerPacket(p.index, *pp);
        break;
    default: break; // requests are never sent to games
    }
}

void OnlineClient::onPeers(std::uint8_t peers, std::uint8_t host) {
    hostSlot_ = host;
    for (int s = 0; s < kMaxPeers; ++s) {
        if (s == slot_) continue;
        PeerState& ps = peer(s);
        const bool present = (peers & (1u << s)) != 0;
        if (present && !ps.present) {
            ps = PeerState{};
            ps.present = true;
            ps.lastHeardUs = nowUs_;
            if (isHost() || s == hostSlot_) ps.channel = std::make_unique<ReliableChannel>();
        } else if (!present && ps.present) {
            ps.present = false;
            ps.channel.reset();
            if (isHost()) freeSeatsOf(s);
        }
    }
}

void OnlineClient::onPeerPacket(int from, const PeerPacket& p) {
    if (from == slot_ || from < 0 || from >= kMaxPeers) return;
    PeerState& ps = peer(from);
    if (!ps.present) { // its packet beat the relay's room update
        ps = PeerState{};
        ps.present = true;
        ps.lastHeardUs = nowUs_;
        if (isHost() || from == hostSlot_) ps.channel = std::make_unique<ReliableChannel>();
    }
    switch (p.type) {
    case PeerType::Reliable:
    case PeerType::Ack:
        if (ps.channel) ps.channel->onPacket(p);
        break;
    case PeerType::Ping: {
        ps.lastStamp = p.stamp;
        ps.stampHeardUs = nowUs_;
        PeerPacket pong;
        pong.type = PeerType::Pong;
        pong.stamp = p.stamp;
        sendPeer(static_cast<std::uint8_t>(1u << from), pong);
        break;
    }
    case PeerType::Pong: {
        const std::uint32_t rtt = nowMs() - p.stamp;
        if (rtt < 60'000) ps.rttMs = rtt;
        break;
    }
    case PeerType::Inputs: onInputs(from, p.inputs); break;
    }
}

void OnlineClient::onInputs(int from, const InputsPacket& in) {
    if (!session_ || in.epoch != epoch_) return;
    PeerState& ps = peer(from);
    ps.lastHeardUs = nowUs_;
    ps.tick = in.tick;
    ps.lastStamp = in.stamp;
    ps.stampHeardUs = nowUs_;
    const auto me = static_cast<std::size_t>(slot_);
    if (in.echo[me] != 0) {
        const std::int64_t rtt = static_cast<std::int64_t>(nowMs()) - in.echo[me] - in.echoAge[me];
        if (rtt >= 0 && rtt < 60'000) ps.rttMs = static_cast<std::uint32_t>(rtt);
    }
    for (std::size_t s = 0; s < ps.acks.size(); ++s) ps.acks[s] = std::max(ps.acks[s], in.confirmed[s]);
    for (const StationInput& si : in.stations) {
        // Only a station's own device speaks for it; a watcher hears every station from the host.
        if (owners_[si.station] != from && !(watching_ && from == hostSlot_)) continue;
        if (!session_->addInput(si)) session_->markDesynced();
    }
    if (from == hostSlot_ && !isHost() && in.hasHash) session_->checkHash(in.hashTick, in.hash, in.drops);
}

void OnlineClient::onLobby(int from, const LobbyMessage& m) {
    if (isHost()) {
        const auto station = roster_.stationOf(static_cast<std::uint8_t>(from));
        switch (m.type) {
        case LobbyType::Hello:
            if (!peer(from).watching) hostSeatGuest(from, m);
            break;
        case LobbyType::Watch: hostWatch(from, m); break;
        case LobbyType::Ready:
            if (station && !roster_.matchRunning) {
                roster_.seats[static_cast<std::size_t>(*station)].ready = m.ready;
                broadcastRoster();
            }
            break;
        case LobbyType::Name:
            if (station) {
                roster_.seats[static_cast<std::size_t>(*station)].name = sanitizeName(m.name, *station);
                broadcastRoster();
            }
            break;
        case LobbyType::Vote:
            if (station && !roster_.matchRunning) {
                roster_.seats[static_cast<std::size_t>(*station)].vote = m.vote;
                broadcastRoster();
            }
            break;
        case LobbyType::EmoteSent:
            if (station) {
                LobbyMessage e;
                e.type = LobbyType::EmoteSent;
                e.station = static_cast<std::uint8_t>(*station);
                e.emote = m.emote;
                broadcastLobby(e);
                event(ClientEventType::EmoteReceived, *station, m.emote);
            }
            break;
        case LobbyType::Leave:
            if (state_ == ClientState::InMatch && peer(from).inMatch && !peer(from).dropped) dropSlot(from);
            freeSeatsOf(from);
            break;
        default: break; // only the host sends the rest
        }
        return;
    }
    if (from != hostSlot_) return;
    switch (m.type) {
    case LobbyType::Welcome:
        if (m.station == kNoSlot) {
            if (watching_ && !watchAccepted_) {
                watchAccepted_ = true;
                event(ClientEventType::RosterChanged);
            }
        } else if (!watching_) {
            localStation_ = m.station;
        }
        break;
    case LobbyType::Refuse:
        close(m.refuse == RefuseReason::BuildMismatch ? CloseReason::BuildMismatch
              : m.refuse == RefuseReason::MatchRunning ? CloseReason::MatchRunning
                                                        : CloseReason::RoomFull);
        break;
    case LobbyType::RosterSync:
        roster_ = m.roster;
        if (const auto st = roster_.stationOf(static_cast<std::uint8_t>(slot_)); st && !watching_) localStation_ = st;
        event(ClientEventType::RosterChanged);
        break;
    case LobbyType::Start: {
        auto setup = decodeSetup(m.start.setup);
        if (!setup) return close(CloseReason::ProtocolError);
        if (setup->build != config_.build) return close(CloseReason::BuildMismatch);
        epoch_ = m.start.epoch;
        pendingStart_ = std::move(setup);
        pendingPack_ = m.start.pack;
        pendingInfo_ = m.start;
        pendingDrops_.clear();
        session_.reset();
        state_ = ClientState::Starting;
        event(ClientEventType::StartReceived);
        break;
    }
    case LobbyType::EmoteSent: event(ClientEventType::EmoteReceived, m.station, m.emote); break;
    case LobbyType::Drop: {
        if (owners_[m.drop.station] == slot_ || (pendingInfo_ && pendingInfo_->owners[m.drop.station] == slot_)) return close(CloseReason::Dropped);
        if (state_ == ClientState::Starting) {
            pendingDrops_.push_back(m.drop);
        } else if (session_) {
            if (session_->applyDrop(m.drop)) event(ClientEventType::StationDropped, m.drop.station);
            else session_->markDesynced();
        }
        break;
    }
    case LobbyType::BackToLobby:
        if (m.epoch != epoch_ || (state_ != ClientState::InMatch && state_ != ClientState::Starting)) break;
        state_ = ClientState::Lobby;
        pendingStart_.reset();
        pendingInfo_.reset();
        lingerUntilUs_ = std::max(lingerUntilUs_, nowUs_ + kLingerUs);
        event(ClientEventType::BackInLobby);
        break;
    default: break;
    }
}

void OnlineClient::hostSeatGuest(int from, const LobbyMessage& hello) {
    LobbyMessage reply;
    if (const auto st = roster_.stationOf(static_cast<std::uint8_t>(from))) { // a repeat: same answer
        reply.type = LobbyType::Welcome;
        reply.station = static_cast<std::uint8_t>(*st);
        sendLobby(from, reply);
        return;
    }
    reply.type = LobbyType::Refuse;
    const auto free = roster_.firstFree();
    if (hello.build != config_.build) reply.refuse = RefuseReason::BuildMismatch;
    else if (roster_.matchRunning) reply.refuse = RefuseReason::MatchRunning;
    else if (!free) reply.refuse = RefuseReason::RoomFull;
    else reply.type = LobbyType::Welcome;
    if (reply.type == LobbyType::Refuse) return sendLobby(from, reply);
    roster_.seats[static_cast<std::size_t>(*free)] = Seat{SeatKind::Human, static_cast<std::uint8_t>(from), sanitizeName(hello.name, *free), false, -1, 0};
    reply.station = static_cast<std::uint8_t>(*free);
    sendLobby(from, reply);
    broadcastRoster();
}

void OnlineClient::hostWatch(int from, const LobbyMessage& m) {
    PeerState& ps = peer(from);
    if (roster_.stationOf(static_cast<std::uint8_t>(from))) return; // a player: it already has a seat
    LobbyMessage reply;
    if (m.build != config_.build) {
        reply.type = LobbyType::Refuse;
        reply.refuse = RefuseReason::BuildMismatch;
        sendLobby(from, reply);
        return;
    }
    reply.type = LobbyType::Welcome;
    reply.station = kNoSlot;
    sendLobby(from, reply);
    if (ps.watching) return; // a repeat
    ps.watching = true;
    ps.startSent = false;
    ps.dropsSent = 0;
    ps.acks = {};
    ps.lastHeardUs = nowUs_;
    roster_.watchers = static_cast<std::uint8_t>(roster_.watchers | (1u << from));
    broadcastRoster();
    // A match under way: the watcher follows it from the start (the host has every station's input).
    if (roster_.matchRunning && currentStart_ && session_ && state_ == ClientState::InMatch) {
        LobbyMessage start;
        start.type = LobbyType::Start;
        start.start = *currentStart_;
        sendLobby(from, start);
        ps.startSent = true;
    }
}

void OnlineClient::freeSeatsOf(int slot) {
    bool changed = false;
    if (slot >= 0 && slot < kMaxPeers && (roster_.watchers & (1u << slot)) != 0) {
        roster_.watchers = static_cast<std::uint8_t>(roster_.watchers & ~(1u << slot));
        peer(slot).watching = false;
        changed = true;
    }
    for (Seat& s : roster_.seats)
        if (s.kind == SeatKind::Human && s.slot == slot) {
            s = Seat{};
            changed = true;
        }
    if (changed) broadcastRoster();
}

bool OnlineClient::setCpuSeat(int station, bool on, std::uint8_t level) {
    if (!isHost() || state_ != ClientState::Lobby || station < 0 || station >= kMaxStations) return false;
    Seat& seat = roster_.seats[static_cast<std::size_t>(station)];
    if (on) {
        if (seat.kind == SeatKind::Human) return false;
        seat = Seat{SeatKind::Cpu, static_cast<std::uint8_t>(slot_), "CPU" + std::to_string(station + 1), true, -1, level};
    } else {
        if (seat.kind != SeatKind::Cpu) return false;
        seat = Seat{};
    }
    broadcastRoster();
    return true;
}

void OnlineClient::setReady(bool ready) {
    if (state_ != ClientState::Lobby) return;
    if (isHost()) {
        if (localStation_) roster_.seats[static_cast<std::size_t>(*localStation_)].ready = ready;
        broadcastRoster();
        return;
    }
    LobbyMessage m;
    m.type = LobbyType::Ready;
    m.ready = ready;
    sendLobby(hostSlot_, m);
}

void OnlineClient::setName(const std::string& name) {
    config_.name = name;
    if (state_ != ClientState::Lobby && state_ != ClientState::InMatch && state_ != ClientState::Starting) return;
    if (isHost()) {
        if (localStation_) roster_.seats[static_cast<std::size_t>(*localStation_)].name = sanitizeName(name, *localStation_);
        broadcastRoster();
        return;
    }
    LobbyMessage m;
    m.type = LobbyType::Name;
    m.name = sanitizeName(name, localStation_.value_or(0));
    sendLobby(hostSlot_, m);
}

void OnlineClient::vote(int mode) {
    if (state_ != ClientState::Lobby || mode < -1 || mode >= static_cast<int>(gameplay::kVoteModeCount)) return;
    if (isHost()) {
        if (localStation_) roster_.seats[static_cast<std::size_t>(*localStation_)].vote = static_cast<std::int8_t>(mode);
        broadcastRoster();
        return;
    }
    LobbyMessage m;
    m.type = LobbyType::Vote;
    m.vote = static_cast<std::int8_t>(mode);
    sendLobby(hostSlot_, m);
}

void OnlineClient::emote(Emote e) {
    if (state_ == ClientState::Idle || state_ == ClientState::Connecting || state_ == ClientState::Closed) return;
    if (isHost()) {
        if (!localStation_) return;
        LobbyMessage m;
        m.type = LobbyType::EmoteSent;
        m.station = static_cast<std::uint8_t>(*localStation_);
        m.emote = e;
        broadcastLobby(m);
        event(ClientEventType::EmoteReceived, *localStation_, e);
        return;
    }
    LobbyMessage m;
    m.type = LobbyType::EmoteSent;
    m.emote = e;
    sendLobby(hostSlot_, m); // the host sends it back to everyone, this device included
}

bool OnlineClient::startMatch(const MatchSpec& spec, gameplay::LevelProvider& levels) {
    if (!isHost() || state_ != ClientState::Lobby || spec.pack.size() > kMaxPackText) return false;
    MatchSetup setup;
    setup.build = config_.build;
    setup.mode = spec.mode;
    setup.config = spec.config;
    StartInfo info;
    for (int s = 0; s < kMaxStations; ++s) {
        const Seat& seat = roster_.seats[static_cast<std::size_t>(s)];
        if (seat.kind == SeatKind::Empty) continue;
        setup.participants.push_back({s, seat.kind == SeatKind::Cpu ? gameplay::ParticipantKind::Bot : gameplay::ParticipantKind::Human});
        info.owners[static_cast<std::size_t>(s)] = seat.slot;
    }
    if (setup.participants.size() < 2) return false;
    info.epoch = static_cast<std::uint16_t>(epoch_ + 1);
    info.setup = encodeSetup(setup);
    info.pack = spec.pack;
    // Everyone, the host included, plays the setup as parsed back from the text, so no field the text
    // leaves out can differ between devices.
    const auto parsed = decodeSetup(info.setup);
    if (!parsed) return false;
    epoch_ = info.epoch;
    roster_.matchRunning = true;
    broadcastRoster();
    LobbyMessage m;
    m.type = LobbyType::Start;
    m.start = info;
    broadcastLobby(m);
    currentStart_ = info;
    beginMatch(info, *parsed, levels);
    for (PeerState& ps : peers_)
        if (ps.present && ps.watching) ps.startSent = true;
    return true;
}

bool OnlineClient::acceptStart(gameplay::LevelProvider& levels) {
    if (state_ != ClientState::Starting || !pendingStart_ || !pendingInfo_) return false;
    beginMatch(*pendingInfo_, *pendingStart_, levels);
    for (const DropInfo& d : pendingDrops_) {
        if (session_->applyDrop(d)) event(ClientEventType::StationDropped, d.station);
        else session_->markDesynced();
    }
    pendingDrops_.clear();
    return true;
}

void OnlineClient::beginMatch(const StartInfo& start, const MatchSetup& setup, gameplay::LevelProvider& levels) {
    owners_ = start.owners;
    SessionSetup ss;
    ss.config = setup.config;
    ss.participants = setup.participants;
    ss.hasher = config_.hasher;
    for (std::size_t s = 0; s < owners_.size(); ++s) ss.local[s] = owners_[s] == slot_;
    session_ = std::make_unique<RollbackSession>(ss, levels);
    for (int s = 0; s < kMaxPeers; ++s) {
        PeerState& ps = peer(s);
        ps.inMatch = s != slot_ && std::find(owners_.begin(), owners_.end(), static_cast<std::uint8_t>(s)) != owners_.end();
        ps.dropped = false;
        ps.acks = {};
        ps.tick = 0;
        ps.lastHeardUs = nowUs_;
    }
    heldPresses_ = {};
    drops_.clear();
    for (PeerState& ps : peers_) {
        ps.startSent = false;
        ps.dropsSent = 0;
    }
    watchBuffering_ = true;
    matchStartUs_ = nowUs_;
    lingerUntilUs_ = 0;
    overReported_ = desyncReported_ = false;
    syncCount_ = 0;
    state_ = ClientState::InMatch;
    event(ClientEventType::MatchStarted);
}

std::uint8_t OnlineClient::matchMask() const {
    std::uint8_t m = 0;
    for (int s = 0; s < kMaxPeers; ++s) {
        const PeerState& ps = peers_[static_cast<std::size_t>(s)];
        if (ps.inMatch && ps.present && !ps.dropped) m = static_cast<std::uint8_t>(m | (1u << s));
    }
    return m;
}

bool OnlineClient::aheadOfOthers() const {
    double sum = 0.0;
    int n = 0;
    constexpr double kTicksPerUs = gameplay::geom::kTickRate / 1e6;
    for (int s = 0; s < kMaxPeers; ++s) {
        const PeerState& ps = peers_[static_cast<std::size_t>(s)];
        if (!ps.inMatch || !ps.present || ps.dropped || nowUs_ - ps.lastHeardUs > kHeardRecentlyUs) continue;
        // Where it is now: what it said, plus the time since, plus half a round trip.
        const double oneWayUs = ps.rttMs ? *ps.rttMs * 500.0 : 0.0;
        sum += ps.tick + static_cast<double>(nowUs_ - ps.lastHeardUs) * kTicksPerUs + oneWayUs * kTicksPerUs;
        ++n;
    }
    return n > 0 && static_cast<double>(session_->tick()) - sum / n > kSyncSlackTicks;
}

StepResult OnlineClient::stepMatch(const std::array<int, kMaxStations>& presses) {
    if (!session_ || state_ != ClientState::InMatch) return StepResult::NotPlaying;
    if (watching_) {
        // A watcher never predicts: it plays only ticks whose input is all in, a little behind the room.
        session_->reconcile();
        if (session_->desynced()) {
            if (!desyncReported_) event(ClientEventType::Desynced);
            desyncReported_ = true;
            return StepResult::Desynced;
        }
        if (session_->confirmedOver()) {
            if (!overReported_) lingerUntilUs_ = nowUs_ + kLingerUs;
            overReported_ = true;
            return StepResult::Over;
        }
        const int n = watchSteps(session_->tick(), session_->inputFrontier(), watchBuffering_);
        for (int i = 0; i < n && session_->canAdvance(); ++i) session_->advance({});
        return n > 0 ? StepResult::Advanced : StepResult::Stalled;
    }
    for (int s = 0; s < kMaxStations; ++s)
        if (session_->isLocal(s)) {
            const auto i = static_cast<std::size_t>(s);
            heldPresses_[i] = std::clamp(heldPresses_[i] + presses[i], 0, kMaxPressesPerTick);
        }
    session_->reconcile();
    if (session_->desynced()) {
        if (!desyncReported_) event(ClientEventType::Desynced);
        desyncReported_ = true;
        return StepResult::Desynced;
    }
    if (session_->confirmedOver()) {
        if (!overReported_) lingerUntilUs_ = nowUs_ + kLingerUs;
        overReported_ = true;
        return StepResult::Over;
    }
    if (!session_->canAdvance()) return StepResult::Stalled;
    if (aheadOfOthers()) {
        if (++syncCount_ >= kSyncSkipEvery) {
            syncCount_ = 0;
            ++skipped_;
            return StepResult::Skipped;
        }
    } else {
        syncCount_ = 0;
    }
    session_->advance(heldPresses_);
    heldPresses_ = {};
    return StepResult::Advanced;
}

void OnlineClient::returnToLobby() {
    if (!isHost() || state_ != ClientState::InMatch) return;
    roster_.matchRunning = false;
    currentStart_.reset();
    for (Seat& s : roster_.seats)
        if (s.kind == SeatKind::Human) s.ready = false;
    LobbyMessage back;
    back.type = LobbyType::BackToLobby;
    back.epoch = epoch_;
    broadcastLobby(back);
    broadcastRoster();
    state_ = ClientState::Lobby;
    lingerUntilUs_ = std::max(lingerUntilUs_, nowUs_ + kLingerUs);
    event(ClientEventType::BackInLobby);
}

bool OnlineClient::sendInputs() {
    // A watcher tells the host how much it has (its acknowledgement), and nobody else anything.
    const std::uint8_t to = watching_ ? (hostSlot_ >= 0 && hostSlot_ < kMaxPeers ? static_cast<std::uint8_t>(1u << hostSlot_) : std::uint8_t{0}) : matchMask();
    if (to == 0) return false;
    InputsPacket in;
    in.epoch = epoch_;
    in.tick = static_cast<std::uint32_t>(session_->tick());
    in.stamp = std::max<std::uint32_t>(1, nowMs());
    for (int s = 0; s < kMaxPeers; ++s) {
        const PeerState& ps = peers_[static_cast<std::size_t>(s)];
        if (ps.lastStamp == 0) continue;
        in.echo[static_cast<std::size_t>(s)] = ps.lastStamp;
        in.echoAge[static_cast<std::size_t>(s)] = static_cast<std::uint16_t>(std::min<std::uint64_t>(65535, (nowUs_ - ps.stampHeardUs) / 1000));
    }
    for (int s = 0; s < kWireStations; ++s) in.confirmed[static_cast<std::size_t>(s)] = session_->knownCount(s);
    if (const auto h = session_->latestHash()) {
        in.hasHash = true;
        in.hashTick = h->first;
        in.hash = h->second;
    }
    in.drops = static_cast<std::uint8_t>(std::min(255, session_->dropCount()));
    std::vector<int> mine;
    for (int s = 0; s < kMaxStations; ++s)
        if (session_->isLocal(s)) mine.push_back(s);
    bool everyoneHasAll = true;
    if (!mine.empty()) {
        const std::size_t budget = (kMaxPayload - kInputsFixedSize) / mine.size();
        for (int s : mine) {
            std::uint32_t from = std::numeric_limits<std::uint32_t>::max();
            for (int r = 0; r < kMaxPeers; ++r)
                if (to & (1u << r)) from = std::min(from, peers_[static_cast<std::size_t>(r)].acks[static_cast<std::size_t>(s)]);
            everyoneHasAll = everyoneHasAll && from >= session_->knownCount(s);
            in.stations.push_back(session_->inputFor(s, from, budget));
        }
    }
    PeerPacket p;
    p.type = PeerType::Inputs;
    p.inputs = std::move(in);
    sendPeer(to, p);
    return everyoneHasAll;
}

bool OnlineClient::sendWatcherInputs() {
    bool allHave = true;
    std::vector<int> playing;
    for (int s = 0; s < kMaxStations; ++s)
        if (session_->isPlaying(s)) playing.push_back(s);
    if (playing.empty()) return true;
    const std::size_t budget = (kMaxPayload - kInputsFixedSize) / playing.size();
    for (int w = 0; w < kMaxPeers; ++w) {
        const PeerState& ps = peers_[static_cast<std::size_t>(w)];
        if (!ps.present || !ps.watching || !ps.startSent) continue;
        InputsPacket in;
        in.epoch = epoch_;
        in.tick = static_cast<std::uint32_t>(session_->tick());
        in.stamp = std::max<std::uint32_t>(1, nowMs());
        for (int s = 0; s < kMaxPeers; ++s) {
            const PeerState& other = peers_[static_cast<std::size_t>(s)];
            if (other.lastStamp == 0) continue;
            in.echo[static_cast<std::size_t>(s)] = other.lastStamp;
            in.echoAge[static_cast<std::size_t>(s)] = static_cast<std::uint16_t>(std::min<std::uint64_t>(65535, (nowUs_ - other.stampHeardUs) / 1000));
        }
        for (int s = 0; s < kWireStations; ++s) in.confirmed[static_cast<std::size_t>(s)] = session_->knownCount(s);
        if (const auto h = session_->latestHash()) {
            in.hasHash = true;
            in.hashTick = h->first;
            in.hash = h->second;
        }
        in.drops = static_cast<std::uint8_t>(std::min(255, session_->dropCount()));
        for (int s : playing) {
            const std::uint32_t from = ps.acks[static_cast<std::size_t>(s)];
            allHave = allHave && from >= session_->knownCount(s);
            in.stations.push_back(session_->inputFor(s, from, budget));
        }
        PeerPacket p;
        p.type = PeerType::Inputs;
        p.inputs = std::move(in);
        sendPeer(static_cast<std::uint8_t>(1u << w), p);
    }
    return allHave;
}

// A watcher follows a drop once it has the dropped station's input up to its end: the drop then only
// says "nothing more comes", which it can always take (the players' drops reach back to what the
// slowest player had, and a watcher may be further behind than that).
void OnlineClient::sendWatcherDrops() {
    for (int w = 0; w < kMaxPeers; ++w) {
        PeerState& ps = peer(w);
        if (!ps.present || !ps.watching || !ps.startSent) continue;
        while (ps.dropsSent < drops_.size()) {
            const DropInfo& d = drops_[ps.dropsSent];
            if (ps.acks[d.station] < d.endTick) break; // in order: the next waits for its input
            LobbyMessage m;
            m.type = LobbyType::Drop;
            m.drop.station = d.station;
            m.drop.endTick = d.endTick;
            m.drop.base = d.endTick;
            sendLobby(w, m);
            ++ps.dropsSent;
        }
    }
}

void OnlineClient::hostDrops() {
    for (int s = 0; s < kMaxPeers; ++s) {
        const PeerState& ps = peer(s);
        if (!ps.inMatch || ps.dropped) continue;
        if (!ps.present || nowUs_ - ps.lastHeardUs > kDropUs) dropSlot(s);
    }
}

void OnlineClient::dropSlot(int slot) {
    peer(slot).dropped = true;
    for (int s = 0; s < kMaxStations; ++s) {
        if (owners_[static_cast<std::size_t>(s)] != slot || session_->dropped(s) || !session_->isPlaying(s)) continue;
        DropInfo d;
        d.station = static_cast<std::uint8_t>(s);
        d.endTick = session_->knownCount(s);
        d.base = d.endTick;
        for (int r = 0; r < kMaxPeers; ++r) {
            const PeerState& other = peer(r);
            if (r != slot && other.inMatch && other.present && !other.dropped) d.base = std::min(d.base, other.acks[static_cast<std::size_t>(s)]);
        }
        d.presses = session_->pressesBetween(s, d.base, d.endTick);
        if (d.presses.size() > kMaxDropPresses) {
            d.presses.erase(d.presses.begin(), d.presses.end() - static_cast<std::ptrdiff_t>(kMaxDropPresses));
            d.base = d.presses.front().tick;
        }
        if (!session_->applyDrop(d)) continue;
        LobbyMessage m;
        m.type = LobbyType::Drop;
        m.drop = d;
        broadcastLobby(m, false); // watchers hear of it once they have the input up to it (sendWatcherDrops)
        drops_.push_back(d);
        event(ClientEventType::StationDropped, s);
    }
}

} // namespace spindle::net
