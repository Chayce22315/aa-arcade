#include "arcade/AdventMenu.hpp"

#include <algorithm>

namespace spindle::arcade {

int adventSlot(int door) {
    for (std::size_t i = 0; i < kAdventLayout.size(); ++i)
        if (kAdventLayout[i] == door) return static_cast<int>(i);
    return -1;
}

void AdventMenu::open(int doorsOpen, int select) {
    open_ = true;
    time_ = 0.0;
    events_.clear();
    doorsOpen_ = std::clamp(doorsOpen, 0, christmas::kDoors);
    const int door = select > 0 ? select : std::max(1, doorsOpen_);
    slot_ = std::max(0, adventSlot(door));
}

void AdventMenu::setDoorsOpen(int n) { doorsOpen_ = std::clamp(n, 0, christmas::kDoors); }

void AdventMenu::move(int dx, int dy) {
    constexpr int kRows = christmas::kDoors / kAdventColumns;
    const int col = ((slot_ % kAdventColumns + dx) % kAdventColumns + kAdventColumns) % kAdventColumns;
    const int row = ((slot_ / kAdventColumns + dy) % kRows + kRows) % kRows;
    slot_ = row * kAdventColumns + col;
    emit(AdventMenuEvent::Sound);
}

void AdventMenu::step(int delta) {
    slot_ = ((slot_ + delta) % christmas::kDoors + christmas::kDoors) % christmas::kDoors;
    emit(AdventMenuEvent::Sound);
}

void AdventMenu::select() {
    const int door = selected();
    if (doorOpen(door))
        emit(AdventMenuEvent::Play, audio::SoundId::MenuSelect, door);
    else
        emit(AdventMenuEvent::Sound, audio::SoundId::MenuBack); // not yet: it opens on its day
}

void AdventMenu::back() { emit(AdventMenuEvent::Close, audio::SoundId::MenuBack); }

void AdventMenu::tapSlot(int slot) {
    if (slot < 0 || slot >= christmas::kDoors) return;
    if (slot == slot_) {
        select();
        return;
    }
    slot_ = slot;
    emit(AdventMenuEvent::Sound);
}

std::vector<AdventMenuAction> AdventMenu::takeEvents() {
    std::vector<AdventMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
