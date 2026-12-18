// The app icon that follows the theme (render/AppIcon): which icon a theme asks for, and the settling
// that keeps a run of theme steps down to one change.

#include <string>

#include "Test.hpp"
#include "render/AppIcon.hpp"

using namespace spindle;
using render::AppIconSync;
using render::ThemeId;

TEST_CASE(app_icon_follows_the_theme_only_when_asked) {
    for (std::size_t i = 0; i < render::kThemeCount; ++i) {
        const auto id = static_cast<ThemeId>(i);
        CHECK(render::appIconFor(id, false).empty());
        if (id == render::kDefaultAppIcon)
            CHECK(render::appIconFor(id, true).empty());
        else
            CHECK_EQ(std::string(render::appIconFor(id, true)), std::string(render::themeKey(id)));
    }
    CHECK(render::appIconFor(ThemeId::Count, true).empty());
}

TEST_CASE(app_icon_default_is_classic_for_the_gen_art_tool) {
    // tools/gen_art.py draws the installed icon from this constant; a change here redraws it.
    CHECK(render::kDefaultAppIcon == ThemeId::Classic);
}

TEST_CASE(app_icon_sync_sends_the_first_wish_at_once) {
    AppIconSync sync;
    CHECK(!sync.applied().has_value());
    const auto first = sync.update("midnight", 0.0);
    REQUIRE(first.has_value());
    CHECK_EQ(*first, std::string("midnight"));
    CHECK(!sync.update("midnight", 0.1).has_value());
    CHECK(!sync.update("midnight", 100.0).has_value());

    AppIconSync fresh;
    const auto none = fresh.update("", 5.0); // the default icon is a wish too: a desktop window needs it
    REQUIRE(none.has_value());
    CHECK(none->empty());
}

TEST_CASE(app_icon_sync_waits_for_a_change_to_settle) {
    AppIconSync sync;
    sync.update("", 0.0);
    CHECK(!sync.update("paper", 1.0).has_value());
    CHECK(!sync.update("paper", 1.0 + AppIconSync::kSettleSeconds - 0.01).has_value());
    const auto sent = sync.update("paper", 1.0 + AppIconSync::kSettleSeconds);
    REQUIRE(sent.has_value());
    CHECK_EQ(*sent, std::string("paper"));
    CHECK_EQ(*sync.applied(), std::string("paper"));
    CHECK(!sync.update("paper", 10.0).has_value());
}

TEST_CASE(app_icon_sync_stepping_through_themes_sends_one_change) {
    AppIconSync sync;
    sync.update("", 0.0);
    double t = 1.0;
    int sent = 0;
    for (const char* key : {"midnight", "paper", "sunset", "phosphor", "spindle"}) {
        for (int frame = 0; frame < 30; ++frame, t += 1.0 / 60.0) // half a second on each
            if (sync.update(key, t)) ++sent;
    }
    CHECK_EQ(sent, 0);
    for (int frame = 0; frame < 120; ++frame, t += 1.0 / 60.0)
        if (const auto icon = sync.update("spindle", t)) {
            ++sent;
            CHECK_EQ(*icon, std::string("spindle"));
        }
    CHECK_EQ(sent, 1);
}

TEST_CASE(app_icon_sync_going_back_before_it_settles_sends_nothing) {
    AppIconSync sync;
    sync.update("sunset", 0.0);
    CHECK(!sync.update("", 1.0).has_value());
    CHECK(!sync.update("sunset", 2.0).has_value()); // back where it was: nothing to change
    CHECK(!sync.update("sunset", 10.0).has_value());
    // ...and a new change starts its own wait.
    CHECK(!sync.update("", 11.0).has_value());
    CHECK(!sync.update("", 12.0).has_value());
    const auto sent = sync.update("", 11.0 + AppIconSync::kSettleSeconds);
    REQUIRE(sent.has_value());
    CHECK(sent->empty());
}
