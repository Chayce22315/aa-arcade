#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "audio/SoundId.hpp"
#include "config/Settings.hpp"
#include "menus/MenuModel.hpp"
#include "render/Theme.hpp"

namespace spindle::arcade {

// Where a tap landed on a menu row: the label, or the left or right half of the value.
enum class RowTap { Label, ValueLeft, ValueRight };

// Where a touch menu's rows were drawn in the last frame (screen pixels), for taps.
struct MenuRowHit {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    float valueX = 0.0f; // the value column starts here (its left half steps down)
    int index = 0;
};
using MenuHits = std::vector<MenuRowHit>;
// The row under a tap (screen pixels) and which part of it was hit.
std::optional<std::pair<int, RowTap>> hitRow(const MenuHits& hits, float x, float y);

// One tap on a touch menu (pause, practice setup): the row becomes the selection, an action row runs
// at once, a value row steps (down from its value's left half, up from anywhere else). Returns whether
// anything changed; moved says whether the selection moved.
bool tapMenuRow(menus::MenuPage& page, int row, RowTap where, bool& moved);

// What the pause menu pauses, and so which rows it offers (docs/RULES.md "Pause").
struct PauseContext {
    bool canRestart = false;   // practice, test play, a free-play game
    bool practice = false;     // practice rows: rounds, slow motion, aim guide
    bool testPlay = false;     // leaving goes back to the level editor
    bool touch = false;        // phones: the vibration rows
    bool phoneVibrates = false;
    // A menu over a match that keeps running (online rooms): no restart, and leaving is leaving the room.
    bool live = false;
    // The themes on offer now (unlocked ones, in order); empty: no theme row.
    std::vector<render::ThemeId> themes;
    // Christmas dresses a cabinet whose looks were never picked: festive and candy canes (docs/DECISIONS.md).
    bool eventLooks = false;
    bool aimGuide = true;      // practice toggles as they are now
    bool slowMotion = false;
};

enum class PauseEventType {
    Resume,          // close the menu and count back in
    Restart,         // start the match (or practice attempt) over
    Quit,            // leave the match
    PreviousRound,   // practice
    NextRound,       // practice
    PracticeOptions, // practice: aimGuide() / slowMotion() changed
    PreviewVolumes,  // a volume changed: hear settings().audio now
    PreviewFeedback, // a feedback setting changed: feel settings().feedback now
    PreviewTheme,    // the theme changed: draw in settings().appearance.theme now
    Sound            // a menu sound to play
};

struct PauseEvent {
    PauseEventType type = PauseEventType::Resume;
    audio::SoundId sound = audio::SoundId::MenuMove;
};

enum class PausePage { Main, Options, HowTo, ConfirmRestart, ConfirmQuit };

// The pause menu's rows and what they do (the screen draws it, the app routes input and events).
// Options edit a copy of the settings; the app commits it when the menu closes.
class PauseMenu {
public:
    PauseMenu() = default;
    PauseMenu(const PauseMenu&) = delete; // rows refer to the settings copy inside
    PauseMenu& operator=(const PauseMenu&) = delete;

    void open(const PauseContext& context, const config::Settings& settings);
    void close();
    bool isOpen() const { return open_; }
    void update(double dt);
    double time() const { return time_; }         // since the menu opened
    double pageTime() const { return pageTime_; } // since the page appeared (rows slide in)

    // up/down move (wrapping), left/right change a value, select runs a row (or steps a value up),
    // back leaves a sub-page, or resumes from the main page.
    void move(int delta);
    void adjust(int dir);
    void select();
    void back();
    void tap(int row, RowTap where);

    PausePage page() const { return page_; }
    const menus::MenuPage& menu() const { return menu_; }
    const PauseContext& context() const { return context_; }
    const config::Settings& settings() const { return edit_; }
    // The theme row's value: the setting, or classic while the setting is a theme not on offer.
    render::ThemeId shownTheme() const;
    bool aimGuide() const { return context_.aimGuide; }
    bool slowMotion() const { return context_.slowMotion; }
    // The page's heading, and the question a confirm page asks.
    std::string heading() const;
    std::string question() const;
    static const std::vector<std::string>& howToLines();

    std::vector<PauseEvent> takeEvents();

private:
    void build(PausePage page);
    void after(); // switches to a page a row asked for (never from inside the row's own callback)
    void emit(PauseEventType type, audio::SoundId sound = audio::SoundId::MenuMove) { events_.push_back({type, sound}); }
    void sound(audio::SoundId id) { emit(PauseEventType::Sound, id); }
    menus::MenuItem action(std::string label, PauseEventType type);
    menus::MenuItem pageRow(std::string label, PausePage to);
    menus::MenuItem volume(std::string label, int& ref);
    menus::MenuItem toggle(std::string label, bool& ref, PauseEventType changed);

    bool open_ = false;
    double time_ = 0.0;
    double pageTime_ = 0.0;
    PauseContext context_;
    config::Settings edit_;
    PausePage page_ = PausePage::Main;
    PausePage pending_ = PausePage::Main;
    bool hasPending_ = false;
    menus::MenuPage menu_;
    std::vector<PauseEvent> events_;
};

} // namespace spindle::arcade
