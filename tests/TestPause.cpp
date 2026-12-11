// The pause menu and the practice setup screen (models), and when the arcade lets a match pause.

#include <algorithm>
#include <vector>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/PauseMenu.hpp"
#include "arcade/PracticeMenu.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelScript.hpp"

using namespace spindle;
using arcade::ArcadeInput;
using arcade::ArcadeMachine;
using arcade::ArcadeState;
using arcade::PauseContext;
using arcade::PauseEventType;
using arcade::PauseMenu;
using arcade::PausePage;
using arcade::RowTap;

namespace {

constexpr int kSecond = gameplay::geom::kTickRate;

std::vector<std::string> labels(const PauseMenu& m) {
    std::vector<std::string> out;
    for (const auto& i : m.menu().items()) out.push_back(i.label);
    return out;
}

bool has(const std::vector<arcade::PauseEvent>& ev, PauseEventType t) {
    return std::any_of(ev.begin(), ev.end(), [t](const arcade::PauseEvent& e) { return e.type == t; });
}

int row(const PauseMenu& m, const std::string& label) {
    const auto& items = m.menu().items();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].label == label) return static_cast<int>(i);
    return -1;
}

// Joins `stations` (free play or credits permitting), votes battle and waits for the match.
void startGame(ArcadeMachine& m, std::initializer_list<int> stations) {
    for (int s : stations) {
        ArcadeInput in;
        in.stations[static_cast<std::size_t>(s)].startPressed = true;
        m.tick(in);
    }
    for (int s : stations) {
        ArcadeInput in;
        in.stations[static_cast<std::size_t>(s)].firePresses = 1; // vote for the card under the cursor
        m.tick(in);
    }
    for (int i = 0; i < 30 * kSecond && m.state() == ArcadeState::Vote; ++i) m.tick({});
}

config::Settings gameSettings(bool freePlay) {
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 99;
    s.arcade.freePlay = freePlay;
    s.arcade.voteSeconds = 5;
    s.bots.singleplayerBots = 0;
    s.bots.multiplayerBots = 0;
    return s;
}

} // namespace

TEST_CASE(pause_menu_rows_follow_what_is_paused) {
    PauseMenu m;
    config::Settings s = config::Settings::defaults();
    m.open({}, s); // a coin game
    CHECK(m.isOpen());
    CHECK(m.page() == PausePage::Main);
    CHECK((labels(m) == std::vector<std::string>{"resume", "options", "how to play", "quit to title"}));
    PauseContext free;
    free.canRestart = true;
    m.open(free, s);
    CHECK((labels(m) == std::vector<std::string>{"resume", "restart", "options", "how to play", "quit to title"}));
    PauseContext test = free;
    test.testPlay = true;
    m.open(test, s);
    CHECK_EQ(m.heading(), std::string("test play"));
    CHECK(labels(m).back() == "back to the editor");
    PauseContext practice = free;
    practice.practice = true;
    m.open(practice, s);
    CHECK((labels(m) == std::vector<std::string>{"resume", "restart round", "previous round", "next round", "aim guide", "slow motion", "options",
                                                "how to play", "end practice"}));
    PauseContext live;
    live.live = true;
    live.canRestart = true;
    m.open(live, s);
    CHECK((labels(m) == std::vector<std::string>{"back to the game", "options", "how to play", "leave room"}));
}

TEST_CASE(pause_menu_back_and_resume) {
    PauseMenu m;
    m.open({}, config::Settings::defaults());
    m.back(); // from the main page: resume
    CHECK(has(m.takeEvents(), PauseEventType::Resume));
    m.select(); // "resume" is selected first
    CHECK(has(m.takeEvents(), PauseEventType::Resume));
    m.move(1);
    m.select(); // options
    CHECK(m.page() == PausePage::Options);
    m.back();
    CHECK(m.page() == PausePage::Main);
    CHECK(!has(m.takeEvents(), PauseEventType::Resume));
    m.move(-1); // wraps to "quit to title"
    CHECK_EQ(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label, std::string("quit to title"));
}

TEST_CASE(pause_menu_confirms_before_throwing_a_game_away) {
    PauseMenu m;
    PauseContext free;
    free.canRestart = true;
    m.open(free, config::Settings::defaults());
    m.tap(row(m, "quit to title"), RowTap::Label);
    CHECK(m.page() == PausePage::ConfirmQuit);
    CHECK(!m.question().empty());
    CHECK_EQ(m.menu().selected(), 1); // starts on "no"
    m.select();
    CHECK(m.page() == PausePage::Main);
    CHECK(!has(m.takeEvents(), PauseEventType::Quit));
    m.tap(row(m, "restart"), RowTap::Label);
    CHECK(m.page() == PausePage::ConfirmRestart);
    m.tap(0, RowTap::Label); // one tap on "yes" runs it
    CHECK(has(m.takeEvents(), PauseEventType::Restart));
    // Test play and practice restart at once.
    PauseContext practice = free;
    practice.practice = true;
    m.open(practice, config::Settings::defaults());
    m.tap(row(m, "restart round"), RowTap::ValueRight);
    CHECK(has(m.takeEvents(), PauseEventType::Restart));
    m.tap(row(m, "end practice"), RowTap::Label);
    CHECK(has(m.takeEvents(), PauseEventType::Quit));
}

TEST_CASE(pause_menu_options_edit_a_copy_and_preview) {
    PauseMenu m;
    config::Settings s = config::Settings::defaults();
    s.audio.masterVolume = 50;
    m.open({}, s);
    m.tap(row(m, "options"), RowTap::Label);
    REQUIRE(m.page() == PausePage::Options);
    const int vol = row(m, "volume");
    m.tap(vol, RowTap::ValueRight);
    CHECK_EQ(m.settings().audio.masterVolume, 60);
    m.tap(vol, RowTap::ValueLeft);
    m.tap(vol, RowTap::ValueLeft);
    CHECK_EQ(m.settings().audio.masterVolume, 40);
    CHECK_EQ(s.audio.masterVolume, 50); // the original is untouched
    CHECK(has(m.takeEvents(), PauseEventType::PreviewVolumes));
    m.tap(row(m, "gamepad rumble"), RowTap::Label);
    CHECK(m.settings().feedback.gamepadRumble != s.feedback.gamepadRumble);
    CHECK(has(m.takeEvents(), PauseEventType::PreviewFeedback));
    m.tap(row(m, "reduce flashes"), RowTap::ValueRight);
    CHECK(m.settings().accessibility.reduceFlashes != s.accessibility.reduceFlashes);
    CHECK(row(m, "vibration") < 0); // not a phone
    PauseContext phone;
    phone.touch = true;
    m.open(phone, s);
    m.tap(row(m, "options"), RowTap::Label);
    const int vib = row(m, "vibration");
    REQUIRE(vib >= 0);
    CHECK(!m.menu().items()[static_cast<std::size_t>(vib)].enabled); // this phone does not vibrate
    // The theme row steps through the themes on offer, and only those.
    CHECK(row(m, "theme") < 0); // none on offer: no row
    PauseContext themed;
    themed.themes = {render::ThemeId::Classic, render::ThemeId::Paper, render::ThemeId::Spindle};
    m.open(themed, s);
    m.tap(row(m, "options"), RowTap::Label);
    const int theme = row(m, "theme");
    REQUIRE(theme >= 0);
    CHECK(m.shownTheme() == render::ThemeId::Classic);
    m.tap(theme, RowTap::ValueRight);
    CHECK(m.settings().appearance.theme == render::ThemeId::Paper);
    CHECK(has(m.takeEvents(), PauseEventType::PreviewTheme));
    m.tap(theme, RowTap::ValueRight);
    m.tap(theme, RowTap::ValueRight);
    CHECK(m.settings().appearance.theme == render::ThemeId::Classic); // wrapped
    m.tap(theme, RowTap::ValueLeft);
    CHECK(m.settings().appearance.theme == render::ThemeId::Spindle);
    CHECK(s.appearance.theme == render::ThemeId::Classic); // the original is untouched
    // A theme that is not on offer (locked) shows and steps from classic.
    s.appearance.theme = render::ThemeId::Phosphor;
    m.open(themed, s);
    m.tap(row(m, "options"), RowTap::Label);
    CHECK(m.shownTheme() == render::ThemeId::Classic);
    m.tap(row(m, "theme"), RowTap::ValueRight);
    CHECK(m.settings().appearance.theme == render::ThemeId::Paper);
    s.appearance.theme = render::ThemeId::Classic;
    // Left / right do nothing on an action row.
    m.open({}, s);
    m.adjust(1);
    CHECK(m.page() == PausePage::Main);
    CHECK(!has(m.takeEvents(), PauseEventType::Resume));
}

TEST_CASE(pause_menu_practice_toggles) {
    PauseMenu m;
    PauseContext practice;
    practice.practice = true;
    practice.canRestart = true;
    practice.aimGuide = true;
    m.open(practice, config::Settings::defaults());
    m.tap(row(m, "aim guide"), RowTap::Label);
    CHECK(!m.aimGuide());
    m.tap(row(m, "slow motion"), RowTap::ValueRight);
    CHECK(m.slowMotion());
    const auto ev = m.takeEvents();
    CHECK(std::count_if(ev.begin(), ev.end(), [](const arcade::PauseEvent& e) { return e.type == PauseEventType::PracticeOptions; }) == 2);
    m.tap(row(m, "next round"), RowTap::Label);
    m.tap(row(m, "previous round"), RowTap::Label);
    const auto rounds = m.takeEvents();
    CHECK(has(rounds, PauseEventType::NextRound));
    CHECK(has(rounds, PauseEventType::PreviousRound));
    CHECK(!PauseMenu::howToLines().empty());
}

TEST_CASE(practice_menu_edits_the_setup) {
    arcade::PracticeMenu m;
    arcade::PracticeSetup s;
    m.open(s, {{"starter", 12}, {"empty", 0}});
    CHECK_EQ(m.packs().size(), std::size_t{1}); // an empty pack cannot be practised
    CHECK_EQ(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label, std::string("start"));
    CHECK(!m.menu().items()[1].enabled); // the pack row waits for the pack source
    m.tap(2, RowTap::ValueRight); // round
    m.tap(2, RowTap::ValueRight);
    CHECK_EQ(m.setup().round, 3);
    m.tap(0, RowTap::ValueRight); // practise: boss rounds
    CHECK(m.setup().source == arcade::PracticeSource::Boss);
    CHECK_EQ(m.setup().round, 10);
    m.tap(0, RowTap::ValueRight); // a level pack
    CHECK(m.setup().source == arcade::PracticeSource::Pack);
    CHECK_EQ(m.setup().pack, std::string("starter"));
    CHECK(m.menu().items()[1].enabled);
    CHECK_EQ(m.stages(), 12);
    m.tap(4, RowTap::ValueLeft); // speed
    CHECK_EQ(m.setup().speedPercent, 100 - arcade::kPracticeSpeedStep);
    m.tap(5, RowTap::ValueLeft); // rings: as in the game -> none
    CHECK_EQ(m.setup().rings, -1);
    m.tap(5, RowTap::ValueLeft); // wraps to the last kind
    CHECK_EQ(m.setup().rings, static_cast<int>(gameplay::kAllPowerups.size()));
    m.tap(8, RowTap::Label);
    auto ev = m.takeEvents();
    CHECK(std::any_of(ev.begin(), ev.end(), [](const auto& e) { return e.type == arcade::PracticeMenuEvent::Start; }));
    m.back();
    ev = m.takeEvents();
    CHECK(std::any_of(ev.begin(), ev.end(), [](const auto& e) { return e.type == arcade::PracticeMenuEvent::Close; }));
    // No packs at all: the pack source is skipped.
    arcade::PracticeMenu none;
    arcade::PracticeSetup boss;
    boss.source = arcade::PracticeSource::Boss;
    none.open(boss, {});
    none.tap(0, RowTap::ValueRight);
    CHECK(none.setup().source == arcade::PracticeSource::Round);
}

TEST_CASE(menu_row_hits_find_the_row_and_the_part_tapped) {
    // Two rows: an action row with no value, then a value row whose value column starts at x 200.
    const arcade::MenuHits hits{{0.0f, 0.0f, 400.0f, 50.0f, 400.0f, 0}, {0.0f, 50.0f, 400.0f, 100.0f, 200.0f, 1}};
    CHECK(!arcade::hitRow(hits, 10.0f, 120.0f));  // below every row
    CHECK(!arcade::hitRow(hits, 410.0f, 20.0f));  // right of the card
    CHECK(!arcade::hitRow({}, 10.0f, 10.0f));
    auto a = arcade::hitRow(hits, 390.0f, 25.0f);
    REQUIRE(a.has_value());
    CHECK_EQ(a->first, 0);
    CHECK(a->second == RowTap::Label); // no value column: the whole row is the label
    auto b = arcade::hitRow(hits, 100.0f, 75.0f);
    REQUIRE(b.has_value());
    CHECK_EQ(b->first, 1);
    CHECK(b->second == RowTap::Label);
    CHECK(arcade::hitRow(hits, 250.0f, 75.0f)->second == RowTap::ValueLeft);  // left half of 200..400
    CHECK(arcade::hitRow(hits, 350.0f, 75.0f)->second == RowTap::ValueRight);
}

TEST_CASE(arcade_pause_is_for_solo_or_free_play) {
    gameplay::LevelScript levels;
    // A coin game with one player: pause, but no free restart.
    {
        config::Settings s = gameSettings(false);
        ArcadeMachine m(s, levels, nullptr, {}, 3);
        ArcadeInput coin;
        coin.coins = 2;
        m.tick(coin);
        startGame(m, {0});
        REQUIRE(m.state() == ArcadeState::Playing);
        CHECK_EQ(m.lineup().humans, 1);
        CHECK(m.pauseAllowed());
        CHECK(!m.canRestart());
        CHECK(!m.restartMatch());
        // Start at the playing station pauses.
        ArcadeInput start;
        start.stations[0].startPressed = true;
        m.tick(start);
        CHECK(m.suspended());
        const auto frozen = m.match()->tickCount();
        for (int i = 0; i < kSecond; ++i) m.tick({});
        CHECK_EQ(m.match()->tickCount(), frozen);
        m.quitMatch();
        CHECK(m.state() == ArcadeState::Attract);
        for (const auto& e : m.takeEvents()) CHECK(e.type != arcade::ArcadeEventType::MatchEnded);
    }
    // Two players on coins: nobody may stop the game for the other.
    {
        config::Settings s = gameSettings(false);
        ArcadeMachine m(s, levels, nullptr, {}, 4);
        ArcadeInput coin;
        coin.coins = 4;
        m.tick(coin);
        startGame(m, {0, 1});
        REQUIRE(m.state() == ArcadeState::Playing);
        REQUIRE(m.lineup().humans == 2);
        CHECK(!m.pauseAllowed());
        CHECK(!m.requestPause());
        ArcadeInput start;
        start.stations[1].startPressed = true;
        m.tick(start);
        CHECK(!m.suspended());
        m.suspend(); // the app going to the background still pauses
        CHECK(m.suspended());
    }
    // Two players on free play: pause and restart.
    {
        config::Settings s = gameSettings(true);
        ArcadeMachine m(s, levels, nullptr, {}, 5);
        startGame(m, {0, 2});
        REQUIRE(m.state() == ArcadeState::Playing);
        REQUIRE(m.lineup().humans == 2);
        CHECK(m.pauseAllowed());
        REQUIRE(m.requestPause());
        CHECK(!m.requestPause()); // already paused
        CHECK(m.canRestart());
        REQUIRE(m.restartMatch());
        CHECK(!m.suspended());
        CHECK(m.state() == ArcadeState::Playing);
        CHECK_EQ(m.match()->round(), s.gameplay.startRound);
    }
}

TEST_CASE(arcade_resume_counts_three_two_one) {
    gameplay::LevelScript levels;
    ArcadeMachine m(gameSettings(true), levels, nullptr, {}, 6);
    startGame(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    for (int i = 0; i < 3 * kSecond && m.match()->phase() != gameplay::MatchPhase::Playing; ++i) m.tick({});
    REQUIRE(m.match()->phase() == gameplay::MatchPhase::Playing);
    REQUIRE(m.requestPause());
    m.takeEvents();
    m.resume();
    CHECK(m.resuming());
    std::vector<audio::SoundId> heard;
    std::vector<int> counts;
    const auto frozen = m.match()->tickCount();
    for (int i = 0; i < 3 * kSecond && m.resuming(); ++i) {
        if (counts.empty() || counts.back() != m.resumeCount()) counts.push_back(m.resumeCount());
        CHECK_EQ(m.match()->tickCount(), frozen);
        m.tick({});
        for (const auto& e : m.takeEvents())
            if (e.type == arcade::ArcadeEventType::Sound) heard.push_back(e.sound);
    }
    CHECK(!m.resuming());
    CHECK((counts == std::vector<int>{3, 2, 1}));
    CHECK(std::find(heard.begin(), heard.end(), audio::SoundId::Count2) != heard.end());
    CHECK(std::find(heard.begin(), heard.end(), audio::SoundId::Count1) != heard.end());
    CHECK(std::find(heard.begin(), heard.end(), audio::SoundId::CountGo) != heard.end());
    m.tick({});
    CHECK(m.match()->tickCount() > frozen);
    // The app going to the background mid-count pauses again.
    REQUIRE(m.requestPause());
    m.resume();
    m.suspend();
    CHECK(m.suspended());
    CHECK(!m.resuming());
}

TEST_CASE(arcade_test_play_pauses_restarts_and_quits_to_the_editor) {
    gameplay::LevelScript levels;
    ArcadeMachine m(gameSettings(false), levels, nullptr, {}, 7);
    m.tick({});
    gameplay::LevelDef level;
    level.launchCount = 5;
    level.rotation.initialSpeed = 1.0;
    level.rotation.segments = {{1.0, 0.0, 30.0}};
    REQUIRE(m.startTestPlay(level));
    CHECK(m.soloSession() == arcade::SoloSession::TestPlay);
    CHECK(m.pauseAllowed());
    CHECK(m.canRestart()); // no coins involved
    for (int i = 0; i < 3 * kSecond; ++i) m.tick({});
    REQUIRE(m.requestPause());
    REQUIRE(m.restartMatch());
    CHECK(m.testPlaying());
    CHECK_EQ(m.match()->tickCount(), std::uint64_t{0});
    REQUIRE(m.requestPause());
    m.quitMatch();
    CHECK(m.state() == ArcadeState::Attract);
    const auto r = m.takeTestPlayResult();
    REQUIRE(r.has_value());
    CHECK(r->aborted);
}
