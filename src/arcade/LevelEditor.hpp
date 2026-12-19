#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gameplay/LevelPack.hpp"

// The level editor's model (docs/RULES.md "Level editor"): a pack being edited, the level shown, a
// cursor angle on the circle and the tool in hand. Every change goes through here, so undo, redo and
// validation work the same from keys, a pad or touch. Pure code: no SDL, no files.
namespace spindle::arcade {

enum class EditorTool { Pins, Rings, Needles, Spin };
inline constexpr int kEditorToolCount = 4;
std::string_view editorToolName(EditorTool t);

// The three numbers of a spin segment the editor adjusts.
enum class SpinField { Speed, Ramp, Hold };

class LevelEditor {
public:
    static constexpr std::size_t kUndoDepth = 50;
    static constexpr double kSpeedStep = 10.0; // degrees per second
    static constexpr double kRampStep = 0.05;  // seconds
    static constexpr double kHoldStep = 0.1;   // seconds

    // Starts from a pack (an empty pack gets one plain level).
    explicit LevelEditor(gameplay::LevelPack pack = {});
    // A new pack: one plain level, the given name.
    static gameplay::LevelPack blankPack(std::string_view name);
    static gameplay::LevelDef blankLevel();

    const gameplay::LevelPack& pack() const { return pack_; }
    int levelIndex() const { return index_; }
    int levelCount() const { return static_cast<int>(pack_.levels.size()); }
    const gameplay::LevelDef& level() const { return pack_.levels[static_cast<std::size_t>(index_)]; }

    // Levels.
    void selectLevel(int index);
    void stepLevel(int dir); // next / previous, wrapping
    bool addLevel();         // a plain level after this one (false at kMaxPackLevels)
    bool duplicateLevel();   // a copy after this one
    bool insertLevel(const gameplay::LevelDef& level); // a given level (a pasted code) after this one
    bool deleteLevel();      // never the last one
    bool moveLevel(int dir); // swaps with its neighbour

    // The cursor: an angle relative to the circle, as pins are stored.
    double cursor() const { return cursor_; }
    void setCursor(double radians);
    void turnCursor(double radians);

    EditorTool tool() const { return tool_; }
    void setTool(EditorTool t) { tool_ = t; }
    void stepTool(int dir);

    // The tool's main action at the cursor ("fire"): pins and rings toggle; needles add one; spin adds a
    // segment. Returns whether anything changed.
    bool act();
    // The tool's adjust ("up/down" on the panel): ring kind, needle count, the selected spin number.
    bool adjust(int dir);

    bool togglePin();  // removes the pin under the cursor, or adds one there
    bool toggleRing(); // removes the ring under the cursor, or adds one of ringKind() there
    gameplay::PowerupKind ringKind() const { return ringKind_; }
    void stepRingKind(int dir);
    bool setNeedles(int count);

    // Spin segments.
    int segment() const { return segment_; }
    void stepSegment(int dir);
    SpinField spinField() const { return field_; }
    void stepSpinField(int dir);
    bool addSegment();    // a copy of the selected one, after it
    bool removeSegment(); // never the last one
    bool adjustSpin(SpinField field, int dir);

    void setName(std::string_view name);

    // Validation of the level shown (nullopt = playable), and of the whole pack.
    std::optional<std::string> problem() const;
    std::optional<std::string> packProblem() const; // "level N: ..." for the first bad one

    bool undo();
    bool redo();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }

    // Saving: the text to write, and whether anything changed since the last save.
    std::string serialized() const { return gameplay::serializeLevelPack(pack_); }
    bool dirty() const { return dirty_; }
    void markSaved() { dirty_ = false; }

private:
    struct Snapshot {
        gameplay::LevelPack pack;
        int index = 0;
        int segment = 0;
    };
    gameplay::LevelDef& edit(); // records an undo step, then the level to change
    void remember();
    void clampSelection();
    double grabRange() const; // a pin or ring this close to the cursor is "under" it

    gameplay::LevelPack pack_;
    gameplay::LevelLimits limits_;
    int index_ = 0;
    double cursor_ = 0.0;
    EditorTool tool_ = EditorTool::Pins;
    gameplay::PowerupKind ringKind_ = gameplay::PowerupKind::Shield;
    int segment_ = 0;
    SpinField field_ = SpinField::Speed;
    std::vector<Snapshot> undo_, redo_;
    bool dirty_ = false;
};

} // namespace spindle::arcade
