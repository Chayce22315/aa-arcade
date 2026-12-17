// 1.3: custom match presets (limits, presets.ini, SPP1 codes, how a preset sets up a match).

#include <cmath>
#include <limits>
#include <string>

#include "Test.hpp"
#include "arcade/Presets.hpp"
#include "arcade/ShareCode.hpp"
#include "config/IniDocument.hpp"
#include "config/Settings.hpp"

using namespace spindle;
using namespace spindle::arcade;
using gameplay::ModeId;
using gameplay::PowerupKind;

namespace {

MatchPreset fancy() {
    MatchPreset p;
    p.name = "fast hands";
    p.mode = ModeId::Blitz;
    p.tries = 5;
    p.roundSeconds = 30;
    p.startRound = 7;
    p.speed = 1.35;
    p.needleSpeed = 1.75;
    p.rings = {PowerupKind::Gold, PowerupKind::Shield};
    p.fireMeter = false;
    p.bossRounds = true;
    return p;
}

} // namespace

TEST_CASE(presets_default_to_the_settings_defaults) {
    const config::Settings s;
    const MatchPreset p;
    CHECK_EQ(p.tries, s.gameplay.tries);
    CHECK_EQ(p.roundSeconds, s.gameplay.roundTimeLimit);
    CHECK_EQ(p.startRound, s.gameplay.startRound);
    CHECK_EQ(p.speed, s.gameplay.rotationSpeedScale);
    CHECK_EQ(p.needleSpeed, s.gameplay.needleSpeedScale);
    CHECK_EQ(p.fireMeter, s.gameplay.fireMeter);
    CHECK(p.rings == gameplay::parsePowerupList(s.gameplay.powerupTypes));
    CHECK(normalizedPreset(p) == p);
}

TEST_CASE(presets_modes_and_names) {
    for (ModeId m : gameplay::kVoteModes) CHECK_EQ(presetModeAllowed(m), m != ModeId::Daily);
    CHECK(!presetModeAllowed(ModeId::Infinite));
    CHECK(!presetModeAllowed(ModeId::BossRush));
    CHECK_EQ(sanitizePresetName("  fast\tand  furious!!  "), std::string("fast and furious"));
    CHECK_EQ(sanitizePresetName("a=b;c#d[e]|f"), std::string("a b c d e f"));
    CHECK_EQ(sanitizePresetName("\x01\x7f\xc3\xa9"), std::string("preset"));
    CHECK_EQ(sanitizePresetName(""), std::string("preset"));
}

TEST_CASE(presets_clamp_every_value) {
    MatchPreset p;
    p.tries = 0;
    p.roundSeconds = 5;
    p.startRound = 0;
    p.speed = 0.1;
    p.needleSpeed = std::numeric_limits<double>::quiet_NaN();
    p.rings = {PowerupKind::Twin, PowerupKind::Present, PowerupKind::Shield, PowerupKind::Twin};
    MatchPreset n = normalizedPreset(p);
    CHECK_EQ(n.tries, kPresetMinTries);
    CHECK_EQ(n.roundSeconds, kPresetMinRoundSeconds);
    CHECK_EQ(n.startRound, kPresetMinStartRound);
    CHECK_EQ(n.speed, kPresetMinScale);
    CHECK_EQ(n.needleSpeed, 1.0);
    CHECK(n.rings == (std::vector<PowerupKind>{PowerupKind::Shield, PowerupKind::Twin}));
    p.tries = 50;
    p.roundSeconds = 999;
    p.startRound = 99;
    p.speed = 1.23456;
    p.needleSpeed = 3.0;
    n = normalizedPreset(p);
    CHECK_EQ(n.tries, kPresetMaxTries);
    CHECK_EQ(n.roundSeconds, kPresetMaxRoundSeconds);
    CHECK_EQ(n.startRound, kPresetMaxStartRound);
    CHECK_NEAR(n.speed, 1.235, 1e-12);
    CHECK_EQ(n.needleSpeed, kPresetMaxScale);
}

TEST_CASE(presets_hold_eight_with_unique_names) {
    Presets ps;
    CHECK(ps.add(fancy()) == std::optional<std::size_t>(0));
    CHECK(ps.add(fancy()) == std::optional<std::size_t>(1));
    CHECK_EQ(ps.at(1).name, std::string("fast hands 2"));
    MatchPreset daily = fancy();
    daily.mode = ModeId::Daily;
    CHECK(!ps.add(daily).has_value());
    MatchPreset longName = fancy();
    longName.name = "sixteen chars ok";
    CHECK(ps.add(longName).has_value());
    CHECK(ps.add(longName).has_value());
    CHECK_EQ(ps.at(3).name, std::string("sixteen chars 2"));
    while (!ps.full()) CHECK(ps.add(MatchPreset{}).has_value());
    CHECK_EQ(ps.size(), kMaxPresets);
    CHECK(!ps.add(MatchPreset{}).has_value());
    CHECK(ps.find("FAST HANDS") == std::optional<std::size_t>(0));

    MatchPreset renamed = fancy();
    renamed.name = "Fast Hands 2"; // taken by preset 1, so preset 0 gets another number
    CHECK(ps.replace(0, renamed));
    CHECK_EQ(ps.at(0).name, std::string("Fast Hands 3"));
    CHECK(!ps.replace(0, daily));
    CHECK(!ps.replace(99, fancy()));
    CHECK(ps.remove(1));
    CHECK(!ps.remove(99));
    CHECK_EQ(ps.size(), kMaxPresets - 1);
}

TEST_CASE(presets_round_trip_through_presets_ini) {
    Presets ps;
    ps.add(fancy());
    MatchPreset gauntlet;
    gauntlet.name = "no rings";
    gauntlet.mode = ModeId::Gauntlet;
    gauntlet.rings.clear();
    gauntlet.bossRounds = false;
    ps.add(gauntlet);
    const Presets back = Presets::parse(config::IniDocument::parse(ps.serialize()));
    CHECK(back == ps);
    CHECK(back.at(1).rings.empty());
    CHECK(Presets::parse(config::IniDocument::parse("")).empty());
}

TEST_CASE(presets_ini_with_bad_values_is_clamped_or_dropped) {
    const char* text = R"([Preset 1]
name = daily is not a preset
mode = daily

[Preset 2]
name = unknown mode
mode = nope

[Preset 3]
name = sloppy
mode = BLITZ
tries = abc
speed = 9
needle_speed = -1
round_seconds = 99999999999999999999
rings = gold, present, bogus
fire_meter = maybe
boss_rounds = yes

[Preset 4]
name = no mode

[Preset 5]
name = sloppy
mode = race
)";
    const Presets ps = Presets::parse(config::IniDocument::parse(text));
    REQUIRE(ps.size() == 2);
    const MatchPreset& p = ps.at(0);
    CHECK_EQ(p.name, std::string("sloppy"));
    CHECK(p.mode == ModeId::Blitz);
    CHECK_EQ(p.tries, 3);
    CHECK_EQ(p.speed, kPresetMaxScale);
    CHECK_EQ(p.needleSpeed, kPresetMinScale);
    CHECK_EQ(p.roundSeconds, MatchPreset{}.roundSeconds); // not a number it can read: the default
    CHECK(p.rings == (std::vector<PowerupKind>{PowerupKind::Gold}));
    CHECK(p.fireMeter);
    CHECK(p.bossRounds);
    CHECK_EQ(ps.at(1).name, std::string("sloppy 2"));
    CHECK(ps.at(1).mode == ModeId::Race);
}

TEST_CASE(presets_travel_as_codes) {
    const auto code = presetShareCode(fancy());
    REQUIRE(code.has_value());
    CHECK(code->starts_with("SPP1-"));
    CHECK(code->size() <= kMaxShareCode);
    std::string err;
    const auto back = presetFromShareCode(*code, &err);
    REQUIRE(back.has_value());
    CHECK(*back == normalizedPreset(fancy()));

    const auto daily = encodeShareCode(kPresetCodePrefix, "name=x\nmode=daily\n");
    REQUIRE(daily.has_value());
    CHECK(!presetFromShareCode(*daily, &err).has_value());
    CHECK_EQ(err, std::string("the preset's game mode is not available"));
    const auto level = encodeShareCode(kLevelCodePrefix, "name=x");
    CHECK(!presetFromShareCode(*level, &err).has_value());
    CHECK_EQ(err, std::string("that is a level code, not a preset code"));
}

TEST_CASE(presets_set_up_the_match) {
    gameplay::MatchConfig c;
    c.mode = gameplay::modeRules(ModeId::Battle);
    c.readyDelay = 2.5;
    applyPreset(fancy(), c);
    CHECK(c.mode.id == ModeId::Blitz);
    CHECK_EQ(c.mode.clockSeconds, gameplay::kBlitzSeconds);
    CHECK(c.mode.bossRounds); // the preset turns them on even in blitz
    CHECK_EQ(c.tries, 5);
    CHECK_EQ(c.roundTimeLimit, 30.0);
    CHECK_EQ(c.startRound, 7);
    CHECK_EQ(c.rotationScale, 1.35);
    CHECK_EQ(c.needleScale, 1.75);
    CHECK(c.powerups == (std::vector<PowerupKind>{PowerupKind::Shield, PowerupKind::Gold}));
    CHECK(!c.fireMeter);
    CHECK_EQ(c.readyDelay, 2.5); // not a preset's business

    // The gauntlet keeps the stage count the arcade gave it and starts at its first stage.
    gameplay::MatchConfig g;
    g.mode = gameplay::modeRules(ModeId::Gauntlet);
    g.mode.target = 7;
    MatchPreset p = fancy();
    p.mode = ModeId::Gauntlet;
    p.bossRounds = false;
    applyPreset(p, g);
    CHECK_EQ(g.mode.target, 7);
    CHECK_EQ(g.startRound, 1);
    CHECK(!g.mode.bossRounds);

    // One shot still forces its single try in the match.
    gameplay::MatchConfig o;
    p.mode = ModeId::OneShot;
    applyPreset(p, o);
    CHECK_EQ(o.mode.forcedTries, 1);
    CHECK_EQ(o.tries, 5);
}
