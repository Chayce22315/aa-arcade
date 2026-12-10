#include "Test.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "NetTestUtil.hpp"
#include "net/OnlineClient.hpp"
#include "net/SimNetwork.hpp"
#include "relay/InProcessRelay.hpp"

using namespace spindle;
using namespace spindle::net;
using gameplay::kMaxStations;

namespace {

constexpr std::uint64_t kStepUs = 4167; // one simulation tick of wall time
const std::string kBuild = "1.2.1+test+levels";

struct Device {
    std::unique_ptr<MemoryTransport> transport;
    std::unique_ptr<OnlineClient> client;
    nettest::QuickLevels levels;
    std::vector<ClientEvent> events;
    bool running = true;        // false: the device vanished (no updates, no packets)
    bool autoAccept = true;
    std::uint64_t acceptAfterUs = 0;
    std::uint64_t startSeenUs = 0;
    StepResult last = StepResult::NotPlaying;

    bool saw(ClientEventType t) const {
        for (const auto& e : events)
            if (e.type == t) return true;
        return false;
    }
};

struct World {
    SimNetwork net;
    relay::InProcessRelay relay;
    std::vector<std::unique_ptr<Device>> devices;
    std::function<int(int, std::uint64_t)> press = [](int s, std::uint64_t t) { return nettest::scriptedPress(s, t, 6, 70); };

    explicit World(std::uint64_t seed, LinkConditions c = {}) : net(seed), relay(net, 1000, seed) { net.setConditions(c); }

    Device& add(const std::string& name, const std::string& build = kBuild) {
        auto d = std::make_unique<Device>();
        const auto id = static_cast<std::uint32_t>(devices.size() + 1);
        d->transport = net.open(id);
        ClientConfig c;
        c.relay = relay.endpoint();
        c.build = build;
        c.name = name;
        c.hasher = &nettest::testHash;
        c.seed = id * 77;
        d->client = std::make_unique<OnlineClient>(*d->transport, c);
        devices.push_back(std::move(d));
        return *devices.back();
    }

    void step() {
        net.advanceUs(kStepUs);
        relay.pump();
        const std::uint64_t now = net.timeUs();
        for (auto& dp : devices) {
            Device& d = *dp;
            if (!d.running) continue;
            OnlineClient& c = *d.client;
            c.update(now);
            for (const auto& e : c.takeEvents()) {
                d.events.push_back(e);
                if (e.type == ClientEventType::StartReceived) d.startSeenUs = now;
                if (e.type == ClientEventType::MatchStarted) d.last = StepResult::NotPlaying;
            }
            if (c.state() == ClientState::Starting && d.autoAccept && now >= d.startSeenUs + d.acceptAfterUs) CHECK(c.acceptStart(d.levels));
            if (c.state() == ClientState::InMatch) {
                std::array<int, kMaxStations> in{};
                for (int s = 0; s < kMaxStations; ++s) in[static_cast<std::size_t>(s)] = press(s, c.session()->tick());
                d.last = c.stepMatch(in);
            }
        }
    }

    bool runUntil(const std::function<bool()>& done, int maxSteps) {
        for (int i = 0; i < maxSteps; ++i) {
            if (done()) return true;
            step();
        }
        return done();
    }

    std::string hostRoom(Device& host) {
        host.client->host(net.timeUs());
        REQUIRE(runUntil([&] { return host.client->state() == ClientState::Lobby; }, 2000));
        return host.client->code();
    }

    bool allOver(const std::vector<Device*>& ds) const {
        for (const Device* d : ds)
            if (d->running && d->last != StepResult::Over) return false;
        return true;
    }
};

// The match the devices played, replayed offline from the host's confirmed presses and drops.
std::uint64_t replayHash(const MatchSetup& setup, const RollbackSession& s) {
    const auto parsed = decodeSetup(encodeSetup(setup));
    REQUIRE(parsed.has_value());
    std::map<std::pair<std::uint64_t, int>, int> presses;
    for (const auto& p : s.confirmedPresses()) presses[{p.tick, p.station}] = p.count;
    nettest::QuickLevels levels;
    gameplay::Match m(parsed->config, parsed->participants, levels);
    m.takeEvents();
    while (!m.over() && m.tickCount() < 100'000) {
        const std::uint64_t k = m.tickCount();
        for (const auto& [st, at] : s.drops())
            if (at == k) m.forfeit(st);
        std::array<int, kMaxStations> in{};
        for (int st = 0; st < kMaxStations; ++st) {
            const auto it = presses.find({k, st});
            in[static_cast<std::size_t>(st)] = it == presses.end() ? 0 : it->second;
        }
        m.tick(in);
        m.takeEvents();
    }
    return nettest::testHash(m);
}

MatchSetup setupOf(const OnlineClient& host, const gameplay::MatchConfig& config, gameplay::ModeId mode = gameplay::ModeId::Battle) {
    MatchSetup s;
    s.build = kBuild;
    s.mode = mode;
    s.config = config;
    for (int st = 0; st < kMaxStations; ++st) {
        const Seat& seat = host.roster().seats[static_cast<std::size_t>(st)];
        if (seat.kind != SeatKind::Empty)
            s.participants.push_back({st, seat.kind == SeatKind::Cpu ? gameplay::ParticipantKind::Bot : gameplay::ParticipantKind::Human});
    }
    return s;
}

void checkSameEnd(const std::vector<Device*>& ds, const MatchSetup& setup) {
    const RollbackSession* ref = ds[0]->client->session();
    REQUIRE(ref != nullptr);
    const std::uint64_t expected = replayHash(setup, *ref);
    CHECK(ref->tick() > 1000); // a real match was played
    for (const Device* d : ds) {
        if (!d->running) continue;
        const RollbackSession* s = d->client->session();
        REQUIRE(s != nullptr);
        CHECK(s->confirmedOver());
        CHECK(!s->desynced());
        CHECK_EQ(nettest::testHash(s->match()), expected);
        CHECK_EQ(s->tick(), ref->tick());
    }
}

} // namespace

TEST_CASE(online_lobby_then_a_match_with_a_cpu_seat) {
    World w(11, {.latencyMs = 20.0, .jitterMs = 5.0});
    Device& host = w.add("ace");
    Device& bob = w.add("bob");
    Device& cy = w.add("c-y!");
    const std::string code = w.hostRoom(host);
    CHECK(validRoomCode(code));
    CHECK(host.client->isHost());
    bob.client->join(code, w.net.timeUs());
    cy.client->join(code, w.net.timeUs());
    REQUIRE(w.runUntil([&] { return bob.client->roster().humans() == 3 && cy.client->roster().humans() == 3; }, 3000));
    CHECK(!bob.client->isHost());
    CHECK_EQ(host.client->roster().seats[0].name, std::string("ACE"));
    CHECK_EQ(bob.client->roster().seats[1].name, std::string("BOB"));
    CHECK_EQ(cy.client->roster().seats[2].name, std::string("CY"));
    CHECK(bob.client->localStation() == std::optional<int>(1));
    CHECK(cy.client->localStation() == std::optional<int>(2));

    bob.client->emote(Emote::Wow);
    cy.client->vote(3);
    cy.client->setName("cyan");
    bob.client->setReady(true);
    cy.client->setReady(true);
    host.client->setReady(true);
    CHECK(host.client->setCpuSeat(3, true, 2));
    CHECK(!bob.client->setCpuSeat(3, false)); // guests cannot
    REQUIRE(w.runUntil([&] { return cy.client->roster().allReady() && cy.client->roster().seats[3].kind == SeatKind::Cpu; }, 3000));
    CHECK_EQ(host.client->roster().seats[2].vote, 3);
    CHECK_EQ(bob.client->roster().seats[2].name, std::string("CYAN"));
    CHECK_EQ(bob.client->roster().seats[3].level, 2);
    int wows = 0;
    for (Device* d : {&host, &bob, &cy})
        for (const auto& e : d->events)
            if (e.type == ClientEventType::EmoteReceived && e.station == 1 && e.emote == Emote::Wow) ++wows;
    CHECK_EQ(wows, 3);
    w.runUntil([] { return false; }, 300); // a second of lobby pings
    CHECK(bob.client->pingMs(0).has_value());
    CHECK(host.client->pingMs(2).has_value());

    const auto config = nettest::quickConfig(4, 99);
    const MatchSetup setup = setupOf(*host.client, config);
    MatchSpec spec;
    spec.config = config;
    REQUIRE(host.client->startMatch(spec, host.levels));
    CHECK(!host.client->startMatch(spec, host.levels)); // already running
    REQUIRE(w.runUntil([&] { return w.allOver({&host, &bob, &cy}); }, 240 * 240));
    checkSameEnd({&host, &bob, &cy}, setup);
    for (Device* d : {&host, &bob, &cy}) CHECK(d->saw(ClientEventType::MatchStarted));
    CHECK(host.client->session()->stats().rollbacks + bob.client->session()->stats().rollbacks > 0);

    host.client->returnToLobby();
    REQUIRE(w.runUntil([&] { return bob.client->state() == ClientState::Lobby && cy.client->state() == ClientState::Lobby; }, 2000));
    CHECK(!bob.client->roster().matchRunning);
    CHECK(!bob.client->roster().seats[1].ready);

    // And a second match in the same room.
    REQUIRE(host.client->startMatch(spec, host.levels));
    for (Device* d : {&host, &bob, &cy}) d->last = StepResult::NotPlaying;
    REQUIRE(w.runUntil([&] { return w.allOver({&host, &bob, &cy}); }, 240 * 240));
    checkSameEnd({&host, &bob, &cy}, setup);
}

TEST_CASE(online_matches_survive_bad_networks) {
    const std::array<LinkConditions, 4> conditions = {{
        {},
        {.latencyMs = 25.0, .jitterMs = 10.0, .loss = 0.05},
        {.latencyMs = 50.0, .jitterMs = 20.0, .loss = 0.10, .reorder = 0.10, .duplicate = 0.02},
        {.latencyMs = 100.0, .jitterMs = 30.0, .loss = 0.20, .reorder = 0.05}, // 200 ms one way between players
    }};
    std::uint64_t seed = 40;
    for (const LinkConditions& c : conditions) {
        World w(++seed, c);
        Device& host = w.add("host");
        Device& guest = w.add("guest");
        const std::string code = w.hostRoom(host);
        guest.client->join(code, w.net.timeUs());
        REQUIRE(w.runUntil([&] { return host.client->roster().humans() == 2; }, 6000));
        const auto config = nettest::quickConfig(4, static_cast<std::uint32_t>(seed));
        MatchSpec spec;
        spec.config = config;
        const MatchSetup setup = setupOf(*host.client, config);
        REQUIRE(host.client->startMatch(spec, host.levels));
        REQUIRE(w.runUntil([&] { return w.allOver({&host, &guest}); }, 240 * 300));
        checkSameEnd({&host, &guest}, setup);
        CHECK(guest.client->session()->latestHash().has_value());
    }
}

TEST_CASE(online_host_drops_a_vanished_player) {
    World w(77, {.latencyMs = 30.0, .jitterMs = 10.0, .loss = 0.05});
    Device& host = w.add("ace");
    Device& bob = w.add("bob");
    Device& cy = w.add("cy");
    const std::string code = w.hostRoom(host);
    bob.client->join(code, w.net.timeUs());
    cy.client->join(code, w.net.timeUs());
    REQUIRE(w.runUntil([&] { return host.client->roster().humans() == 3; }, 3000));
    const auto config = nettest::quickConfig(6, 5);
    MatchSpec spec;
    spec.config = config;
    const MatchSetup setup = setupOf(*host.client, config);
    REQUIRE(host.client->startMatch(spec, host.levels));
    REQUIRE(w.runUntil([&] { return cy.client->session() && cy.client->session()->tick() > 1500; }, 4000));
    cy.running = false; // pulled the plug: no LEAVE, nothing
    REQUIRE(w.runUntil([&] { return w.allOver({&host, &bob}); }, 240 * 300));
    REQUIRE(host.client->session()->drops().size() == 1u);
    CHECK(cy.client->localStation() == std::optional<int>(host.client->session()->drops()[0].first));
    CHECK(bob.client->session()->drops() == host.client->session()->drops());
    CHECK(bob.saw(ClientEventType::StationDropped));
    checkSameEnd({&host, &bob}, setup);
}

TEST_CASE(online_guest_leaving_is_dropped_at_once) {
    World w(78);
    Device& host = w.add("ace");
    Device& bob = w.add("bob");
    const std::string code = w.hostRoom(host);
    bob.client->join(code, w.net.timeUs());
    REQUIRE(w.runUntil([&] { return host.client->roster().humans() == 2; }, 3000));
    MatchSpec spec;
    spec.config = nettest::quickConfig(6, 8);
    REQUIRE(host.client->startMatch(spec, host.levels));
    REQUIRE(w.runUntil([&] { return bob.client->session() && bob.client->session()->tick() > 600; }, 3000));
    bob.client->leave();
    CHECK(bob.client->state() == ClientState::Closed);
    CHECK(bob.client->closeReason() == CloseReason::Left);
    // Two players, one left: the forfeit ends the match well before the ten second timeout.
    REQUIRE(w.runUntil([&] { return host.last == StepResult::Over; }, 240 * 3));
    CHECK(host.saw(ClientEventType::StationDropped));
}

TEST_CASE(online_time_sync_slows_the_device_ahead) {
    World w(90, {.latencyMs = 10.0});
    Device& host = w.add("ace");
    Device& late = w.add("late");
    late.acceptAfterUs = 150'000; // the guest takes 150 ms to load its levels
    const std::string code = w.hostRoom(host);
    late.client->join(code, w.net.timeUs());
    REQUIRE(w.runUntil([&] { return host.client->roster().humans() == 2; }, 3000));
    MatchSpec spec;
    spec.config = nettest::quickConfig(6, 3);
    const MatchSetup setup = setupOf(*host.client, spec.config);
    REQUIRE(host.client->startMatch(spec, host.levels));
    REQUIRE(w.runUntil([&] { return late.client->session() && late.client->session()->tick() > 240 * 8; }, 240 * 12));
    CHECK(host.client->skippedTicks() > 0);
    CHECK_EQ(late.client->skippedTicks(), 0u);
    const auto gap = static_cast<std::int64_t>(host.client->session()->tick()) - static_cast<std::int64_t>(late.client->session()->tick());
    CHECK(gap >= -6 && gap <= 12); // caught up (the guest's view lags by the one-way trip)
    REQUIRE(w.runUntil([&] { return w.allOver({&host, &late}); }, 240 * 300));
    checkSameEnd({&host, &late}, setup);
}

TEST_CASE(online_refusals_and_closures) {
    World w(5);
    Device& host = w.add("ace");
    Device& other = w.add("old", "1.2.0+other+levels");
    Device& typo = w.add("typo");
    Device& bad = w.add("bad");
    const std::string code = w.hostRoom(host);
    other.client->join(code, w.net.timeUs());
    typo.client->join("BBBBBB", w.net.timeUs());
    bad.client->join("hello", w.net.timeUs());
    CHECK(bad.client->state() == ClientState::Closed); // not even a code
    CHECK(bad.client->closeReason() == CloseReason::NoSuchRoom);
    REQUIRE(w.runUntil([&] { return other.client->state() == ClientState::Closed && typo.client->state() == ClientState::Closed; }, 3000));
    CHECK(other.client->closeReason() == CloseReason::BuildMismatch);
    CHECK(typo.client->closeReason() == CloseReason::NoSuchRoom);
    CHECK_EQ(host.client->roster().humans(), 1);

    // A full room.
    std::vector<Device*> guests;
    for (int i = 0; i < 4; ++i) {
        Device& g = w.add("g" + std::to_string(i));
        g.client->join(code, w.net.timeUs());
        guests.push_back(&g);
    }
    REQUIRE(w.runUntil([&] { return guests[3]->client->state() == ClientState::Closed; }, 3000));
    CHECK(guests[3]->client->closeReason() == CloseReason::RoomFull);
    REQUIRE(w.runUntil([&] { return host.client->roster().humans() == 4; }, 3000));

    // The host leaves: the room closes for everyone.
    host.client->leave();
    REQUIRE(w.runUntil([&] { return guests[0]->client->state() == ClientState::Closed; }, 3000));
    CHECK(guests[0]->client->closeReason() == CloseReason::HostLeft);
    CHECK_EQ(w.relay.rooms().roomCount(), 0u);
}

TEST_CASE(online_unreachable_relay) {
    SimNetwork net(1);
    auto t = net.open(1);
    ClientConfig c;
    c.relay = Endpoint::memory(999); // nobody there
    c.build = kBuild;
    OnlineClient client(*t, c);
    client.host(0);
    std::uint64_t now = 0;
    while (client.state() == ClientState::Connecting && now < 10'000'000) {
        now += 10'000;
        net.setTimeUs(now);
        client.update(now);
    }
    CHECK(client.state() == ClientState::Closed);
    CHECK(client.closeReason() == CloseReason::RelayUnreachable);
    CHECK(now >= kHandshakeTimeoutUs);
}
