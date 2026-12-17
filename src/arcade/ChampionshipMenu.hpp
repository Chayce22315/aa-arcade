#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Championship.hpp"
#include "arcade/PauseMenu.hpp"
#include "arcade/Presets.hpp"
#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

namespace spindle::arcade {

// The world championship screen (docs/RULES.md "World championship"): the setup (how many, who, which
// mode), a human's initials, the "pass the cabinet" card before each heat, the bracket and the champion.
enum class ChampionshipPage { Setup, Entrants, Name, Next, Bracket, Winner };

enum class ChampionshipMenuEvent {
    Start,   // draw a championship from entrants() / heatMode() / preset()
    Play,    // play the next heat
    Abandon, // forget the championship in progress (or the finished one: a new one)
    Close,
    Sound,
};

struct ChampionshipMenuAction {
    ChampionshipMenuEvent type = ChampionshipMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
};

inline constexpr int kDefaultEntrants = 8;
inline constexpr std::size_t kInitials = 3;
// The letters a human's initials cycle through (a space ends them early).
inline constexpr std::string_view kInitialLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";

// The CPU entrant at a slot of the setup is called this (unique per slot).
std::string_view cpuEntrantName(std::size_t slot);
// "player", "cpu easy" .. "cpu expert".
std::string entrantKindName(const Entrant& e);

class ChampionshipMenu {
public:
    ChampionshipMenu() = default;
    ChampionshipMenu(const ChampionshipMenu&) = delete; // rows refer to the setup inside
    ChampionshipMenu& operator=(const ChampionshipMenu&) = delete;

    // current: the championship saved now (started or not). presets: the ones a championship can use
    // (their mode must be allowed). canPlay: free play is on.
    void open(const Championship& current, const Presets& presets, bool canPlay);
    // The championship changed (drawn, a heat played, abandoned): the right page for it.
    void show(const Championship& current, std::string message = {});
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

    ChampionshipPage page() const { return page_; }
    const menus::MenuPage& menu() const { return menu_; }
    const Championship& championship() const { return championship_; }
    // The setup.
    const std::vector<Entrant>& entrants() const { return entrants_; }
    gameplay::ModeId heatMode() const;
    std::optional<MatchPreset> preset() const;
    // The entrant whose initials the name page edits.
    std::size_t naming() const { return naming_; }
    const std::string& initials() const { return initials_; } // the name page's letters so far
    bool canPlay() const { return canPlay_; }
    const std::string& message() const { return message_; }
    std::vector<ChampionshipMenuAction> takeEvents();

private:
    void build();
    void buildSetup(std::vector<menus::MenuItem>& rows);
    void buildEntrants(std::vector<menus::MenuItem>& rows);
    void buildName(std::vector<menus::MenuItem>& rows);
    void buildNext(std::vector<menus::MenuItem>& rows);
    void buildBracket(std::vector<menus::MenuItem>& rows);
    void buildWinner(std::vector<menus::MenuItem>& rows);
    void go(ChampionshipPage page, int cursor);
    void settle();
    void resize(int n);
    void setKind(std::size_t i, int kind); // 0 = player, 1..4 = cpu easy..expert
    void emit(ChampionshipMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove) { events_.push_back({e, s}); }

    bool open_ = false;
    bool canPlay_ = false;
    double time_ = 0.0;
    ChampionshipPage page_ = ChampionshipPage::Setup;
    Championship championship_;
    std::vector<MatchPreset> presets_; // the usable ones
    std::vector<Entrant> entrants_;
    std::size_t mode_ = 0;              // index into the allowed modes
    std::optional<std::size_t> preset_; // index into presets_
    std::size_t naming_ = 0;
    std::string initials_;              // the name page's letters, kInitials of them
    bool confirmAbandon_ = false;
    std::string message_;
    struct Goto {
        ChampionshipPage page = ChampionshipPage::Setup;
        int cursor = 0;
    };
    std::optional<Goto> goto_;
    menus::MenuPage menu_;
    std::vector<ChampionshipMenuAction> events_;
};

} // namespace spindle::arcade
