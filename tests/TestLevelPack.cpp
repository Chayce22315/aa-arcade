// 1.2 phase C: level packs (format, errors, the starter pack, the provider), the gauntlet's best runs,
// boss levels from the script, and the magnet and twin rings.

#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "Test.hpp"
#include "arcade/Progress.hpp"
#include "bots/BotController.hpp"
#include "collision/Collision.hpp"
#include "config/IniDocument.hpp"
#include "gameplay/CachingLevelProvider.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/LevelScript.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/Playfield.hpp"
#include "scripting/LuaSandbox.hpp"

using namespace spindle;
using namespace spindle::gameplay;
using collision::angularDistance;
using collision::wrapAngle;

namespace {

constexpr double kDeg = geom::kPi / 180.0;

const char* kSample = R"(; a test pack
name = Test Pack

[level]                 ; 1
needles = 6
pins = 0, 90.5          ; degrees
spin = 80/0/30

[level]
needles = 7
pins = 45, 225
spin = 120/0.5/2; -150/0.25/1.5
start = 60
rings = 135 shield, 315 twin
)";

LevelDef stillLevel(int launch, std::vector<double> prepins = {}) {
    LevelDef d;
    d.launchCount = launch;
    d.prepins = std::move(prepins);
    d.rotation.initialSpeed = 0.0;
    d.rotation.segments = {{0.0, 0.0, 30.0}};
    return d;
}

// Fires once on the first tick and runs until a needle has stuck, the field stopped or a few seconds passed.
void fireOnce(Playfield& f) {
    for (std::uint64_t tick = 1; tick < 5 * geom::kTickRate && f.status() == FieldStatus::Playing; ++tick) {
        const int before = f.placed();
        if (tick == 1) f.fire(tick);
        f.step(tick, geom::kTickSeconds, 0.0, 0.0);
        if (f.placed() > before || f.inFlight() == 0) return;
    }
}

Playfield armed(const LevelDef& level, PowerCarry carry) {
    Playfield f;
    f.begin(level, makeFieldConfig(1.0));
    f.restoreCarry(carry, 0);
    return f;
}

} // namespace

TEST_CASE(pack_parses_comments_degrees_spin_and_rings) {
    std::string err;
    const auto pack = parseLevelPack(kSample, defaultLimits(), &err);
    if (!pack) test::fail(__FILE__, __LINE__, err);
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->name, std::string("Test Pack"));
    REQUIRE(pack->levels.size() == 2u);
    const LevelDef& a = pack->levels[0];
    CHECK_EQ(a.launchCount, 6);
    REQUIRE(a.prepins.size() == 2u);
    CHECK(angularDistance(a.prepins[1], 90.5 * kDeg) < 1e-9);
    CHECK_NEAR(a.rotation.initialSpeed, 80.0 * kDeg, 1e-9); // no start: the first segment's speed
    const LevelDef& b = pack->levels[1];
    REQUIRE(b.rotation.segments.size() == 2u);
    CHECK_NEAR(b.rotation.segments[1].targetSpeed, -150.0 * kDeg, 1e-9);
    CHECK_NEAR(b.rotation.segments[1].rampTime, 0.25, 1e-12);
    CHECK_NEAR(b.rotation.initialSpeed, 60.0 * kDeg, 1e-9);
    REQUIRE(b.pickups.size() == 2u);
    CHECK(b.pickups[1].kind == PowerupKind::Twin);
    CHECK_EQ(b.round, 2);
}

TEST_CASE(pack_round_trips_through_text) {
    const auto pack = parseLevelPack(kSample, defaultLimits(), nullptr);
    REQUIRE(pack.has_value());
    const std::string text = serializeLevelPack(*pack);
    std::string err;
    const auto again = parseLevelPack(text, defaultLimits(), &err);
    if (!again) test::fail(__FILE__, __LINE__, err + "\n" + text);
    REQUIRE(again.has_value());
    CHECK_EQ(again->name, pack->name);
    REQUIRE(again->levels.size() == pack->levels.size());
    for (std::size_t i = 0; i < pack->levels.size(); ++i) {
        const LevelDef& x = pack->levels[i];
        const LevelDef& y = again->levels[i];
        CHECK_EQ(x.launchCount, y.launchCount);
        REQUIRE(x.prepins.size() == y.prepins.size());
        for (std::size_t k = 0; k < x.prepins.size(); ++k) CHECK(angularDistance(x.prepins[k], y.prepins[k]) < 0.01 * kDeg);
        REQUIRE(x.rotation.segments.size() == y.rotation.segments.size());
        CHECK_NEAR(x.rotation.initialSpeed, y.rotation.initialSpeed, 1e-6);
        for (std::size_t k = 0; k < x.rotation.segments.size(); ++k) {
            CHECK_NEAR(x.rotation.segments[k].targetSpeed, y.rotation.segments[k].targetSpeed, 1e-6);
            CHECK_NEAR(x.rotation.segments[k].holdTime, y.rotation.segments[k].holdTime, 1e-9);
        }
        REQUIRE(x.pickups.size() == y.pickups.size());
        for (std::size_t k = 0; k < x.pickups.size(); ++k) CHECK(x.pickups[k].kind == y.pickups[k].kind);
    }
}

TEST_CASE(pack_errors_name_the_line_or_the_level) {
    const auto bad = [](const std::string& text) {
        std::string err;
        CHECK(!parseLevelPack(text, defaultLimits(), &err).has_value());
        return err;
    };
    CHECK(bad("name = x\n[level]\nneedles = 5\nspin = 80/0/30\ncolour = red\n").starts_with("line 5"));
    CHECK(bad("name = x\n[level]\nspin = 80/0/30\n").starts_with("level 1"));               // no needles
    CHECK(bad("name = x\n[level]\nneedles = 5\n").starts_with("level 1"));                  // no spin
    CHECK(bad("name = x\n[level]\nneedles = 5\nspin = 80/0\n").starts_with("line 4"));      // two numbers
    CHECK(bad("name = x\n[level]\nneedles = 5\nspin = 80/0/30\npins = 0, 2\n").starts_with("level 1")); // pins too close
    CHECK(bad("name = x\n[level]\nneedles = 5\nspin = 80/0/30\nrings = 90 laser\n").starts_with("line 5"));
    CHECK(bad("name = x\n").find("no [level]") != std::string::npos);
    CHECK(bad("needles = 5\n").starts_with("line 1"));
    std::string many = "name = big\n";
    for (int i = 0; i <= kMaxPackLevels; ++i) many += "[level]\nneedles = 5\nspin = 80/0/30\n";
    CHECK(bad(many).find("more than 99") != std::string::npos);
}

TEST_CASE(pack_starter_is_valid_and_played_in_order) {
    const auto starter = starterPack();
    REQUIRE(starter.has_value());
    CHECK_EQ(starter->name, std::string("starter"));
    CHECK_EQ(starter->levels.size(), 15u);
    LevelLimits limits = defaultLimits();
    limits.powerups.assign(kAllPowerups.begin(), kAllPowerups.end());
    for (const LevelDef& l : starter->levels) CHECK(!validateLevel(l, limits).has_value());
    PackLevelProvider provider(*starter);
    CHECK_EQ(provider.size(), 15);
    for (int r = 1; r <= 15; ++r) {
        const LevelDef d = provider.level(r, 0, {});
        CHECK_EQ(d.round, r);
        CHECK_EQ(d.launchCount, starter->levels[static_cast<std::size_t>(r - 1)].launchCount);
    }
    CHECK_EQ(provider.level(40, 0, {}).launchCount, starter->levels.back().launchCount); // past the end: the last again
    CHECK_EQ(packFileName("My Pack!"), std::string("my-pack"));
    CHECK_EQ(packFileName("  "), std::string("pack"));
}

TEST_CASE(progress_keeps_the_best_gauntlet_run_per_pack) {
    arcade::Progress p;
    CHECK_EQ(p.gauntletBest("starter"), 0);
    CHECK(p.noteGauntlet("starter", 5));
    CHECK(!p.noteGauntlet("starter", 3));
    CHECK(p.noteGauntlet("mine", 2));
    const arcade::Progress q = arcade::Progress::parse(config::IniDocument::parse(p.serialize()));
    CHECK_EQ(q.gauntletBest("starter"), 5);
    CHECK_EQ(q.gauntletBest("mine"), 2);
    CHECK(q == p);
}

TEST_CASE(levels_boss_rounds_are_valid_ringless_and_optional) {
    LevelScript script;
    LevelLimits limits = script.limits();
    for (std::uint32_t seed : {1u, 7u, 1234u})
        for (int round = 10; round <= 100; round += 10) {
            const auto boss = script.bossLevel(round, seed);
            REQUIRE(boss.has_value());
            CHECK(boss->pickups.empty());
            CHECK(!validateLevel(*boss, limits).has_value());
            CHECK(boss->launchCount >= 8);
        }
    // A script without boss_level has none (the match then plays an ordinary round, worth double).
    std::string err;
    auto sandbox = LevelScript::load({"function level(round, limits) return { launch = 5, rotation = { initial = 60, segments = { { speed = 60, ramp = 0, hold = 30 } } } } end", "test"}, &err);
    REQUIRE(sandbox != nullptr);
    CHECK(!LevelScript::generate(*sandbox, 10, 1, limits, &err, "boss_level").has_value());
    CHECK(err.find("boss_level") != std::string::npos);
}

TEST_CASE(rings_magnet_slides_into_the_middle_of_a_near_gap) {
    const double land = wrapAngle(geom::kAttachAngle);
    PowerCarry magnet;
    magnet.magnet = true;
    {
        // The gap around the landing spot runs from -0.2 to +0.4 rad: its middle (+0.1) is close, so it slides.
        Playfield f = armed(stillLevel(3, {wrapAngle(land - 0.2), wrapAngle(land + 0.4)}), magnet);
        fireOnce(f);
        REQUIRE(f.placed() == 1);
        CHECK(angularDistance(f.attached().back().angle, wrapAngle(land + 0.1)) < 1e-9);
        CHECK(!f.magnetArmed());
    }
    {
        // A wide gap: its middle is too far (more than 12 degrees), the needle stays where it landed.
        Playfield f = armed(stillLevel(3, {wrapAngle(land - 0.2), wrapAngle(land + 1.2)}), magnet);
        fireOnce(f);
        REQUIRE(f.placed() == 1);
        CHECK(angularDistance(f.attached().back().angle, land) < 1e-9);
    }
    {
        // Without the magnet the same landing stays put.
        Playfield f = armed(stillLevel(3, {wrapAngle(land - 0.2), wrapAngle(land + 0.4)}), {});
        fireOnce(f);
        CHECK(angularDistance(f.attached().back().angle, land) < 1e-9);
    }
}

TEST_CASE(rings_twin_sticks_opposite_and_a_taken_spot_is_a_miss) {
    const double land = wrapAngle(geom::kAttachAngle);
    PowerCarry twin;
    twin.twin = true;
    {
        Playfield f = armed(stillLevel(4), twin);
        fireOnce(f);
        REQUIRE(f.placed() == 2); // the twin is a placed needle too
        CHECK_EQ(f.needlesLeft(), 3); // but it does not come out of the queue
        CHECK(angularDistance(f.attached()[0].angle, land) < 1e-9);
        CHECK(angularDistance(f.attached()[1].angle, wrapAngle(land + geom::kPi)) < 1e-9);
        CHECK(!f.twinArmed());
        CHECK_EQ(f.takePlacements().size(), 2u);
    }
    {
        Playfield f = armed(stillLevel(4, {wrapAngle(land + geom::kPi)}), twin);
        fireOnce(f);
        CHECK(f.status() == FieldStatus::Failed);
        REQUIRE(f.conflictAttached().has_value());
        CHECK_EQ(*f.conflictAttached(), 0u);
    }
    {
        // An armed shield saves it: the needle bounces back and the twin waits for the next one.
        PowerCarry both = twin;
        both.shield = true;
        Playfield f = armed(stillLevel(4, {wrapAngle(land + geom::kPi)}), both);
        fireOnce(f);
        CHECK(f.status() == FieldStatus::Playing);
        CHECK_EQ(f.needlesLeft(), 4);
        CHECK(f.twinArmed());
        CHECK(!f.shieldArmed());
    }
    // Both rings ride the round-end safe.
    Playfield f = armed(stillLevel(4), twin);
    CHECK(f.twinArmed());
}

// Found by fuzz/fuzz_level_pack: a long name cut just after a space kept the space, and the next load
// trimmed it, so a saved pack came back under another name.
TEST_CASE(pack_name_cut_to_length_survives_a_save) {
    const std::string text = "name = abcdefghijklmnopqrstuvw xyz\n[level]\nneedles = 5\nspin = 80/0/30\n";
    const auto pack = parseLevelPack(text, defaultLimits(), nullptr);
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->name, std::string("abcdefghijklmnopqrstuvw"));
    const auto back = parseLevelPack(serializeLevelPack(*pack), defaultLimits(), nullptr);
    REQUIRE(back.has_value());
    CHECK_EQ(back->name, pack->name);
}

// ------------------------------------------------------------------ 1.3: pack author, description, boss levels, the last spin

TEST_CASE(pack_author_description_and_boss_round_trip) {
    const std::string text = "name = mine\nauthor = AB 1\ndescription = three short ones; then a boss\n"
                             "[level]\nneedles = 5\nspin = 80/0/30\n"
                             "[level]\nneedles = 6\nspin = -90/0/30\nboss = no\n"
                             "[level]\nneedles = 7\npins = 0, 180\nspin = 120/0/30\nrings = 90 gold\nBoss = YES\n";
    std::string err;
    const auto pack = parseLevelPack(text, defaultLimits(), &err);
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->author, std::string("AB 1"));
    CHECK_EQ(pack->description, std::string("three short ones; then a boss"));
    REQUIRE(pack->levels.size() == 3u);
    CHECK(!pack->levels[0].boss && !pack->levels[1].boss && pack->levels[2].boss);
    const std::string saved = serializeLevelPack(*pack);
    CHECK(saved.find("author = AB 1\n") != std::string::npos);
    CHECK(saved.find("boss = yes\n") != std::string::npos);
    const auto back = parseLevelPack(saved, defaultLimits(), &err);
    REQUIRE(back.has_value());
    CHECK_EQ(back->author, pack->author);
    CHECK_EQ(back->description, pack->description);
    for (std::size_t i = 0; i < 3; ++i) CHECK_EQ(back->levels[i].boss, pack->levels[i].boss);
    CHECK_EQ(serializeLevelPack(*back), saved);
}

TEST_CASE(pack_without_the_new_keys_reads_and_writes_as_before) {
    const auto pack = parseLevelPack(kSample, defaultLimits(), nullptr);
    REQUIRE(pack.has_value());
    CHECK(pack->author.empty() && pack->description.empty());
    for (const LevelDef& l : pack->levels) CHECK(!l.boss);
    const std::string saved = serializeLevelPack(*pack);
    CHECK(saved.find("author") == std::string::npos);
    CHECK(saved.find("description") == std::string::npos);
    CHECK(saved.find("boss") == std::string::npos);
    // The built-in packs have no boss levels.
    for (const auto& builtIn : {starterPack(), adventPack()}) {
        REQUIRE(builtIn.has_value());
        for (const LevelDef& l : builtIn->levels) CHECK(!l.boss);
    }
}

TEST_CASE(pack_new_keys_refuse_bad_values) {
    const auto bad = [](const std::string& text) {
        std::string err;
        CHECK(!parseLevelPack(text, defaultLimits(), &err).has_value());
        return err;
    };
    const std::string level = "[level]\nneedles = 5\nspin = 80/0/30\n";
    CHECK(bad("name = x\nauthor = " + std::string(kMaxPackAuthor + 1, 'a') + "\n" + level).starts_with("line 2"));
    CHECK(bad("name = x\ndescription = " + std::string(kMaxPackDescription + 1, 'd') + "\n" + level).starts_with("line 2"));
    CHECK(bad("name = x\nauthor = a\tb\n" + level).starts_with("line 2"));
    CHECK(bad("name = x\n" + level + "boss = maybe\n").starts_with("line 5"));
    CHECK(bad("name = x\n" + level + "author = me\n").starts_with("line 5")); // the author belongs to the pack
    // Exactly at the caps is fine.
    CHECK(parseLevelPack("name = x\nauthor = " + std::string(kMaxPackAuthor, 'a') + "\ndescription = " + std::string(kMaxPackDescription, 'd') +
                             "\n" + level,
                         defaultLimits(), nullptr)
              .has_value());
}

TEST_CASE(pack_boss_level_plays_as_a_boss_round_worth_double) {
    const auto play = [](bool boss, bool cached, bool rings) {
        LevelPack pack;
        pack.name = "boss";
        LevelDef d;
        d.launchCount = 4;
        d.rotation.initialSpeed = 1.6;
        d.rotation.segments = {{1.6, 0.0, 30.0}};
        d.pickups = {{1.0, PowerupKind::Gold}};
        d.boss = boss;
        pack.levels.push_back(d);
        PackLevelProvider inner(pack);
        CachingLevelProvider cache(inner);
        LevelProvider& levels = cached ? static_cast<LevelProvider&>(cache) : static_cast<LevelProvider&>(inner);
        CHECK_EQ(levels.bossLevelAt(1), boss);
        MatchConfig c;
        c.tries = 2;
        c.readyDelay = 0.25;
        c.resolveDelay = 0.25;
        c.tally = scoring::TallyStyle::Off;
        c.mode = modeRules(ModeId::Gauntlet);
        c.mode.target = 1;
        if (rings) c.powerups = {PowerupKind::Gold};
        Match m(c, {{0, ParticipantKind::Human}}, levels);
        bool bossEvent = false;
        for (const MatchEvent& e : m.takeEvents()) bossEvent |= e.type == MatchEventType::BossRound;
        const std::size_t ringsOnCircle = m.field(0).pickups().size();
        const bool bossRound = m.bossRound();
        // Fire whenever the landing spot is clear of everything already in the circle.
        for (int i = 0; i < 60 * geom::kTickRate && m.phase() != MatchPhase::Tally && !m.over(); ++i) {
            std::array<int, kMaxStations> fire{};
            const Playfield& f = m.field(0);
            if (m.phase() == MatchPhase::Playing && f.canFireAt(m.tickCount() + 1) && f.inFlight() == 0) {
                const auto& fc = f.config();
                const double flight = (fc.launchDistance - fc.needleLength) / fc.needleSpeed;
                const RotorState& r = m.rotor().state();
                const double land = wrapAngle(geom::kAttachAngle - (r.angle + r.speed * (flight + geom::kTickSeconds)));
                bool clear = true;
                for (double a : f.attachedAngles()) clear = clear && angularDistance(land, a) >= 2.5 * f.minSeparation();
                fire[0] = clear ? 1 : 0;
            }
            m.tick(fire);
            for (const MatchEvent& e : m.takeEvents()) bossEvent |= e.type == MatchEventType::BossRound;
        }
        struct Out {
            bool boss, event;
            std::size_t rings;
            std::int64_t score;
            int cleared;
        };
        return Out{bossRound, bossEvent, ringsOnCircle, m.participant(0)->score, m.participant(0)->roundsCleared};
    };
    for (bool cached : {false, true}) {
        // The same play pays double as a boss round (no rings, so both rounds play the same needles).
        const auto plain = play(false, cached, false);
        const auto boss = play(true, cached, false);
        CHECK(!plain.boss && !plain.event);
        CHECK(boss.boss && boss.event);
        CHECK_EQ(plain.cleared, 1);
        CHECK_EQ(boss.cleared, 1);
        CHECK(plain.score > 0);
        CHECK_EQ(boss.score, 2 * plain.score);
        // With rings on, the ordinary level keeps its ring and the boss level loses it.
        CHECK_EQ(play(false, cached, true).rings, 1u);
        CHECK_EQ(play(true, cached, true).rings, 0u);
    }
}

TEST_CASE(pack_the_last_spin_is_ten_levels_ending_in_a_boss) {
    const auto pack = finalePack();
    REQUIRE(pack.has_value());
    CHECK_EQ(pack->name, std::string("the last spin"));
    CHECK_EQ(pack->author, std::string("spindle"));
    CHECK(!pack->description.empty());
    REQUIRE(pack->levels.size() == 10u);
    for (std::size_t i = 0; i < pack->levels.size(); ++i) CHECK_EQ(pack->levels[i].boss, i == 9);
    // It climbs: never fewer needles to place and needles in the circle than the level before.
    for (std::size_t i = 1; i < pack->levels.size(); ++i) {
        const LevelDef& a = pack->levels[i - 1];
        const LevelDef& b = pack->levels[i];
        CHECK(b.launchCount >= a.launchCount);
        CHECK(b.launchCount + static_cast<int>(b.prepins.size()) >= a.launchCount + static_cast<int>(a.prepins.size()) - 2);
    }
    // Every ring kind but the seasonal present turns up somewhere.
    for (PowerupKind k : kAllPowerups) {
        bool found = false;
        for (const LevelDef& l : pack->levels)
            for (const Pickup& p : l.pickups) found = found || p.kind == k;
        CHECK(found);
    }
}

namespace {

std::unique_ptr<bots::BotController> finaleBot(std::uint64_t seed) {
    std::string err;
    auto brain = bots::BotBrain::create(bots::BotBrain::embeddedSource(), config::Difficulty::Hard, seed, &err);
    return brain ? std::make_unique<bots::BotController>(std::move(brain)) : nullptr;
}

// One Hard CPU plays one stage of the last spin with every ring on; true when it clears it.
bool cpuClearsFinaleStage(const LevelPack& pack, int stage, std::uint64_t seed) {
    PackLevelProvider levels(pack);
    MatchConfig c;
    c.tries = 1;
    c.seed = static_cast<std::uint32_t>(seed);
    c.tally = scoring::TallyStyle::Off;
    c.fireMeter = true;
    c.powerups.assign(kAllPowerups.begin(), kAllPowerups.end());
    c.mode = modeRules(ModeId::Gauntlet);
    c.mode.target = levels.size();
    c.startRound = stage;
    auto bot = finaleBot(seed);
    REQUIRE(bot != nullptr);
    Match m(c, {{0, ParticipantKind::Bot}}, levels);
    for (int i = 0; i < 120 * geom::kTickRate && !m.over(); ++i) {
        std::array<int, kMaxStations> fire{};
        if (m.phase() == MatchPhase::Playing && m.stationInRound(0))
            fire[0] = bot->think(m.rotor().state(), m.field(0), m.roundTime(), m.roundTimeLeft(), m.tickCount() + 1);
        m.tick(fire);
        for (const MatchEvent& e : m.takeEvents()) {
            if (e.type == MatchEventType::RoundStarted) bot->beginRound();
            if (e.type == MatchEventType::StationCleared && e.station == 0) return true;
            if (e.type == MatchEventType::StationFailed && e.station == 0) return false;
        }
    }
    return false;
}

} // namespace

// Fair: a Hard CPU gets through every stage of the last spin, the boss included, within a few tries.
TEST_CASE(pack_the_last_spin_every_stage_is_beatable_by_a_hard_cpu) {
    const auto pack = finalePack();
    REQUIRE(pack.has_value());
    constexpr int kAttempts = 12;
    for (int stage = 1; stage <= static_cast<int>(pack->levels.size()); ++stage) {
        int clears = 0;
        for (int k = 0; k < kAttempts; ++k) clears += cpuClearsFinaleStage(*pack, stage, 1000u + static_cast<std::uint64_t>(stage * 37 + k)) ? 1 : 0;
        std::printf("the last spin, stage %d: a hard cpu cleared %d of %d\n", stage, clears, kAttempts);
        CHECK(clears >= 1);
    }
}
