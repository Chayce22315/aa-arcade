// The Christmas event: its date window and [Events] switch, the advent calendar's doors and pack, the
// present ring (deterministic, enabled rings only), progress, the looks and the replay flag.

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/AdventMenu.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/Events.hpp"
#include "arcade/Progress.hpp"
#include "arcade/Replay.hpp"
#include "bots/BotController.hpp"
#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/LevelScript.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/StateHash.hpp"

using namespace spindle;
using arcade::ArcadeInput;
using arcade::ArcadeMachine;
using arcade::ArcadeState;
using config::EventSwitch;
using gameplay::PowerupKind;

namespace {

constexpr int kSecond = gameplay::geom::kTickRate;

gameplay::LevelDef constantLevel(int launch, double speed) {
    gameplay::LevelDef d;
    d.launchCount = launch;
    d.rotation.initialSpeed = speed;
    d.rotation.segments = {{speed, 0.0, 30.0}};
    return d;
}

// Every round is the same level (rings the match does not offer are dropped, as the real providers do).
class OneLevel final : public gameplay::LevelProvider {
public:
    explicit OneLevel(gameplay::LevelDef level) : level_(std::move(level)) {}
    gameplay::LevelDef level(int round, std::uint32_t, const std::vector<PowerupKind>& powerups) override {
        gameplay::LevelDef d = level_;
        d.round = round;
        std::erase_if(d.pickups, [&](const gameplay::Pickup& p) { return !gameplay::contains(powerups, p.kind); });
        return d;
    }

private:
    gameplay::LevelDef level_;
};

// Where a needle fired on the first playing tick of a match round lands (a dry run of the same level).
double firstLanding(const gameplay::LevelDef& level, const gameplay::MatchConfig& config) {
    gameplay::LevelDef plain = level;
    plain.pickups.clear();
    plain.launchCount = 1;
    OneLevel levels(plain);
    gameplay::MatchConfig c = config;
    c.powerups.clear();
    c.christmas = false;
    gameplay::Match m(c, {{0, gameplay::ParticipantKind::Human}}, levels);
    bool fired = false;
    for (int i = 0; i < 10 * kSecond && !m.over(); ++i) {
        std::array<int, gameplay::kMaxStations> fire{};
        if (m.phase() == gameplay::MatchPhase::Playing && !fired) {
            fire[0] = 1;
            fired = true;
        }
        m.tick(fire);
        if (!m.field(0).attached().empty()) return m.field(0).attached().back().angle;
    }
    return 0.0;
}

gameplay::MatchConfig christmasConfig(std::vector<PowerupKind> enabled) {
    gameplay::MatchConfig c;
    c.tries = 3;
    c.readyDelay = 0.5;
    c.resolveDelay = 0.5;
    c.tally = gameplay::scoring::TallyStyle::Off;
    c.seed = 77;
    c.powerups = std::move(enabled);
    c.christmas = true;
    return c;
}

std::unique_ptr<bots::BotController> makeBot(std::uint64_t seed) {
    std::string err;
    auto brain = bots::BotBrain::create(bots::BotBrain::embeddedSource(), config::Difficulty::Normal, seed, &err);
    return brain ? std::make_unique<bots::BotController>(std::move(brain)) : nullptr;
}

// Four CPUs play a recorded match (with or without the event); returns the replay.
arcade::Replay recordBots(gameplay::LevelProvider& levels, bool christmas, std::vector<std::uint64_t>* hashes = nullptr) {
    gameplay::MatchConfig c;
    c.mode = gameplay::modeRules(gameplay::ModeId::Marathon);
    c.seed = 2412;
    c.tries = 1;
    c.startRound = 3; // rings from round 3
    c.powerups.assign(gameplay::kAllPowerups.begin(), gameplay::kAllPowerups.end());
    c.tally = gameplay::scoring::TallyStyle::Off;
    c.christmas = christmas;
    std::vector<gameplay::ParticipantSpec> specs;
    std::array<std::unique_ptr<bots::BotController>, gameplay::kMaxStations> bots;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        specs.push_back({s, gameplay::ParticipantKind::Bot});
        bots[static_cast<std::size_t>(s)] = makeBot(500u + static_cast<std::uint64_t>(s));
    }
    gameplay::Match m(c, specs, levels);
    arcade::ReplayRecorder rec;
    rec.begin(m.config(), specs, gameplay::ModeId::Marathon, "test-build");
    for (int i = 0; i < 300 * kSecond && !m.over(); ++i) {
        std::array<int, gameplay::kMaxStations> fire{};
        for (const auto& e : m.takeEvents())
            if (e.type == gameplay::MatchEventType::RoundStarted)
                for (auto& b : bots) b->beginRound(false);
        if (m.phase() == gameplay::MatchPhase::Playing)
            for (int s = 0; s < gameplay::kMaxStations; ++s)
                if (m.stationInRound(s))
                    fire[static_cast<std::size_t>(s)] = bots[static_cast<std::size_t>(s)]->think(m.rotor().state(), m.field(s), m.roundTime(),
                                                                                                m.roundTimeLeft(), m.tickCount() + 1);
        rec.record(m.tickCount(), fire);
        m.tick(fire);
        if (hashes && i % kSecond == 0) hashes->push_back(gameplay::stateHash(m));
    }
    rec.finish(m);
    REQUIRE(rec.finished());
    return rec.replay();
}

// Station 1 fires whenever it may (it soon hits its own needles).
void spamTick(ArcadeMachine& m) {
    ArcadeInput in;
    const gameplay::Match* match = m.match();
    if (m.state() == ArcadeState::Playing && match && match->phase() == gameplay::MatchPhase::Playing && match->stationInRound(0))
        in.stations[0].firePresses = match->field(0).canFireAt(match->tickCount() + 1) ? 1 : 0;
    m.tick(in);
}

} // namespace

TEST_CASE(events_christmas_runs_from_1_december_to_6_january_by_local_date) {
    using arcade::christmasActive;
    CHECK(!christmasActive(EventSwitch::Auto, "2026-11-30"));
    CHECK(christmasActive(EventSwitch::Auto, "2026-12-01"));
    CHECK(christmasActive(EventSwitch::Auto, "2026-12-11"));
    CHECK(christmasActive(EventSwitch::Auto, "2026-12-31"));
    CHECK(christmasActive(EventSwitch::Auto, "2027-01-01"));
    CHECK(christmasActive(EventSwitch::Auto, "2027-01-06"));
    CHECK(!christmasActive(EventSwitch::Auto, "2027-01-07"));
    CHECK(!christmasActive(EventSwitch::Auto, "2026-07-04"));
    // A date that is not a date never switches it on.
    CHECK(!christmasActive(EventSwitch::Auto, ""));
    CHECK(!christmasActive(EventSwitch::Auto, "2026-12-32"));
    CHECK(!christmasActive(EventSwitch::Auto, "2026-13-01"));
    CHECK(!christmasActive(EventSwitch::Auto, "26-12-25"));
    CHECK(!arcade::parseCalendarDate("2026-02-29").has_value());
    CHECK(arcade::parseCalendarDate("2028-02-29").has_value());
    CHECK(arcade::parseCalendarDate("2026-12-11") == (arcade::CalendarDate{2026, 12, 11}));
}

TEST_CASE(events_christmas_switch_auto_on_and_off) {
    using arcade::christmasActive;
    CHECK(christmasActive(EventSwitch::On, "2026-07-04"));
    CHECK(christmasActive(EventSwitch::On, ""));
    CHECK(!christmasActive(EventSwitch::Off, "2026-12-25"));
    CHECK(christmasActive(EventSwitch::Auto, "2026-12-25"));
    // The settings file: christmas = auto|on|off, auto by default.
    CHECK(config::Settings::defaults().events.christmas == EventSwitch::Auto);
    config::Settings s = config::Settings::defaults();
    s.events.christmas = EventSwitch::Off;
    config::IniDocument doc;
    config::storeSettings(s, doc);
    const std::string text = doc.serialize();
    CHECK(text.find("[Events]") != std::string::npos);
    CHECK(text.find("christmas = off") != std::string::npos);
    const auto back = config::IniDocument::parse(text);
    CHECK(config::loadSettings(back).settings.events.christmas == EventSwitch::Off);
}

TEST_CASE(events_advent_doors_open_one_a_day_and_stay_open_until_6_january) {
    using arcade::adventDoorsOpen;
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2026-11-30"), 0);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2026-12-01"), 1);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2026-12-11"), 11);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2026-12-24"), 24);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2026-12-25"), 25);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2026-12-31"), 25);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2027-01-06"), 25);
    CHECK_EQ(adventDoorsOpen(EventSwitch::Auto, "2027-01-07"), 0);
    CHECK_EQ(adventDoorsOpen(EventSwitch::On, "2026-07-04"), 25); // forced on: every door
    CHECK_EQ(adventDoorsOpen(EventSwitch::On, "2026-12-03"), 3);  // in December the date still decides
    CHECK_EQ(adventDoorsOpen(EventSwitch::Off, "2026-12-25"), 0);
}

TEST_CASE(events_advent_calendar_plays_only_open_doors) {
    // The layout holds every door once.
    std::array<int, arcade::christmas::kDoors> seen{};
    for (int d : arcade::kAdventLayout) ++seen[static_cast<std::size_t>(d - 1)];
    CHECK(std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }));

    arcade::AdventMenu menu;
    menu.open(11);
    CHECK_EQ(menu.selected(), 11); // the newest open door
    menu.select();
    auto events = menu.takeEvents();
    REQUIRE(events.size() == 1);
    CHECK(events[0].type == arcade::AdventMenuEvent::Play && events[0].door == 11);
    menu.open(11, 12);
    CHECK_EQ(menu.selected(), 12);
    menu.select(); // not yet
    events = menu.takeEvents();
    REQUIRE(events.size() == 1);
    CHECK(events[0].type == arcade::AdventMenuEvent::Sound);
    menu.open(0);
    CHECK_EQ(menu.selected(), 1);
    // The grid wraps; taps pick, then play.
    menu.open(25, 25);
    CHECK_EQ(menu.selectedSlot(), 12);
    menu.move(0, -1);
    CHECK_EQ(menu.selected(), 12);
    menu.move(-3, 0); // column 2 wraps round to column 4
    CHECK_EQ(menu.selectedSlot(), 9);
    menu.step(-10);
    CHECK_EQ(menu.selectedSlot(), 24);
    menu.takeEvents();
    menu.tapSlot(0);
    CHECK_EQ(menu.selected(), 7);
    menu.tapSlot(0);
    events = menu.takeEvents();
    REQUIRE(events.size() == 2);
    CHECK(events[1].type == arcade::AdventMenuEvent::Play && events[1].door == 7);
    menu.back();
    events = menu.takeEvents();
    REQUIRE(events.size() == 1);
    CHECK(events[0].type == arcade::AdventMenuEvent::Close);
}

TEST_CASE(events_advent_pack_has_25_valid_doors_ramping_up) {
    const auto pack = gameplay::adventPack();
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->levels.size(), std::size_t{25});
    int presents = 0;
    for (std::size_t i = 0; i < pack->levels.size(); ++i) {
        const gameplay::LevelDef& l = pack->levels[i];
        if (i > 0) CHECK(l.launchCount >= pack->levels[i - 1].launchCount); // gentle to hard
        for (const auto& p : l.pickups) presents += p.kind == PowerupKind::Present;
    }
    CHECK(pack->levels.front().launchCount < pack->levels.back().launchCount);
    CHECK(pack->levels.front().prepins.empty());
    CHECK(presents >= 10);
    // Round trip through the text form, presents included.
    std::string err;
    const auto again = gameplay::parseLevelPack(gameplay::serializeLevelPack(*pack), gameplay::defaultLimits(), &err);
    REQUIRE(again.has_value());
    CHECK_EQ(again->levels.size(), std::size_t{25});
}

TEST_CASE(events_present_contents_are_deterministic_and_only_enabled_rings) {
    const std::vector<PowerupKind> enabled{PowerupKind::Shield, PowerupKind::Gold, PowerupKind::Twin};
    const auto a = gameplay::Match::presentContents(91, 4, enabled, 40);
    const auto b = gameplay::Match::presentContents(91, 4, enabled, 40);
    CHECK(a == b);
    CHECK_EQ(a.size(), std::size_t{40});
    for (PowerupKind k : a) CHECK(gameplay::contains(enabled, k));
    int kinds = 0;
    for (PowerupKind k : enabled) kinds += std::count(a.begin(), a.end(), k) > 0 ? 1 : 0;
    CHECK_EQ(kinds, 3); // forty draws reach every enabled ring
    CHECK(gameplay::Match::presentContents(91, 5, enabled, 40) != a); // another round, other presents
    CHECK(gameplay::Match::presentContents(91, 4, {}, 3).empty());
    CHECK(gameplay::Match::presentContents(91, 4, {PowerupKind::Present}, 3).empty()); // never a present in a present
    // "present" is a ring name for packs and the level script, never a setting.
    CHECK(gameplay::parsePowerup("present") == PowerupKind::Present);
    std::vector<std::string> unknown;
    CHECK(gameplay::parsePowerupList("present, gold", &unknown) == std::vector<PowerupKind>{PowerupKind::Gold});
    CHECK_EQ(unknown.size(), std::size_t{1});
}

TEST_CASE(events_a_present_opens_into_an_enabled_ring_only_in_a_christmas_match) {
    gameplay::MatchConfig c = christmasConfig({PowerupKind::Shield});
    gameplay::LevelDef level = constantLevel(3, 1.0);
    level.pickups = {{firstLanding(level, c), PowerupKind::Present}};
    OneLevel levels(level);
    {
        gameplay::Match m(c, {{0, gameplay::ParticipantKind::Human}}, levels);
        REQUIRE(m.field(0).pickups().size() == 1);
        CHECK(m.field(0).pickups()[0].pickup.kind == PowerupKind::Present);
        CHECK(m.field(0).pickups()[0].contents == PowerupKind::Shield); // the only enabled ring
        bool fired = false, opened = false, claimed = false;
        for (int i = 0; i < 5 * kSecond && !opened; ++i) {
            std::array<int, gameplay::kMaxStations> fire{};
            if (m.phase() == gameplay::MatchPhase::Playing && !fired) {
                fire[0] = 1;
                fired = true;
            }
            m.tick(fire);
            for (const auto& e : m.takeEvents()) {
                opened |= e.type == gameplay::MatchEventType::PresentOpened && e.value == static_cast<int>(PowerupKind::Shield);
                claimed |= e.type == gameplay::MatchEventType::PowerupClaimed && e.value == static_cast<int>(PowerupKind::Shield);
            }
        }
        CHECK(opened && claimed);
        CHECK(m.field(0).shieldArmed());
        CHECK(m.field(0).lastClaimWasPresent());
        CHECK_EQ(m.participant(0)->presentsOpened, 1);
        CHECK_EQ(m.participant(0)->powerupsClaimed, 1);
    }
    {
        gameplay::MatchConfig off = c;
        off.christmas = false;
        gameplay::Match m(off, {{0, gameplay::ParticipantKind::Human}}, levels);
        CHECK(m.field(0).pickups().empty()); // no event, no presents
        CHECK(m.ringKinds() == std::vector<PowerupKind>{PowerupKind::Shield});
    }
    {
        gameplay::MatchConfig none = c;
        none.powerups.clear();
        gameplay::Match m(none, {{0, gameplay::ParticipantKind::Human}}, levels);
        CHECK(m.field(0).pickups().empty()); // rings off: presents too
        CHECK(m.ringKinds().empty());
    }
}

TEST_CASE(events_christmas_matches_are_deterministic_and_carry_presents) {
    std::vector<std::uint64_t> first, second;
    gameplay::LevelScript a, b;
    const arcade::Replay r1 = recordBots(a, true, &first);
    const arcade::Replay r2 = recordBots(b, true, &second);
    CHECK(first == second);
    CHECK(r1.finalScores == r2.finalScores);
    // The level script offers presents in a Christmas match only.
    std::string err;
    auto sandbox = gameplay::LevelScript::load(gameplay::LevelScript::embeddedSource(), &err);
    REQUIRE(sandbox != nullptr);
    gameplay::LevelLimits limits = gameplay::defaultLimits();
    limits.powerups.assign(gameplay::kAllPowerups.begin(), gameplay::kAllPowerups.end());
    int plain = 0;
    for (int round = 3; round <= 60; ++round) {
        auto def = gameplay::LevelScript::generate(*sandbox, round, 9, limits, &err);
        REQUIRE(def.has_value());
        for (const auto& p : def->pickups) plain += p.kind == PowerupKind::Present;
    }
    CHECK_EQ(plain, 0);
    limits.powerups.push_back(PowerupKind::Present);
    int presents = 0, rings = 0;
    for (int round = 3; round <= 60; ++round) {
        auto def = gameplay::LevelScript::generate(*sandbox, round, 9, limits, &err);
        REQUIRE(def.has_value());
        for (const auto& p : def->pickups) presents += p.kind == PowerupKind::Present;
        rings += static_cast<int>(def->pickups.size());
    }
    CHECK(presents > 0);
    CHECK(presents * 2 < rings); // about a third
}

TEST_CASE(events_replay_round_trip_with_and_without_the_flag) {
    gameplay::LevelScript levels;
    const arcade::Replay plain = recordBots(levels, false);
    CHECK(plain.serialize().find("christmas") == std::string::npos); // old replays read the same
    auto back = arcade::Replay::parse(plain.serialize());
    REQUIRE(back.has_value());
    CHECK(!back->config.christmas);
    CHECK(*back == plain);
    gameplay::LevelScript again;
    CHECK(arcade::runReplay(*back, again) == plain.finalScores);

    gameplay::LevelScript festive;
    const arcade::Replay merry = recordBots(festive, true);
    CHECK(merry.serialize().find("christmas = 1\n") != std::string::npos);
    back = arcade::Replay::parse(merry.serialize());
    REQUIRE(back.has_value());
    CHECK(back->config.christmas);
    CHECK(*back == merry);
    gameplay::LevelScript replayed;
    CHECK(arcade::runReplay(*back, replayed) == merry.finalScores);
    // The flag matters: the same presses without it are a different game.
    arcade::Replay stripped = *back;
    stripped.config.christmas = false;
    gameplay::LevelScript other;
    CHECK(arcade::runReplay(stripped, other) != merry.finalScores);
}

TEST_CASE(events_progress_counts_presents_and_doors) {
    arcade::Progress p;
    CHECK(p.addPresents(9).empty());
    const auto unwrapped = p.addPresents(1);
    REQUIRE(unwrapped.size() == 1);
    CHECK(unwrapped[0] == arcade::Achievement::Unwrapped);
    CHECK(p.addPresents(1).empty()); // once
    for (int d = 1; d <= 4; ++d) CHECK(p.recordDoor(d, 100 * d, true).empty());
    CHECK(p.recordDoor(5, 50, false).empty()); // played, not cleared
    const auto opener = p.recordDoor(5, 40, true);
    REQUIRE(opener.size() == 1);
    CHECK(opener[0] == arcade::Achievement::DoorOpener);
    CHECK_EQ(p.door(5).best, 50); // the best attempt stays
    CHECK(p.door(5).cleared);
    CHECK(!p.door(6).cleared && p.door(6).best == 0);
    std::vector<arcade::Achievement> all;
    for (int d = 6; d <= 25; ++d)
        for (auto a : p.recordDoor(d, 10, true)) all.push_back(a);
    CHECK(all == std::vector<arcade::Achievement>{arcade::Achievement::AllWrappedUp});
    CHECK_EQ(p.doorsCleared(), 25);
    CHECK(p.recordDoor(26, 10, true).empty() && p.recordDoor(0, 10, true).empty());
    // Saved and read back.
    const arcade::Progress q = arcade::Progress::parse(config::IniDocument::parse(p.serialize()));
    CHECK(q == p);
    CHECK_EQ(q.presentsOpened(), std::uint64_t{11});
}

TEST_CASE(events_arcade_dresses_up_only_while_the_event_runs) {
    gameplay::LevelScript levels;
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 31;
    ArcadeMachine m(s, levels, {}, {}, 7);
    // Off: classic looks, the title song, no holidays card, no doors.
    CHECK(m.theme() == render::ThemeId::Classic && m.needleSkin() == render::NeedleSkin::Classic);
    CHECK(m.musicCue().scene == audio::MusicScene::Title);
    m.setAdventDoorsOpen(11);
    CHECK_EQ(m.adventDoorsOpen(), 0);
    CHECK(!m.startAdvent(1));
    for (int i = 0; i < static_cast<int>((ArcadeMachine::kTitleTime + 0.1) * kSecond); ++i) m.tick({});
    CHECK(m.attractPage() != arcade::AttractPage::Holidays);
    // On: festive with candy canes (nobody picked a look), the festive song, the card after the title.
    m.setChristmasActive(true);
    CHECK(m.theme() == render::ThemeId::Festive && m.needleSkin() == render::NeedleSkin::CandyCane);
    CHECK(m.musicCue().scene == audio::MusicScene::Festive);
    ArcadeMachine fresh(s, levels, {}, {}, 7);
    fresh.setChristmasActive(true);
    for (int i = 0; i < static_cast<int>((ArcadeMachine::kTitleTime + 0.1) * kSecond); ++i) fresh.tick({});
    CHECK(fresh.attractPage() == arcade::AttractPage::Holidays);
    // A picked look is kept, event or not.
    config::Settings picked = s;
    picked.appearance.picked = true;
    picked.appearance.theme = render::ThemeId::Paper;
    m.applySettings(picked);
    CHECK(m.theme() == render::ThemeId::Paper && m.needleSkin() == render::NeedleSkin::Classic);
    // Stepping the theme from the event's looks keeps the candy canes and marks the looks picked.
    m.applySettings(s);
    m.stepTheme(1);
    CHECK(m.settings().appearance.picked);
    CHECK(m.settings().appearance.needleSkin == render::NeedleSkin::CandyCane);
    CHECK(m.settings().appearance.theme != render::ThemeId::Festive);
}

TEST_CASE(events_advent_door_is_three_tries_alone_and_goes_into_progress) {
    gameplay::LevelScript levels;
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 31;
    s.gameplay.readyDelay = 0.3;
    s.gameplay.roundEndScreen = config::RoundEndScreen::Off;
    ArcadeMachine m(s, levels, {}, {}, 7);
    m.setChristmasActive(true);
    m.setAdventDoorsOpen(11);
    CHECK_EQ(m.adventDoorsOpen(), 11);
    CHECK(!m.startAdvent(12)); // opens on 12 December
    CHECK(!m.startAdvent(0));
    REQUIRE(m.startAdvent(11));
    CHECK(m.adventPlaying());
    CHECK(m.state() == ArcadeState::Playing);
    REQUIRE(m.match() != nullptr);
    CHECK(m.match()->config().christmas);
    CHECK_EQ(m.match()->config().tries, 3);
    CHECK_EQ(m.match()->participantCount(), 1);
    CHECK(!m.canRestart()); // a door's tries are its own
    CHECK(!m.startAdvent(10)); // one door at a time
    // Fire at random until the visit is over: three tries at most, then back to the calendar.
    int attempts = 0;
    const gameplay::Match* last = nullptr;
    for (int i = 0; i < 400 * kSecond && m.adventPlaying(); ++i) {
        if (m.match() != last) {
            last = m.match();
            ++attempts;
            if (last) CHECK_EQ(last->config().tries, 4 - attempts);
        }
        spamTick(m);
    }
    CHECK(!m.adventPlaying());
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(attempts >= 1 && attempts <= 3);
    const auto r = m.takeAdventEnded();
    REQUIRE(r.has_value());
    CHECK(r->door == 11 && r->played);
    CHECK(!m.takeAdventEnded().has_value());
    CHECK(m.progress().door(11).best == r->score);
    CHECK(m.progress().door(11).cleared == r->cleared);
    CHECK(m.progress().earned(arcade::Achievement::SnowedIn)); // a door played during the event
    if (!r->cleared) CHECK_EQ(attempts, 3);
    // Leaving a door before any try is over records nothing.
    REQUIRE(m.startAdvent(3));
    m.quitMatch();
    const auto left = m.takeAdventEnded();
    REQUIRE(left.has_value());
    CHECK(!left->played);
    CHECK_EQ(m.progress().door(3).best, 0);
}
