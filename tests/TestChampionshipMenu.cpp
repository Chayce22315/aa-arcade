// 1.3: the world championship screen - the setup, who plays, initials, and the pages of a championship.

#include <algorithm>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/ChampionshipMenu.hpp"

using namespace spindle;
using namespace spindle::arcade;
using gameplay::ModeId;

namespace {

int count(const std::vector<ChampionshipMenuAction>& events, ChampionshipMenuEvent type) {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const ChampionshipMenuAction& a) { return a.type == type; }));
}

int rowOf(const ChampionshipMenu& m, std::string_view label) {
    const auto& items = m.menu().items();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].label == label) return static_cast<int>(i);
    return -1;
}

std::string valueOf(const ChampionshipMenu& m, std::string_view label) {
    const int i = rowOf(m, label);
    if (i < 0) return "<missing>";
    const auto& item = m.menu().items()[static_cast<std::size_t>(i)];
    return item.value ? item.value() : std::string();
}

void cursorTo(ChampionshipMenu& m, std::string_view label) {
    for (std::size_t i = 0; i < m.menu().items().size(); ++i) {
        if (m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label == label) return;
        m.move(1);
    }
    REQUIRE(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label == label);
}

std::string selectedLabel(const ChampionshipMenu& m) { return m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label; }

Championship drawn(int n) {
    std::vector<Entrant> es;
    for (int i = 0; i < n; ++i) {
        Entrant e;
        e.name = std::string(cpuEntrantName(static_cast<std::size_t>(i)));
        e.human = i == 0;
        es.push_back(e);
    }
    Championship c;
    c.start(es, ModeId::Battle, std::nullopt, 7);
    return c;
}

} // namespace

TEST_CASE(championship_menu_first_setup_is_you_and_seven_cpus) {
    ChampionshipMenu m;
    m.open({}, {}, true);
    CHECK(m.page() == ChampionshipPage::Setup);
    REQUIRE(m.entrants().size() == static_cast<std::size_t>(kDefaultEntrants));
    CHECK(m.entrants()[0].human);
    CHECK_EQ(m.entrants()[0].name, std::string("P1"));
    for (std::size_t i = 1; i < m.entrants().size(); ++i) CHECK(!m.entrants()[i].human);
    CHECK_EQ(valueOf(m, "who plays"), std::string("1 player, 7 cpus"));
    CHECK(championshipModeAllowed(m.heatMode()));
    CHECK(!m.preset().has_value());
}

TEST_CASE(championship_menu_entrants_stay_between_2_and_16) {
    ChampionshipMenu m;
    m.open({}, {}, true);
    cursorTo(m, "entrants");
    for (int i = 0; i < 30; ++i) m.adjust(1);
    CHECK_EQ(m.entrants().size(), static_cast<std::size_t>(kMaxEntrants));
    for (int i = 0; i < 30; ++i) m.adjust(-1);
    CHECK_EQ(m.entrants().size(), static_cast<std::size_t>(kMinEntrants));
    CHECK(m.entrants()[0].human); // the first entrant is kept
}

TEST_CASE(championship_menu_heat_modes_skip_teams_gauntlet_and_daily) {
    ChampionshipMenu m;
    m.open({}, {}, true);
    cursorTo(m, "heat mode");
    std::vector<ModeId> seen;
    for (int i = 0; i < 30; ++i) {
        m.adjust(1);
        seen.push_back(m.heatMode());
    }
    for (ModeId id : seen) CHECK(championshipModeAllowed(id));
    CHECK(std::find(seen.begin(), seen.end(), ModeId::Teams) == seen.end());
    CHECK(std::find(seen.begin(), seen.end(), ModeId::Gauntlet) == seen.end());
    CHECK(std::find(seen.begin(), seen.end(), ModeId::Daily) == seen.end());
}

TEST_CASE(championship_menu_a_preset_sets_the_mode) {
    Presets ps;
    MatchPreset blitz;
    blitz.name = "fast";
    blitz.mode = ModeId::Blitz;
    ps.add(blitz);
    MatchPreset teams; // teams cannot be a heat: not offered
    teams.name = "pairs";
    teams.mode = ModeId::Teams;
    ps.add(teams);
    ChampionshipMenu m;
    m.open({}, ps, true);
    cursorTo(m, "rules");
    CHECK_EQ(valueOf(m, "rules"), std::string("the cabinet's"));
    m.adjust(1);
    REQUIRE(m.preset().has_value());
    CHECK_EQ(m.preset()->name, std::string("fast"));
    CHECK(m.heatMode() == ModeId::Blitz);
    CHECK(!m.menu().items()[static_cast<std::size_t>(rowOf(m, "heat mode"))].enabled);
    CHECK_EQ(selectedLabel(m), std::string("rules")); // the cursor stays put as the rows change
    m.adjust(1); // wraps past the end: no preset (teams is not on offer)
    CHECK(!m.preset().has_value());
    CHECK(m.menu().items()[static_cast<std::size_t>(rowOf(m, "heat mode"))].enabled);
}

TEST_CASE(championship_menu_kinds_cycle_and_names_follow) {
    ChampionshipMenu m;
    m.open({}, {}, true);
    m.tap(rowOf(m, "who plays"), RowTap::Label);
    REQUIRE(m.page() == ChampionshipPage::Entrants);
    // Entrant 2 (a CPU): right steps it to hard, then expert, then a player named P2.
    cursorTo(m, m.menu().items()[1].label);
    m.adjust(1);
    CHECK(m.entrants()[1].skill == config::Difficulty::Hard);
    m.adjust(1);
    CHECK(m.entrants()[1].skill == config::Difficulty::Expert);
    m.adjust(1);
    CHECK(m.entrants()[1].human);
    CHECK_EQ(m.entrants()[1].name, std::string("P2"));
    CHECK_EQ(m.menu().selected(), 1);
    m.adjust(-1); // back to a CPU: its CPU name again
    CHECK(!m.entrants()[1].human);
    CHECK_EQ(m.entrants()[1].name, std::string(cpuEntrantName(1)));
    m.back();
    CHECK(m.page() == ChampionshipPage::Setup);
    CHECK_EQ(selectedLabel(m), std::string("who plays"));
}

TEST_CASE(championship_menu_initials_are_three_letters) {
    ChampionshipMenu m;
    m.open({}, {}, true);
    m.tap(rowOf(m, "who plays"), RowTap::Label);
    m.tap(0, RowTap::Label); // P1's name
    REQUIRE(m.page() == ChampionshipPage::Name);
    CHECK_EQ(m.naming(), 0u);
    CHECK_EQ(valueOf(m, "letter 1"), std::string("P"));
    // letter 1: P -> R; letter 2: 1 -> 3; letter 3: space -> A.
    m.adjust(1);
    m.adjust(1);
    m.select(); // on to letter 2
    CHECK_EQ(selectedLabel(m), std::string("letter 2"));
    m.adjust(1);
    m.adjust(1);
    m.select();
    m.adjust(1);
    cursorTo(m, "done");
    m.select();
    CHECK(m.page() == ChampionshipPage::Entrants);
    CHECK_EQ(m.entrants()[0].name, std::string("R3A"));
    CHECK(m.entrants()[0].human);
}

TEST_CASE(championship_menu_start_needs_free_play) {
    ChampionshipMenu m;
    m.open({}, {}, false);
    CHECK(!m.menu().items()[static_cast<std::size_t>(rowOf(m, "draw the heats"))].enabled);
    CHECK_EQ(valueOf(m, "draw the heats"), std::string("free play only"));
    m.setCanPlay(true);
    m.tap(rowOf(m, "draw the heats"), RowTap::Label);
    CHECK_EQ(count(m.takeEvents(), ChampionshipMenuEvent::Start), 1);
}

TEST_CASE(championship_menu_pages_follow_the_championship) {
    ChampionshipMenu m;
    const Championship c = drawn(6);
    REQUIRE(c.active());
    m.open(c, {}, true);
    CHECK(m.page() == ChampionshipPage::Next);
    CHECK_EQ(selectedLabel(m), std::string("play the heat"));
    m.select();
    CHECK_EQ(count(m.takeEvents(), ChampionshipMenuEvent::Play), 1);
    m.tap(rowOf(m, "bracket"), RowTap::Label);
    CHECK(m.page() == ChampionshipPage::Bracket);
    m.back();
    CHECK(m.page() == ChampionshipPage::Next);
    CHECK_EQ(selectedLabel(m), std::string("bracket"));
    // Abandoning asks twice.
    cursorTo(m, "abandon the championship");
    m.select();
    CHECK_EQ(count(m.takeEvents(), ChampionshipMenuEvent::Abandon), 0);
    CHECK_EQ(valueOf(m, "abandon the championship"), std::string("press again"));
    m.select();
    CHECK_EQ(count(m.takeEvents(), ChampionshipMenuEvent::Abandon), 1);
    // A played-out championship opens on its champion.
    Championship done = drawn(2);
    HeatResult r;
    r.winnerStation = 1;
    REQUIRE(done.recordHeat(r));
    REQUIRE(done.finished());
    m.show(done, "the final is over");
    CHECK(m.page() == ChampionshipPage::Winner);
    CHECK_EQ(m.message(), std::string("the final is over"));
    m.tap(rowOf(m, "new championship"), RowTap::Label);
    CHECK_EQ(count(m.takeEvents(), ChampionshipMenuEvent::Abandon), 1);
    m.show({});
    CHECK(m.page() == ChampionshipPage::Setup);
}
