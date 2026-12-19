#pragma once

#include <optional>
#include <string>
#include <vector>

#include "arcade/Boards.hpp"
#include "arcade/PauseMenu.hpp"
#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

namespace spindle::arcade {

// The extras' reading pages (docs/RULES.md "Records", "Statistics", "Archives", "Your spindle story"):
// sections of board pages, paged with left / right, and under them a few rows: the section, the page,
// an action (the story's "save" or "share") and back.
enum class PagesKind { Records, Statistics, Archives, Story };

enum class PagesMenuEvent {
    Action, // the action row: save or share the story card
    Close,
    Sound,
};

struct PagesMenuAction {
    PagesMenuEvent type = PagesMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
};

class PagesMenu {
public:
    PagesMenu() = default;
    PagesMenu(const PagesMenu&) = delete; // rows refer to the pages inside
    PagesMenu& operator=(const PagesMenu&) = delete;

    // action: the action row's label ("" for none). section / page: where to open (clamped).
    void open(PagesKind kind, std::vector<BoardSection> sections, std::string action = {}, int section = 0, int page = 0);
    // New contents (the saves changed), the place kept where it still exists.
    void refresh(std::vector<BoardSection> sections);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }

    void move(int delta);
    // Left / right: the section on the section row, else the page (from any row).
    void adjust(int dir);
    void select();
    void back();
    void tap(int row, RowTap where);

    PagesKind kind() const { return kind_; }
    const menus::MenuPage& menu() const { return menu_; }
    const std::vector<BoardSection>& sections() const { return sections_; }
    int section() const { return section_; }
    int page() const { return page_; }
    int pageCount() const; // pages in the current section
    const BoardPage* current() const;
    // What the action did ("saved to ..."), shown under the page until the page turns.
    const std::string& message() const { return message_; }
    void setMessage(std::string m) { message_ = std::move(m); }
    std::vector<PagesMenuAction> takeEvents();

private:
    void build();
    void clampPlace();
    void turnSection(int dir);
    void turnPage(int dir);
    void emit(PagesMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove) { events_.push_back({e, s}); }

    bool open_ = false;
    double time_ = 0.0;
    PagesKind kind_ = PagesKind::Records;
    std::vector<BoardSection> sections_;
    std::string action_;
    int section_ = 0;
    int page_ = 0;
    std::string message_;
    menus::MenuPage menu_;
    std::vector<PagesMenuAction> events_;
};

} // namespace spindle::arcade
