#include "arcade/BackupMenu.hpp"

#include <format>
#include <utility>

namespace spindle::arcade {

using menus::MenuItem;

namespace {
// The first page's rows.
constexpr int kMainExport = 0, kMainImport = 1;
// The confirm page's rows.
constexpr int kConfirmApply = 0, kConfirmCancel = 1;
} // namespace

void BackupMenu::open(bool phone, std::vector<std::string> imports) {
    open_ = true;
    phone_ = phone;
    time_ = 0.0;
    imports_ = std::move(imports);
    from_.clear();
    summary_.clear();
    changes_ = false;
    message_.clear();
    events_.clear();
    goto_.reset();
    show(BackupPage::Main, kMainExport);
}

void BackupMenu::setImports(std::vector<std::string> imports) {
    imports_ = std::move(imports);
    if (page_ != BackupPage::Confirm) show(page_, menu_.selected());
}

void BackupMenu::show(BackupPage page, int cursor) {
    page_ = page;
    build();
    menu_.select(cursor);
}

void BackupMenu::build() {
    std::vector<MenuItem> rows;
    switch (page_) {
    case BackupPage::Main: {
        MenuItem out;
        out.label = phone_ ? "share a backup" : "export a backup";
        out.activate = [this] { emit(BackupMenuEvent::Export, audio::SoundId::MenuSelect); };
        rows.push_back(std::move(out));
        MenuItem in;
        if (phone_) {
            in.label = "import from the clipboard";
            in.activate = [this] { emit(BackupMenuEvent::Paste, audio::SoundId::MenuSelect); };
        } else {
            in.label = "import a backup";
            in.value = [this] { return imports_.empty() ? std::string("none in imports/") : std::format("{} in imports/", imports_.size()); };
            in.activate = [this] {
                message_.clear();
                goto_ = {BackupPage::Files, 0};
                emit(BackupMenuEvent::Sound, audio::SoundId::MenuSelect);
            };
        }
        rows.push_back(std::move(in));
        MenuItem back;
        back.label = "back";
        back.separatorBefore = true;
        back.activate = [this] { emit(BackupMenuEvent::Close, audio::SoundId::MenuMove); };
        rows.push_back(std::move(back));
        break;
    }
    case BackupPage::Files: {
        for (const std::string& f : imports_) {
            MenuItem m;
            m.label = f;
            m.activate = [this, f] { emit(BackupMenuEvent::Read, audio::SoundId::MenuSelect, f); };
            rows.push_back(std::move(m));
        }
        if (imports_.empty()) {
            MenuItem none;
            none.label = "no backups in imports/ yet";
            none.enabled = false;
            rows.push_back(std::move(none));
        }
        MenuItem back;
        back.label = "back";
        back.separatorBefore = true;
        back.activate = [this] {
            goto_ = {BackupPage::Main, kMainImport};
            emit(BackupMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        rows.push_back(std::move(back));
        break;
    }
    case BackupPage::Confirm: {
        MenuItem apply;
        apply.label = "merge it into this cabinet";
        apply.enabled = changes_;
        apply.activate = [this] { emit(BackupMenuEvent::Apply, audio::SoundId::MenuSelect); };
        rows.push_back(std::move(apply));
        MenuItem cancel;
        cancel.label = "cancel";
        cancel.activate = [this] {
            message_ = "nothing was changed";
            goto_ = {BackupPage::Main, kMainImport};
            emit(BackupMenuEvent::Sound, audio::SoundId::MenuMove);
        };
        rows.push_back(std::move(cancel));
        break;
    }
    }
    const char* title = page_ == BackupPage::Main ? "backup" : page_ == BackupPage::Files ? "import a backup" : "merge this backup?";
    menu_ = menus::MenuPage(title, std::move(rows));
}

void BackupMenu::confirm(std::string from, std::vector<std::string> summary, bool changes) {
    from_ = std::move(from);
    summary_ = std::move(summary);
    changes_ = changes;
    message_ = changes ? std::string() : std::string("this cabinet has everything in it already");
    goto_.reset();
    show(BackupPage::Confirm, changes ? kConfirmApply : kConfirmCancel);
}

void BackupMenu::done(std::string message) {
    message_ = std::move(message);
    summary_.clear();
    changes_ = false;
    goto_.reset();
    show(BackupPage::Main, kMainExport);
}

void BackupMenu::settle() {
    if (!goto_) return;
    const auto [page, cursor] = *goto_;
    goto_.reset();
    show(page, cursor);
}

void BackupMenu::move(int delta) {
    if (!open_ || delta == 0) return;
    const int before = menu_.selected();
    menu_.move(delta);
    if (menu_.selected() != before) emit(BackupMenuEvent::Sound, audio::SoundId::MenuMove);
}

void BackupMenu::select() {
    if (!open_) return;
    menu_.activate();
    settle();
}

void BackupMenu::back() {
    if (!open_) return;
    switch (page_) {
    case BackupPage::Main: emit(BackupMenuEvent::Close, audio::SoundId::MenuMove); return;
    case BackupPage::Files: goto_ = {BackupPage::Main, kMainImport}; break;
    case BackupPage::Confirm:
        message_ = "nothing was changed";
        goto_ = {BackupPage::Main, kMainImport};
        break;
    }
    emit(BackupMenuEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

void BackupMenu::tap(int row, RowTap where) {
    if (!open_) return;
    bool moved = false;
    const std::size_t before = events_.size();
    tapMenuRow(menu_, row, where, moved);
    if (moved && events_.size() == before) emit(BackupMenuEvent::Sound, audio::SoundId::MenuMove);
    settle();
}

std::vector<BackupMenuAction> BackupMenu::takeEvents() {
    std::vector<BackupMenuAction> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::arcade
