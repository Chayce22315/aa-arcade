#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/PauseMenu.hpp"
#include "arcade/Presets.hpp"
#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

namespace spindle::arcade {

// The custom match screen (docs/RULES.md "Custom matches"): the saved presets, one preset's rules, and
// its rings. The menu works on its own copy of the presets; the app saves presets() on Save.
enum class PresetsPage { List, Edit, Rings };

enum class PresetsMenuEvent {
    Play,  // index: start a custom match on that preset (free play only)
    Save,  // presets() changed: write presets.ini
    Copy,  // index: put that preset's share code on the clipboard (and the share sheet on phones)
    Paste, // read the clipboard and hand it to paste()
    Close,
    Sound,
};

struct PresetsMenuAction {
    PresetsMenuEvent type = PresetsMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
    std::size_t index = 0;
};

inline constexpr int kPresetRoundSecondsStep = 5;
inline constexpr double kPresetScaleStep = 0.05;

class PresetsMenu {
public:
    PresetsMenu() = default;
    PresetsMenu(const PresetsMenu&) = delete; // rows refer to the presets inside
    PresetsMenu& operator=(const PresetsMenu&) = delete;

    // canPlay: free play is on (a custom match is free play only; the presets can be edited anyway).
    void open(Presets presets, bool canPlay);
    void setCanPlay(bool canPlay);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }

    void move(int delta);
    void adjust(int dir);
    void select();
    void back();
    void tap(int row, RowTap where);

    // A pasted share code: added as a new preset and opened for editing. False (and a message saying
    // why) for a code that is not a preset or when all kMaxPresets are taken.
    bool paste(std::string_view code);
    // A line under the rows ("code copied", why a paste failed); empty for none.
    void setMessage(std::string text) { message_ = std::move(text); }
    const std::string& message() const { return message_; }

    PresetsPage page() const { return page_; }
    const Presets& presets() const { return presets_; }
    // The preset on the edit and rings pages (nullopt on the list).
    std::optional<std::size_t> editing() const;
    bool canPlay() const { return canPlay_; }
    const menus::MenuPage& menu() const { return menu_; }
    std::vector<PresetsMenuAction> takeEvents();

private:
    void build();
    void buildList(std::vector<menus::MenuItem>& rows);
    void buildEdit(std::vector<menus::MenuItem>& rows);
    void buildRings(std::vector<menus::MenuItem>& rows);
    void show(PresetsPage page, int cursor);
    // Writes a changed copy of the edited preset back (normalized, its name kept unique).
    void change(MatchPreset p);
    void leaveEdit();
    // Applies a page change a row asked for, once the row's callback has returned (the rows are rebuilt).
    void settle();
    void emit(PresetsMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove, std::size_t index = 0) { events_.push_back({e, s, index}); }

    bool open_ = false;
    bool canPlay_ = false;
    double time_ = 0.0;
    Presets presets_;
    PresetsPage page_ = PresetsPage::List;
    std::size_t index_ = 0; // the preset on the edit and rings pages
    bool dirty_ = false;    // the edited preset changed since it was opened
    bool confirmDelete_ = false;
    struct Goto {
        PresetsPage page = PresetsPage::List;
        int cursor = 0;
    };
    std::optional<Goto> goto_;
    std::string message_;
    menus::MenuPage menu_;
    std::vector<PresetsMenuAction> events_;
};

// "all", "none" or "5 of 11".
std::string presetRingsSummary(const MatchPreset& p);
// A short line for the list: "battle  3 tries  45 s".
std::string presetSummary(const MatchPreset& p);

} // namespace spindle::arcade
