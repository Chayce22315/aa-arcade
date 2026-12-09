#include <cmath>
#include <cstdint>

#include "Test.hpp"
#include "collision/Collision.hpp"
#include "gameplay/AimGuide.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/Playfield.hpp"
#include "gameplay/Rotor.hpp"

using namespace spindle::gameplay;
using spindle::collision::wrapAngle;

namespace {

LevelDef aimLevel(int launch, double speed, std::vector<double> prepins = {}) {
    LevelDef d;
    d.launchCount = launch;
    d.prepins = std::move(prepins);
    d.rotation.initialSpeed = speed;
    d.rotation.segments = {{speed, 0.0, 30.0}};
    return d;
}

// One match-style tick: advance the rotor, fire if asked, step the field.
void playTick(Playfield& f, Rotor& rotor, std::uint64_t& tick, bool fire) {
    ++tick;
    const double before = rotor.state().angle;
    rotor.advance(geom::kTickSeconds);
    const double delta = wrapAngle(rotor.state().angle - before);
    if (fire) f.fire(tick);
    f.step(tick, geom::kTickSeconds, before, delta);
}

} // namespace

TEST_CASE(would_collide_checks_the_minimum_gap) {
    Playfield f;
    f.begin(aimLevel(3, 1.0, {0.0}), makeFieldConfig(1.0));
    const double gap = f.minSeparation();
    CHECK(f.wouldCollide(0.0));
    CHECK(f.wouldCollide(gap * 0.5));
    CHECK(f.wouldCollide(-gap * 0.9));
    CHECK(f.wouldCollide(geom::kTwoPi + gap * 0.2)); // wraps
    CHECK(!f.wouldCollide(gap * 1.5));
    CHECK(!f.wouldCollide(geom::kPi));
}

TEST_CASE(would_collide_on_an_empty_circle_is_false) {
    Playfield f;
    f.begin(aimLevel(3, 1.0), makeFieldConfig(1.0));
    for (int i = 0; i < 16; ++i) CHECK(!f.wouldCollide(i * geom::kTwoPi / 16.0));
}

TEST_CASE(would_collide_includes_the_twin_spot) {
    // A still rotor: every needle lands at the attach angle, where a twin ring waits.
    LevelDef level = aimLevel(4, 0.0);
    level.pickups = {{geom::kAttachAngle, PowerupKind::Twin}};
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, makeFieldConfig(1.0));
    const double first = wrapAngle(geom::kAttachAngle);
    CHECK(!f.wouldCollide(first + geom::kPi)); // no twin yet: the opposite side is free
    std::uint64_t tick = 0;
    playTick(f, rotor, tick, true);
    for (int i = 0; i < geom::kTickRate && f.inFlight() > 0; ++i) playTick(f, rotor, tick, false);
    REQUIRE(f.placed() == 1);
    REQUIRE(f.twinArmed());
    CHECK(f.wouldCollide(first + geom::kPi));            // its twin would land on the first needle
    CHECK(!f.wouldCollide(first + geom::kPi / 2.0));     // both spots free
    CHECK(f.wouldCollide(first));                         // the spot itself is taken
}

TEST_CASE(preview_matches_the_real_landing) {
    const LevelDef level = aimLevel(6, 2.3, {0.4, 2.9});
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, makeFieldConfig(1.0));
    std::uint64_t tick = 0;
    for (int i = 0; i < 37; ++i) playTick(f, rotor, tick, false);
    const ThrowPreview p = previewThrow(f, rotor, tick);
    REQUIRE(p.valid);
    CHECK(!p.touches);
    CHECK(p.ticks > 0);
    playTick(f, rotor, tick, true);
    for (int i = 0; i < kPreviewTickLimit && f.inFlight() > 0; ++i) playTick(f, rotor, tick, false);
    REQUIRE(f.status() == FieldStatus::Playing);
    REQUIRE(f.attached().size() == 3);
    CHECK(std::fabs(f.attached().back().angle - p.relAngle) < 1e-12);
}

TEST_CASE(preview_sees_a_touch_coming) {
    // A still rotor with a needle already at the landing spot.
    const LevelDef level = aimLevel(3, 0.0, {geom::kAttachAngle});
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, makeFieldConfig(1.0));
    const ThrowPreview p = previewThrow(f, rotor, 0);
    REQUIRE(p.valid);
    CHECK(p.touches);
    CHECK(f.wouldCollide(p.relAngle));
    std::uint64_t tick = 0;
    playTick(f, rotor, tick, true);
    for (int i = 0; i < kPreviewTickLimit && f.status() == FieldStatus::Playing; ++i) playTick(f, rotor, tick, false);
    CHECK(f.status() == FieldStatus::Failed);
}

TEST_CASE(preview_is_invalid_while_the_launcher_reloads) {
    const LevelDef level = aimLevel(4, 1.0);
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, makeFieldConfig(1.0));
    std::uint64_t tick = 0;
    playTick(f, rotor, tick, true);
    REQUIRE(f.inFlight() == 1);
    CHECK(!previewThrow(f, rotor, tick).valid); // fired a tick ago: the launcher is not ready
    Playfield done;
    CHECK(!previewThrow(done, rotor, tick).valid); // not playing at all
}

TEST_CASE(preview_leaves_the_real_field_alone) {
    const LevelDef level = aimLevel(4, 1.5, {1.0});
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, makeFieldConfig(1.0));
    const auto before = rotor.state().angle;
    (void)previewThrow(f, rotor, 0);
    CHECK_EQ(f.needlesLeft(), 4);
    CHECK_EQ(f.inFlight(), 0);
    CHECK(rotor.state().angle == before);
}
