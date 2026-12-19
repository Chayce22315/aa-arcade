// The extras screen: rows as the app offers them, closed rows, the cursor, and what a pick says.

#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/ExtrasMenu.hpp"

using namespace spindle;
using arcade::ExtrasEntry;
using arcade::ExtrasMenu;
using arcade::ExtrasMenuAction;
using arcade::ExtrasMenuEvent;
using arcade::ExtrasRow;

namespace {

std::vector<ExtrasEntry> games() {
    return {{ExtrasRow::Infinite, true, ""}, {ExtrasRow::BossRush, true, ""}, {ExtrasRow::Finale, false, "not installed"},
            {ExtrasRow::Championship, false, "needs free play"}, {ExtrasRow::Credits, true, ""}};
}

std::vector<ExtrasMenuAction> chosen(ExtrasMenu& m) {
    std::vector<ExtrasMenuAction> out;
    for (const auto& a : m.takeEvents())
        if (a.type == ExtrasMenuEvent::Choose) out.push_back(a);
    return out;
}

} // namespace

TEST_CASE(extras_rows_have_names_and_blurbs) {
    for (int i = 0; i <= static_cast<int>(ExtrasRow::Credits); ++i) {
        const auto row = static_cast<ExtrasRow>(i);
        CHECK(!arcade::extrasRowName(row).empty());
        CHECK(!arcade::extrasRowBlurb(row).empty());
    }
}

TEST_CASE(extras_menu_picks_an_open_row_and_skips_closed_ones) {
    ExtrasMenu m;
    m.open(games());
    REQUIRE(m.isOpen());
    REQUIRE(m.current() != nullptr);
    CHECK(m.current()->row == ExtrasRow::Infinite);
    m.select();
    auto picks = chosen(m);
    REQUIRE(picks.size() == 1);
    CHECK(picks[0].row == ExtrasRow::Infinite);
    m.move(1);
    m.move(1); // over the finale and the championship, both closed
    CHECK(m.current()->row == ExtrasRow::Credits);
    m.move(1); // wraps
    CHECK(m.current()->row == ExtrasRow::Infinite);
    m.move(-1);
    CHECK(m.current()->row == ExtrasRow::Credits);
}

TEST_CASE(extras_menu_refuses_a_tap_on_a_closed_row) {
    ExtrasMenu m;
    m.open(games(), ExtrasRow::BossRush);
    CHECK(m.current()->row == ExtrasRow::BossRush);
    m.tap(3); // the championship: needs free play
    CHECK(chosen(m).empty());
    CHECK(m.current()->row == ExtrasRow::BossRush);
    m.tap(4);
    auto picks = chosen(m);
    REQUIRE(picks.size() == 1);
    CHECK(picks[0].row == ExtrasRow::Credits);
    m.tap(99); // nowhere
    CHECK(chosen(m).empty());
}

TEST_CASE(extras_menu_keeps_its_cursor_when_rows_change) {
    ExtrasMenu m;
    m.open(games(), ExtrasRow::Credits);
    auto opened = games();
    opened[3].open = true; // free play went on
    opened[3].note.clear();
    m.refresh(opened);
    CHECK(m.current()->row == ExtrasRow::Credits);
    m.move(-1);
    CHECK(m.current()->row == ExtrasRow::Championship);
    CHECK(m.menu().items()[3].enabled);
    CHECK(!m.menu().items()[2].enabled);
    REQUIRE(m.menu().items()[2].value);
    CHECK_EQ(m.menu().items()[2].value(), std::string("not installed"));
}

TEST_CASE(extras_menu_shows_rows_in_their_order_whatever_the_app_lists) {
    ExtrasMenu m;
    m.open({{ExtrasRow::Backup, true, ""}, {ExtrasRow::Records, true, ""}, {ExtrasRow::Infinite, true, ""}, {ExtrasRow::Packs, true, ""}},
           ExtrasRow::Packs);
    REQUIRE(m.entries().size() == 4u);
    CHECK(m.entries()[0].row == ExtrasRow::Infinite);
    CHECK(m.entries()[1].row == ExtrasRow::Records);
    CHECK(m.entries()[2].row == ExtrasRow::Packs);
    CHECK(m.entries()[3].row == ExtrasRow::Backup);
    CHECK(m.current()->row == ExtrasRow::Packs);
    m.refresh({{ExtrasRow::Packs, true, ""}, {ExtrasRow::Infinite, true, ""}, {ExtrasRow::Records, true, ""}});
    CHECK(m.entries()[1].row == ExtrasRow::Records);
    CHECK(m.current()->row == ExtrasRow::Packs);
    m.move(-1);
    CHECK(m.current()->row == ExtrasRow::Records);
}

TEST_CASE(extras_menu_back_closes) {
    ExtrasMenu m;
    m.open({});
    CHECK(m.current() == nullptr);
    m.select(); // nothing to pick
    CHECK(chosen(m).empty());
    m.back();
    bool closed = false;
    for (const auto& a : m.takeEvents()) closed = closed || a.type == ExtrasMenuEvent::Close;
    CHECK(closed);
}
