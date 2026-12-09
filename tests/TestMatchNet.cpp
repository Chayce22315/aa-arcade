// What online play needs from the match itself: copies are full snapshots, a station can forfeit in
// any mode, and a caching level provider hands back exactly what the script would.

#include <algorithm>

#include "NetTestUtil.hpp"
#include "Test.hpp"
#include "gameplay/CachingLevelProvider.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/Modes.hpp"

using namespace spindle::gameplay;
using nettest::quickConfig;
using nettest::QuickLevels;
using nettest::scriptedPress;
using nettest::testHash;

namespace {

std::array<int, kMaxStations> presses(std::uint64_t tick, std::uint64_t salt = 0) {
    std::array<int, kMaxStations> f{};
    for (int s = 0; s < kMaxStations; ++s) f[static_cast<std::size_t>(s)] = scriptedPress(s, tick, salt);
    return f;
}

std::vector<ParticipantSpec> seats(int n) {
    std::vector<ParticipantSpec> v;
    for (int s = 0; s < n; ++s) v.push_back({s, ParticipantKind::Human});
    return v;
}

void run(Match& m, int ticks, std::uint64_t salt = 0) {
    for (int i = 0; i < ticks && !m.over(); ++i) m.tick(presses(m.tickCount(), salt));
}

bool sawEvent(const std::vector<MatchEvent>& ev, MatchEventType t, int station = -1) {
    return std::any_of(ev.begin(), ev.end(), [&](const MatchEvent& e) { return e.type == t && (station < 0 || e.station == station); });
}

MatchConfig modeConfig(ModeId id) {
    MatchConfig c = quickConfig(3);
    c.mode = modeRules(id);
    return c;
}

} // namespace

TEST_CASE(match_copy_is_a_full_snapshot) {
    QuickLevels levels;
    Match a(quickConfig(5), seats(3), levels);
    run(a, 900);
    REQUIRE(!a.over());
    Match b = a; // mid-game copy
    CHECK(testHash(a) == testHash(b));
    for (int i = 0; i < 20000 && !(a.over() && b.over()); ++i) {
        const auto f = presses(a.tickCount(), 3);
        a.tick(f);
        b.tick(f);
        if (i % 500 == 0) CHECK(testHash(a) == testHash(b));
    }
    CHECK(a.over());
    CHECK(testHash(a) == testHash(b));
    CHECK(a.winnerStation() == b.winnerStation());
    // Assignment over a different match restores the snapshot too.
    Match c(quickConfig(1), seats(2), levels);
    Match snapshot = c;
    run(c, 2500, 9);
    c = snapshot;
    CHECK(testHash(c) == testHash(snapshot));
}

TEST_CASE(match_forfeit_mid_round_ends_two_player_battle) {
    QuickLevels levels;
    Match m(quickConfig(3), seats(2), levels);
    run(m, 600);
    for (int i = 0; i < 2000 && m.phase() != MatchPhase::Playing; ++i) m.tick({});
    REQUIRE(m.phase() == MatchPhase::Playing);
    m.takeEvents();
    CHECK(m.forfeit(1));
    CHECK(!m.forfeit(1)); // only once
    auto ev = m.takeEvents();
    CHECK(sawEvent(ev, MatchEventType::Eliminated, 1));
    CHECK(m.participant(1)->forfeited);
    CHECK(m.participant(1)->eliminated);
    m.tick({}); // the round is cut short and scored
    for (int i = 0; i < 5000 && !m.over(); ++i) m.tick({});
    CHECK(m.over());
    CHECK(m.winnerStation() == 0);
    CHECK(m.lastDecision().rule == RuleCase::Forfeit);
    CHECK(m.standings().front() == 0);
}

TEST_CASE(match_forfeit_between_rounds_ends_at_once) {
    QuickLevels levels;
    Match m(quickConfig(3), seats(2), levels);
    REQUIRE(m.phase() == MatchPhase::Ready);
    CHECK(m.forfeit(0));
    m.tick({});
    CHECK(m.over());
    CHECK(m.winnerStation() == 1);
    auto ev = m.takeEvents();
    CHECK(sawEvent(ev, MatchEventType::Winner, 1));
}

TEST_CASE(match_forfeit_of_one_of_three_plays_on) {
    QuickLevels levels;
    Match m(quickConfig(3), seats(3), levels);
    run(m, 400);
    CHECK(m.forfeit(2));
    run(m, 200);
    CHECK(!m.over());
    CHECK(!m.stationInRound(2) || m.phase() == MatchPhase::Playing);
    run(m, 200000, 5);
    CHECK(m.over());
    CHECK(m.winnerStation() != 2);
    CHECK(m.standings().back() == 2);
}

TEST_CASE(match_forfeit_by_everyone_ends_without_winner) {
    QuickLevels levels;
    Match m(quickConfig(3), seats(2), levels);
    run(m, 300);
    CHECK(m.forfeit(0));
    CHECK(m.forfeit(1));
    for (int i = 0; i < 4000 && !m.over(); ++i) m.tick({});
    CHECK(m.over());
    CHECK(m.winnerStation() == -1);
}

TEST_CASE(match_forfeit_solo_is_just_a_knockout) {
    QuickLevels levels;
    Match m(quickConfig(3), seats(1), levels);
    run(m, 300);
    CHECK(m.forfeit(0));
    CHECK(m.aliveCount() == 0);
    // A lone player's match ends like any other knock-out of the last player: no winner.
    for (int i = 0; i < 20000 && !m.over(); ++i) m.tick({});
    CHECK(m.over());
    CHECK(m.winnerStation() == -1);
}

TEST_CASE(match_forfeit_in_teams_keeps_the_partner_playing) {
    QuickLevels levels;
    Match m(modeConfig(ModeId::Teams), seats(4), levels);
    run(m, 300);
    CHECK(m.forfeit(0)); // team 0 still has P2
    run(m, 200);
    CHECK(!m.over());
    CHECK(m.teamPool(0) > 0);
    CHECK(m.forfeit(1)); // team 0 is gone
    for (int i = 0; i < 6000 && !m.over(); ++i) m.tick({});
    CHECK(m.over());
    REQUIRE(m.winningTeam().has_value());
    CHECK(*m.winningTeam() == 1);
    CHECK(m.winnerStation() == 2 || m.winnerStation() == 3);
}

TEST_CASE(match_forfeit_in_score_modes_never_wins_on_totals) {
    for (ModeId id : {ModeId::Blitz, ModeId::Bounty, ModeId::Crown, ModeId::Race, ModeId::Marathon}) {
        QuickLevels levels;
        Match m(modeConfig(id), seats(3), levels);
        run(m, 2500, 1);
        CHECK(m.forfeit(0));
        run(m, 400000, 2);
        CHECK(m.over());
        CHECK(m.winnerStation() != 0);
        CHECK(m.standings().back() == 0);
    }
}

TEST_CASE(match_forfeit_in_sudden_death_hands_the_win_over) {
    QuickLevels levels(4, 2.0);
    MatchConfig c = quickConfig(1);
    Match m(c, seats(2), levels);
    // Nobody fires: both time out on the same tick, T8 -> sudden death.
    for (int i = 0; i < 40000 && !m.suddenDeath() && !m.over(); ++i) m.tick({});
    REQUIRE(m.suddenDeath());
    REQUIRE(!m.over());
    CHECK(m.forfeit(1));
    for (int i = 0; i < 6000 && !m.over(); ++i) m.tick({});
    CHECK(m.over());
    CHECK(m.winnerStation() == 0);
}

TEST_CASE(match_forfeit_drops_the_crown) {
    QuickLevels levels;
    Match m(modeConfig(ModeId::Crown), seats(3), levels);
    for (int i = 0; i < 200000 && m.crownHolder() < 0 && !m.over(); ++i) m.tick(presses(m.tickCount(), 4));
    REQUIRE(m.crownHolder() >= 0);
    const int holder = m.crownHolder();
    m.takeEvents();
    CHECK(m.forfeit(holder));
    CHECK(m.crownHolder() == -1);
    CHECK(sawEvent(m.takeEvents(), MatchEventType::CrownLost, holder));
}

TEST_CASE(match_forfeit_ignores_bad_stations) {
    QuickLevels levels;
    Match m(quickConfig(3), seats(2), levels);
    CHECK(!m.forfeit(-1));
    CHECK(!m.forfeit(4));
    CHECK(!m.forfeit(3)); // empty seat
}

TEST_CASE(caching_level_provider_returns_identical_levels_once) {
    QuickLevels inner;
    CachingLevelProvider cache(inner, 4);
    const std::vector<PowerupKind> rings{PowerupKind::Shield};
    const LevelDef a = cache.level(3, 9, rings);
    const LevelDef b = cache.level(3, 9, rings);
    CHECK(inner.calls == 1);
    CHECK(a.launchCount == b.launchCount);
    CHECK(a.rotation.initialSpeed == b.rotation.initialSpeed);
    cache.level(3, 9, {}); // other rings: another entry
    CHECK(inner.calls == 2);
    cache.level(3, 10, rings); // other seed
    CHECK(inner.calls == 3);
    CHECK(!cache.bossLevel(10, 9).has_value()); // the inner provider has no boss levels...
    CHECK(!cache.bossLevel(10, 9).has_value()); // ...and that answer is cached too
    CHECK(cache.size() == 4);
    cache.level(4, 9, rings); // capacity 4: the oldest entry goes
    CHECK(cache.size() == 4);
    cache.level(3, 9, rings);
    CHECK(inner.calls == 5);
    CHECK(cache.hits() >= 2);
}

TEST_CASE(caching_level_provider_keeps_matches_identical) {
    QuickLevels plain, inner;
    CachingLevelProvider cache(inner);
    Match a(quickConfig(2), seats(3), plain);
    Match b(quickConfig(2), seats(3), cache);
    for (int i = 0; i < 60000 && !(a.over() && b.over()); ++i) {
        const auto f = presses(a.tickCount(), 6);
        a.tick(f);
        b.tick(f);
    }
    CHECK(a.over());
    CHECK(testHash(a) == testHash(b));
}
