// 1.3: the extras' reading pages (arcade/PagesMenu) - turning pages and sections, the action row, back.

#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/PagesMenu.hpp"

using namespace spindle;
using namespace spindle::arcade;

namespace {

int count(const std::vector<PagesMenuAction>& events, PagesMenuEvent type) {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const PagesMenuAction& a) { return a.type == type; }));
}

int rowOf(const PagesMenu& m, std::string_view label) {
    const auto& items = m.menu().items();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].label == label) return static_cast<int>(i);
    return -1;
}

std::string valueOf(const PagesMenu& m, std::string_view label) {
    const int i = rowOf(m, label);
    if (i < 0) return "<missing>";
    const auto& item = m.menu().items()[static_cast<std::size_t>(i)];
    return item.value ? item.value() : std::string();
}

BoardSection section(std::string name, int pages) {
    BoardSection s{std::move(name), {}};
    for (int i = 0; i < pages; ++i) s.pages.push_back({std::format("{} {}", s.name, i + 1), {}, {}, {}, std::nullopt, false});
    return s;
}

} // namespace

TEST_CASE(pages_menu_records_turn_the_mode_with_left_and_right_and_wrap) {
    PagesMenu m;
    m.open(PagesKind::Records, {section("mode", 14)}, {}, 0, 13);
    REQUIRE(m.isOpen());
    CHECK_EQ(m.page(), 13);
    CHECK_EQ(rowOf(m, "section"), -1); // one section: no section row
    CHECK_EQ(rowOf(m, "mode"), 0);
    CHECK_EQ(valueOf(m, "mode"), std::string("mode 14"));
    m.adjust(1);
    CHECK_EQ(m.page(), 0); // wrapped
    CHECK_EQ(count(m.takeEvents(), PagesMenuEvent::Sound), 1);
    // Left / right turn the page from the back row too.
    m.move(1);
    CHECK_EQ(m.menu().selected(), rowOf(m, "back"));
    m.adjust(-1);
    CHECK_EQ(m.page(), 13);
    CHECK_EQ(m.menu().selected(), rowOf(m, "back"));
    REQUIRE(m.current() != nullptr);
    CHECK_EQ(m.current()->title, std::string("mode 14"));
    m.takeEvents();
    m.select(); // on back
    CHECK_EQ(count(m.takeEvents(), PagesMenuEvent::Close), 1);
}

TEST_CASE(pages_menu_archives_switch_sections_and_start_each_on_its_first_page) {
    PagesMenu m;
    m.open(PagesKind::Archives, {section("history", 8), section("cabinet", 1), section("notes", 12)}, {}, 0, 3);
    CHECK_EQ(rowOf(m, "section"), 0);
    CHECK_EQ(rowOf(m, "page"), 1);
    CHECK_EQ(valueOf(m, "page"), std::string("4 of 8"));
    m.adjust(1); // the cursor is on the section row: the next section
    CHECK_EQ(m.section(), 1);
    CHECK_EQ(m.page(), 0);
    CHECK_EQ(rowOf(m, "page"), -1); // one page: no page row
    CHECK_EQ(valueOf(m, "section"), std::string("cabinet"));
    m.adjust(1);
    CHECK_EQ(m.section(), 2);
    CHECK_EQ(rowOf(m, "page"), 1);
    m.move(1); // the page row
    m.adjust(-1);
    CHECK_EQ(m.page(), 11);
    CHECK_EQ(valueOf(m, "page"), std::string("12 of 12"));
    m.select(); // enter on a value row turns it on
    CHECK_EQ(m.page(), 0);
    // Taps: the page row's left half turns back, the section row's right half forward.
    m.tap(rowOf(m, "page"), RowTap::ValueLeft);
    CHECK_EQ(m.page(), 11);
    m.tap(rowOf(m, "section"), RowTap::ValueRight);
    CHECK_EQ(m.section(), 0);
    CHECK_EQ(m.page(), 0);
}

TEST_CASE(pages_menu_story_action_and_message) {
    PagesMenu m;
    m.open(PagesKind::Story, {section("story", 1)}, "save the picture");
    CHECK_EQ(rowOf(m, "save the picture"), 0);
    CHECK_EQ(rowOf(m, "back"), 1);
    m.select();
    const auto ev = m.takeEvents();
    REQUIRE(count(ev, PagesMenuEvent::Action) == 1);
    m.setMessage("saved to screenshots/spindle-story.png");
    CHECK_EQ(m.message(), std::string("saved to screenshots/spindle-story.png"));
    m.tap(rowOf(m, "back"), RowTap::Label);
    CHECK_EQ(count(m.takeEvents(), PagesMenuEvent::Close), 1);
    m.back();
    CHECK_EQ(count(m.takeEvents(), PagesMenuEvent::Close), 1);
}

TEST_CASE(pages_menu_refresh_keeps_the_place_where_it_still_exists) {
    PagesMenu m;
    m.open(PagesKind::Statistics, {section("statistics", 5)}, {}, 0, 4);
    m.setMessage("x");
    m.refresh({section("statistics", 5)});
    CHECK_EQ(m.page(), 4);
    m.refresh({section("statistics", 2)});
    CHECK_EQ(m.page(), 1);
    m.refresh({});
    CHECK(m.current() == nullptr);
    m.adjust(1); // nothing to turn
    CHECK_EQ(m.page(), 0);
    m.open(PagesKind::Statistics, {section("statistics", 3)});
    m.adjust(1);
    CHECK(m.message().empty());
}
