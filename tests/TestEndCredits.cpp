// The end credits (arcade/EndCredits): reading credits.txt, the cabinet's numbers woven in, and the roll's
// timing: watched once at the last card, fast forward, leaving early.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/EndCredits.hpp"
#include "assets/EmbeddedAssets.hpp"

using namespace spindle;
using arcade::EndCredits;
using arcade::EndCreditsEvent;
using arcade::RollLine;
using arcade::RollLineKind;

namespace {

int count(const std::vector<arcade::EndCreditsAction>& events, EndCreditsEvent type) {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [type](const auto& e) { return e.type == type; }));
}

// Runs the roll for `seconds` in sixtieths, gathering what it said.
std::vector<arcade::EndCreditsAction> run(EndCredits& roll, double seconds) {
    std::vector<arcade::EndCreditsAction> all;
    for (double t = 0.0; t < seconds; t += 1.0 / 60.0) {
        roll.update(1.0 / 60.0);
        for (const auto& e : roll.takeEvents()) all.push_back(e);
    }
    return all;
}

std::vector<RollLine> shortRoll() { return arcade::rollLines("! spindle\n# made by\n* someone\n\nplain\n@end bye\n", {}); }

} // namespace

TEST_CASE(end_credits_read_every_kind_and_weave_in_the_numbers) {
    const std::vector<arcade::BoardLine> numbers{{"games played", "12", {}, false}, {"needles placed", "340", {}, false}};
    const auto lines = arcade::rollLines("; a comment\r\n! spindle\r\n# made by\n@logo\n*  Someone \n\nplain words\n@numbers\n@end so long\nafter the end\n", numbers);
    const std::vector<RollLine> want{
        {RollLineKind::Title, "spindle", {}},          {RollLineKind::Heading, "made by", {}},
        {RollLineKind::Logo, {}, {}},                  {RollLineKind::Name, "Someone", {}},
        {RollLineKind::Gap, {}, {}},                   {RollLineKind::Text, "plain words", {}},
        {RollLineKind::Number, "games played", "12"},  {RollLineKind::Number, "needles placed", "340"},
        {RollLineKind::End, "so long", {}},
    };
    CHECK(lines == want);
}

TEST_CASE(end_credits_always_end_on_a_last_card) {
    auto lines = arcade::rollLines("just this\n\n\n", {});
    REQUIRE(lines.size() == std::size_t{2}); // the trailing gaps go; a last card is added
    CHECK(lines[1] == (RollLine{RollLineKind::End, "goodbye, spindle", {}}));
    lines = arcade::rollLines("@end\n", {});
    REQUIRE(lines.size() == std::size_t{1});
    CHECK_EQ(lines[0].text, std::string("goodbye, spindle"));
}

TEST_CASE(end_credits_text_is_the_studios_and_names_what_spindle_uses) {
    const auto text = assets::embeddedText("credits.txt");
    REQUIRE(text.has_value());
    const auto lines = arcade::rollLines(*text, {{"games played", "0", {}, false}});
    const auto has = [&lines](RollLineKind k, std::string_view words) {
        return std::any_of(lines.begin(), lines.end(), [&](const RollLine& l) { return l.kind == k && l.text == words; });
    };
    CHECK(lines.front() == (RollLine{RollLineKind::Title, "spindle", {}}));
    CHECK(has(RollLineKind::Name, "Pixelated Studios"));
    CHECK(has(RollLineKind::Name, "SDL 3"));
    CHECK(has(RollLineKind::Name, "Lua 5.4"));
    CHECK(has(RollLineKind::Name, "Mbed TLS"));
    CHECK(has(RollLineKind::Number, "games played"));
    CHECK(std::count_if(lines.begin(), lines.end(), [](const RollLine& l) { return l.kind == RollLineKind::Logo; }) == 1);
    CHECK(lines.back() == (RollLine{RollLineKind::End, "goodbye, spindle", {}}));
    // The roll never wraps: every line fits a phone held sideways at the roll's text size.
    for (const RollLine& l : lines) {
        CHECK(l.text.size() <= std::size_t{56});
        if (l.text.size() > 56) test::fail(__FILE__, __LINE__, "too long: " + l.text);
    }
}

TEST_CASE(end_credits_roll_up_and_stop_with_the_last_card_in_the_middle) {
    EndCredits roll;
    roll.open(shortRoll(), true);
    CHECK(roll.isOpen() && roll.fromExtras());
    CHECK_EQ(roll.scroll(), 0.0);
    // The first line starts just under the screen.
    CHECK_EQ(arcade::kRollVisibleRows + roll.lineTop(0) - static_cast<float>(roll.scroll()), arcade::kRollVisibleRows);
    const std::size_t last = roll.lines().size() - 1;
    const double middle = static_cast<double>(arcade::kRollVisibleRows + roll.lineTop(last) + arcade::rollLineRows(RollLineKind::End) * 0.5f) - roll.endScroll();
    CHECK(std::abs(middle - static_cast<double>(arcade::kRollVisibleRows) * 0.5) < 1e-6);
    const double seconds = roll.endScroll() / arcade::kRollRowsPerSecond;
    auto events = run(roll, seconds * 0.5);
    CHECK(!roll.atEnd() && count(events, EndCreditsEvent::Watched) == 0);
    events = run(roll, seconds * 0.5 + 0.1);
    CHECK(roll.atEnd() && roll.watched());
    CHECK_EQ(count(events, EndCreditsEvent::Watched), 1);
    CHECK_EQ(roll.scroll(), roll.endScroll()); // it stops there
    events = run(roll, 10.0);
    CHECK_EQ(count(events, EndCreditsEvent::Watched), 0); // once per roll
    CHECK_EQ(roll.scroll(), roll.endScroll());
}

TEST_CASE(end_credits_fast_forward_and_leaving) {
    EndCredits roll;
    roll.open(shortRoll(), false);
    roll.press(); // fast forward on
    CHECK(roll.fast());
    const double seconds = roll.endScroll() / (arcade::kRollRowsPerSecond * arcade::kRollFastForward);
    auto events = run(roll, seconds + 0.1);
    CHECK(roll.atEnd() && !roll.fast());
    CHECK_EQ(count(events, EndCreditsEvent::Watched), 1); // fast forward still counts
    // A press on the last card does nothing until it has stayed a moment, then leaves.
    roll.press();
    CHECK_EQ(count(roll.takeEvents(), EndCreditsEvent::Close), 0);
    run(roll, arcade::kRollEndHold);
    CHECK(roll.canLeave());
    roll.press();
    CHECK_EQ(count(roll.takeEvents(), EndCreditsEvent::Close), 1);

    // Back before the end leaves at once and is not watched.
    roll.open(shortRoll(), false);
    run(roll, 1.0);
    roll.back();
    const auto left = roll.takeEvents();
    CHECK_EQ(count(left, EndCreditsEvent::Close), 1);
    CHECK_EQ(count(left, EndCreditsEvent::Watched), 0);
    CHECK(!roll.watched());
    // A second press toggles fast forward back off.
    roll.press();
    roll.press();
    CHECK(!roll.fast());
}
