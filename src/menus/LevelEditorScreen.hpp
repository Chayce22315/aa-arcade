#pragma once

#include <optional>
#include <string>
#include <vector>

#include "arcade/HoldRepeat.hpp"
#include "arcade/LevelEditor.hpp"
#include "gameplay/Rotor.hpp"
#include "input/InputSystem.hpp"
#include "menus/ServiceMenu.hpp"
#include "render/Layout.hpp"
#include "render/Renderer2D.hpp"

// The level editor screen (docs/RULES.md "Level editor"): the circle with its pins and rings and a
// cursor needle, the tool panel on the right, and the pack's levels across the top. Station 1 turns the
// cursor and fires; the menu keys work the panel; on a phone, tap the circle to place and tap the rows.
// Test play hands the level to the arcade (one human, alone) and comes back with the result.
namespace spindle::menus {

class LevelEditorScreen {
public:
    enum class Row {
        Pack,
        Level,
        Tool,
        Kind,
        Needles,
        Segment,
        Speed,
        Ramp,
        Hold,
        Preview,
        NewLevel,
        CopyLevel,
        DeleteLevel,
        MoveLevel,
        CopyCode,  // the level as a share code, onto the clipboard
        PasteCode, // a level code from the clipboard, as a new level after this one
        Undo,
        Redo,
        TestPlay,
        Save,
        UseInGauntlet,
        Load,
        Exit
    };

    explicit LevelEditorScreen(ServiceHost& host);

    void open();
    // Opens on a given pack (the pack browser's "edit it"): it is edited from there, saved under its name.
    void openPack(gameplay::LevelPack pack);
    void close();
    bool isOpen() const { return open_; }
    bool testPlaying() const { return testing_; }
    // While editing (not during a test play).
    void update(const input::TickInput& in, double dt);
    // The arcade's test play is over: back to the editor with its result.
    void testPlayDone(const arcade::ArcadeMachine::TestPlayResult& r);
    void draw(render::Renderer2D& r, const render::ScreenLayout& layout, double time);

    // For the self-test.
    arcade::LevelEditor& editor() { return editor_; }
    const std::vector<Row>& rows() const { return rows_; }
    Row selectedRow() const { return rows_[static_cast<std::size_t>(std::min(selected_, static_cast<int>(rows_.size()) - 1))]; }
    bool selectRow(Row row);
    void activate(); // the selected row's action (select / start)
    void adjust(int dir);
    void pressBack(); // Android's back button: cancels the name, or leaves (twice with unsaved changes)
    const std::string& message() const { return message_; }
    bool naming() const { return naming_; }

private:
    void rebuildRows();
    void say(std::string text);
    std::string rowLabel(Row row) const;
    std::string rowValue(Row row) const;
    bool rowAdjusts(Row row) const;
    void back();
    void startTestPlay();
    bool save(bool quiet = false);
    void tickNaming(const input::TickInput& in, double dt);
    void handleTaps(const input::TickInput& in);

    ServiceHost& host_;
    arcade::LevelEditor editor_;
    bool open_ = false;
    bool testing_ = false;
    bool naming_ = false;
    std::string nameDraft_;
    int nameCursor_ = 0;
    std::vector<Row> rows_;
    int selected_ = 0;
    std::string message_;
    double messageTime_ = 0.0;
    bool exitArmed_ = false; // unsaved changes: a second exit leaves without saving
    bool preview_ = false;   // the circle turns as the level would
    std::optional<gameplay::Rotor> rotor_;
    int previewLevel_ = -1;
    arcade::HoldRepeat left_, right_;
    double turnHeld_ = 0.0;
    int loadChoice_ = 0;
    // Last drawn geometry, for taps (screen pixels).
    render::Vec2 centre_{};
    float radius_ = 0.0f;
    std::vector<std::pair<render::Rect, Row>> rowRects_;
    render::ScreenLayout layout_{};
};

} // namespace spindle::menus
