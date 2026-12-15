#include "Test.hpp"

#include <cstdint>
#include <optional>
#include <vector>

#include "net/Protocol.hpp"
#include "net/SimNetwork.hpp"
#include "relay/InProcessRelay.hpp"
#include "relay/RelayRooms.hpp"
#include "scripting/LuaSandbox.hpp"

using namespace spindle;
using net::Endpoint;
using net::RelayError;
using net::RelayPacket;
using net::RelayType;
using net::RoomClose;
using relay::Outgoing;
using relay::RelayRooms;

namespace {

struct Harness {
    explicit Harness(relay::RelayLimits limits = {})
        : rooms(
              [this] {
                  const std::uint64_t high = rng.next();
                  return (high << 32) | rng.next();
              },
              limits) {}
    scripting::Pcg32 rng{12345, 6};
    RelayRooms rooms;
    std::uint64_t now = 1'000'000;

    std::vector<Outgoing> send(const Endpoint& from, const RelayPacket& p) { return raw(from, net::encodeRelay(p)); }
    std::vector<Outgoing> raw(const Endpoint& from, const std::vector<std::uint8_t>& bytes) {
        std::vector<Outgoing> out;
        rooms.receive(from, bytes, now, out);
        return out;
    }
    std::vector<Outgoing> tick() {
        std::vector<Outgoing> out;
        rooms.tick(now, out);
        return out;
    }
};

Endpoint addr(int n, std::uint16_t port = 5000) { return Endpoint::ipv4(10, 0, static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n), port); }

RelayPacket create(std::uint32_t nonce = 1) {
    RelayPacket p;
    p.type = RelayType::Create;
    p.nonce = nonce;
    return p;
}
RelayPacket join(const std::string& code, std::uint32_t nonce = 2) {
    RelayPacket p;
    p.type = RelayType::Join;
    p.nonce = nonce;
    p.code = code;
    return p;
}
RelayPacket data(std::uint64_t token, std::uint8_t toMask, std::vector<std::uint8_t> payload = {1, 2, 3}) {
    RelayPacket p;
    p.type = RelayType::Data;
    p.token = token;
    p.toMask = toMask;
    p.payload = std::move(payload);
    return p;
}
RelayPacket withToken(RelayType type, std::uint64_t token) {
    RelayPacket p;
    p.type = type;
    p.token = token;
    return p;
}

std::optional<RelayPacket> only(const std::vector<Outgoing>& out, const Endpoint& to) {
    std::optional<RelayPacket> found;
    int n = 0;
    for (const Outgoing& o : out)
        if (o.to == to) {
            found = net::decodeRelay(o.data);
            ++n;
        }
    return n == 1 ? found : std::nullopt;
}

struct Seat {
    Endpoint at;
    std::uint64_t token = 0;
    int index = 0;
};

// A room with a host and `guests` guests.
std::pair<std::string, std::vector<Seat>> room(Harness& h, int guests, int base = 1) {
    std::vector<Seat> seats;
    const auto created = only(h.send(addr(base), create()), addr(base));
    REQUIRE(created && created->type == RelayType::Created);
    seats.push_back({addr(base), created->token, created->index});
    for (int g = 1; g <= guests; ++g) {
        const auto out = h.send(addr(base + g), join(created->code));
        const auto joined = only(out, addr(base + g));
        REQUIRE(joined && joined->type == RelayType::Joined);
        seats.push_back({addr(base + g), joined->token, joined->index});
    }
    return {created->code, seats};
}

} // namespace

TEST_CASE(relay_create_and_join) {
    Harness h;
    const auto out = h.send(addr(1), create(7));
    REQUIRE(out.size() == 1u);
    CHECK(out[0].data.size() <= net::kHandshakeSize);
    const auto created = net::decodeRelay(out[0].data);
    REQUIRE(created && created->type == RelayType::Created);
    CHECK_EQ(created->nonce, 7u);
    CHECK(net::validRoomCode(created->code));
    CHECK_EQ(created->index, 0);
    CHECK_EQ(created->peers, 1);
    CHECK(created->token != 0);

    const auto joinOut = h.send(addr(2), join(created->code, 9));
    const auto joined = only(joinOut, addr(2));
    REQUIRE(joined && joined->type == RelayType::Joined);
    CHECK_EQ(joined->nonce, 9u);
    CHECK_EQ(joined->index, 1);
    CHECK_EQ(joined->peers, 0b11);
    CHECK_EQ(joined->host, 0);
    const auto update = only(joinOut, addr(1));
    REQUIRE(update && update->type == RelayType::RoomUpdate);
    CHECK_EQ(update->peers, 0b11);
    CHECK_EQ(h.rooms.roomCount(), 1u);
    CHECK_EQ(h.rooms.peerCount(), 2u);

    const auto wrong = only(h.send(addr(3), join("BBBBBB")), addr(3));
    REQUIRE(wrong && wrong->type == RelayType::Error);
    CHECK(wrong->error == RelayError::NoSuchRoom);
}

TEST_CASE(relay_forwards_data_to_the_named_slots_only) {
    Harness h;
    auto [code, seats] = room(h, 2);
    const auto out = h.send(seats[0].at, data(seats[0].token, 0b1111));
    CHECK_EQ(out.size(), 2u); // not back to the sender, not to the empty slot
    const auto atGuest = only(out, seats[2].at);
    REQUIRE(atGuest && atGuest->type == RelayType::Relayed);
    CHECK_EQ(atGuest->index, 0);
    CHECK(atGuest->payload == std::vector<std::uint8_t>({1, 2, 3}));

    const auto direct = h.send(seats[1].at, data(seats[1].token, 0b0001));
    CHECK_EQ(direct.size(), 1u);
    CHECK(direct[0].to == seats[0].at);
    CHECK_EQ(h.rooms.stats().forwarded, 3u);
}

TEST_CASE(relay_rejects_unknown_tokens) {
    Harness h;
    auto [code, seats] = room(h, 1);
    const auto bad = only(h.send(addr(9), data(12345, 1)), addr(9));
    REQUIRE(bad && bad->type == RelayType::Error);
    CHECK(bad->error == RelayError::BadToken);
    CHECK(h.send(addr(9), withToken(RelayType::Leave, 12345)).empty());
    const auto ping = only(h.send(addr(9), withToken(RelayType::Ping, 999)), addr(9));
    REQUIRE(ping && ping->error == RelayError::BadToken);
}

TEST_CASE(relay_ping_answers_with_the_room) {
    Harness h;
    auto [code, seats] = room(h, 1);
    RelayPacket ping = withToken(RelayType::Ping, seats[1].token);
    ping.stamp = 4242;
    const auto pong = only(h.send(seats[1].at, ping), seats[1].at);
    REQUIRE(pong && pong->type == RelayType::Pong);
    CHECK_EQ(pong->stamp, 4242u);
    CHECK_EQ(pong->peers, 0b11);
}

TEST_CASE(relay_rooms_hold_four) {
    Harness h;
    auto [code, seats] = room(h, 3);
    const auto full = only(h.send(addr(50), join(code)), addr(50));
    REQUIRE(full && full->type == RelayType::Error);
    CHECK(full->error == RelayError::RoomFull);
}

TEST_CASE(relay_host_leaving_closes_the_room) {
    Harness h;
    auto [code, seats] = room(h, 2);
    const auto out = h.send(seats[0].at, withToken(RelayType::Leave, seats[0].token));
    for (int g = 1; g <= 2; ++g) {
        const auto u = only(out, seats[static_cast<std::size_t>(g)].at);
        REQUIRE(u && u->type == RelayType::RoomUpdate);
        CHECK(u->closed == RoomClose::HostLeft);
    }
    CHECK_EQ(h.rooms.roomCount(), 0u);
    CHECK_EQ(h.rooms.peerCount(), 0u);
    const auto gone = only(h.send(seats[1].at, data(seats[1].token, 1)), seats[1].at);
    REQUIRE(gone && gone->error == RelayError::BadToken);
}

TEST_CASE(relay_guest_leaving_updates_the_rest) {
    Harness h;
    auto [code, seats] = room(h, 2);
    const auto out = h.send(seats[1].at, withToken(RelayType::Leave, seats[1].token));
    const auto u = only(out, seats[0].at);
    REQUIRE(u && u->type == RelayType::RoomUpdate);
    CHECK(u->closed == RoomClose::Open);
    CHECK_EQ(u->peers, 0b101);
    // The slot is free again.
    const auto again = only(h.send(addr(60), join(code)), addr(60));
    REQUIRE(again && again->type == RelayType::Joined);
    CHECK_EQ(again->index, 1);
}

TEST_CASE(relay_times_out_silent_players) {
    Harness h;
    auto [code, seats] = room(h, 2);
    h.now += 6'000'000;
    h.send(seats[0].at, withToken(RelayType::Ping, seats[0].token));
    h.send(seats[2].at, withToken(RelayType::Ping, seats[2].token));
    h.now += 5'000'000; // guest 1 silent for 11 s
    const auto out = h.tick();
    const auto u = only(out, seats[0].at);
    REQUIRE(u && u->type == RelayType::RoomUpdate);
    CHECK_EQ(u->peers, 0b101);
    CHECK_EQ(h.rooms.stats().timeouts, 1u);
    h.now += 11'000'000; // now everyone
    const auto closing = h.tick();
    CHECK_EQ(h.rooms.roomCount(), 0u);
    const auto u2 = only(closing, seats[2].at);
    REQUIRE(u2.has_value());
    CHECK(u2->closed == RoomClose::HostLeft);
}

TEST_CASE(relay_idle_rooms_expire) {
    Harness h;
    auto [code, seats] = room(h, 1);
    for (int minute = 0; minute < 16; ++minute) {
        h.now += 5'000'000; // pings keep the players, not the room
        h.send(seats[0].at, withToken(RelayType::Ping, seats[0].token));
        h.send(seats[1].at, withToken(RelayType::Ping, seats[1].token));
        h.tick();
        h.now += 55'000'000;
        h.send(seats[0].at, withToken(RelayType::Ping, seats[0].token));
        h.send(seats[1].at, withToken(RelayType::Ping, seats[1].token));
        if (h.rooms.roomCount() == 0) break;
        h.tick();
    }
    CHECK_EQ(h.rooms.roomCount(), 0u);
    CHECK(h.rooms.stats().roomsClosed == 1u);

    Harness busy;
    auto [code2, seats2] = room(busy, 1);
    for (int i = 0; i < 20 * 6; ++i) {
        busy.now += 9'000'000;
        busy.send(seats2[0].at, data(seats2[0].token, 0b10));
        busy.send(seats2[1].at, withToken(RelayType::Ping, seats2[1].token));
        busy.tick();
    }
    CHECK_EQ(busy.rooms.roomCount(), 1u);
}

TEST_CASE(relay_rate_limits_creates_joins_and_packets) {
    Harness h;
    for (int i = 0; i < relay::kCreatesPerMinute; ++i) {
        const auto ok = only(h.send(addr(1, static_cast<std::uint16_t>(1000 + i)), create()), addr(1, static_cast<std::uint16_t>(1000 + i)));
        REQUIRE(ok && ok->type == RelayType::Created);
    }
    const auto limited = only(h.send(addr(1, 2000), create()), addr(1, 2000));
    REQUIRE(limited && limited->type == RelayType::Error);
    CHECK(limited->error == RelayError::RateLimited);
    h.now += 12'000'000; // one more allowed per 12 s
    const auto later = only(h.send(addr(1, 2001), create()), addr(1, 2001));
    REQUIRE(later && later->type == RelayType::Created);

    Harness j;
    for (int i = 0; i < relay::kJoinsPerMinute; ++i) {
        const auto r = only(j.send(addr(2, static_cast<std::uint16_t>(1000 + i)), join("BBBBBB")), addr(2, static_cast<std::uint16_t>(1000 + i)));
        REQUIRE(r && r->error == RelayError::NoSuchRoom);
    }
    const auto r = only(j.send(addr(2, 3000), join("BBBBBB")), addr(2, 3000));
    REQUIRE(r && r->error == RelayError::RateLimited);

    Harness p;
    auto [code, seats] = room(p, 1);
    int delivered = 0;
    for (int i = 0; i < 1000; ++i) delivered += static_cast<int>(p.send(seats[0].at, data(seats[0].token, 0b10)).size());
    CHECK(delivered < relay::kPacketsPerSecond); // the handshake used a few
    CHECK(delivered > relay::kPacketsPerSecond - 10);
    p.now += 1'000'000;
    CHECK_EQ(p.send(seats[0].at, data(seats[0].token, 0b10)).size(), 1u);
}

TEST_CASE(relay_repeated_requests_get_the_same_answer) {
    Harness h;
    const auto first = only(h.send(addr(1), create(5)), addr(1));
    const auto again = only(h.send(addr(1), create(5)), addr(1));
    REQUIRE(first && again);
    CHECK_EQ(again->code, first->code);
    CHECK_EQ(again->token, first->token);
    CHECK_EQ(h.rooms.roomCount(), 1u);

    const auto j1 = only(h.send(addr(2), join(first->code, 8)), addr(2));
    const auto j2 = only(h.send(addr(2), join(first->code, 8)), addr(2));
    REQUIRE(j1 && j2);
    CHECK_EQ(j1->token, j2->token);
    CHECK_EQ(h.rooms.peerCount(), 2u);

    // A new CREATE from the same address replaces the old room.
    const auto fresh = only(h.send(addr(1), create(6)), addr(1));
    REQUIRE(fresh && fresh->type == RelayType::Created);
    CHECK(fresh->code != first->code);
    CHECK_EQ(h.rooms.roomCount(), 1u);
}

TEST_CASE(relay_follows_a_rebound_nat_port) {
    Harness h;
    auto [code, seats] = room(h, 1);
    const Endpoint moved = addr(2, 6001);
    h.send(moved, withToken(RelayType::Ping, seats[1].token));
    const auto out = h.send(seats[0].at, data(seats[0].token, 0b10));
    REQUIRE(out.size() == 1u);
    CHECK(out[0].to == moved);
}

TEST_CASE(relay_never_amplifies_before_a_token) {
    Harness h;
    auto [code, seats] = room(h, 1, 100);
    scripting::Pcg32 rng(77, 1);
    std::vector<std::vector<std::uint8_t>> seeds = {net::encodeRelay(create()), net::encodeRelay(join(code)), net::encodeRelay(join("BBBBBB")),
                                                    net::encodeRelay(withToken(RelayType::Ping, 5)), net::encodeRelay(data(5, 1))};
    for (int i = 0; i < 4000; ++i) {
        std::vector<std::uint8_t> pkt = seeds[static_cast<std::size_t>(i) % seeds.size()];
        const int edits = static_cast<int>(rng.range(0, 4));
        for (int e = 0; e < edits && !pkt.empty(); ++e) {
            switch (rng.range(0, 2)) {
            case 0: pkt[static_cast<std::size_t>(rng.range(0, static_cast<std::int64_t>(pkt.size()) - 1))] = static_cast<std::uint8_t>(rng.next()); break;
            case 1: pkt.resize(static_cast<std::size_t>(rng.range(0, static_cast<std::int64_t>(pkt.size())))); break;
            default: pkt.push_back(static_cast<std::uint8_t>(rng.next())); break;
            }
        }
        const Endpoint from = addr(1000 + (i % 5000), static_cast<std::uint16_t>(i));
        h.now += 20'000'000; // past every rate limit
        for (const Outgoing& o : h.raw(from, pkt))
            if (o.to == from) CHECK(o.data.size() <= pkt.size());
    }
}

TEST_CASE(relay_tells_other_versions_to_update) {
    Harness h;
    auto pkt = net::encodeRelay(create(31));
    pkt[2] = 9;
    const auto out = h.raw(addr(1), pkt);
    REQUIRE(out.size() == 1u);
    const auto e = net::decodeRelay(out[0].data);
    REQUIRE(e && e->type == RelayType::Error);
    CHECK(e->error == RelayError::BadVersion);
    CHECK_EQ(e->nonce, 31u);
    CHECK_EQ(h.rooms.roomCount(), 0u);
}

TEST_CASE(relay_shutdown_tells_everyone) {
    Harness h;
    auto [code, seats] = room(h, 2);
    std::vector<Outgoing> out;
    h.rooms.shutdown(out);
    CHECK_EQ(out.size(), 3u);
    for (const Outgoing& o : out) {
        const auto u = net::decodeRelay(o.data);
        REQUIRE(u.has_value());
        CHECK(u->closed == RoomClose::Shutdown);
    }
    CHECK_EQ(h.rooms.roomCount(), 0u);
}

TEST_CASE(relay_bounds_its_per_address_table) {
    relay::RelayLimits limits;
    limits.maxTrackedHosts = 4;
    Harness h(limits);
    for (int i = 0; i < 4; ++i) CHECK_EQ(h.send(addr(i), create()).size(), 1u);
    CHECK(h.send(addr(9), create()).empty());
    CHECK(h.rooms.stats().rateLimited >= 1u);
    h.now += relay::kHostForgetUs + 1;
    h.tick();
    CHECK_EQ(h.rooms.trackedHosts(), 0u);
    CHECK_EQ(h.send(addr(9), create()).size(), 1u);
}

TEST_CASE(relay_limits_tunnelled_players_per_port) {
    // A tunnel agent on the relay's machine forwards every player from 127.x or ::1, each on its own
    // local port: those are limited per port, everything else per address.
    Endpoint v6;
    v6.kind = Endpoint::Kind::Ipv6;
    v6.addr[15] = 1;
    CHECK(Endpoint::ipv4(127, 0, 0, 1, 1).isLoopback());
    CHECK(Endpoint::ipv4(127, 9, 8, 7, 1).isLoopback());
    CHECK(v6.isLoopback());
    CHECK(!Endpoint::ipv4(10, 0, 0, 1, 1).isLoopback());
    CHECK(!Endpoint::ipv4(128, 0, 0, 1, 1).isLoopback());
    CHECK(!Endpoint::memory(1).isLoopback());
    Endpoint v6other = v6;
    v6other.addr[0] = 0x20;
    CHECK(!v6other.isLoopback());

    Harness h;
    const int players = relay::kCreatesPerMinute * 4;
    for (int i = 0; i < players; ++i) {
        Endpoint from = i % 2 ? v6 : Endpoint::ipv4(127, 0, 0, 1, 0);
        from.port = static_cast<std::uint16_t>(40000 + i);
        const auto ok = only(h.send(from, create()), from);
        REQUIRE(ok && ok->type == RelayType::Created);
    }
    CHECK_EQ(h.rooms.roomCount(), static_cast<std::size_t>(players));
    CHECK_EQ(h.rooms.stats().rateLimited, 0u);

    // One port is still held to the limits.
    const Endpoint same = Endpoint::ipv4(127, 0, 0, 1, 50000);
    for (int i = 0; i < relay::kCreatesPerMinute; ++i) {
        const auto ok = only(h.send(same, create(static_cast<std::uint32_t>(100 + i))), same);
        REQUIRE(ok && ok->type == RelayType::Created);
    }
    const auto limited = only(h.send(same, create(200)), same);
    REQUIRE(limited && limited->type == RelayType::Error);
    CHECK(limited->error == RelayError::RateLimited);
}

TEST_CASE(relay_in_process_over_the_sim_network) {
    net::SimNetwork sim(3);
    sim.setConditions({.latencyMs = 10.0});
    relay::InProcessRelay rel(sim, 100);
    auto a = sim.open(1);
    auto b = sim.open(2);
    a->send(rel.endpoint(), net::encodeRelay(create()));
    const auto step = [&] {
        for (int i = 0; i < 30; ++i) {
            sim.advanceUs(1000);
            rel.pump();
        }
    };
    step();
    const auto c = a->receive();
    REQUIRE(c.has_value());
    const auto created = net::decodeRelay(c->data);
    REQUIRE(created && created->type == RelayType::Created);
    b->send(rel.endpoint(), net::encodeRelay(join(created->code)));
    step();
    const auto j = b->receive();
    REQUIRE(j.has_value());
    const auto joined = net::decodeRelay(j->data);
    REQUIRE(joined && joined->type == RelayType::Joined);
    b->send(rel.endpoint(), net::encodeRelay(data(joined->token, 1, {42})));
    step();
    bool gotData = false;
    while (auto d = a->receive()) {
        const auto p = net::decodeRelay(d->data);
        if (p && p->type == RelayType::Relayed) gotData = p->payload == std::vector<std::uint8_t>({42}) && p->index == 1;
    }
    CHECK(gotData);
}
