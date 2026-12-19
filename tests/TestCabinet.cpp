// 1.3: the cabinet's [Cabinet] and [Effects] settings (attract loop, demo, title, idle, effect unlocks).

#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/Cabinet.hpp"
#include "arcade/CabinetEffects.hpp"
#include "config/IniDocument.hpp"
#include "config/Settings.hpp"

using namespace spindle;
using namespace spindle::arcade;
using config::IniDocument;
using config::Settings;

namespace {

using AP = AttractPage;

bool always(AttractPage, bool) { return true; }

MedalCounts medals(int bronze, int silver, int gold, int platinum) {
    MedalCounts m;
    m.atLeast[static_cast<std::size_t>(Tier::None)] = bronze;
    m.atLeast[static_cast<std::size_t>(Tier::Bronze)] = bronze;
    m.atLeast[static_cast<std::size_t>(Tier::Silver)] = silver;
    m.atLeast[static_cast<std::size_t>(Tier::Gold)] = gold;
    m.atLeast[static_cast<std::size_t>(Tier::Platinum)] = platinum;
    return m;
}

} // namespace

// ---------------------------------------------------------------- [Cabinet]

TEST_CASE(cabinet_defaults_reproduce_the_old_attract_loop) {
    const Settings::Cabinet c = Settings::defaults().cabinet;
    CHECK_EQ(attractSeconds(c, AP::Title), ArcadeMachine::kTitleTime);
    CHECK_EQ(attractSeconds(c, AP::HowTo), ArcadeMachine::kHowToTime);
    CHECK_EQ(attractSeconds(c, AP::WhatsNew), ArcadeMachine::kWhatsNewTime);
    CHECK_EQ(attractSeconds(c, AP::Demo), ArcadeMachine::kDemoMaxTime);
    CHECK_EQ(attractSeconds(c, AP::Replay), ArcadeMachine::kReplayMaxTime);
    CHECK_EQ(attractSeconds(c, AP::HighScores), ArcadeMachine::kHighScoresTime);
    CHECK_EQ(attractSeconds(c, AP::Stats), ArcadeMachine::kStatsTime);
    CHECK_EQ(attractSeconds(c, AP::Holidays), ArcadeMachine::kHolidaysTime);
    CHECK_EQ(attractSeconds(c, AP::Archive), ArcadeMachine::kArchiveTime);
    CHECK_EQ(static_cast<double>(c.idleSeconds), ArcadeMachine::kInsertCoinIdle);
    // 1.2's order: title, the christmas card, what's new, how to play, the demo, then a record game,
    // the high scores and the stats; 1.3 adds a card from the archives after the stats.
    const std::vector<AttractPage> order{AP::Title,  AP::Holidays,   AP::WhatsNew, AP::HowTo,  AP::Demo,
                                         AP::Replay, AP::HighScores, AP::Stats,    AP::Archive};
    CHECK(attractOrder(c.attractPages) == order);
    CHECK(c.demoMode == "any");
    CHECK_EQ(c.demoCpus, 4);
    CHECK(c.logo == config::LogoStyle::Needles);
    CHECK(c.clock == config::ClockStyle::Off);
    CHECK(c.prompt == config::PromptStyle::Blink);
    CHECK_EQ(c.dimMinutes, 0);
    CHECK(c.tagline.empty());
}

TEST_CASE(cabinet_settings_round_trip_and_reject_unknown_values) {
    Settings s = Settings::defaults();
    s.cabinet.attractPages = "demo, title";
    s.cabinet.titleSeconds = 12;
    s.cabinet.demoMode = "teams";
    s.cabinet.demoCpus = 2;
    s.cabinet.logo = config::LogoStyle::Wave;
    s.cabinet.tagline = "free play friday";
    s.cabinet.clock = config::ClockStyle::H12;
    s.cabinet.prompt = config::PromptStyle::Pulse;
    s.cabinet.idleSeconds = 45;
    s.cabinet.dimMinutes = 10;
    s.effects.score = config::ScoreAnimation::SlotRoll;
    s.effects.victory = config::VictoryStyle::Confetti;
    s.effects.elimination = config::EliminationStyle::Implode;
    s.effects.transitions = config::MenuTransition::Wipe;
    IniDocument doc = IniDocument::parse(config::defaultSettingsText());
    config::storeSettings(s, doc);
    const auto back = config::loadSettings(IniDocument::parse(doc.serialize()));
    CHECK_EQ(back.invalidCount(), std::size_t{0});
    CHECK(back.settings.cabinet == s.cabinet);
    CHECK(back.settings.effects == s.effects);

    const auto bad = config::loadSettings(IniDocument::parse("[Cabinet]\nattract_pages = title, bogus\ndemo_mode = chess\ndemo_cpus = 9\n"
                                                             "logo = sparkly\nclock = 25h\nstart_prompt = strobe\nidle_seconds = 2\n"
                                                             "[Effects]\nscore = rainbow\nvictory = parade\nelimination = melt\ntransitions = spin\n"));
    CHECK(bad.settings.cabinet == Settings::defaults().cabinet);
    CHECK(bad.settings.effects == Settings::defaults().effects);
    CHECK_EQ(bad.invalidCount(), std::size_t{11});
    // A repeated page and an empty list are refused too.
    CHECK(config::loadSettings(IniDocument::parse("[Cabinet]\nattract_pages = title, title\n")).invalidCount() == 1);
    CHECK(config::loadSettings(IniDocument::parse("[Cabinet]\nattract_pages = \n")).invalidCount() == 1);
    // Names are forgiving about case and spacing, and come back normalised.
    const auto loose = config::loadSettings(IniDocument::parse("[Cabinet]\nattract_pages =  High_Scores ,DEMO\ndemo_mode = Teams\n"));
    CHECK(loose.settings.cabinet.attractPages == "high_scores, demo");
    CHECK(loose.settings.cabinet.demoMode == "teams");
}

TEST_CASE(cabinet_next_attract_page_skips_what_is_not_ready) {
    const std::vector<AttractPage> order{AP::Title, AP::HighScores, AP::Demo, AP::Stats};
    CHECK(nextAttractPage(order, std::nullopt, always) == AP::Title);
    CHECK(nextAttractPage(order, AP::Title, always) == AP::HighScores);
    CHECK(nextAttractPage(order, AP::Stats, always) == AP::Title);
    // A page not in the order starts the loop from the top.
    CHECK(nextAttractPage(order, AP::Replay, always) == AP::Title);
    // Pages that are not available are passed over.
    const auto noScores = [](AttractPage p, bool) { return p != AP::HighScores; };
    CHECK(nextAttractPage(order, AP::Title, noScores) == AP::Demo);
    // Wrapping is reported once the search passes the end of the loop.
    std::vector<std::pair<AttractPage, bool>> asked;
    const auto record = [&asked](AttractPage p, bool wrapped) {
        asked.emplace_back(p, wrapped);
        return p == AP::Demo;
    };
    CHECK(nextAttractPage(order, AP::Stats, record) == AP::Demo);
    CHECK(asked.size() == 3);
    CHECK(asked[0].first == AP::Title && asked[0].second);
    CHECK(asked[2].first == AP::Demo && asked[2].second);
    // Nothing available: the title.
    CHECK(nextAttractPage(order, AP::Demo, [](AttractPage, bool) { return false; }) == AP::Title);
}

TEST_CASE(cabinet_attract_rows_toggle_and_move) {
    const std::string setting = "title, demo, stats";
    const auto rows = attractRows(setting);
    CHECK_EQ(rows.size(), kAttractPageCount);
    CHECK(rows[0] == (AttractRow{AP::Title, true, 1}));
    CHECK(rows[1] == (AttractRow{AP::Demo, true, 2}));
    CHECK(rows[2] == (AttractRow{AP::Stats, true, 3}));
    CHECK(!rows[3].shown && rows[3].position == 0);

    CHECK(toggleAttractPage(setting, AP::Demo) == "title, stats");
    CHECK(toggleAttractPage(setting, AP::HighScores) == "title, demo, stats, high_scores");
    CHECK(toggleAttractPage("title", AP::Title) == "title"); // the loop keeps one page
    CHECK(moveAttractPage(setting, AP::Stats, -1) == "title, stats, demo");
    CHECK(moveAttractPage(setting, AP::Title, -1) == setting); // already first
    CHECK(moveAttractPage(setting, AP::Stats, 1) == setting);  // already last
    CHECK(moveAttractPage(setting, AP::Replay, -1) == setting); // hidden pages do not move
    // Names and keys agree.
    for (std::size_t i = 0; i < kAttractPageCount; ++i) {
        const auto p = static_cast<AttractPage>(i);
        CHECK(attractPageFromKey(attractPageKey(p)) == p);
        CHECK(!attractPageName(p).empty());
    }
    CHECK(!attractPageFromKey("bogus"));
}

TEST_CASE(cabinet_demo_mode_and_cpus) {
    CHECK(!demoModeSetting("any"));
    CHECK(demoModeSetting("teams") == gameplay::ModeId::Teams);
    CHECK(!demoModeSetting("bogus"));
    CHECK_EQ(demoCpuCount(4, gameplay::ModeId::Battle), 4);
    CHECK_EQ(demoCpuCount(2, gameplay::ModeId::Battle), 2);
    CHECK_EQ(demoCpuCount(1, gameplay::ModeId::Battle), kMinDemoCpus);
    CHECK_EQ(demoCpuCount(2, gameplay::ModeId::Teams), 4); // teams needs every seat
    CHECK_EQ(demoCpuCount(9, gameplay::ModeId::Battle), 4);
}

TEST_CASE(cabinet_title_tagline_clock_and_prompt) {
    CHECK(titleTagline("", "built in") == "built in");
    CHECK(titleTagline("-", "built in").empty());
    CHECK(titleTagline("ours", "built in") == "ours");

    CHECK(formatClock(21, 7, config::ClockStyle::H24) == "21:07");
    CHECK(formatClock(21, 7, config::ClockStyle::H12) == "9:07 pm");
    CHECK(formatClock(0, 5, config::ClockStyle::H12) == "12:05 am");
    CHECK(formatClock(12, 0, config::ClockStyle::H12) == "12:00 pm");
    CHECK(formatClock(9, 30, config::ClockStyle::Off).empty());
    CHECK(formatClock(24, 0, config::ClockStyle::H24).empty());

    // Blink is exactly 1.2's blink: on for 62% of each second.
    for (double t = 0.0; t < 3.0; t += 0.01) {
        const bool old = std::fmod(t, 1.0) < 0.62;
        CHECK_EQ(promptAlpha(config::PromptStyle::Blink, t), old ? 1.0f : 0.0f);
    }
    CHECK_EQ(promptAlpha(config::PromptStyle::Steady, 0.9), 1.0f);
    CHECK_EQ(promptAlpha(config::PromptStyle::Fast, 0.3), 0.0f);
    CHECK_EQ(promptAlpha(config::PromptStyle::Fast, 0.1), 1.0f);
    CHECK_NEAR(promptAlpha(config::PromptStyle::Pulse, 0.0), 1.0f, 1e-5);
    CHECK_NEAR(promptAlpha(config::PromptStyle::Pulse, kPulsePeriod * 0.5), kPulseLow, 1e-5);
}

TEST_CASE(cabinet_dimming) {
    CHECK_EQ(dimAmount(1e6, 0), 0.0f); // never
    CHECK_EQ(dimAmount(59.0, 1), 0.0f);
    CHECK_NEAR(dimAmount(60.0 + kDimFadeSeconds * 0.5, 1), kDimAlpha * 0.5f, 1e-5);
    CHECK_EQ(dimAmount(600.0, 1), kDimAlpha);
}

// ---------------------------------------------------------------- [Effects]

TEST_CASE(effects_unlock_tiers_are_the_named_table) {
    using enum EffectKind;
    for (EffectKind k : {Score, Victory, Elimination, Transition}) CHECK(effectUnlock(k, 0) == (EffectUnlock{Tier::None, 0}));
    CHECK(effectUnlock(Score, 1) == (EffectUnlock{Tier::Bronze, 3}));
    CHECK(effectUnlock(Score, 2) == (EffectUnlock{Tier::Silver, 3}));
    CHECK(effectUnlock(Score, 3) == (EffectUnlock{Tier::Gold, 3}));
    CHECK(effectUnlock(Victory, 1) == (EffectUnlock{Tier::Bronze, 6}));
    CHECK(effectUnlock(Victory, 3) == (EffectUnlock{Tier::Gold, 6}));
    CHECK(effectUnlock(Elimination, 2) == (EffectUnlock{Tier::Silver, 9}));
    CHECK(effectUnlock(Transition, 1) == (EffectUnlock{Tier::Bronze, 1}));
    CHECK(effectUnlock(Transition, 3) == (EffectUnlock{Tier::Platinum, 1}));
    CHECK(effectRequirement(Score, 3) == "3 gold medals");
    CHECK(effectRequirement(Transition, 1) == "1 bronze medal");
    CHECK(effectRequirement(Score, 0).empty());
    CHECK(effectOptionName(Score, 1) == "slot roll");
    CHECK(effectOptionName(Elimination, 2) == "dissolve");
    CHECK(effectKindName(Elimination) == "knock-outs");

    const MedalCounts none = medals(0, 0, 0, 0);
    CHECK(effectUnlocked(Score, 0, none));
    CHECK(!effectUnlocked(Score, 1, none));
    const MedalCounts some = medals(9, 3, 2, 0);
    CHECK(effectUnlocked(Score, 1, some));
    CHECK(effectUnlocked(Score, 2, some));
    CHECK(!effectUnlocked(Score, 3, some));
    CHECK(effectUnlocked(Elimination, 1, some));
    CHECK(!effectUnlocked(Transition, 3, some));
}

TEST_CASE(effects_resolve_locked_and_reduce_flashes) {
    Settings::Effects chosen;
    chosen.score = config::ScoreAnimation::Pop;
    chosen.victory = config::VictoryStyle::Spotlight;
    chosen.elimination = config::EliminationStyle::Fade;
    chosen.transitions = config::MenuTransition::Slide;
    // Nothing unlocked: everything is drawn as 1.2's look.
    CHECK(resolveEffects(chosen, medals(0, 0, 0, 0), false) == Settings::Effects{});
    // All unlocked: as chosen.
    const MedalCounts all = medals(40, 40, 40, 40);
    CHECK(resolveEffects(chosen, all, false) == chosen);
    // Reduce flashes always wins: pop and slide are not calm; spotlight and fade are.
    const auto calm = resolveEffects(chosen, all, true);
    CHECK(calm.score == config::ScoreAnimation::Classic);
    CHECK(calm.victory == config::VictoryStyle::Spotlight);
    CHECK(calm.elimination == config::EliminationStyle::Fade);
    CHECK(calm.transitions == config::MenuTransition::None);
    chosen.victory = config::VictoryStyle::Fireworks;
    chosen.transitions = config::MenuTransition::Fade;
    CHECK(resolveEffects(chosen, all, true).victory == config::VictoryStyle::Crown);
    CHECK(resolveEffects(chosen, all, true).transitions == config::MenuTransition::Fade);
    // Option numbers and the settings agree.
    Settings::Effects e;
    setEffectOption(e, EffectKind::Victory, 3);
    CHECK(e.victory == config::VictoryStyle::Confetti);
    CHECK_EQ(effectOption(e, EffectKind::Victory), 3);
}

TEST_CASE(effects_score_animations) {
    // Slot roll: the places that changed roll, then stop from left to right.
    CHECK(slotRollText(1200, 1350, 10.0) == "1350");
    const std::string rolling = slotRollText(1200, 1350, 0.0);
    CHECK_EQ(rolling.size(), std::size_t{4});
    CHECK_EQ(rolling[0], '1'); // unchanged places never roll
    CHECK(rolling[1] != '3' || rolling[2] != '5');
    const std::string half = slotRollText(1200, 1350, kSlotRollFirstStop + kSlotRollDigitStep * 1.5);
    CHECK_EQ(half[1], '3'); // stopped
    CHECK_EQ(slotRollText(1200, 1350, kSlotRollFirstStop + kSlotRollDigitStep * 2.5)[2], '5');
    CHECK(slotRollText(-5, 10, 0.0) == "10");
    CHECK(slotRollText(5, 120, 10.0) == "120");
    // Typewriter: typed digit by digit behind a cursor.
    CHECK(typewriterText(1350, 0.0) == "1_");
    CHECK(typewriterText(1350, kTypewriterStep * 2.5) == "135_");
    CHECK(typewriterText(1350, 1.0) == "1350");
    // Pop: big at once, back to size.
    CHECK_NEAR(popScale(0.0), 1.0f + kPopGrow, 1e-5);
    CHECK_EQ(popScale(kPopSeconds), 1.0f);
    CHECK(popScale(kPopSeconds * 0.5) > 1.0f);
}

TEST_CASE(effects_elimination_and_transitions) {
    CHECK_EQ(eliminationProgress(-1.0), 0.0f);
    CHECK_EQ(eliminationProgress(kEliminationSeconds * 2.0), 1.0f);
    // Dissolve: once a cell has gone it stays gone, and all have gone at the end.
    for (int cell = 0; cell < 64; ++cell) {
        bool gone = false;
        for (float k = 0.0f; k <= 1.0f; k += 0.05f) {
            const bool now = dissolveCellGone(cell, k);
            CHECK(!(gone && !now));
            gone = now;
        }
        CHECK(dissolveCellGone(cell, 1.0f));
        CHECK(!dissolveCellGone(cell, 0.0f));
    }
    // Transitions: nothing at none or once done; each look covers its own way and clears.
    CHECK(!transitionCover(config::MenuTransition::None, 0.0).active());
    CHECK(!transitionCover(config::MenuTransition::Fade, kTransitionSeconds).active());
    const auto fade = transitionCover(config::MenuTransition::Fade, 0.0);
    CHECK(fade.black > 0.9f && fade.shift == 0.0f && fade.cover == 0.0f);
    CHECK(transitionCover(config::MenuTransition::Slide, 0.0).shift > 0.9f);
    CHECK(transitionCover(config::MenuTransition::Wipe, 0.0).cover > 0.9f);
    CHECK(transitionCover(config::MenuTransition::Wipe, kTransitionSeconds * 0.5).cover < transitionCover(config::MenuTransition::Wipe, 0.0).cover);
}
