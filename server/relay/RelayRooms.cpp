#include "relay/RelayRooms.hpp"

#include <algorithm>

namespace spindle::relay {

using net::RelayError;
using net::RelayPacket;
using net::RelayType;
using net::RoomClose;

namespace {
constexpr std::uint64_t kUsPerSecond = 1'000'000;
constexpr std::uint64_t kUsPerMinute = 60 * kUsPerSecond;

std::uint64_t perUnit(std::uint64_t window, int count) { return window / static_cast<std::uint64_t>(std::max(1, count)); }
} // namespace

bool RelayRooms::Bucket::take(std::uint64_t nowUs, std::uint64_t cost, std::uint64_t cap) {
    if (!primed) {
        primed = true;
        credit = cap;
    } else if (nowUs > lastUs) {
        credit = std::min(cap, credit + (nowUs - lastUs));
    }
    lastUs = std::max(lastUs, nowUs);
    if (credit < cost) return false;
    credit -= cost;
    return true;
}

RelayRooms::RelayRooms(Random random, RelayLimits limits) : random_(std::move(random)), limits_(limits) {}

RelayRooms::HostState* RelayRooms::host(const net::Endpoint& from, std::uint64_t nowUs) {
    // A loopback source is a tunnel on this machine (playit.gg and the like) forwarding every player,
    // each from its own local port: limit those per port, or one busy player would limit them all.
    const net::Endpoint key = from.isLoopback() ? from : from.hostOnly();
    auto it = hosts_.find(key);
    if (it == hosts_.end()) {
        if (hosts_.size() >= limits_.maxTrackedHosts) return nullptr; // fail closed under a flood of addresses
        it = hosts_.emplace(key, HostState{}).first;
    }
    it->second.lastSeenUs = nowUs;
    return &it->second;
}

void RelayRooms::reply(std::vector<Outgoing>& out, const net::Endpoint& to, const RelayPacket& p) { out.push_back({to, net::encodeRelay(p)}); }

void RelayRooms::error(std::vector<Outgoing>& out, const net::Endpoint& to, std::uint32_t nonce, RelayError e) {
    RelayPacket p;
    p.type = RelayType::Error;
    p.nonce = nonce;
    p.error = e;
    reply(out, to, p);
}

void RelayRooms::receive(const net::Endpoint& from, std::span<const std::uint8_t> data, std::uint64_t nowUs, std::vector<Outgoing>& out) {
    ++stats_.packetsIn;
    if (data.size() > net::kMaxDatagram) {
        ++stats_.malformed;
        return;
    }
    HostState* h = host(from, nowUs);
    if (!h || !h->packets.take(nowUs, perUnit(kUsPerSecond, limits_.packetsPerSecond), kUsPerSecond)) {
        ++stats_.rateLimited;
        return;
    }
    const auto header = net::peekRelayHeader(data);
    if (!header) {
        ++stats_.malformed;
        return;
    }
    if (header->version != net::kProtocolVersion) {
        // A different spindle: tell it, in the frozen header + ERROR layout every version keeps, and
        // never with a reply longer than the request.
        ++stats_.malformed;
        const bool request = header->type == RelayType::Create || header->type == RelayType::Join;
        if (request && data.size() >= net::kHeaderSize + 5) {
            const std::uint32_t nonce = static_cast<std::uint32_t>(data[4]) | (static_cast<std::uint32_t>(data[5]) << 8) |
                                        (static_cast<std::uint32_t>(data[6]) << 16) | (static_cast<std::uint32_t>(data[7]) << 24);
            error(out, from, nonce, RelayError::BadVersion);
        }
        return;
    }
    const auto p = net::decodeRelay(data);
    if (!p) {
        ++stats_.malformed;
        return;
    }
    switch (p->type) {
    case RelayType::Create:
    case RelayType::Join: handshake(from, *p, *h, nowUs, out); break;
    case RelayType::Data:
    case RelayType::Ping:
    case RelayType::Leave: withToken(from, *p, nowUs, out); break;
    default: ++stats_.malformed; break; // relay -> game packets are never accepted
    }
}

std::uint8_t RelayRooms::peerMask(const Room& room) const {
    std::uint8_t m = 0;
    for (std::size_t i = 0; i < room.peers.size(); ++i)
        if (room.peers[i].used) m = static_cast<std::uint8_t>(m | (1u << i));
    return m;
}

void RelayRooms::sendJoined(std::vector<Outgoing>& out, const Room& room, int index, RelayType type, std::uint32_t nonce) {
    const Peer& peer = room.peers[static_cast<std::size_t>(index)];
    RelayPacket p;
    p.type = type;
    p.nonce = nonce;
    p.code = room.code;
    p.token = peer.token;
    p.index = static_cast<std::uint8_t>(index);
    p.peers = peerMask(room);
    p.host = static_cast<std::uint8_t>(room.host);
    reply(out, peer.addr, p);
}

void RelayRooms::broadcastUpdate(std::vector<Outgoing>& out, const Room& room, RoomClose closed, int except) {
    RelayPacket p;
    p.type = RelayType::RoomUpdate;
    p.peers = peerMask(room);
    p.host = static_cast<std::uint8_t>(room.host);
    p.closed = closed;
    for (std::size_t i = 0; i < room.peers.size(); ++i)
        if (room.peers[i].used && static_cast<int>(i) != except) reply(out, room.peers[i].addr, p);
}

std::string RelayRooms::newCode() {
    std::string code(net::kCodeLength, ' ');
    for (char& c : code) c = net::kCodeAlphabet[static_cast<std::size_t>(random_() % net::kCodeAlphabet.size())];
    return code;
}

std::uint64_t RelayRooms::newToken() {
    for (;;) {
        const std::uint64_t t = random_();
        if (t != 0 && !tokens_.count(t)) return t;
    }
}

void RelayRooms::handshake(const net::Endpoint& from, const RelayPacket& p, HostState& h, std::uint64_t nowUs, std::vector<Outgoing>& out) {
    const RelayType answer = p.type == RelayType::Create ? RelayType::Created : RelayType::Joined;
    // Already in a room from this address: a repeat of the same request (its reply was lost) gets the
    // same answer again, anything else means the old session is gone.
    Room* oldRoom = nullptr;
    int oldIndex = -1;
    for (auto& [code, room] : rooms_)
        for (std::size_t i = 0; i < room.peers.size() && !oldRoom; ++i)
            if (room.peers[i].used && room.peers[i].addr == from) {
                oldRoom = &room;
                oldIndex = static_cast<int>(i);
            }
    if (oldRoom) {
        const Peer& peer = oldRoom->peers[static_cast<std::size_t>(oldIndex)];
        const bool same = peer.joinNonce == p.nonce && (p.type == RelayType::Create ? oldIndex == oldRoom->host : oldRoom->code == p.code);
        if (same) return sendJoined(out, *oldRoom, oldIndex, answer, p.nonce);
        removePeer(*oldRoom, oldIndex, RoomClose::HostLeft, out);
    }
    if (p.type == RelayType::Create) {
        if (!h.creates.take(nowUs, perUnit(kUsPerMinute, limits_.createsPerMinute), kUsPerMinute)) {
            ++stats_.rateLimited;
            return error(out, from, p.nonce, RelayError::RateLimited);
        }
        if (rooms_.size() >= static_cast<std::size_t>(std::max(0, limits_.maxRooms))) return error(out, from, p.nonce, RelayError::ServerFull);
        std::string code;
        for (int attempt = 0; attempt < 32 && code.empty(); ++attempt) {
            std::string c = newCode();
            if (!rooms_.count(c)) code = std::move(c);
        }
        if (code.empty()) return error(out, from, p.nonce, RelayError::ServerFull);
        Room room;
        room.code = code;
        room.host = 0;
        room.lastDataUs = nowUs;
        room.peers[0] = Peer{true, from, newToken(), nowUs, p.nonce};
        tokens_[room.peers[0].token] = Slot{code, 0};
        const auto it = rooms_.emplace(code, std::move(room)).first;
        ++stats_.roomsCreated;
        sendJoined(out, it->second, 0, answer, p.nonce);
        return;
    }
    if (!h.joins.take(nowUs, perUnit(kUsPerMinute, limits_.joinsPerMinute), kUsPerMinute)) {
        ++stats_.rateLimited;
        return error(out, from, p.nonce, RelayError::RateLimited);
    }
    const auto it = rooms_.find(p.code);
    if (it == rooms_.end()) {
        ++stats_.refusedJoins;
        return error(out, from, p.nonce, RelayError::NoSuchRoom);
    }
    Room& room = it->second;
    const auto free = std::find_if(room.peers.begin(), room.peers.end(), [](const Peer& q) { return !q.used; });
    if (free == room.peers.end()) {
        ++stats_.refusedJoins;
        return error(out, from, p.nonce, RelayError::RoomFull);
    }
    const int index = static_cast<int>(free - room.peers.begin());
    *free = Peer{true, from, newToken(), nowUs, p.nonce};
    tokens_[free->token] = Slot{room.code, index};
    ++stats_.joins;
    sendJoined(out, room, index, answer, p.nonce);
    broadcastUpdate(out, room, RoomClose::Open, index);
}

void RelayRooms::withToken(const net::Endpoint& from, const RelayPacket& p, std::uint64_t nowUs, std::vector<Outgoing>& out) {
    const auto t = tokens_.find(p.token);
    if (t == tokens_.end()) {
        if (p.type != RelayType::Leave) error(out, from, 0, RelayError::BadToken); // smaller than DATA or PING
        return;
    }
    const auto r = rooms_.find(t->second.code);
    if (r == rooms_.end()) return; // cannot happen: rooms and tokens are removed together
    Room& room = r->second;
    const int index = t->second.index;
    Peer& peer = room.peers[static_cast<std::size_t>(index)];
    peer.addr = from; // the token proves who it is, so follow a NAT that moved its port
    peer.lastSeenUs = nowUs;
    switch (p.type) {
    case RelayType::Data: {
        room.lastDataUs = nowUs;
        RelayPacket fwd;
        fwd.type = RelayType::Relayed;
        fwd.index = static_cast<std::uint8_t>(index);
        fwd.payload = p.payload;
        const auto wire = net::encodeRelay(fwd);
        for (std::size_t i = 0; i < room.peers.size(); ++i) {
            if (!(p.toMask & (1u << i)) || static_cast<int>(i) == index || !room.peers[i].used) continue;
            out.push_back({room.peers[i].addr, wire});
            ++stats_.forwarded;
            stats_.bytesForwarded += wire.size();
        }
        break;
    }
    case RelayType::Ping: {
        RelayPacket pong;
        pong.type = RelayType::Pong;
        pong.stamp = p.stamp;
        pong.peers = peerMask(room);
        pong.host = static_cast<std::uint8_t>(room.host);
        reply(out, from, pong);
        break;
    }
    case RelayType::Leave: removePeer(room, index, RoomClose::HostLeft, out); break;
    default: break;
    }
}

void RelayRooms::removePeer(Room& room, int index, RoomClose hostReason, std::vector<Outgoing>& out) {
    Peer& peer = room.peers[static_cast<std::size_t>(index)];
    tokens_.erase(peer.token);
    peer = Peer{};
    if (index == room.host || peerMask(room) == 0) {
        const std::string code = room.code;
        closeRoom(code, hostReason, out);
        return;
    }
    broadcastUpdate(out, room, RoomClose::Open, -1);
}

void RelayRooms::closeRoom(const std::string& code, RoomClose why, std::vector<Outgoing>& out) {
    const auto it = rooms_.find(code);
    if (it == rooms_.end()) return;
    Room& room = it->second;
    broadcastUpdate(out, room, why, -1);
    for (const Peer& peer : room.peers)
        if (peer.used) tokens_.erase(peer.token);
    rooms_.erase(it);
    ++stats_.roomsClosed;
}

void RelayRooms::tick(std::uint64_t nowUs, std::vector<Outgoing>& out) {
    std::vector<std::string> codes;
    codes.reserve(rooms_.size());
    for (const auto& [code, room] : rooms_) codes.push_back(code);
    std::sort(codes.begin(), codes.end()); // a fixed order, so runs repeat exactly
    for (const std::string& code : codes) {
        for (int i = 0; i < net::kMaxPeers; ++i) {
            const auto it = rooms_.find(code);
            if (it == rooms_.end()) break;
            const Peer& peer = it->second.peers[static_cast<std::size_t>(i)];
            if (peer.used && nowUs > peer.lastSeenUs && nowUs - peer.lastSeenUs > limits_.peerTimeoutUs) {
                ++stats_.timeouts;
                removePeer(it->second, i, RoomClose::HostLeft, out);
            }
        }
        const auto it = rooms_.find(code);
        if (it != rooms_.end() && nowUs > it->second.lastDataUs && nowUs - it->second.lastDataUs > limits_.roomIdleUs)
            closeRoom(code, RoomClose::Expired, out);
    }
    for (auto it = hosts_.begin(); it != hosts_.end();) {
        if (nowUs > it->second.lastSeenUs && nowUs - it->second.lastSeenUs > kHostForgetUs)
            it = hosts_.erase(it);
        else
            ++it;
    }
}

void RelayRooms::shutdown(std::vector<Outgoing>& out) {
    std::vector<std::string> codes;
    for (const auto& [code, room] : rooms_) codes.push_back(code);
    std::sort(codes.begin(), codes.end());
    for (const std::string& code : codes) closeRoom(code, RoomClose::Shutdown, out);
}

} // namespace spindle::relay
