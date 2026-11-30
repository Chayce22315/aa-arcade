// 1.2 phase D: the level editor's model - cursor, pins and rings, needles, spin, levels, undo and redo,
// validation and saving.

#include <cmath>
#include <string>

#include "Test.hpp"
#include "arcade/LevelEditor.hpp"
#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"

using namespace spindle;
using arcade::EditorTool;
using arcade::LevelEditor;
using arcade::SpinField;
using collision::angularDistance;

namespace {
constexpr double kDeg = gameplay::geom::kPi / 180.0;
}

TEST_CASE(editor_starts_with_a_playable_level_and_toggles_pins_at_the_cursor) {
    LevelEditor e(LevelEditor::blankPack("mine"));
    CHECK_EQ(e.levelCount(), 1);
    CHECK(!e.problem().has_value());
    CHECK(!e.dirty());
    e.setCursor(30 * kDeg);
    CHECK(e.togglePin());
    REQUIRE(e.level().prepins.size() == 1u);
    CHECK(angularDistance(e.level().prepins[0], 30 * kDeg) < 1e-12);
    CHECK(e.dirty());
    // A second toggle near the pin (within its grab range) takes it out again.
    e.turnCursor(1 * kDeg);
    CHECK(e.togglePin());
    CHECK(e.level().prepins.empty());
    // The cursor wraps round the circle.
    e.setCursor(350 * kDeg);
    e.turnCursor(20 * kDeg);
    CHECK(angularDistance(e.cursor(), 10 * kDeg) < 1e-9);
}

TEST_CASE(editor_validation_flags_pins_too_close_together) {
    LevelEditor e;
    e.setCursor(0.0);
    e.togglePin();
    e.setCursor(36 * kDeg);
    e.togglePin();
    CHECK(!e.problem().has_value());
    // 6 degrees from the 36 degree pin: outside its grab range (so it is added), but closer than
    // pre-placed needles may be.
    e.setCursor(42 * kDeg);
    e.togglePin();
    CHECK_EQ(e.level().prepins.size(), 3u);
    CHECK(e.problem().has_value());
    CHECK(e.packProblem().value_or("").starts_with("level 1"));
    CHECK(e.undo());
    CHECK(!e.problem().has_value());
}

TEST_CASE(editor_rings_needles_and_spin) {
    LevelEditor e;
    e.setTool(EditorTool::Rings);
    e.stepRingKind(1);
    CHECK(e.ringKind() == gameplay::PowerupKind::Skip);
    e.setCursor(90 * kDeg);
    CHECK(e.act());
    REQUIRE(e.level().pickups.size() == 1u);
    CHECK(e.level().pickups[0].kind == gameplay::PowerupKind::Skip);
    CHECK(e.act()); // again on the same spot: removed
    CHECK(e.level().pickups.empty());

    e.setTool(EditorTool::Needles);
    const int before = e.level().launchCount;
    CHECK(e.adjust(1));
    CHECK_EQ(e.level().launchCount, before + 1);
    CHECK(!e.setNeedles(0) || e.level().launchCount == 1);
    CHECK(e.setNeedles(500) && e.level().launchCount == gameplay::defaultLimits().maxLaunch);
    CHECK(e.problem().has_value()); // that many needles cannot fit round the circle
    CHECK(e.setNeedles(8));

    e.setTool(EditorTool::Spin);
    const double speed = e.level().rotation.segments[0].targetSpeed;
    CHECK(e.adjustSpin(SpinField::Speed, 1));
    CHECK_NEAR(e.level().rotation.segments[0].targetSpeed, speed + LevelEditor::kSpeedStep * kDeg, 1e-9);
    CHECK_NEAR(e.level().rotation.initialSpeed, e.level().rotation.segments[0].targetSpeed, 1e-12); // starts at it
    CHECK(e.act()); // adds a segment (a copy, after the selected one)
    CHECK_EQ(e.level().rotation.segments.size(), 2u);
    CHECK_EQ(e.segment(), 1);
    CHECK(e.adjustSpin(SpinField::Speed, -30)); // any negative step is one step
    CHECK(e.adjustSpin(SpinField::Hold, -1));
    CHECK(e.adjustSpin(SpinField::Ramp, 1));
    CHECK(e.removeSegment());
    CHECK(!e.removeSegment()); // never the last one
    CHECK(!e.problem().has_value());
}

TEST_CASE(editor_levels_add_duplicate_move_delete) {
    LevelEditor e;
    e.setCursor(0.0);
    e.togglePin();
    CHECK(e.duplicateLevel());
    CHECK_EQ(e.levelCount(), 2);
    CHECK_EQ(e.levelIndex(), 1);
    CHECK_EQ(e.level().prepins.size(), 1u);
    CHECK(e.addLevel());
    CHECK_EQ(e.levelIndex(), 2);
    CHECK(e.level().prepins.empty());
    CHECK(e.moveLevel(-1));
    CHECK_EQ(e.levelIndex(), 1);
    CHECK(e.level().prepins.empty());
    CHECK_EQ(e.pack().levels[1].round, 2);
    e.stepLevel(2); // wraps
    CHECK_EQ(e.levelIndex(), 0);
    CHECK(e.deleteLevel());
    CHECK(e.deleteLevel());
    CHECK(!e.deleteLevel()); // never the last one
    CHECK_EQ(e.levelCount(), 1);
}

TEST_CASE(editor_undo_and_redo_walk_every_change) {
    LevelEditor e;
    CHECK(!e.canUndo());
    e.setCursor(0.0);
    e.togglePin();
    e.setCursor(90 * kDeg);
    e.togglePin();
    e.addLevel();
    CHECK_EQ(e.levelCount(), 2);
    CHECK(e.undo());
    CHECK_EQ(e.levelCount(), 1);
    CHECK(e.undo());
    CHECK_EQ(e.level().prepins.size(), 1u);
    CHECK(e.redo());
    CHECK_EQ(e.level().prepins.size(), 2u);
    e.setCursor(180 * kDeg);
    e.togglePin(); // a new change clears the redo stack
    CHECK(!e.canRedo());
    for (int i = 0; i < 80; ++i) e.adjust(0), e.setNeedles(2 + i % 20); // more changes than the stack holds
    int undos = 0;
    while (e.undo()) ++undos;
    CHECK_EQ(undos, static_cast<int>(LevelEditor::kUndoDepth));
}

TEST_CASE(editor_saves_a_pack_that_loads_back) {
    LevelEditor e(LevelEditor::blankPack("round trip"));
    e.setCursor(45 * kDeg);
    e.togglePin();
    e.setTool(EditorTool::Rings);
    e.setCursor(200 * kDeg);
    e.act();
    e.addLevel();
    e.setName("Round Trip 2");
    std::string err;
    const auto back = gameplay::parseLevelPack(e.serialized(), gameplay::defaultLimits(), &err);
    if (!back) test::fail(__FILE__, __LINE__, err);
    REQUIRE(back.has_value());
    CHECK_EQ(back->name, std::string("Round Trip 2"));
    CHECK_EQ(back->levels.size(), 2u);
    CHECK_EQ(back->levels[0].prepins.size(), 1u);
    CHECK_EQ(back->levels[0].pickups.size(), 1u);
    CHECK(e.dirty());
    e.markSaved();
    CHECK(!e.dirty());
    CHECK_EQ(gameplay::packFileName(e.pack().name), std::string("round-trip-2"));
}
