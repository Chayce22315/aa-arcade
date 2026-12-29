#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

namespace spindle::arcade {

// What the extras screen offers (docs/RULES.md "Extras"). The app decides which rows exist and which
// are open right now; the order here is the order on screen.
enum class ExtrasRow {
    Infinite,
    BossRush,
    Finale,
    Championship,
    CustomMatch, // play and edit the match presets
    Watch,
    Records,
    Statistics,
    Archives,
    Story,
    Packs,
    Backup,
    Turf, // spindle plus: four players, one circle
    BigSpindle, // spindle plus: co-op boss
    Credits,
};

std::string_view extrasRowName(ExtrasRow row);
std::string_view extrasRowBlurb(ExtrasRow row);

// One row as the app offers it: closed rows stay on screen with the reason ("needs free play").
struct ExtrasEntry {
    ExtrasRow row = ExtrasRow::Infinite;
    bool open = true;
    std::string note; // right-hand value: why it is closed, or a short status ("best 12 400")
};

enum class ExtrasMenuEvent { Choose, Close, Sound };

struct ExtrasMenuAction {
    ExtrasMenuEvent type = ExtrasMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
    ExtrasRow row = ExtrasRow::Infinite; // Choose: the row picked
};

// The extras screen: the games and pages outside the vote. The app opens it from the attract screen
// (X, the phone's gear page, a gamepad's back held a second) and acts on Choose.
class ExtrasMenu {
public:
    ExtrasMenu() = default;
    ExtrasMenu(const ExtrasMenu&) = delete; // rows refer to the entries inside
    ExtrasMenu& operator=(const ExtrasMenu&) = delete;

    // select: the row to put the cursor on (the first row when it is not offered).
    void open(std::vector<ExtrasEntry> entries, ExtrasRow select = ExtrasRow::Infinite);
    // The same rows with new notes and states, the cursor kept (free play switched on, say).
    void refresh(std::vector<ExtrasEntry> entries);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }

    void move(int delta);
    void select();
    void back();
    void tap(int row);

    const menus::MenuPage& menu() const { return menu_; }
    const std::vector<ExtrasEntry>& entries() const { return entries_; }
    // The entry under the cursor (nullptr when nothing is offered).
    const ExtrasEntry* current() const;
    std::vector<ExtrasMenuAction> takeEvents();

private:
    void build();
    void sortRows();
    void emit(ExtrasMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove, ExtrasRow row = ExtrasRow::Infinite) {
        events_.push_back({e, s, row});
    }

    bool open_ = false;
    double time_ = 0.0;
    std::vector<ExtrasEntry> entries_;
    menus::MenuPage menu_;
    std::vector<ExtrasMenuAction> events_;
};

} // namespace spindle::arcade
