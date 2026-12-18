#include "arcade/PagesMenu.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace spindle::arcade {

using menus::MenuItem;

void PagesMenu::open(PagesKind kind, std::vector<BoardSection> sections, std::string action, int section, int page) {
    open_ = true;
    time_ = 0.0;
    kind_ = kind;
    sections_ = std::move(sections);
    action_ = std::move(action);
    section_ = section;
    page_ = page;
    message_.clear();
    events_.clear();
    clampPlace();
    build();
    menu_.select(0);
}

void PagesMenu::refresh(std::vector<BoardSection> sections) {
    const int cursor = menu_.selected();
    sections_ = std::move(sections);
    clampPlace();
    build();
    menu_.select(cursor);
}

void PagesMenu::clampPlace() {
    const int sections = static_cast<int>(sections_.size());
    section_ = sections == 0 ? 0 : std::clamp(section_, 0, sections - 1);
    const int pages = pageCount();
    page_ = pages == 0 ? 0 : std::clamp(page_, 0, pages - 1);
}

int PagesMenu::pageCount() const {
    if (section_ < 0 || static_cast<std::size_t>(section_) >= sections_.size()) return 0;
    return static_cast<int>(sections_[static_cast<std::size_t>(section_)].pages.size());
}

const BoardPage* PagesMenu::current() const {
    if (page_ < 0 || page_ >= pageCount()) return nullptr;
    return &sections_[static_cast<std::size_t>(section_)].pages[static_cast<std::size_t>(page_)];
}

void PagesMenu::build() {
    std::vector<MenuItem> rows;
    if (sections_.size() > 1) {
        MenuItem m;
        m.label = "section";
        m.value = [this] { return sections_[static_cast<std::size_t>(section_)].name; };
        m.adjust = [this](int d) { turnSection(d); };
        rows.push_back(std::move(m));
    }
    if (pageCount() > 1) {
        MenuItem m;
        m.label = kind_ == PagesKind::Records ? "mode" : "page";
        m.value = [this] {
            const BoardPage* p = current();
            if (kind_ == PagesKind::Records && p) return p->title;
            return std::format("{} of {}", page_ + 1, pageCount());
        };
        m.adjust = [this](int d) { turnPage(d); };
        rows.push_back(std::move(m));
    }
    if (!action_.empty()) {
        MenuItem m;
        m.label = action_;
        m.activate = [this] { emit(PagesMenuEvent::Action, audio::SoundId::MenuSelect); };
        m.separatorBefore = !rows.empty();
        rows.push_back(std::move(m));
    }
    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(PagesMenuEvent::Close, audio::SoundId::MenuMove); };
    back.separatorBefore = !rows.empty();
    rows.push_back(std::move(back));
    menu_ = menus::MenuPage("", std::move(rows));
}

// The rows' callbacks only change the place; the rows are the same ones until the caller rebuilds them.
void PagesMenu::turnSection(int dir) {
    const int n = static_cast<int>(sections_.size());
    if (n <= 1 || dir == 0) return;
    section_ = ((section_ + (dir > 0 ? 1 : -1)) % n + n) % n;
    page_ = 0;
    message_.clear();
    emit(PagesMenuEvent::Sound, audio::SoundId::MenuMove);
}

void PagesMenu::turnPage(int dir) {
    const int n = pageCount();
    if (n <= 1 || dir == 0) return;
    page_ = ((page_ + (dir > 0 ? 1 : -1)) % n + n) % n;
    message_.clear();
    emit(PagesMenuEvent::Sound, audio::SoundId::MenuMove);
}

void PagesMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) emit(PagesMenuEvent::Sound, audio::SoundId::MenuMove);
}

void PagesMenu::adjust(int dir) {
    if (!open_ || dir == 0) return;
    const int cursor = menu_.selected();
    if (sections_.size() > 1 && cursor == 0)
        turnSection(dir);
    else
        turnPage(dir);
    build(); // a section with one page has no page row
    menu_.select(cursor);
}

void PagesMenu::select() {
    if (!open_) return;
    const int cursor = menu_.selected();
    const auto& items = menu_.items();
    if (cursor < 0 || static_cast<std::size_t>(cursor) >= items.size()) return;
    if (items[static_cast<std::size_t>(cursor)].activate) {
        menu_.activate();
        return;
    }
    adjust(1); // enter on the section or page row turns it on
}

void PagesMenu::back() {
    if (!open_) return;
    emit(PagesMenuEvent::Close, audio::SoundId::MenuMove);
}

void PagesMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    tapMenuRow(menu_, row, where, moved);
    if (moved && events_.size() == before) emit(PagesMenuEvent::Sound, audio::SoundId::MenuMove);
    const int cursor = menu_.selected();
    build();
    menu_.select(cursor);
}

std::vector<PagesMenuAction> PagesMenu::takeEvents() {
    std::vector<PagesMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
