#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "arcade/PauseMenu.hpp"
#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

// The backup screen (docs/SETTINGS.md "Backups"): export this cabinet's saves, or import a backup.
// On a computer a backup is a file (exports/ when made, imports/ to read one); on a phone it goes
// through the share sheet and comes back through the clipboard. An import always shows what it would
// change and waits for a yes. The menu only asks; the app reads, merges and writes.
namespace spindle::arcade {

enum class BackupPage { Main, Files, Confirm };

enum class BackupMenuEvent {
    Export, // make a backup (a file on a computer, the share sheet on a phone)
    Read,   // file: read imports/<file> and hand what it would change to confirm()
    Paste,  // read the clipboard and hand what it would change to confirm()
    Apply,  // merge the backup confirm() showed
    Close,
    Sound,
};

struct BackupMenuAction {
    BackupMenuEvent type = BackupMenuEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
    std::string file;
};

class BackupMenu {
public:
    BackupMenu() = default;
    BackupMenu(const BackupMenu&) = delete; // rows refer to the files inside
    BackupMenu& operator=(const BackupMenu&) = delete;

    // phone: export to the share sheet and import from the clipboard. imports: the files in imports/.
    void open(bool phone, std::vector<std::string> imports);
    void setImports(std::vector<std::string> imports);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }

    void move(int delta);
    void select();
    void back();
    void tap(int row, RowTap where);

    // A backup was read: show what merging it changes. from: where it came from ("made 2026-12-17").
    // changes: false when it would change nothing (the merge row is shut).
    void confirm(std::string from, std::vector<std::string> summary, bool changes);
    // Back to the first page with a line under the rows ("merged - 3 achievements earned").
    void done(std::string message);
    void setMessage(std::string text) { message_ = std::move(text); }
    const std::string& message() const { return message_; }

    BackupPage page() const { return page_; }
    bool phone() const { return phone_; }
    const std::vector<std::string>& imports() const { return imports_; }
    const std::string& from() const { return from_; }
    const std::vector<std::string>& summary() const { return summary_; }
    const menus::MenuPage& menu() const { return menu_; }
    std::vector<BackupMenuAction> takeEvents();

private:
    void build();
    void show(BackupPage page, int cursor);
    void settle();
    void emit(BackupMenuEvent e, audio::SoundId s = audio::SoundId::MenuMove, std::string file = {}) { events_.push_back({e, s, std::move(file)}); }

    bool open_ = false;
    bool phone_ = false;
    double time_ = 0.0;
    std::vector<std::string> imports_;
    BackupPage page_ = BackupPage::Main;
    std::string from_;
    std::vector<std::string> summary_;
    bool changes_ = false;
    std::optional<std::pair<BackupPage, int>> goto_;
    std::string message_;
    menus::MenuPage menu_;
    std::vector<BackupMenuAction> events_;
};

} // namespace spindle::arcade
