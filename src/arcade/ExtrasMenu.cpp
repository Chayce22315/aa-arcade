#include "arcade/ExtrasMenu.hpp"

#include <algorithm>

namespace spindle::arcade {

using menus::MenuItem;

std::string_view extrasRowName(ExtrasRow row) {
    switch (row) {
    case ExtrasRow::Infinite: return "infinite arcade";
    case ExtrasRow::BossRush: return "boss rush";
    case ExtrasRow::Finale: return "the last spin";
    case ExtrasRow::Championship: return "world championship";
    case ExtrasRow::CustomMatch: return "custom match";
    case ExtrasRow::Watch: return "watch";
    case ExtrasRow::Records: return "records";
    case ExtrasRow::Statistics: return "statistics";
    case ExtrasRow::Archives: return "the spindle archives";
    case ExtrasRow::Story: return "your spindle story";
    case ExtrasRow::Packs: return "level packs";
    case ExtrasRow::Backup: return "backup";
    case ExtrasRow::Turf: return "turf";
    case ExtrasRow::BigSpindle: return "one big spindle";
    case ExtrasRow::Credits: return "credits";
    }
    return "?";
}

std::string_view extrasRowBlurb(ExtrasRow row) {
    switch (row) {
    case ExtrasRow::Infinite: return "no end - a boss every 5 rounds, and after round 25 it only gets faster";
    case ExtrasRow::BossRush: return "ten bosses in a row, each one faster - your tries carry over";
    case ExtrasRow::Finale: return "ten levels from everything spindle had, and one last boss";
    case ExtrasRow::Championship: return "2 to 16 players in heats of four - the winners go through to the final";
    case ExtrasRow::CustomMatch: return "your own rules, saved as up to 8 presets and shared as codes - no vote";
    case ExtrasRow::Watch: return "a CPU exhibition or a saved record game (online rooms: \"watch a room\" in online play)";
    case ExtrasRow::Records: return "the cabinet's best in every mode";
    case ExtrasRow::Statistics: return "everything this cabinet has counted";
    case ExtrasRow::Archives: return "how spindle came to be, and what this cabinet has seen";
    case ExtrasRow::Story: return "your time with spindle on one card, to keep or share";
    case ExtrasRow::Packs: return "every level pack: play, practise, edit or share";
    case ExtrasRow::Backup: return "move your progress, records and settings to another device";
    case ExtrasRow::Turf: return "who can take up the whole circle?";
    case ExtrasRow::BigSpindle: return "co-op: fill the boss together";
    case ExtrasRow::Credits: return "goodbye, spindle";
    }
    return "";
}

// The rows go on screen in ExtrasRow order, whatever order the app listed them in.
void ExtrasMenu::sortRows() {
    std::stable_sort(entries_.begin(), entries_.end(), [](const ExtrasEntry& a, const ExtrasEntry& b) { return a.row < b.row; });
}

void ExtrasMenu::open(std::vector<ExtrasEntry> entries, ExtrasRow select) {
    open_ = true;
    time_ = 0.0;
    events_.clear();
    entries_ = std::move(entries);
    sortRows();
    build();
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].row == select) menu_.select(static_cast<int>(i));
}

void ExtrasMenu::refresh(std::vector<ExtrasEntry> entries) {
    const ExtrasEntry* at = current();
    const ExtrasRow keep = at ? at->row : ExtrasRow::Infinite;
    entries_ = std::move(entries);
    sortRows();
    build();
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].row == keep) menu_.select(static_cast<int>(i));
}

void ExtrasMenu::build() {
    std::vector<MenuItem> rows;
    rows.reserve(entries_.size());
    ExtrasRow previous = ExtrasRow::Infinite;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const ExtrasEntry& e = entries_[i];
        MenuItem item;
        item.label = std::string(extrasRowName(e.row));
        item.enabled = e.open;
        if (!e.note.empty()) item.value = [this, i] { return entries_[i].note; };
        item.activate = [this, i] { emit(ExtrasMenuEvent::Choose, audio::SoundId::MenuSelect, entries_[i].row); };
        // Games, then the cabinet's memory, then the rest.
        const auto group = [](ExtrasRow r) { return r <= ExtrasRow::Watch ? 0 : r <= ExtrasRow::Story ? 1 : 2; };
        item.separatorBefore = i > 0 && group(e.row) != group(previous);
        previous = e.row;
        rows.push_back(std::move(item));
    }
    menu_ = menus::MenuPage("extras", std::move(rows));
}

const ExtrasEntry* ExtrasMenu::current() const {
    if (entries_.empty()) return nullptr;
    const auto i = static_cast<std::size_t>(std::clamp(menu_.selected(), 0, static_cast<int>(entries_.size()) - 1));
    return &entries_[i];
}

void ExtrasMenu::move(int delta) {
    if (menu_.move(delta)) emit(ExtrasMenuEvent::Sound);
}

void ExtrasMenu::select() {
    const ExtrasEntry* e = current();
    if (!e || !e->open || !menu_.activate()) emit(ExtrasMenuEvent::Sound, audio::SoundId::MenuBack);
}

void ExtrasMenu::back() { emit(ExtrasMenuEvent::Close, audio::SoundId::MenuBack); }

void ExtrasMenu::tap(int row) {
    if (row < 0 || row >= static_cast<int>(entries_.size())) return;
    if (!entries_[static_cast<std::size_t>(row)].open) {
        emit(ExtrasMenuEvent::Sound, audio::SoundId::MenuBack);
        return;
    }
    menu_.select(row);
    select();
}

std::vector<ExtrasMenuAction> ExtrasMenu::takeEvents() {
    std::vector<ExtrasMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
