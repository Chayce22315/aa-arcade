#pragma once

#include <array>
#include <vector>

#include "arcade/Events.hpp"
#include "audio/SoundId.hpp"

namespace spindle::arcade {

enum class AdventMenuEvent { Play, Close, Sound };

struct AdventMenuAction {
    AdventMenuEvent type = AdventMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
    int door = 0; // Play: the door to play
};

// The doors as they hang on the calendar, row by row (5 x 5), mixed up like a real one; 25 in the middle.
inline constexpr int kAdventColumns = 5;
inline constexpr std::array<int, christmas::kDoors> kAdventLayout{7,  15, 1,  22, 10, //
                                                                   18, 4,  12, 3,  20, //
                                                                   2,  9,  25, 14, 6,  //
                                                                   23, 11, 5,  17, 24, //
                                                                   13, 19, 8,  16, 21};
// Where a door hangs (0..24), or -1 for a door that is not on the calendar.
int adventSlot(int door);

// The advent calendar screen (docs/RULES.md "Christmas"): a grid of doors, the open ones playable.
// The app opens it from the attract screen during the event (the C key, the gear menu) and starts the
// chosen door on Play; it comes back after the door.
class AdventMenu {
public:
    // select: the door to put the cursor on (0 = the newest open door, or door 1 when none is open).
    void open(int doorsOpen, int select = 0);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }
    // The date rolled over (or the event ended) while the calendar is up.
    void setDoorsOpen(int n);

    int doorsOpen() const { return doorsOpen_; }
    int selected() const { return kAdventLayout[static_cast<std::size_t>(slot_)]; } // the door under the cursor
    int selectedSlot() const { return slot_; }
    bool doorOpen(int door) const { return door >= 1 && door <= doorsOpen_; }

    void move(int dx, int dy); // across the grid (arrows), wrapping
    void step(int delta);      // to the previous / next slot in reading order (a station's left / right)
    void select();             // plays the door under the cursor, if it is open
    void back();
    void tapSlot(int slot);    // touch: a tap on a door picks it, a tap on the picked door plays it
    std::vector<AdventMenuAction> takeEvents();

private:
    void emit(AdventMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove, int door = 0) { events_.push_back({e, s, door}); }

    bool open_ = false;
    double time_ = 0.0;
    int doorsOpen_ = 0;
    int slot_ = 0;
    std::vector<AdventMenuAction> events_;
};

} // namespace spindle::arcade
