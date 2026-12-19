#include "net/Lobby.hpp"

#include <algorithm>
#include <format>

#include "arcade/Replay.hpp"
#include "net/ReliableChannel.hpp"
#include "net/Wire.hpp"

namespace spindle::net {

namespace {
bool nameChar(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
} // namespace

std::string sanitizeName(std::string_view raw, int station) {
    std::string out;
    for (char c : raw) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (nameChar(c)) out.push_back(c);
        if (out.size() == kMaxNameLength) break;
    }
    if (out.empty()) out = std::format("P{}", std::clamp(station, 0, kWireStations - 1) + 1);
    return out;
}

bool validName(std::string_view name) { return !name.empty() && name.size() <= kMaxNameLength && std::all_of(name.begin(), name.end(), nameChar); }

int Roster::occupied() const {
    return static_cast<int>(std::count_if(seats.begin(), seats.end(), [](const Seat& s) { return s.kind != SeatKind::Empty; }));
}

int Roster::watching() const {
    int n = 0;
    for (int s = 0; s < kMaxPeers; ++s)
        if (watchers & (1u << s)) ++n;
    return n;
}

int Roster::humans() const {
    return static_cast<int>(std::count_if(seats.begin(), seats.end(), [](const Seat& s) { return s.kind == SeatKind::Human; }));
}

std::optional<int> Roster::stationOf(std::uint8_t slot) const {
    for (std::size_t i = 0; i < seats.size(); ++i)
        if (seats[i].kind == SeatKind::Human && seats[i].slot == slot) return static_cast<int>(i);
    return std::nullopt;
}

std::optional<int> Roster::firstFree() const {
    for (std::size_t i = 0; i < seats.size(); ++i)
        if (seats[i].kind == SeatKind::Empty) return static_cast<int>(i);
    return std::nullopt;
}

bool Roster::allReady() const {
    return occupied() >= 2 && std::all_of(seats.begin(), seats.end(), [](const Seat& s) { return s.kind != SeatKind::Human || s.ready; });
}

std::string encodeSetup(const MatchSetup& setup) {
    arcade::Replay r;
    r.build = setup.build;
    r.mode = setup.mode;
    r.config = setup.config;
    r.participants = setup.participants;
    return r.serialize();
}

std::optional<MatchSetup> decodeSetup(std::string_view text, std::string* error) {
    if (text.size() > kMaxSetupText) {
        if (error) *error = "setup too long";
        return std::nullopt;
    }
    auto r = arcade::Replay::parse(text, error);
    if (!r) return std::nullopt;
    std::array<bool, gameplay::kMaxStations> seen{};
    for (const auto& p : r->participants) {
        if (seen[static_cast<std::size_t>(p.station)]) {
            if (error) *error = "a station is in the line-up twice";
            return std::nullopt;
        }
        seen[static_cast<std::size_t>(p.station)] = true;
    }
    if (!r->presses.empty()) {
        if (error) *error = "a setup has no presses";
        return std::nullopt;
    }
    MatchSetup s;
    s.build = std::move(r->build);
    s.mode = r->mode;
    s.config = r->config;
    s.participants = std::move(r->participants);
    return s;
}

std::vector<std::uint8_t> encodeLobby(const LobbyMessage& m) {
    ByteWriter w;
    w.u8(static_cast<std::uint8_t>(m.type));
    switch (m.type) {
    case LobbyType::Hello:
    case LobbyType::Watch:
        w.str16(m.build);
        w.str16(m.name);
        break;
    case LobbyType::Welcome: w.u8(m.station); break;
    case LobbyType::Refuse: w.u8(static_cast<std::uint8_t>(m.refuse)); break;
    case LobbyType::RosterSync:
        w.u8(m.roster.matchRunning ? 1 : 0);
        for (const Seat& s : m.roster.seats) {
            w.u8(static_cast<std::uint8_t>(s.kind));
            w.u8(s.slot);
            w.str16(s.name);
            w.u8(s.ready ? 1 : 0);
            w.u8(static_cast<std::uint8_t>(s.vote));
            w.u8(s.level);
        }
        w.u8(m.roster.watchers);
        break;
    case LobbyType::Ready: w.u8(m.ready ? 1 : 0); break;
    case LobbyType::Name: w.str16(m.name); break;
    case LobbyType::Vote: w.u8(static_cast<std::uint8_t>(m.vote)); break;
    case LobbyType::Start:
        w.u16(m.start.epoch);
        for (std::uint8_t o : m.start.owners) w.u8(o);
        w.blob32(m.start.setup);
        w.blob32(m.start.pack);
        break;
    case LobbyType::EmoteSent:
        w.u8(m.station);
        w.u8(static_cast<std::uint8_t>(m.emote));
        break;
    case LobbyType::Leave: break;
    case LobbyType::Drop:
        w.u8(m.drop.station);
        w.u32(m.drop.endTick);
        w.u32(m.drop.base);
        w.u16(static_cast<std::uint16_t>(m.drop.presses.size()));
        for (const DropPress& p : m.drop.presses) {
            w.u32(p.tick);
            w.u8(p.count);
        }
        break;
    case LobbyType::BackToLobby: w.u16(m.epoch); break;
    }
    return w.take();
}

std::optional<LobbyMessage> decodeLobby(std::span<const std::uint8_t> data) {
    if (data.empty() || data.size() > kMaxReliableMessage) return std::nullopt;
    ByteReader r(data);
    LobbyMessage m;
    const std::uint8_t type = r.u8();
    if (type < static_cast<std::uint8_t>(LobbyType::Hello) || type > static_cast<std::uint8_t>(LobbyType::Watch)) return std::nullopt;
    m.type = static_cast<LobbyType>(type);
    const auto slotOk = [](std::uint8_t s) { return s < kMaxPeers || s == kNoSlot; };
    switch (m.type) {
    case LobbyType::Hello:
    case LobbyType::Watch:
        m.build = r.str16(kMaxBuildLength);
        m.name = r.str16(kMaxNameLength);
        if (!m.name.empty() && !validName(m.name)) return std::nullopt;
        break;
    case LobbyType::Welcome:
        m.station = r.u8();
        if (m.station >= kWireStations && m.station != kNoSlot) return std::nullopt;
        break;
    case LobbyType::Refuse: {
        const std::uint8_t why = r.u8();
        if (why > static_cast<std::uint8_t>(RefuseReason::MatchRunning)) return std::nullopt;
        m.refuse = static_cast<RefuseReason>(why);
        break;
    }
    case LobbyType::RosterSync: {
        const std::uint8_t running = r.u8();
        if (running > 1) return std::nullopt;
        m.roster.matchRunning = running == 1;
        for (Seat& s : m.roster.seats) {
            const std::uint8_t kind = r.u8();
            s.slot = r.u8();
            s.name = r.str16(kMaxNameLength);
            const std::uint8_t ready = r.u8();
            s.vote = static_cast<std::int8_t>(r.u8());
            s.level = r.u8();
            if (kind > static_cast<std::uint8_t>(SeatKind::Cpu) || !slotOk(s.slot) || ready > 1) return std::nullopt;
            if (s.vote < -1 || s.vote >= static_cast<int>(gameplay::kVoteModeCount)) return std::nullopt;
            s.kind = static_cast<SeatKind>(kind);
            s.ready = ready == 1;
            if (s.kind != SeatKind::Empty && !validName(s.name)) return std::nullopt;
            if (s.kind == SeatKind::Empty && (!s.name.empty() || s.slot != kNoSlot)) return std::nullopt;
        }
        m.roster.watchers = r.u8();
        if (m.roster.watchers >= (1u << kMaxPeers)) return std::nullopt;
        break;
    }
    case LobbyType::Ready: {
        const std::uint8_t ready = r.u8();
        if (ready > 1) return std::nullopt;
        m.ready = ready == 1;
        break;
    }
    case LobbyType::Name:
        m.name = r.str16(kMaxNameLength);
        if (!validName(m.name)) return std::nullopt;
        break;
    case LobbyType::Vote:
        m.vote = static_cast<std::int8_t>(r.u8());
        if (m.vote < -1 || m.vote >= static_cast<int>(gameplay::kVoteModeCount)) return std::nullopt;
        break;
    case LobbyType::Start:
        m.start.epoch = r.u16();
        for (std::uint8_t& o : m.start.owners) {
            o = r.u8();
            if (!slotOk(o)) return std::nullopt;
        }
        m.start.setup = r.blob32(kMaxSetupText);
        m.start.pack = r.blob32(kMaxPackText);
        if (r.ok() && m.start.setup.empty()) return std::nullopt;
        break;
    case LobbyType::EmoteSent: {
        m.station = r.u8();
        const std::uint8_t e = r.u8();
        if (m.station >= kWireStations || e >= kEmoteCount) return std::nullopt;
        m.emote = static_cast<Emote>(e);
        break;
    }
    case LobbyType::Leave: break;
    case LobbyType::Drop: {
        m.drop.station = r.u8();
        m.drop.endTick = r.u32();
        m.drop.base = r.u32();
        const std::size_t n = r.u16();
        if (m.drop.station >= kWireStations || m.drop.base > m.drop.endTick || n > kMaxDropPresses) return std::nullopt;
        for (std::size_t i = 0; i < n && r.ok(); ++i) {
            DropPress p;
            p.tick = r.u32();
            p.count = r.u8();
            if (p.tick < m.drop.base || p.tick >= m.drop.endTick || p.count == 0 || p.count > kMaxPressesPerTick) return std::nullopt;
            if (!m.drop.presses.empty() && p.tick <= m.drop.presses.back().tick) return std::nullopt;
            m.drop.presses.push_back(p);
        }
        break;
    }
    case LobbyType::BackToLobby: m.epoch = r.u16(); break;
    }
    if (!r.done()) return std::nullopt;
    return m;
}

} // namespace spindle::net
