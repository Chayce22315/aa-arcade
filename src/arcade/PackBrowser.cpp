#include "arcade/PackBrowser.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace spindle::arcade {

using menus::MenuItem;

namespace {

// The list's rows: sort, show, then the packs.
constexpr int kListSort = 0, kListFilter = 1, kListFirstPack = 2;
// The pack page's rows.
constexpr int kPackPlay = 1, kPackDelete = 5;

int wrap(int v, int n) { return ((v % n) + n) % n; }

} // namespace

std::string PackBrowser::playLabel(const PackEntry& e) {
    if (e.builtIn() && e.file == "finale") return "play the last spin";
    if (e.builtIn() && e.file == "advent") return "open the advent calendar";
    return "play it in the gauntlet";
}

bool PackBrowser::canPractice(const PackEntry& e) { return !e.broken() && (!e.builtIn() || e.file == "starter"); }

bool PackBrowser::canPlay(const PackEntry& e) const {
    if (e.broken()) return false;
    if (e.builtIn() && e.file == "finale") return true;
    if (e.builtIn() && e.file == "advent") return rules_.adventOpen;
    return rules_.freePlay || e.file == rules_.gauntletFile;
}

void PackBrowser::open(std::vector<PackEntry> entries, PackBrowserRules rules, std::string_view select) {
    open_ = true;
    time_ = 0.0;
    rules_ = std::move(rules);
    message_.clear();
    events_.clear();
    goto_.reset();
    entries_ = std::move(entries);
    reorder();
    confirmDelete_ = false;
    const int row = listRowOf(select);
    show(PackBrowserPage::List, row >= 0 ? row : order_.empty() ? kListSort : kListFirstPack);
}

void PackBrowser::refresh(std::vector<PackEntry> entries, std::string_view select) {
    const int keep = menu_.selected();
    entries_ = std::move(entries);
    reorder();
    confirmDelete_ = false;
    goto_.reset();
    const int row = listRowOf(select);
    show(PackBrowserPage::List, row >= 0 ? row : page_ == PackBrowserPage::List ? keep : kListFirstPack);
}

void PackBrowser::setRules(PackBrowserRules rules) {
    if (rules == rules_) return;
    rules_ = std::move(rules);
    show(page_, menu_.selected());
}

void PackBrowser::reorder() { order_ = browseOrder(entries_, sort_, filter_); }

const PackEntry* PackBrowser::find(std::string_view file) const {
    for (const PackEntry& e : entries_)
        if (e.file == file) return &e;
    return nullptr;
}

int PackBrowser::listRowOf(std::string_view file) const {
    if (file.empty()) return -1;
    for (std::size_t i = 0; i < order_.size(); ++i)
        if (entries_[order_[i]].file == file) return kListFirstPack + static_cast<int>(i);
    return -1;
}

const PackEntry* PackBrowser::shown() const {
    if (page_ == PackBrowserPage::Pack) return find(file_);
    const int i = menu_.selected() - kListFirstPack;
    if (i < 0 || static_cast<std::size_t>(i) >= order_.size()) return nullptr;
    return &entries_[order_[static_cast<std::size_t>(i)]];
}

void PackBrowser::show(PackBrowserPage page, int cursor) {
    page_ = page;
    if (page_ == PackBrowserPage::Pack && !find(file_)) page_ = PackBrowserPage::List;
    build();
    menu_.select(cursor);
}

void PackBrowser::build() {
    std::vector<MenuItem> rows;
    if (page_ == PackBrowserPage::List) buildList(rows);
    else buildPack(rows);
    menu_ = menus::MenuPage(page_ == PackBrowserPage::List ? "level packs" : "pack", std::move(rows));
}

void PackBrowser::buildList(std::vector<MenuItem>& rows) {
    MenuItem sort;
    sort.label = "sort by";
    sort.value = [this] { return std::string(packSortName(sort_)); };
    sort.adjust = [this](int dir) {
        sort_ = static_cast<PackSort>(wrap(static_cast<int>(sort_) + dir, kPackSortCount));
        reorder();
        goto_ = Goto{PackBrowserPage::List, {}, kListSort};
        emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(sort));
    MenuItem filter;
    filter.label = "show";
    filter.value = [this] { return std::format("{} ({})", packFilterName(filter_), order_.size()); };
    filter.adjust = [this](int dir) {
        filter_ = static_cast<PackFilter>(wrap(static_cast<int>(filter_) + dir, kPackFilterCount));
        reorder();
        goto_ = Goto{PackBrowserPage::List, {}, kListFilter};
        emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(filter));
    for (std::size_t i = 0; i < order_.size(); ++i) {
        const PackEntry& e = entries_[order_[i]];
        MenuItem m;
        m.label = e.title();
        m.separatorBefore = i == 0;
        std::string value;
        if (e.broken()) value = "broken";
        else value = std::format("{} level{}, {}", e.levels(), e.levels() == 1 ? "" : "s", difficultyName(e.difficulty));
        if (e.origin == PackOrigin::Imported) value += " (imported)";
        else if (e.builtIn()) value += " (built in)";
        m.value = [value] { return value; };
        m.activate = [this, file = e.file] {
            file_ = file;
            level_ = 0;
            confirmDelete_ = false;
            message_.clear();
            goto_ = Goto{PackBrowserPage::Pack, {}, kPackPlay};
            emit(PackBrowserEvent::Sound, audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(m));
    }
    if (order_.empty()) {
        MenuItem none;
        none.label = filter_ == PackFilter::Broken ? "no broken packs" : "no packs here";
        none.enabled = false;
        none.separatorBefore = true;
        rows.push_back(std::move(none));
    }
    MenuItem paste;
    paste.label = "import a level code";
    paste.separatorBefore = true;
    paste.activate = [this] { emit(PackBrowserEvent::Paste, audio::SoundId::MenuSelect); };
    rows.push_back(std::move(paste));
    MenuItem back;
    back.label = "back";
    back.activate = [this] { emit(PackBrowserEvent::Close, audio::SoundId::MenuMove); };
    rows.push_back(std::move(back));
}

void PackBrowser::buildPack(std::vector<MenuItem>& rows) {
    const PackEntry& e = *find(file_);
    const bool ok = !e.broken();
    MenuItem level;
    level.label = "level";
    level.enabled = ok;
    level.value = [this, n = e.levels()] { return n > 0 ? std::format("{} of {}", level_ + 1, n) : std::string("-"); };
    level.adjust = [this, n = e.levels()](int dir) {
        if (n <= 0) return;
        level_ = wrap(level_ + dir, n);
        emit(PackBrowserEvent::Sound, audio::SoundId::VoteTick);
    };
    rows.push_back(std::move(level));
    MenuItem play;
    play.label = playLabel(e);
    play.enabled = canPlay(e);
    if (!play.enabled && ok) play.value = [advent = e.builtIn() && e.file == "advent"] { return std::string(advent ? "not open now" : "free play only"); };
    play.activate = [this] { emit(PackBrowserEvent::Gauntlet, audio::SoundId::MenuSelect, file_); };
    rows.push_back(std::move(play));
    MenuItem practice;
    practice.label = "practise it";
    practice.enabled = canPractice(e);
    practice.activate = [this] { emit(PackBrowserEvent::Practice, audio::SoundId::MenuSelect, file_); };
    rows.push_back(std::move(practice));
    MenuItem edit;
    edit.label = e.builtIn() ? "edit a copy" : "edit it";
    edit.enabled = ok;
    edit.activate = [this] { emit(PackBrowserEvent::Edit, audio::SoundId::MenuSelect, file_); };
    rows.push_back(std::move(edit));
    MenuItem copy;
    copy.label = "copy this level's code";
    copy.enabled = ok;
    copy.activate = [this] { emit(PackBrowserEvent::CopyLevel, audio::SoundId::MenuSelect, file_, level_); };
    rows.push_back(std::move(copy));
    MenuItem del;
    del.label = confirmDelete_ ? "delete - press again" : "delete";
    del.enabled = !e.builtIn();
    del.separatorBefore = true;
    del.activate = [this] {
        if (!confirmDelete_) {
            confirmDelete_ = true;
            message_ = "press delete again to remove the file for good";
            goto_ = Goto{PackBrowserPage::Pack, {}, kPackDelete};
            emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
            return;
        }
        confirmDelete_ = false;
        emit(PackBrowserEvent::Delete, audio::SoundId::MenuSelect, file_);
    };
    rows.push_back(std::move(del));
    MenuItem back;
    back.label = "back";
    back.activate = [this] {
        goto_ = Goto{PackBrowserPage::List, file_, 0};
        confirmDelete_ = false;
        message_.clear();
        emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
    };
    rows.push_back(std::move(back));
}

void PackBrowser::settle() {
    if (!goto_) return;
    const Goto g = std::move(*goto_);
    goto_.reset();
    int cursor = g.cursor;
    if (g.page == PackBrowserPage::List && !g.file.empty()) {
        const int row = listRowOf(g.file);
        cursor = row >= 0 ? row : kListFirstPack;
    }
    show(g.page, cursor);
}

void PackBrowser::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) {
        if (confirmDelete_) {
            confirmDelete_ = false;
            message_.clear();
            show(page_, menu_.selected());
        }
        emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
    }
}

void PackBrowser::adjust(int dir) {
    if (!open_ || menu_.items().empty()) return;
    if (!menu_.items()[static_cast<std::size_t>(menu_.selected())].adjust) return;
    menu_.adjust(dir);
    settle();
}

void PackBrowser::select() {
    if (!open_) return;
    menu_.activate();
    settle();
}

void PackBrowser::back() {
    if (!open_) return;
    if (page_ == PackBrowserPage::List) {
        emit(PackBrowserEvent::Close, audio::SoundId::MenuMove);
        return;
    }
    goto_ = Goto{PackBrowserPage::List, file_, 0};
    confirmDelete_ = false;
    message_.clear();
    emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

void PackBrowser::tap(int row, RowTap where) {
    if (!open_) return;
    if (row != menu_.selected() && confirmDelete_) { // delete asks twice on the same row
        confirmDelete_ = false;
        message_.clear();
        show(page_, menu_.selected());
    }
    bool moved = false;
    const std::size_t before = events_.size();
    tapMenuRow(menu_, row, where, moved);
    if (moved && events_.size() == before) emit(PackBrowserEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

std::vector<PackBrowserAction> PackBrowser::takeEvents() {
    std::vector<PackBrowserAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
