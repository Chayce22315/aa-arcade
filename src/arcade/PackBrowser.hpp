#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/PackLibrary.hpp"
#include "arcade/PauseMenu.hpp"
#include "audio/SoundId.hpp"
#include "menus/MenuModel.hpp"

// The level pack browser (docs/RULES.md "Level packs and share codes"): every pack, sorted and
// filtered, and one pack's page with its levels and what can be done with it. The menu only asks; the
// app reads and writes the files, starts the games and refreshes the list.
namespace spindle::arcade {

enum class PackBrowserPage { List, Pack };

enum class PackBrowserEvent {
    Gauntlet,  // file: play it (the last spin for the finale, the calendar for the advent pack)
    Practice,  // file: open practice on it
    Edit,      // file: open it in the level editor (a built-in one as a copy)
    CopyLevel, // file, level: put that level's share code on the clipboard (and the share sheet)
    Paste,     // read the clipboard and import the level code in it
    Delete,    // file: remove the saved pack (asked twice; never a built-in)
    Close,
    Sound,
};

struct PackBrowserAction {
    PackBrowserEvent type = PackBrowserEvent::Sound;
    audio::SoundId sound = audio::SoundId::MenuMove;
    std::string file;
    int level = 0; // CopyLevel: 0-based
};

// What the browser can start right now (the app decides).
struct PackBrowserRules {
    bool freePlay = false;     // a pack other than the gauntlet's own needs free play to be played
    std::string gauntletFile;  // the pack the gauntlet plays now ("starter" when none is set)
    bool adventOpen = false;   // the advent calendar can open
    bool operator==(const PackBrowserRules&) const = default;
};

class PackBrowser {
public:
    PackBrowser() = default;
    PackBrowser(const PackBrowser&) = delete; // rows refer to the entries inside
    PackBrowser& operator=(const PackBrowser&) = delete;

    // Opens on the list (the sort and filter stay from last time). select: a file to put the cursor on.
    void open(std::vector<PackEntry> entries, PackBrowserRules rules, std::string_view select = {});
    // New entries after an import or a delete: back to the list, on `select` when it is shown.
    void refresh(std::vector<PackEntry> entries, std::string_view select = {});
    void setRules(PackBrowserRules rules);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    void update(double dt) { time_ += dt; }
    double time() const { return time_; }

    void move(int delta);
    void adjust(int dir);
    void select();
    void back();
    void tap(int row, RowTap where);

    void setMessage(std::string text) { message_ = std::move(text); }
    const std::string& message() const { return message_; }

    PackBrowserPage page() const { return page_; }
    PackSort sort() const { return sort_; }
    PackFilter filter() const { return filter_; }
    const std::vector<PackEntry>& entries() const { return entries_; }
    const std::vector<std::size_t>& order() const { return order_; }
    // The pack on its page, or the list's pack under the cursor (nullptr on the other rows).
    const PackEntry* shown() const;
    // The level previewed: the one chosen on the pack page, the first on the list.
    int level() const { return page_ == PackBrowserPage::Pack ? level_ : 0; }
    const menus::MenuPage& menu() const { return menu_; }
    std::vector<PackBrowserAction> takeEvents();

    // The pack page's play row: "play the last spin", "open the advent calendar", "play in the gauntlet".
    static std::string playLabel(const PackEntry& e);
    // Practice takes the starter pack and saved packs (the finale and the calendar are played whole).
    static bool canPractice(const PackEntry& e);
    bool canPlay(const PackEntry& e) const;

private:
    void build();
    void buildList(std::vector<menus::MenuItem>& rows);
    void buildPack(std::vector<menus::MenuItem>& rows);
    void show(PackBrowserPage page, int cursor);
    void reorder();
    int listRowOf(std::string_view file) const; // the list row of a pack (-1 when not shown)
    const PackEntry* find(std::string_view file) const;
    void settle();
    void emit(PackBrowserEvent e, audio::SoundId s = audio::SoundId::MenuMove, std::string file = {}, int level = 0) {
        events_.push_back({e, s, std::move(file), level});
    }

    bool open_ = false;
    double time_ = 0.0;
    std::vector<PackEntry> entries_;
    std::vector<std::size_t> order_;
    PackBrowserRules rules_;
    PackSort sort_ = PackSort::Name;
    PackFilter filter_ = PackFilter::All;
    PackBrowserPage page_ = PackBrowserPage::List;
    std::string file_; // the pack on the pack page
    int level_ = 0;
    bool confirmDelete_ = false;
    struct Goto {
        PackBrowserPage page = PackBrowserPage::List;
        std::string file; // List: the pack to put the cursor on; empty = keep the row
        int cursor = 0;
    };
    std::optional<Goto> goto_;
    std::string message_;
    menus::MenuPage menu_;
    std::vector<PackBrowserAction> events_;
};

} // namespace spindle::arcade
