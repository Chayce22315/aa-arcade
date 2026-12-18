#include "Test.hpp"

#include <cstdint>
#include <deque>
#include <vector>

#include "net/Lobby.hpp"
#include "net/ReliableChannel.hpp"
#include "NetTestUtil.hpp"
#include "scripting/LuaSandbox.hpp"

using namespace spindle;
using namespace spindle::net;

namespace {

LobbyMessage roundTrip(const LobbyMessage& m) {
    const auto wire = encodeLobby(m);
    const auto back = decodeLobby(wire);
    REQUIRE(back.has_value());
    return *back;
}

Roster sampleRoster() {
    Roster r;
    r.seats[0] = Seat{SeatKind::Human, 0, "ACE", true, 2, 0};
    r.seats[1] = Seat{SeatKind::Cpu, 0, "CPU2", true, -1, 3};
    r.seats[3] = Seat{SeatKind::Human, 2, "ZED9", false, 0, 0};
    return r;
}

std::vector<std::uint8_t> message(std::size_t size, std::uint8_t seed) {
    std::vector<std::uint8_t> m(size);
    for (std::size_t i = 0; i < size; ++i) m[i] = static_cast<std::uint8_t>(seed + i * 7);
    return m;
}

} // namespace

TEST_CASE(lobby_names_are_sanitized) {
    CHECK_EQ(sanitizeName("ace", 0), std::string("ACE"));
    CHECK_EQ(sanitizeName("  j-o_e! 42", 1), std::string("JOE42"));
    CHECK_EQ(sanitizeName("abcdefghijkl", 1), std::string("ABCDEFGH"));
    CHECK_EQ(sanitizeName("", 2), std::string("P3"));
    CHECK_EQ(sanitizeName("\xC3\xA9\xC3\xA9", 3), std::string("P4"));
    CHECK(validName("ACE1"));
    CHECK(!validName(""));
    CHECK(!validName("ace"));
    CHECK(!validName("ABCDEFGHI"));
}

TEST_CASE(lobby_roster_helpers) {
    const Roster r = sampleRoster();
    CHECK_EQ(r.occupied(), 3);
    CHECK_EQ(r.humans(), 2);
    CHECK(r.stationOf(2) == std::optional<int>(3));
    CHECK(!r.stationOf(1).has_value());
    CHECK(r.firstFree() == std::optional<int>(2));
    CHECK(!r.allReady());
    Roster ready = r;
    ready.seats[3].ready = true;
    CHECK(ready.allReady());
    Roster alone;
    alone.seats[0] = Seat{SeatKind::Human, 0, "ACE", true, -1, 0};
    CHECK(!alone.allReady()); // a match needs two
}

TEST_CASE(lobby_messages_round_trip) {
    LobbyMessage hello;
    hello.type = LobbyType::Hello;
    hello.build = "1.2.1+abc+def";
    hello.name = "ACE";
    const auto h = roundTrip(hello);
    CHECK_EQ(h.build, hello.build);
    CHECK_EQ(h.name, hello.name);

    LobbyMessage roster;
    roster.type = LobbyType::RosterSync;
    roster.roster = sampleRoster();
    roster.roster.matchRunning = true;
    CHECK(roundTrip(roster).roster == roster.roster);

    LobbyMessage start;
    start.type = LobbyType::Start;
    start.start.epoch = 7;
    start.start.setup = "mode = battle\n";
    start.start.owners = {0, 0, kNoSlot, 2};
    start.start.pack = "pack text";
    CHECK(roundTrip(start).start == start.start);

    LobbyMessage drop;
    drop.type = LobbyType::Drop;
    drop.drop = DropInfo{2, 900, 700, {{700, 1}, {850, 3}}};
    CHECK(roundTrip(drop).drop == drop.drop);

    LobbyMessage emote;
    emote.type = LobbyType::EmoteSent;
    emote.station = 3;
    emote.emote = Emote::Oops;
    const auto e = roundTrip(emote);
    CHECK(e.emote == Emote::Oops);
    CHECK_EQ(e.station, 3);

    LobbyMessage vote;
    vote.type = LobbyType::Vote;
    vote.vote = 11;
    CHECK_EQ(roundTrip(vote).vote, 11);
    vote.vote = -1;
    CHECK_EQ(roundTrip(vote).vote, -1);

    LobbyMessage back;
    back.type = LobbyType::BackToLobby;
    back.epoch = 9;
    CHECK_EQ(roundTrip(back).epoch, 9);

    for (LobbyType t : {LobbyType::Welcome, LobbyType::Refuse, LobbyType::Ready, LobbyType::Leave}) {
        LobbyMessage m;
        m.type = t;
        CHECK(roundTrip(m).type == t);
    }
}

TEST_CASE(lobby_decoder_rejects_malformed_messages) {
    CHECK(!decodeLobby({}).has_value());
    const std::vector<std::uint8_t> unknown = {200};
    CHECK(!decodeLobby(unknown).has_value());

    LobbyMessage name;
    name.type = LobbyType::Name;
    name.name = "bad name";
    CHECK(!decodeLobby(encodeLobby(name)).has_value());
    name.name = "ABCDEFGHI";
    CHECK(!decodeLobby(encodeLobby(name)).has_value());

    LobbyMessage roster;
    roster.type = LobbyType::RosterSync;
    roster.roster = sampleRoster();
    roster.roster.seats[2].name = "GHOST"; // an empty seat with a name
    CHECK(!decodeLobby(encodeLobby(roster)).has_value());
    roster.roster = sampleRoster();
    roster.roster.seats[0].slot = 7;
    CHECK(!decodeLobby(encodeLobby(roster)).has_value());
    roster.roster = sampleRoster();
    roster.roster.seats[0].vote = 12;
    CHECK(!decodeLobby(encodeLobby(roster)).has_value());

    LobbyMessage drop;
    drop.type = LobbyType::Drop;
    drop.drop = DropInfo{1, 900, 700, {{850, 1}, {700, 1}}};
    CHECK(!decodeLobby(encodeLobby(drop)).has_value()); // out of order
    drop.drop = DropInfo{1, 900, 700, {{900, 1}}};
    CHECK(!decodeLobby(encodeLobby(drop)).has_value()); // at the end tick
    drop.drop = DropInfo{1, 600, 700, {}};
    CHECK(!decodeLobby(encodeLobby(drop)).has_value()); // base after end
    drop.drop = DropInfo{4, 900, 700, {}};
    CHECK(!decodeLobby(encodeLobby(drop)).has_value());

    LobbyMessage emote;
    emote.type = LobbyType::EmoteSent;
    emote.emote = static_cast<Emote>(4);
    CHECK(!decodeLobby(encodeLobby(emote)).has_value());

    LobbyMessage start;
    start.type = LobbyType::Start;
    start.start.setup = "x";
    const auto full = encodeLobby(start);
    for (std::size_t n = 1; n < full.size(); ++n)
        CHECK(!decodeLobby(std::vector<std::uint8_t>(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n))).has_value());
    auto trailing = full;
    trailing.push_back(0);
    CHECK(!decodeLobby(trailing).has_value());
    start.start.setup.clear();
    CHECK(!decodeLobby(encodeLobby(start)).has_value());
}

TEST_CASE(lobby_setup_reuses_the_replay_format) {
    MatchSetup s;
    s.build = "1.2.1+abc+def";
    s.mode = gameplay::ModeId::Teams;
    s.config = nettest::quickConfig(3, 1234);
    s.config.rotationScale = 1.1;
    s.participants = {{0, gameplay::ParticipantKind::Human}, {2, gameplay::ParticipantKind::Bot}, {3, gameplay::ParticipantKind::Human}};
    const auto back = decodeSetup(encodeSetup(s));
    REQUIRE(back.has_value());
    CHECK_EQ(back->build, s.build);
    CHECK(back->mode == s.mode);
    CHECK_EQ(back->config.seed, 1234u);
    CHECK_EQ(back->config.tries, 3);
    CHECK_EQ(back->config.rotationScale, 1.1);
    CHECK(back->config.mode.id == gameplay::ModeId::Teams);
    CHECK(back->participants == s.participants);

    MatchSetup twice = s;
    twice.participants.push_back({0, gameplay::ParticipantKind::Human});
    CHECK(!decodeSetup(encodeSetup(twice)).has_value());
    CHECK(!decodeSetup("not a setup").has_value());
    CHECK(!decodeSetup(std::string(kMaxSetupText + 1, ';')).has_value());
}

TEST_CASE(reliable_channel_delivers_in_order_through_loss) {
    ReliableChannel a, b;
    scripting::Pcg32 rng(9, 2);
    std::deque<std::pair<std::uint64_t, PeerPacket>> toB, toA; // (deliver at, packet)
    const std::vector<std::vector<std::uint8_t>> sent = {message(10, 1), message(4000, 2), message(400, 3), message(1, 4), message(30000, 5)};
    for (const auto& m : sent) REQUIRE(a.send(m));
    REQUIRE(b.send(message(50, 6)));
    std::vector<std::vector<std::uint8_t>> got;
    std::vector<std::vector<std::uint8_t>> gotA;
    const auto ship = [&rng](std::vector<PeerPacket>& out, std::deque<std::pair<std::uint64_t, PeerPacket>>& q, std::uint64_t now) {
        for (auto& p : out) {
            const auto wire = encodePeer(p); // through the real codec
            const auto back = decodePeer(wire);
            REQUIRE(back.has_value());
            if (rng.nextDouble() < 0.3) continue; // lost
            q.emplace_back(now + 20'000 + static_cast<std::uint64_t>(rng.range(0, 60'000)), *back);
        }
        out.clear();
    };
    const auto deliver = [](std::deque<std::pair<std::uint64_t, PeerPacket>>& q, ReliableChannel& to, std::uint64_t now) {
        for (auto it = q.begin(); it != q.end();) {
            if (it->first <= now) {
                to.onPacket(it->second);
                it = q.erase(it);
            } else {
                ++it;
            }
        }
    };
    std::vector<PeerPacket> out;
    for (std::uint64_t now = 0; now < 30'000'000 && (got.size() < sent.size() || gotA.empty() || !a.idle() || !b.idle()); now += 10'000) {
        a.poll(now, out);
        ship(out, toB, now);
        b.poll(now, out);
        ship(out, toA, now);
        deliver(toB, b, now);
        deliver(toA, a, now);
        while (auto m = b.receive()) got.push_back(*m);
        while (auto m = a.receive()) gotA.push_back(*m);
    }
    CHECK(got == sent);
    REQUIRE(gotA.size() == 1u);
    CHECK(gotA[0] == message(50, 6));
    CHECK(a.idle());
    CHECK(b.idle());
    CHECK(!a.failed());
    CHECK(!b.failed());
}

TEST_CASE(reliable_channel_limits) {
    ReliableChannel a;
    CHECK(!a.send({}));
    CHECK(!a.send(std::vector<std::uint8_t>(kMaxReliableMessage + 1, 1)));
    CHECK(a.send(std::vector<std::uint8_t>(kMaxReliableMessage, 1)));

    // A peer that never ends its message breaks the channel instead of growing it without bound.
    ReliableChannel b;
    for (std::uint32_t seq = 0; seq < 200 && !b.failed(); ++seq) {
        PeerPacket p;
        p.type = PeerType::Reliable;
        p.fragment.seq = seq;
        p.fragment.last = false;
        p.fragment.data.assign(kMaxFragmentData, 1);
        b.onPacket(p);
    }
    CHECK(b.failed());

    // Fragments far ahead of a gap are not buffered; duplicates are acknowledged again.
    ReliableChannel c;
    PeerPacket far;
    far.type = PeerType::Reliable;
    far.fragment.seq = kReliableReceiveWindow + 5;
    far.fragment.last = true;
    far.fragment.data = {1};
    c.onPacket(far);
    std::vector<PeerPacket> out;
    c.poll(0, out);
    REQUIRE(out.size() == 1u);
    CHECK(out[0].type == PeerType::Ack);
    CHECK_EQ(out[0].ack, 0u);
    CHECK(!c.receive().has_value());

    // An ACK for something never sent is ignored.
    ReliableChannel d;
    REQUIRE(d.send({1, 2, 3}));
    d.onPacket(PeerPacket{PeerType::Ack, {}, 5, {}, 0});
    CHECK(!d.idle());
}

TEST_CASE(lobby_watch_messages_round_trip) {
    LobbyMessage watch;
    watch.type = LobbyType::Watch;
    watch.build = "1.3.0+abc+def";
    watch.name = "EVE";
    const auto w = roundTrip(watch);
    CHECK(w.type == LobbyType::Watch);
    CHECK_EQ(w.build, watch.build);
    CHECK_EQ(w.name, watch.name);

    LobbyMessage welcome;
    welcome.type = LobbyType::Welcome;
    welcome.station = kNoSlot; // you watch
    CHECK_EQ(roundTrip(welcome).station, kNoSlot);
    welcome.station = static_cast<std::uint8_t>(kWireStations);
    CHECK(!decodeLobby(encodeLobby(welcome)).has_value());

    LobbyMessage roster;
    roster.type = LobbyType::RosterSync;
    roster.roster = sampleRoster();
    roster.roster.watchers = 0b0010;
    const auto r = roundTrip(roster);
    CHECK(r.roster == roster.roster);
    CHECK_EQ(r.roster.watching(), 1);
    roster.roster.watchers = static_cast<std::uint8_t>(1u << kMaxPeers); // no such relay slot
    CHECK(!decodeLobby(encodeLobby(roster)).has_value());

    Roster two;
    two.watchers = 0b1010;
    CHECK_EQ(two.watching(), 2);
    CHECK_EQ(two.humans(), 0); // watchers take no seat
}
