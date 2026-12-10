#pragma once

#include <optional>
#include <string>
#include <vector>

#include "arcade/PauseMenu.hpp"
#include "arcade/Practice.hpp"
#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

namespace spindle::arcade {

// A level pack practice can pick: its file name and how many stages it has.
struct PracticePack {
    std::string file;
    int stages = 0;
};

enum class PracticeMenuEvent { Start, Close, Sound };

struct PracticeMenuAction {
    PracticeMenuEvent type = PracticeMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
};

// The practice setup screen (docs/RULES.md "Practice"): what to practise and how. The app opens it
// from the title, the gear menu or Shift+P, and starts practice with setup() on Start.
class PracticeMenu {
public:
    PracticeMenu() = default;
    PracticeMenu(const PracticeMenu&) = delete; // rows refer to the setup inside
    PracticeMenu& operator=(const PracticeMenu&) = delete;

    // last: the session that just ended, shown next to the setup.
    void open(const PracticeSetup& setup, std::vector<PracticePack> packs, std::optional<PracticeStats> last = std::nullopt);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }

    void move(int delta);
    void adjust(int dir);
    void select();
    void back();
    void tap(int row, RowTap where);

    const menus::MenuPage& menu() const { return menu_; }
    const PracticeSetup& setup() const { return setup_; }
    const std::vector<PracticePack>& packs() const { return packs_; }
    const std::optional<PracticeStats>& last() const { return last_; }
    int stages() const; // the chosen pack's stage count (0 when there is none)
    std::vector<PracticeMenuAction> takeEvents();

private:
    void build();
    void emit(PracticeMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove) { events_.push_back({e, s}); }
    int packIndex() const;

    bool open_ = false;
    double time_ = 0.0;
    PracticeSetup setup_;
    std::vector<PracticePack> packs_;
    std::optional<PracticeStats> last_;
    menus::MenuPage menu_;
    std::vector<PracticeMenuAction> events_;
};

} // namespace spindle::arcade
