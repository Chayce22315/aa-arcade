#include "net/Protocol.hpp"

#include <algorithm>

#include "net/Wire.hpp"

namespace spindle::net {

bool validRoomCode(std::string_view code) {
    return code.size() == kCodeLength && std::all_of(code.begin(), code.end(), [](char c) { return kCodeAlphabet.find(c) != std::string_view::npos; });
}

std::string normalizeRoomCode(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (c == ' ' || c == '-' || c == '\t') continue;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        out.push_back(c);
        if (out.size() > kCodeLength) return {};
    }
    return validRoomCode(out) ? out : std::string();
}

namespace {

void header(ByteWriter& w, std::uint8_t type) {
    w.u8(kMagic0);
    w.u8(kMagic1);
    w.u8(kProtocolVersion);
    w.u8(type);
}

void code(ByteWriter& w, const std::string& c) {
    for (std::size_t i = 0; i < kCodeLength; ++i) w.u8(i < c.size() ? static_cast<std::uint8_t>(c[i]) : std::uint8_t{'?'});
}

std::string code(ByteReader& r) {
    const auto b = r.bytes(kCodeLength);
    std::string c(b.begin(), b.end());
    if (r.ok() && !validRoomCode(c)) r.fail();
    return c;
}

bool slotMask(std::uint8_t m) { return (m & ~0x0Fu) == 0; }

} // namespace

std::optional<RelayHeader> peekRelayHeader(std::span<const std::uint8_t> data) {
    if (data.size() < kHeaderSize || data[0] != kMagic0 || data[1] != kMagic1) return std::nullopt;
    return RelayHeader{data[2], static_cast<RelayType>(data[3])};
}

std::vector<std::uint8_t> encodeRelay(const RelayPacket& p) {
    ByteWriter w;
    header(w, static_cast<std::uint8_t>(p.type));
    switch (p.type) {
    case RelayType::Create:
        w.u32(p.nonce);
        w.padTo(kHandshakeSize);
        break;
    case RelayType::Join:
        w.u32(p.nonce);
        code(w, p.code);
        w.padTo(kHandshakeSize);
        break;
    case RelayType::Created:
    case RelayType::Joined:
        w.u32(p.nonce);
        code(w, p.code);
        w.u64(p.token);
        w.u8(p.index);
        w.u8(p.peers);
        w.u8(p.host);
        break;
    case RelayType::Error:
        w.u32(p.nonce);
        w.u8(static_cast<std::uint8_t>(p.error));
        break;
    case RelayType::Data:
        w.u64(p.token);
        w.u8(p.toMask);
        w.bytes(p.payload);
        break;
    case RelayType::Relayed:
        w.u8(p.index);
        w.bytes(p.payload);
        break;
    case RelayType::Ping:
        w.u64(p.token);
        w.u32(p.stamp);
        break;
    case RelayType::Pong:
        w.u32(p.stamp);
        w.u8(p.peers);
        w.u8(p.host);
        break;
    case RelayType::Leave: w.u64(p.token); break;
    case RelayType::RoomUpdate:
        w.u8(p.peers);
        w.u8(p.host);
        w.u8(static_cast<std::uint8_t>(p.closed));
        break;
    }
    return w.take();
}

std::optional<RelayPacket> decodeRelay(std::span<const std::uint8_t> data) {
    const auto h = peekRelayHeader(data);
    if (!h || h->version != kProtocolVersion || data.size() > kMaxDatagram) return std::nullopt;
    ByteReader r(data.subspan(kHeaderSize));
    RelayPacket p;
    p.type = h->type;
    switch (p.type) {
    case RelayType::Create:
        if (data.size() < kHandshakeSize) return std::nullopt;
        p.nonce = r.u32();
        r.rest(); // padding
        break;
    case RelayType::Join:
        if (data.size() < kHandshakeSize) return std::nullopt;
        p.nonce = r.u32();
        p.code = code(r);
        r.rest();
        break;
    case RelayType::Created:
    case RelayType::Joined:
        p.nonce = r.u32();
        p.code = code(r);
        p.token = r.u64();
        p.index = r.u8();
        p.peers = r.u8();
        p.host = r.u8();
        if (p.index >= kMaxPeers || p.host >= kMaxPeers || !slotMask(p.peers)) return std::nullopt;
        break;
    case RelayType::Error: {
        p.nonce = r.u32();
        const std::uint8_t e = r.u8();
        if (e > static_cast<std::uint8_t>(RelayError::BadToken)) return std::nullopt;
        p.error = static_cast<RelayError>(e);
        break;
    }
    case RelayType::Data: {
        p.token = r.u64();
        p.toMask = r.u8();
        const auto rest = r.rest();
        if (!slotMask(p.toMask) || rest.empty() || rest.size() > kMaxPayload) return std::nullopt;
        p.payload.assign(rest.begin(), rest.end());
        break;
    }
    case RelayType::Relayed: {
        p.index = r.u8();
        const auto rest = r.rest();
        if (p.index >= kMaxPeers || rest.empty() || rest.size() > kMaxPayload) return std::nullopt;
        p.payload.assign(rest.begin(), rest.end());
        break;
    }
    case RelayType::Ping:
        p.token = r.u64();
        p.stamp = r.u32();
        break;
    case RelayType::Pong:
        p.stamp = r.u32();
        p.peers = r.u8();
        p.host = r.u8();
        if (!slotMask(p.peers) || p.host >= kMaxPeers) return std::nullopt;
        break;
    case RelayType::Leave: p.token = r.u64(); break;
    case RelayType::RoomUpdate: {
        p.peers = r.u8();
        p.host = r.u8();
        const std::uint8_t c = r.u8();
        if (!slotMask(p.peers) || p.host >= kMaxPeers || c > static_cast<std::uint8_t>(RoomClose::Shutdown)) return std::nullopt;
        p.closed = static_cast<RoomClose>(c);
        break;
    }
    default: return std::nullopt;
    }
    if (!r.done()) return std::nullopt;
    return p;
}

std::size_t encodedSize(const StationInput& s) { return 1 + 4 + 2 + 1 + s.presses.size() * 3; }

std::vector<std::uint8_t> encodePeer(const PeerPacket& p) {
    ByteWriter w;
    w.u8(static_cast<std::uint8_t>(p.type));
    switch (p.type) {
    case PeerType::Reliable:
        w.u32(p.fragment.seq);
        w.u8(p.fragment.last ? 1 : 0);
        w.u32(p.fragment.ack);
        w.u16(static_cast<std::uint16_t>(p.fragment.data.size()));
        w.bytes(p.fragment.data);
        break;
    case PeerType::Ack: w.u32(p.ack); break;
    case PeerType::Inputs: {
        const InputsPacket& in = p.inputs;
        w.u16(in.epoch);
        w.u32(in.tick);
        w.u32(in.stamp);
        for (int i = 0; i < kMaxPeers; ++i) {
            w.u32(in.echo[static_cast<std::size_t>(i)]);
            w.u16(in.echoAge[static_cast<std::size_t>(i)]);
        }
        for (std::uint32_t c : in.confirmed) w.u32(c);
        w.u8(in.hasHash ? 1 : 0);
        w.u32(in.hashTick);
        w.u64(in.hash);
        w.u8(in.drops);
        w.u8(static_cast<std::uint8_t>(in.stations.size()));
        for (const StationInput& s : in.stations) {
            w.u8(s.station);
            w.u32(s.start);
            w.u16(s.length);
            w.u8(static_cast<std::uint8_t>(s.presses.size()));
            for (const InputPress& pr : s.presses) {
                w.u16(pr.offset);
                w.u8(pr.count);
            }
        }
        break;
    }
    case PeerType::Ping:
    case PeerType::Pong: w.u32(p.stamp); break;
    }
    return w.take();
}

std::optional<PeerPacket> decodePeer(std::span<const std::uint8_t> data) {
    if (data.empty() || data.size() > kMaxPayload) return std::nullopt;
    ByteReader r(data);
    PeerPacket p;
    const std::uint8_t type = r.u8();
    p.type = static_cast<PeerType>(type);
    switch (p.type) {
    case PeerType::Reliable: {
        p.fragment.seq = r.u32();
        const std::uint8_t flags = r.u8();
        if (flags > 1) return std::nullopt;
        p.fragment.last = flags == 1;
        p.fragment.ack = r.u32();
        const std::size_t n = r.u16();
        if (n == 0 || n > kMaxFragmentData) return std::nullopt;
        const auto b = r.bytes(n);
        p.fragment.data.assign(b.begin(), b.end());
        break;
    }
    case PeerType::Ack: p.ack = r.u32(); break;
    case PeerType::Inputs: {
        InputsPacket& in = p.inputs;
        in.epoch = r.u16();
        in.tick = r.u32();
        in.stamp = r.u32();
        for (int i = 0; i < kMaxPeers; ++i) {
            in.echo[static_cast<std::size_t>(i)] = r.u32();
            in.echoAge[static_cast<std::size_t>(i)] = r.u16();
        }
        for (auto& c : in.confirmed) c = r.u32();
        const std::uint8_t hasHash = r.u8();
        if (hasHash > 1) return std::nullopt;
        in.hasHash = hasHash == 1;
        in.hashTick = r.u32();
        in.hash = r.u64();
        in.drops = r.u8();
        const std::size_t count = r.u8();
        if (count > static_cast<std::size_t>(kWireStations)) return std::nullopt;
        std::uint8_t seen = 0;
        for (std::size_t i = 0; i < count && r.ok(); ++i) {
            StationInput s;
            s.station = r.u8();
            s.start = r.u32();
            s.length = r.u16();
            const std::size_t n = r.u8();
            if (s.station >= kWireStations || (seen & (1u << s.station)) || s.length > kMaxInputSpan || n > s.length) return std::nullopt;
            if (static_cast<std::uint64_t>(s.start) + s.length > 0xFFFFFFFFull) return std::nullopt;
            seen = static_cast<std::uint8_t>(seen | (1u << s.station));
            int last = -1;
            for (std::size_t k = 0; k < n && r.ok(); ++k) {
                InputPress pr;
                pr.offset = r.u16();
                pr.count = r.u8();
                if (pr.offset >= s.length || static_cast<int>(pr.offset) <= last || pr.count == 0 || pr.count > kMaxPressesPerTick) return std::nullopt;
                last = pr.offset;
                s.presses.push_back(pr);
            }
            in.stations.push_back(std::move(s));
        }
        break;
    }
    case PeerType::Ping:
    case PeerType::Pong: p.stamp = r.u32(); break;
    default: return std::nullopt;
    }
    if (!r.done()) return std::nullopt;
    return p;
}

} // namespace spindle::net
