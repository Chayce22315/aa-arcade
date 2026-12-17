// 1.3: the world championship model (the draw, heats for every field size, stats, championship.ini).

#include <algorithm>
#include <format>
#include <set>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/Championship.hpp"
#include "config/IniDocument.hpp"

using namespace spindle;
using namespace spindle::arcade;
using gameplay::ModeId;

namespace {

std::vector<Entrant> field(int n) {
    std::vector<Entrant> out;
    for (int i = 0; i < n; ++i) {
        Entrant e;
        e.human = i < 2;
        e.name = e.human ? std::format("P{}", i + 1) : std::format("CPU {}", i - 1);
        e.skill = i % 3 == 0 ? config::Difficulty::Hard : config::Difficulty::Normal;
        out.push_back(e);
    }
    return out;
}

// A result where the station `winner` wins (scores fall with the station, the winner on top).
HeatResult result(int size, int winner, int needles = 10) {
    HeatResult r;
    for (int s = 0; s < size; ++s) {
        r.stations[static_cast<std::size_t>(s)] = {1000 - 100 * s, needles + s, s != winner};
    }
    r.stations[static_cast<std::size_t>(winner)].score = 5000;
    r.winnerStation = winner;
    return r;
}

std::string replaced(std::string text, std::string_view from, std::string_view to) {
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

bool parses(const std::string& text) {
    std::string err;
    const bool ok = Championship::parse(config::IniDocument::parse(text), &err).has_value();
    if (!ok) CHECK(!err.empty());
    return ok;
}

} // namespace

TEST_CASE(championship_heat_sizes_for_every_field) {
    for (int n = kMinEntrants; n <= kMaxEntrants; ++n) {
        const auto sizes = heatSizes(n);
        CHECK_EQ(static_cast<int>(sizes.size()), (n + 3) / 4);
        int sum = 0;
        for (int s : sizes) {
            CHECK(s >= 2 && s <= kMaxHeatSize);
            sum += s;
        }
        CHECK_EQ(sum, n);
        CHECK(*std::max_element(sizes.begin(), sizes.end()) - *std::min_element(sizes.begin(), sizes.end()) <= 1);
        CHECK_EQ(championshipRounds(n), n <= 4 ? 1 : 2);
    }
    CHECK(heatSizes(5) == (std::vector<int>{3, 2}));
    CHECK(heatSizes(13) == (std::vector<int>{4, 3, 3, 3}));
}

TEST_CASE(championship_modes) {
    for (ModeId m : gameplay::kEveryMode)
        CHECK_EQ(championshipModeAllowed(m), gameplay::isVoteMode(m) && m != ModeId::Teams && m != ModeId::Gauntlet && m != ModeId::Daily);
}

TEST_CASE(championship_every_field_plays_to_one_champion) {
    for (int n = kMinEntrants; n <= kMaxEntrants; ++n) {
        Championship c;
        REQUIRE(c.start(field(n), ModeId::Battle, std::nullopt, 0xC0FFEEu + static_cast<std::uint32_t>(n)));
        CHECK(c.active());
        // Round 1: everyone in exactly one heat.
        std::multiset<int> seen;
        for (const Heat& h : c.rounds().front().heats) seen.insert(h.entrants.begin(), h.entrants.end());
        CHECK_EQ(static_cast<int>(seen.size()), n);
        for (int i = 0; i < n; ++i) CHECK_EQ(static_cast<int>(seen.count(i)), 1);

        int heats = 0;
        std::set<std::uint32_t> seeds;
        while (const Heat* h = c.currentHeat()) {
            const int size = static_cast<int>(h->entrants.size());
            CHECK(size >= 2 && size <= kMaxHeatSize);
            CHECK(!c.heatLabel().empty());
            seeds.insert(c.heatSeed());
            CHECK(c.heatSeed() != 0u);
            const int winnerStation = heats % size;
            const int winner = h->entrants[static_cast<std::size_t>(winnerStation)];
            const auto roundBefore = static_cast<std::size_t>(c.roundIndex()), heatBefore = static_cast<std::size_t>(c.heatIndex());
            REQUIRE(c.recordHeat(result(size, winnerStation)));
            ++heats;
            CHECK_EQ(c.rounds()[roundBefore].heats[heatBefore].winner, winner);
        }
        CHECK(c.finished());
        CHECK(!c.active());
        CHECK(c.currentHeat() == nullptr);
        CHECK(!c.recordHeat(result(2, 0)));
        CHECK_EQ(static_cast<int>(c.rounds().size()), championshipRounds(n));
        CHECK_EQ(static_cast<int>(seeds.size()), heats); // every heat plays its own levels
        // Winners advance in heat order, and the final's winner is the champion.
        for (std::size_t r = 1; r < c.rounds().size(); ++r) {
            std::vector<int> winners, next;
            for (const Heat& h : c.rounds()[r - 1].heats) winners.push_back(h.winner);
            for (const Heat& h : c.rounds()[r].heats) next.insert(next.end(), h.entrants.begin(), h.entrants.end());
            CHECK(winners == next);
        }
        REQUIRE(c.champion().has_value());
        CHECK_EQ(c.rounds().back().heats.size(), std::size_t{1});
        CHECK_EQ(*c.champion(), c.rounds().back().heats.front().winner);
        int won = 0;
        for (const Entrant& e : c.entrants()) won += e.heatsWon;
        CHECK_EQ(won, heats);
        CHECK_EQ(c.entrants()[static_cast<std::size_t>(*c.champion())].heatsWon, championshipRounds(n));
    }
}

TEST_CASE(championship_draw_comes_from_the_seed) {
    Championship a, b, d;
    REQUIRE(a.start(field(16), ModeId::Chaos, std::nullopt, 42));
    REQUIRE(b.start(field(16), ModeId::Chaos, std::nullopt, 42));
    CHECK(a == b);
    CHECK_EQ(a.heatSeed(), b.heatSeed());
    bool differs = false;
    for (std::uint32_t seed = 43; seed < 48 && !differs; ++seed) {
        REQUIRE(d.start(field(16), ModeId::Chaos, std::nullopt, seed));
        differs = d.rounds() != a.rounds();
    }
    CHECK(differs);
}

TEST_CASE(championship_refuses_bad_starts) {
    Championship c;
    REQUIRE(c.start(field(6), ModeId::Battle, std::nullopt, 1));
    const Championship before = c;
    CHECK(!c.start(field(1), ModeId::Battle, std::nullopt, 1));
    CHECK(!c.start(field(17), ModeId::Battle, std::nullopt, 1));
    for (ModeId m : {ModeId::Teams, ModeId::Gauntlet, ModeId::Daily, ModeId::Infinite, ModeId::BossRush})
        CHECK(!c.start(field(6), m, std::nullopt, 1));
    auto unnamed = field(4);
    unnamed[2].name = " \t|;";
    CHECK(!c.start(unnamed, ModeId::Battle, std::nullopt, 1));
    MatchPreset p;
    p.mode = ModeId::Race;
    CHECK(!c.start(field(4), ModeId::Battle, p, 1)); // the preset's mode is the heat mode
    CHECK(c == before);
    CHECK(c.start(field(4), ModeId::Race, p, 1));
    REQUIRE(c.preset().has_value());
    CHECK(c.preset()->mode == ModeId::Race);
}

TEST_CASE(championship_labels) {
    Championship c;
    REQUIRE(c.start(field(16), ModeId::Battle, std::nullopt, 7));
    CHECK_EQ(c.heatLabel(), std::string("round 1  heat 1 of 4"));
    CHECK_EQ(c.roundLabel(0), std::string("round 1"));
    CHECK_EQ(c.roundLabel(1), std::string("final"));
    for (int i = 0; i < 4; ++i) REQUIRE(c.recordHeat(result(4, 0)));
    CHECK(c.finalHeat());
    CHECK_EQ(c.heatLabel(), std::string("final"));
    REQUIRE(c.start(field(3), ModeId::Battle, std::nullopt, 7));
    CHECK(c.finalHeat());
    CHECK_EQ(c.heatLabel(), std::string("final"));
    CHECK_EQ(c.totalRounds(), 1);
}

TEST_CASE(championship_heat_winner_and_stats) {
    Championship c;
    REQUIRE(c.start(field(4), ModeId::Battle, std::nullopt, 9));
    const std::vector<int> order = c.currentHeat()->entrants;
    HeatResult r;
    r.stations[0] = {300, 12, true};
    r.stations[1] = {900, 20, true};
    r.stations[2] = {900, 18, false};
    r.stations[3] = {100, 4, true};
    r.winnerStation = -1; // no match winner: the best score, then the lower station
    REQUIRE(c.recordHeat(r));
    REQUIRE(c.champion().has_value());
    CHECK_EQ(*c.champion(), order[1]);
    const Entrant& first = c.entrants()[static_cast<std::size_t>(order[1])];
    CHECK_EQ(first.needles, 20);
    CHECK_EQ(first.knockouts, 1);
    CHECK_EQ(first.bestHeatScore, std::int64_t{900});
    CHECK_EQ(first.heatsWon, 1);
    CHECK_EQ(c.entrants()[static_cast<std::size_t>(order[2])].knockouts, 0);
    CHECK_EQ(c.entrants()[static_cast<std::size_t>(order[3])].heatsWon, 0);
    // A winner station outside the heat falls back the same way.
    REQUIRE(c.start(field(2), ModeId::Battle, std::nullopt, 9));
    HeatResult r2;
    r2.stations[0] = {10, 1, false};
    r2.stations[1] = {20, 1, false};
    r2.winnerStation = 3;
    REQUIRE(c.recordHeat(r2));
    CHECK_EQ(*c.champion(), c.rounds()[0].heats[0].entrants[1]);
}

TEST_CASE(championship_survives_a_restart) {
    MatchPreset p;
    p.name = "quick";
    p.mode = ModeId::Blitz;
    p.tries = 2;
    Championship c;
    REQUIRE(c.start(field(13), ModeId::Blitz, p, 2024));
    const auto check = [](const Championship& x) {
        std::string err;
        const auto back = Championship::parse(config::IniDocument::parse(x.serialize()), &err);
        REQUIRE(back.has_value());
        CHECK(*back == x);
        CHECK_EQ(back->heatSeed(), x.heatSeed());
    };
    check(c);
    for (int i = 0; i < 3; ++i) REQUIRE(c.recordHeat(result(static_cast<int>(c.currentHeat()->entrants.size()), i % 2, 7 + i)));
    check(c);
    // Carrying on from the saved copy plays exactly like carrying on.
    auto copy = *Championship::parse(config::IniDocument::parse(c.serialize()));
    while (c.currentHeat()) {
        const auto r = result(static_cast<int>(c.currentHeat()->entrants.size()), 1);
        REQUIRE(c.recordHeat(r));
        REQUIRE(copy.recordHeat(r));
        check(c);
    }
    CHECK(c == copy);
    CHECK(c.finished());
}

TEST_CASE(championship_refuses_files_that_do_not_add_up) {
    Championship c;
    REQUIRE(c.start(field(6), ModeId::Battle, std::nullopt, 77));
    REQUIRE(c.recordHeat(result(3, 0)));
    const std::string good = c.serialize();
    REQUIRE(parses(good));
    const std::string firstWinner = std::to_string(c.rounds()[0].heats[0].winner + 1);
    const int outsider = c.rounds()[0].heats[1].entrants[0] + 1;
    CHECK(!parses(replaced(good, "winners = " + firstWinner, "winners = " + std::to_string(outsider))));
    CHECK(!parses(replaced(good, "winners = " + firstWinner, "winners = " + firstWinner + ", " + firstWinner)));
    CHECK(!parses(replaced(good, "mode = battle", "mode = teams")));
    CHECK(!parses(replaced(good, "mode = battle", "mode = nope")));
    CHECK(!parses(replaced(good, "seed = 77", "seed = 78")));       // a different draw than the bracket
    CHECK(!parses(replaced(good, "entrants = 6", "entrants = 7")));  // an entrant missing
    CHECK(!parses(replaced(good, "entrants = 6", "entrants = 17")));
    CHECK(!parses(replaced(good, "skill = hard", "skill = godlike")));
    CHECK(!parses(replaced(good, "human = 1", "human = 2")));
    CHECK(!parses(replaced(good, "name = P1", "name = P1|x")));
    CHECK(!parses(replaced(good, "heats_won = 1", "heats_won = 2")));
    CHECK(!parses(replaced(good, " > -", " > 1")));
    CHECK(!parses(good + "round_2 = 1 2 > -\n"));
    CHECK(!parses(replaced(good, "round_1 = ", "round_9 = ")));
    CHECK(!parses(""));
}
