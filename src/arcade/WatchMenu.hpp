#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "arcade/PauseMenu.hpp"
#include "audio/SoundId.hpp"
#include "config/Settings.hpp"
#include "gameplay/Modes.hpp"
#include "menus/MenuModel.hpp"

namespace spindle::arcade {

// The Extras screen's "watch" page (docs/RULES.md "Watch"): a CPU exhibition (a mode and two to four
// CPU skills) or a saved record game, then watched in the spectator view.
enum class WatchKind { Exhibition, Record };

// A record game that can be watched: its mode and whose it is.
struct WatchRecord {
    gameplay::ModeId mode = gameplay::ModeId::Battle;
    std::string name;
    std::int64_t score = 0;
};

enum class WatchMenuEvent { Start, Close, Sound };

struct WatchMenuAction {
    WatchMenuEvent type = WatchMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
};

inline constexpr int kMinWatchCpus = 2;
inline constexpr int kMaxWatchCpus = 4;
// The CPUs an exhibition of `mode` seats: what was asked for, between the limits; teams always four.
int exhibitionSeats(gameplay::ModeId mode, int wanted);

class WatchMenu {
public:
    WatchMenu() = default;
    WatchMenu(const WatchMenu&) = delete; // rows refer to the setup inside
    WatchMenu& operator=(const WatchMenu&) = delete;

    // records: the record games there are (any order; shown in mode order). The setup is kept from the
    // last time; a record no longer there falls back to the first.
    void open(std::vector<WatchRecord> records);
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
    WatchKind kind() const { return kind_; }
    gameplay::ModeId mode() const;
    // The exhibition's CPUs, one skill each (exhibitionSeats of them).
    std::vector<config::Difficulty> skills() const;
    // The record game picked (none when there are none).
    std::optional<WatchRecord> record() const;
    const std::vector<WatchRecord>& records() const { return records_; }
    const std::string& message() const { return message_; }
    void setMessage(std::string m) { message_ = std::move(m); }
    std::vector<WatchMenuAction> takeEvents();

private:
    void build();
    void rebuild(int cursor);
    void emit(WatchMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove) { events_.push_back({e, s}); }

    bool open_ = false;
    double time_ = 0.0;
    WatchKind kind_ = WatchKind::Exhibition;
    std::size_t mode_ = 0; // index into gameplay::kVoteModes
    int cpus_ = kMaxWatchCpus;
    std::vector<config::Difficulty> skills_{config::Difficulty::Normal, config::Difficulty::Hard, config::Difficulty::Expert,
                                            config::Difficulty::Easy};
    std::vector<WatchRecord> records_;
    std::size_t record_ = 0;
    std::optional<int> rebuildAt_;
    std::string message_;
    menus::MenuPage menu_;
    std::vector<WatchMenuAction> events_;
};

} // namespace spindle::arcade
