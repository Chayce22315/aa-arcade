// The pack browser and backup screens' menus (src/arcade/PackBrowser.hpp, BackupMenu.hpp), and the
// level editor taking a pasted level (LevelEditor::insertLevel).

#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/BackupMenu.hpp"
#include "arcade/LevelEditor.hpp"
#include "arcade/PackBrowser.hpp"

using namespace spindle;
using namespace spindle::arcade;

namespace {

PackEntry entry(std::string file, PackOrigin origin, int levels, double difficulty) {
    PackEntry e;
    e.file = file;
    e.origin = origin;
    gameplay::LevelPack p;
    p.name = file;
    for (int i = 0; i < levels; ++i) {
        gameplay::LevelDef l;
        l.launchCount = 3 + i;
        l.rotation.segments = {{1.0, 0.0, 1.0}};
        p.levels.push_back(l);
    }
    e.pack = std::move(p);
    e.difficulty = difficulty;
    return e;
}

std::vector<PackEntry> library() {
    std::vector<PackEntry> all;
    all.push_back(entry("starter", PackOrigin::BuiltIn, 4, 3.0));
    all.push_back(entry("finale", PackOrigin::BuiltIn, 10, 8.0));
    all.push_back(entry("mine", PackOrigin::Mine, 2, 1.0));
    PackEntry broken;
    broken.file = "oops";
    broken.error = "line 2: bad";
    all.push_back(std::move(broken));
    return all;
}

std::vector<std::string> labels(const menus::MenuPage& page) {
    std::vector<std::string> out;
    for (const auto& i : page.items()) out.push_back(i.label);
    return out;
}

int rowOf(const menus::MenuPage& page, std::string_view label) {
    for (std::size_t i = 0; i < page.items().size(); ++i)
        if (page.items()[i].label == label) return static_cast<int>(i);
    return -1;
}

bool enabled(const menus::MenuPage& page, std::string_view label) {
    const int i = rowOf(page, label);
    return i >= 0 && page.items()[static_cast<std::size_t>(i)].enabled;
}

template <class Menu>
void goTo(Menu& m, std::string_view label) {
    const int i = rowOf(m.menu(), label);
    REQUIRE(i >= 0);
    m.tap(i, RowTap::Label);
}

template <class Events, class Type>
bool has(const Events& events, Type t) {
    for (const auto& e : events)
        if (e.type == t) return true;
    return false;
}

} // namespace

TEST_CASE(pack_browser_lists_sorts_and_filters) {
    PackBrowser b;
    b.open(library(), {});
    CHECK(b.page() == PackBrowserPage::List);
    CHECK_EQ(labels(b.menu()), (std::vector<std::string>{"sort by", "show", "finale", "mine", "oops", "starter", "import a level code", "back"}));
    CHECK_EQ(b.menu().selected(), 2); // the first pack
    CHECK_EQ(b.shown()->file, std::string("finale"));
    // Sort: levels, most first, the broken file last.
    b.move(-2);
    CHECK_EQ(b.menu().selected(), 0);
    b.adjust(1);
    CHECK(b.sort() == PackSort::Levels);
    CHECK_EQ(labels(b.menu()), (std::vector<std::string>{"sort by", "show", "finale", "starter", "mine", "oops", "import a level code", "back"}));
    CHECK_EQ(b.menu().selected(), 0);
    CHECK(b.shown() == nullptr);
    // Show: broken only.
    b.move(1);
    b.adjust(-1);
    CHECK(b.filter() == PackFilter::Broken);
    CHECK_EQ(labels(b.menu()), (std::vector<std::string>{"sort by", "show", "oops", "import a level code", "back"}));
    b.adjust(-1); // mine
    b.adjust(-1); // built in
    CHECK(b.filter() == PackFilter::BuiltIn);
    CHECK_EQ(labels(b.menu()), (std::vector<std::string>{"sort by", "show", "finale", "starter", "import a level code", "back"}));
    // The import row asks the app to paste.
    b.takeEvents();
    goTo(b, "import a level code");
    CHECK(has(b.takeEvents(), PackBrowserEvent::Paste));
    b.back();
    CHECK(has(b.takeEvents(), PackBrowserEvent::Close));
}

TEST_CASE(pack_browser_pack_page_offers_what_the_pack_allows) {
    PackBrowser b;
    PackBrowserRules rules;
    rules.freePlay = false;
    rules.gauntletFile = "starter";
    b.open(library(), rules, "mine");
    CHECK_EQ(b.shown()->file, std::string("mine"));
    b.select();
    CHECK(b.page() == PackBrowserPage::Pack);
    CHECK_EQ(labels(b.menu()), (std::vector<std::string>{"level", "play it in the gauntlet", "practise it", "edit it", "copy this level's code", "delete", "back"}));
    CHECK(!enabled(b.menu(), "play it in the gauntlet")); // coin play: only the gauntlet's own pack
    CHECK(enabled(b.menu(), "practise it"));
    b.setRules({true, "starter", false});
    CHECK(enabled(b.menu(), "play it in the gauntlet"));
    // The level row picks the level the code is copied from.
    b.takeEvents();
    goTo(b, "level");
    CHECK_EQ(b.level(), 1);
    goTo(b, "copy this level's code");
    auto events = b.takeEvents();
    REQUIRE(has(events, PackBrowserEvent::CopyLevel));
    for (const auto& e : events)
        if (e.type == PackBrowserEvent::CopyLevel) {
            CHECK_EQ(e.file, std::string("mine"));
            CHECK_EQ(e.level, 1);
        }
    // Delete asks twice.
    goTo(b, "delete");
    CHECK(!has(b.takeEvents(), PackBrowserEvent::Delete));
    CHECK_EQ(rowOf(b.menu(), "delete - press again"), 5);
    goTo(b, "delete - press again");
    events = b.takeEvents();
    REQUIRE(has(events, PackBrowserEvent::Delete));
    // Back: the list, on the same pack.
    b.back();
    CHECK(b.page() == PackBrowserPage::List);
    CHECK_EQ(b.shown()->file, std::string("mine"));
}

TEST_CASE(pack_browser_built_ins_and_broken_files) {
    PackBrowser b;
    b.open(library(), {false, "starter", false}, "finale");
    b.select();
    CHECK_EQ(labels(b.menu())[1], std::string("play the last spin"));
    CHECK(enabled(b.menu(), "play the last spin")); // the last spin takes coins like any game
    CHECK(!enabled(b.menu(), "practise it"));
    CHECK(enabled(b.menu(), "edit a copy"));
    CHECK(!enabled(b.menu(), "delete"));
    b.back();
    b.refresh(library(), "starter");
    b.select();
    CHECK(enabled(b.menu(), "play it in the gauntlet")); // the gauntlet's own pack
    CHECK(enabled(b.menu(), "practise it"));
    b.back();
    b.refresh(library(), "oops");
    CHECK(b.shown()->broken());
    b.select();
    CHECK(!enabled(b.menu(), "level"));
    CHECK(!enabled(b.menu(), "play it in the gauntlet"));
    CHECK(!enabled(b.menu(), "edit it"));
    CHECK(!enabled(b.menu(), "copy this level's code"));
    CHECK(enabled(b.menu(), "delete"));
    // An emptied list still has its rows.
    b.refresh({}, {});
    CHECK(b.page() == PackBrowserPage::List);
    CHECK_EQ(labels(b.menu()), (std::vector<std::string>{"sort by", "show", "no packs here", "import a level code", "back"}));
    CHECK(!enabled(b.menu(), "no packs here"));
    CHECK(PackBrowser::playLabel(entry("advent", PackOrigin::BuiltIn, 25, 2.0)) == "open the advent calendar");
}

TEST_CASE(backup_menu_on_a_computer_reads_a_file_and_asks_first) {
    BackupMenu m;
    m.open(false, {"a.txt", "b.txt"});
    CHECK_EQ(labels(m.menu()), (std::vector<std::string>{"export a backup", "import a backup", "back"}));
    m.select();
    CHECK(has(m.takeEvents(), BackupMenuEvent::Export));
    goTo(m, "import a backup");
    CHECK(m.page() == BackupPage::Files);
    CHECK_EQ(labels(m.menu()), (std::vector<std::string>{"a.txt", "b.txt", "back"}));
    m.takeEvents();
    goTo(m, "b.txt");
    auto events = m.takeEvents();
    REQUIRE(has(events, BackupMenuEvent::Read));
    for (const auto& e : events)
        if (e.type == BackupMenuEvent::Read) CHECK_EQ(e.file, std::string("b.txt"));
    m.confirm("imports/b.txt: made 2026-12-17", {"achievements: 1 more earned, 1 medal up"}, true);
    CHECK(m.page() == BackupPage::Confirm);
    CHECK_EQ(m.menu().selected(), 0);
    CHECK(enabled(m.menu(), "merge it into this cabinet"));
    m.select();
    CHECK(has(m.takeEvents(), BackupMenuEvent::Apply));
    m.done("merged");
    CHECK(m.page() == BackupPage::Main);
    CHECK_EQ(m.message(), std::string("merged"));
    // Backing out of the question changes nothing.
    m.confirm("x", {}, true);
    m.back();
    CHECK(m.page() == BackupPage::Main);
    CHECK_EQ(m.message(), std::string("nothing was changed"));
    m.back();
    CHECK(has(m.takeEvents(), BackupMenuEvent::Close));
}

TEST_CASE(backup_menu_on_a_phone_uses_the_clipboard) {
    BackupMenu m;
    m.open(true, {});
    CHECK_EQ(labels(m.menu()), (std::vector<std::string>{"share a backup", "import from the clipboard", "back"}));
    goTo(m, "import from the clipboard");
    CHECK(has(m.takeEvents(), BackupMenuEvent::Paste));
    // A backup that changes nothing: the merge row is shut, the cursor on cancel.
    m.confirm("the clipboard", {"achievements: nothing new"}, false);
    CHECK(!enabled(m.menu(), "merge it into this cabinet"));
    CHECK_EQ(m.menu().selected(), 1);
    CHECK(!m.message().empty());
}

TEST_CASE(editor_inserts_a_pasted_level_after_the_current_one) {
    LevelEditor ed(LevelEditor::blankPack("p"));
    gameplay::LevelDef pasted = LevelEditor::blankLevel();
    pasted.launchCount = 17;
    ed.markSaved();
    REQUIRE(ed.insertLevel(pasted));
    CHECK_EQ(ed.levelCount(), 2);
    CHECK_EQ(ed.levelIndex(), 1);
    CHECK_EQ(ed.level().launchCount, 17);
    CHECK_EQ(ed.level().round, 2);
    CHECK(ed.dirty());
    REQUIRE(ed.undo());
    CHECK_EQ(ed.levelCount(), 1);
    while (ed.levelCount() < gameplay::kMaxPackLevels) REQUIRE(ed.addLevel());
    CHECK(!ed.insertLevel(pasted));
}
