#include "Test.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <vector>

#include "NetTestUtil.hpp"
#include "net/RollbackSession.hpp"
#include "scripting/LuaSandbox.hpp"

using namespace spindle;
using namespace spindle::net;
using gameplay::kMaxStations;

namespace {

using PressFn = std::function<int(int station, std::uint64_t tick)>;

// The same match played offline, straight through, with every press known: what every device must end with.
struct Reference {
    std::uint64_t hash = 0;
    std::uint64_t endTick = 0;
    std::vector<TimedEvent> events;
    std::map<std::uint64_t, std::uint64_t> hashes; // every kHashIntervalTicks
};

Reference reference(const gameplay::MatchConfig& config, const std::vector<gameplay::ParticipantSpec>& seats, const PressFn& press,
                    const std::map<int, std::uint64_t>& forfeits = {}, std::uint64_t limit = 40'000) {
    nettest::QuickLevels levels;
    gameplay::Match m(config, seats, levels);
    Reference r;
    for (const auto& e : m.takeEvents()) r.events.push_back({0, e});
    while (!m.over() && m.tickCount() < limit) {
        const std::uint64_t k = m.tickCount();
        if (k % kHashIntervalTicks == 0) r.hashes[k] = nettest::testHash(m);
        for (const auto& [s, at] : forfeits)
            if (at == k) m.forfeit(s);
        std::array<int, kMaxStations> in{};
        for (const auto& p : seats) {
            const auto f = forfeits.find(p.station);
            in[static_cast<std::size_t>(p.station)] = f != forfeits.end() && k >= f->second ? 0 : press(p.station, k);
        }
        m.tick(in);
        for (const auto& e : m.takeEvents()) r.events.push_back({k, e});
    }
    r.hash = nettest::testHash(m);
    r.endTick = m.tickCount();
    return r;
}

std::vector<gameplay::ParticipantSpec> humans(int n) {
    std::vector<gameplay::ParticipantSpec> v;
    for (int s = 0; s < n; ++s) v.push_back({s, gameplay::ParticipantKind::Human});
    return v;
}

SessionSetup setupFor(const gameplay::MatchConfig& config, const std::vector<gameplay::ParticipantSpec>& seats, int localStation) {
    SessionSetup s;
    s.config = config;
    s.participants = seats;
    s.local[static_cast<std::size_t>(localStation)] = true;
    s.hasher = &nettest::testHash;
    return s;
}

bool sameEvents(const std::vector<TimedEvent>& a, const std::vector<TimedEvent>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].tick != b[i].tick || a[i].event.type != b[i].event.type || a[i].event.station != b[i].event.station || a[i].event.value != b[i].event.value)
            return false;
    return true;
}

// Devices exchanging input with a delay (in steps) and random loss, each sending only its own station.
struct Mesh {
    struct Packet {
        int to = 0;
        int at = 0; // step to deliver at
        StationInput input;
    };
    std::vector<std::unique_ptr<nettest::QuickLevels>> levels;
    std::vector<std::unique_ptr<RollbackSession>> peers;
    std::vector<std::vector<TimedEvent>> confirmed, shown;
    std::deque<Packet> wire;
    scripting::Pcg32 rng{5, 9};
    int step = 0;
    int delay = 6;
    double loss = 0.2;
    std::vector<bool> silent; // stopped playing (vanished)

    Mesh(const gameplay::MatchConfig& config, int n) {
        const auto seats = humans(n);
        for (int s = 0; s < n; ++s) {
            levels.push_back(std::make_unique<nettest::QuickLevels>());
            peers.push_back(std::make_unique<RollbackSession>(setupFor(config, seats, s), *levels.back()));
        }
        confirmed.resize(static_cast<std::size_t>(n));
        shown.resize(static_cast<std::size_t>(n));
        silent.assign(static_cast<std::size_t>(n), false);
    }

    void run(const PressFn& press, int steps, const std::function<void(Mesh&)>& each = {}) {
        for (int i = 0; i < steps; ++i) {
            ++step;
            for (auto it = wire.begin(); it != wire.end();) {
                if (it->at <= step) {
                    if (!silent[static_cast<std::size_t>(it->to)]) CHECK(peers[static_cast<std::size_t>(it->to)]->addInput(it->input));
                    it = wire.erase(it);
                } else {
                    ++it;
                }
            }
            for (std::size_t p = 0; p < peers.size(); ++p) {
                if (silent[p]) continue;
                RollbackSession& s = *peers[p];
                const int st = static_cast<int>(p);
                std::array<int, kMaxStations> in{};
                in[p] = press(st, s.tick());
                s.advance(in);
                for (auto& e : s.takeConfirmedEvents()) confirmed[p].push_back(e);
                for (auto& e : s.takePresentationEvents()) shown[p].push_back(e);
                // Send this station's input to everyone, redundantly from what they have.
                for (std::size_t q = 0; q < peers.size(); ++q) {
                    if (q == p || rng.nextDouble() < loss) continue;
                    const std::uint32_t from = peers[q]->knownCount(st);
                    wire.push_back({static_cast<int>(q), step + delay + static_cast<int>(rng.range(0, 2)), s.inputFor(st, from, 400)});
                }
                // Guests check the host's (peer 0's) hashes.
                if (p != 0 && !silent[0]) {
                    if (const auto h = peers[0]->latestHash()) s.checkHash(h->first, h->second, peers[0]->dropCount());
                }
            }
            if (each) each(*this);
            bool done = true;
            for (std::size_t p = 0; p < peers.size(); ++p) done = done && (silent[p] || peers[p]->confirmedOver());
            if (done) return;
        }
    }
};

} // namespace

TEST_CASE(rollback_two_peers_match_the_offline_game) {
    const auto config = nettest::quickConfig(6, 21);
    const PressFn press = [](int s, std::uint64_t t) { return nettest::scriptedPress(s, t, 3, 70); };
    Mesh mesh(config, 2);
    mesh.run(press, 60'000);
    const Reference ref = reference(config, humans(2), press);
    CHECK(ref.endTick > 2000); // a real match, several rounds long
    for (std::size_t p = 0; p < 2; ++p) {
        const RollbackSession& s = *mesh.peers[p];
        REQUIRE(s.confirmedOver());
        CHECK(!s.desynced());
        CHECK_EQ(s.tick(), ref.endTick);
        CHECK_EQ(nettest::testHash(s.match()), ref.hash);
        CHECK(sameEvents(mesh.confirmed[p], ref.events));
        CHECK(s.stats().rollbacks > 0);
        CHECK(s.stats().deepest <= static_cast<std::uint64_t>(kRollbackTicks));
        // Shown once each.
        std::set<std::tuple<std::uint64_t, int, int, int>> keys;
        std::map<std::tuple<std::uint64_t, int, int>, int> nth;
        for (const auto& e : mesh.shown[p]) {
            const int n = nth[{e.tick, static_cast<int>(e.event.type), e.event.station}]++;
            CHECK(keys.emplace(e.tick, static_cast<int>(e.event.type), e.event.station, n).second);
        }
        // The confirmed presses replay to the same game.
        const auto presses = s.confirmedPresses();
        std::map<std::pair<std::uint64_t, int>, int> table;
        for (const auto& pr : presses) table[{pr.tick, pr.station}] = pr.count;
        const Reference again = reference(config, humans(2), [&table](int st, std::uint64_t t) {
            const auto it = table.find({t, st});
            return it == table.end() ? 0 : it->second;
        });
        CHECK_EQ(again.hash, ref.hash);
    }
}

TEST_CASE(rollback_four_peers_with_heavy_loss) {
    const auto config = nettest::quickConfig(4, 5);
    const PressFn press = [](int s, std::uint64_t t) { return nettest::scriptedPress(s, t, 8, 70); };
    Mesh mesh(config, 4);
    mesh.delay = 12;
    mesh.loss = 0.35;
    mesh.run(press, 80'000);
    const Reference ref = reference(config, humans(4), press);
    for (std::size_t p = 0; p < 4; ++p) {
        REQUIRE(mesh.peers[p]->confirmedOver());
        CHECK(!mesh.peers[p]->desynced());
        CHECK_EQ(nettest::testHash(mesh.peers[p]->match()), ref.hash);
        CHECK(sameEvents(mesh.confirmed[p], ref.events));
    }
}

TEST_CASE(rollback_stalls_beyond_the_window) {
    const auto config = nettest::quickConfig();
    nettest::QuickLevels levels;
    RollbackSession s(setupFor(config, humans(2), 0), levels);
    int advanced = 0;
    for (int i = 0; i < 200; ++i) {
        if (!s.canAdvance()) break;
        s.advance({});
        ++advanced;
    }
    CHECK_EQ(advanced, kRollbackTicks);
    CHECK_EQ(s.confirmedTick(), 0u);
    CHECK(s.waitingOn() == std::vector<int>({1}));
    s.advance({}); // a stalled advance does nothing
    CHECK_EQ(s.tick(), static_cast<std::uint64_t>(kRollbackTicks));
    CHECK_EQ(s.stats().stalls, 1u);

    StationInput in;
    in.station = 1;
    in.start = 0;
    in.length = 40;
    CHECK(s.addInput(in));
    s.reconcile();
    CHECK_EQ(s.confirmedTick(), 40u);
    CHECK(s.canAdvance());
}

TEST_CASE(rollback_rejects_contradicting_input) {
    const auto config = nettest::quickConfig();
    nettest::QuickLevels levels;
    RollbackSession s(setupFor(config, humans(2), 0), levels);
    StationInput in;
    in.station = 1;
    in.start = 0;
    in.length = 20;
    in.presses = {{5, 1}};
    CHECK(s.addInput(in));
    StationInput again = in;
    again.length = 30;
    CHECK(s.addInput(again)); // overlaps, agrees, extends
    CHECK_EQ(s.knownCount(1), 30u);
    StationInput liar = in;
    liar.presses = {{6, 1}};
    CHECK(!s.addInput(liar));
    StationInput gap;
    gap.station = 1;
    gap.start = 50;
    gap.length = 10;
    CHECK(s.addInput(gap)); // ignored, not an error
    CHECK_EQ(s.knownCount(1), 30u);
    StationInput mine;
    mine.station = 0;
    mine.length = 10;
    mine.presses = {{1, 1}};
    CHECK(s.addInput(mine)); // nobody else feeds this device's station
    CHECK_EQ(s.knownCount(0), 0u);
}

TEST_CASE(rollback_input_packing) {
    const auto config = nettest::quickConfig();
    nettest::QuickLevels levels;
    RollbackSession s(setupFor(config, humans(2), 0), levels);
    for (int t = 0; t < 60; ++t) {
        std::array<int, kMaxStations> in{};
        in[0] = t % 3 == 0 ? 2 : 0;
        s.advance(in);
    }
    const StationInput all = s.inputFor(0, 0, 480);
    CHECK_EQ(all.length, 60);
    CHECK_EQ(all.presses.size(), 20u);
    const StationInput part = s.inputFor(0, 10, encodedSize(StationInput{}) + 3 * 4);
    CHECK_EQ(part.presses.size(), 4u);
    CHECK_EQ(part.start, 10u);
    CHECK_EQ(part.length, 14); // up to (not including) the fifth press, at tick 24
    CHECK(encodedSize(part) <= encodedSize(StationInput{}) + 3 * 4);
    CHECK_EQ(s.inputFor(0, 60, 480).length, 0);
    const auto between = s.pressesBetween(0, 0, 10);
    CHECK_EQ(between.size(), 4u);
    CHECK_EQ(between[1].tick, 3u);
    CHECK_EQ(between[1].count, 2);
}

TEST_CASE(rollback_hash_mismatch_is_a_desync) {
    const auto config = nettest::quickConfig();
    nettest::QuickLevels levels;
    RollbackSession s(setupFor(config, humans(2), 0), levels);
    StationInput in;
    in.station = 1;
    in.length = 250;
    CHECK(s.addInput(in));
    for (int t = 0; t < 250; ++t) s.advance({});
    const auto mine = s.latestHash();
    REQUIRE(mine.has_value());
    CHECK_EQ(mine->first, kHashIntervalTicks);
    s.checkHash(mine->first, mine->second, 0);
    CHECK(!s.desynced());
    s.checkHash(mine->first, mine->second, 1); // after a drop this device has not seen: not compared
    CHECK(!s.desynced());
    s.checkHash(mine->first, mine->second ^ 1, 0);
    CHECK(s.desynced());
    CHECK_EQ(s.desyncTick(), kHashIntervalTicks);
    CHECK(!s.canAdvance());
}

TEST_CASE(rollback_drop_matches_a_forfeit_offline) {
    const auto config = nettest::quickConfig(5, 17);
    const PressFn press = [](int s, std::uint64_t t) { return nettest::scriptedPress(s, t, 4, 70); };
    Mesh mesh(config, 3);
    mesh.delay = 8;
    mesh.loss = 0.25;
    std::uint64_t dropTick = 0;
    int stalledSteps = 0;
    mesh.run(press, 80'000, [&](Mesh& m) {
        if (m.step == 700) m.silent[1] = true; // station 1's device vanishes
        if (!m.silent[1] || dropTick) return;
        RollbackSession& host = *m.peers[0];
        if (host.waitingOn() == std::vector<int>({1})) ++stalledSteps;
        if (stalledSteps < 30) return;
        DropInfo d;
        d.station = 1;
        d.endTick = host.knownCount(1);
        d.base = std::min(host.knownCount(1), m.peers[2]->knownCount(1));
        d.presses = host.pressesBetween(1, d.base, d.endTick);
        dropTick = d.endTick;
        CHECK(host.applyDrop(d));
        CHECK(m.peers[2]->applyDrop(d));
        CHECK(m.peers[2]->applyDrop(d)); // repeated: same answer
    });
    REQUIRE(dropTick > 0);
    const Reference ref = reference(config, humans(3), press, {{1, dropTick}});
    for (std::size_t p : {0u, 2u}) {
        const RollbackSession& s = *mesh.peers[p];
        REQUIRE(s.confirmedOver());
        CHECK(!s.desynced());
        CHECK_EQ(s.dropCount(), 1);
        CHECK_EQ(nettest::testHash(s.match()), ref.hash);
    }
}

TEST_CASE(rollback_drop_rules) {
    const auto config = nettest::quickConfig();
    nettest::QuickLevels levels;
    RollbackSession s(setupFor(config, humans(3), 0), levels);
    DropInfo own{0, 10, 0, {}};
    CHECK(!s.applyDrop(own)); // the host dropped this device: its match is over
    StationInput in;
    in.station = 1;
    in.length = 30;
    in.presses = {{12, 1}};
    CHECK(s.addInput(in));
    DropInfo lacking{2, 50, 20, {}};
    CHECK(!s.applyDrop(lacking)); // this device has none of station 2's input before tick 20
    DropInfo contradicts{1, 40, 0, {{11, 1}}};
    CHECK(!s.applyDrop(contradicts));
    DropInfo far{1, 100'000, 0, {{12, 1}}};
    CHECK(!s.applyDrop(far));
    DropInfo shorter{1, 20, 5, {{12, 1}}}; // the host had less: what this device had past 20 is void
    CHECK(s.applyDrop(shorter));
    CHECK_EQ(s.knownCount(1), 20u);
    CHECK(s.dropped(1));
    REQUIRE(s.drops().size() == 1u);
    CHECK_EQ(s.drops()[0].first, 1);
    CHECK_EQ(s.drops()[0].second, 20u);
    StationInput late = in;
    late.start = 20;
    late.presses = {{3, 1}};
    CHECK(s.addInput(late)); // input past a drop is ignored
    CHECK_EQ(s.knownCount(1), 20u);
}
