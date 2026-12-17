// 1.3: the custom match screen - the preset list, the edit and rings pages, saving, share codes.

#include <algorithm>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/PresetsMenu.hpp"

using namespace spindle;
using namespace spindle::arcade;
using gameplay::ModeId;
using gameplay::PowerupKind;

namespace {

int count(const std::vector<PresetsMenuAction>& events, PresetsMenuEvent type) {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const PresetsMenuAction& a) { return a.type == type; }));
}

const PresetsMenuAction* find(const std::vector<PresetsMenuAction>& events, PresetsMenuEvent type) {
    for (const auto& a : events)
        if (a.type == type) return &a;
    return nullptr;
}

int rowOf(const PresetsMenu& m, std::string_view label) {
    const auto& items = m.menu().items();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].label == label) return static_cast<int>(i);
    return -1;
}

std::string valueOf(const PresetsMenu& m, std::string_view label) {
    const int i = rowOf(m, label);
    if (i < 0) return "<missing>";
    const auto& item = m.menu().items()[static_cast<std::size_t>(i)];
    return item.value ? item.value() : std::string();
}

void goTo(PresetsMenu& m, std::string_view label) {
    const int i = rowOf(m, label);
    REQUIRE(i >= 0);
    m.tap(i, RowTap::Label);
}

// Moves the cursor onto a row without touching it (a tap on a value row steps the value).
void cursorTo(PresetsMenu& m, std::string_view label) {
    for (std::size_t i = 0; i < m.menu().items().size(); ++i) {
        if (m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label == label) return;
        m.move(1);
    }
    REQUIRE(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label == label);
}

Presets two() {
    Presets ps;
    MatchPreset a;
    a.name = "quick";
    a.mode = ModeId::Blitz;
    ps.add(a);
    MatchPreset b;
    b.name = "long";
    b.tries = 9;
    ps.add(b);
    return ps;
}

} // namespace

TEST_CASE(presets_menu_lists_the_presets_then_new_paste_and_back) {
    PresetsMenu m;
    m.open(two(), true);
    REQUIRE(m.isOpen());
    CHECK(m.page() == PresetsPage::List);
    CHECK_EQ(rowOf(m, "quick"), 0);
    CHECK_EQ(rowOf(m, "long"), 1);
    CHECK(rowOf(m, "new preset") > 1);
    CHECK(rowOf(m, "paste a code") > 1);
    CHECK(rowOf(m, "back") > 1);
    CHECK(!m.editing().has_value());
    m.back();
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Close), 1);
}

TEST_CASE(presets_menu_new_preset_saves_and_opens_it_on_the_mode_row) {
    PresetsMenu m;
    m.open({}, true);
    goTo(m, "new preset");
    auto ev = m.takeEvents();
    CHECK_EQ(count(ev, PresetsMenuEvent::Save), 1);
    REQUIRE(m.page() == PresetsPage::Edit);
    REQUIRE(m.editing().has_value());
    CHECK_EQ(m.presets().size(), 1u);
    CHECK_EQ(m.presets().at(0).name, std::string("battle"));
    CHECK_EQ(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label, std::string("mode"));
    // An automatic name follows the mode.
    m.adjust(1);
    CHECK(m.presets().at(0).mode != ModeId::Battle);
    CHECK_EQ(m.presets().at(0).name, std::string(gameplay::modeKey(m.presets().at(0).mode)));
}

TEST_CASE(presets_menu_never_offers_daily_or_the_extras) {
    PresetsMenu m;
    m.open({}, true);
    goTo(m, "new preset");
    std::vector<ModeId> seen;
    for (int i = 0; i < 40; ++i) {
        m.adjust(1);
        seen.push_back(m.presets().at(0).mode);
    }
    for (ModeId id : seen) CHECK(presetModeAllowed(id));
    CHECK(std::find(seen.begin(), seen.end(), ModeId::Daily) == seen.end());
    CHECK(std::find(seen.begin(), seen.end(), ModeId::Infinite) == seen.end());
    CHECK(std::find(seen.begin(), seen.end(), ModeId::Gauntlet) != seen.end());
}

TEST_CASE(presets_menu_edits_stay_in_range_and_save_when_leaving) {
    PresetsMenu m;
    m.open(two(), true);
    goTo(m, "long"); // tries 9
    REQUIRE(m.page() == PresetsPage::Edit);
    (void)m.takeEvents();
    cursorTo(m, "tries");
    m.adjust(1);
    CHECK_EQ(m.presets().at(1).tries, kPresetMaxTries);
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Save), 0); // nothing changed yet
    m.adjust(-1);
    CHECK_EQ(m.presets().at(1).tries, 8);
    cursorTo(m, "round time");
    m.adjust(1);
    CHECK_EQ(m.presets().at(1).roundSeconds, 45 + kPresetRoundSecondsStep);
    CHECK_EQ(valueOf(m, "round time"), std::string("50 s"));
    cursorTo(m, "circle speed");
    m.adjust(-1);
    CHECK_EQ(valueOf(m, "circle speed"), std::string("95%"));
    for (int i = 0; i < 40; ++i) m.adjust(-1);
    CHECK_EQ(valueOf(m, "circle speed"), std::string("50%"));
    goTo(m, "fire meter"); // a tap on a switch flips it
    CHECK(!m.presets().at(1).fireMeter);
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Save), 0); // saved once, on the way out
    m.back();
    CHECK(m.page() == PresetsPage::List);
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Save), 1);
    CHECK_EQ(m.menu().selected(), 1); // back on the preset just edited
}

TEST_CASE(presets_menu_rings_page_toggles_each_kind_and_all) {
    PresetsMenu m;
    m.open(two(), true);
    goTo(m, "quick");
    CHECK_EQ(valueOf(m, "rings"), std::string("all"));
    goTo(m, "rings");
    REQUIRE(m.page() == PresetsPage::Rings);
    goTo(m, std::string(gameplay::powerupName(PowerupKind::Shield)));
    CHECK_EQ(m.presets().at(0).rings.size(), gameplay::kAllPowerups.size() - 1);
    goTo(m, "all off");
    CHECK(m.presets().at(0).rings.empty());
    goTo(m, std::string(gameplay::powerupName(PowerupKind::Gold)));
    goTo(m, std::string(gameplay::powerupName(PowerupKind::Shield)));
    // Kept in the canonical order whichever was switched on first.
    const std::vector<PowerupKind> both = normalizedPreset([] {
        MatchPreset p;
        p.rings = {PowerupKind::Gold, PowerupKind::Shield};
        return p;
    }()).rings;
    CHECK(m.presets().at(0).rings == both);
    m.back();
    REQUIRE(m.page() == PresetsPage::Edit);
    CHECK_EQ(valueOf(m, "rings"), std::string("2 of 11"));
    CHECK_EQ(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label, std::string("rings"));
}

TEST_CASE(presets_menu_play_needs_free_play_and_saves_first) {
    PresetsMenu m;
    m.open(two(), false);
    goTo(m, "quick");
    REQUIRE(m.page() == PresetsPage::Edit);
    CHECK(!m.menu().items()[static_cast<std::size_t>(rowOf(m, "play"))].enabled);
    CHECK_EQ(valueOf(m, "play"), std::string("free play only"));
    CHECK(m.menu().items()[static_cast<std::size_t>(m.menu().selected())].label != "play");
    m.tap(rowOf(m, "play"), RowTap::Label);
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Play), 0);
    m.setCanPlay(true);
    cursorTo(m, "tries");
    m.adjust(1);
    (void)m.takeEvents();
    goTo(m, "play");
    const auto ev = m.takeEvents();
    REQUIRE(find(ev, PresetsMenuEvent::Play) != nullptr);
    CHECK_EQ(find(ev, PresetsMenuEvent::Play)->index, 0u);
    CHECK_EQ(count(ev, PresetsMenuEvent::Save), 1);
    // The save comes before the play, so the match starts on what is on disk.
    CHECK(find(ev, PresetsMenuEvent::Save) < find(ev, PresetsMenuEvent::Play));
}

TEST_CASE(presets_menu_delete_asks_twice) {
    PresetsMenu m;
    m.open(two(), true);
    goTo(m, "quick");
    goTo(m, "delete");
    CHECK_EQ(m.presets().size(), 2u);
    CHECK_EQ(valueOf(m, "delete"), std::string("press again"));
    m.move(-1); // moving away forgets it
    m.move(1);
    CHECK_EQ(valueOf(m, "delete"), std::string(""));
    m.select();
    m.select();
    CHECK_EQ(m.presets().size(), 1u);
    CHECK_EQ(m.presets().at(0).name, std::string("long"));
    CHECK(m.page() == PresetsPage::List);
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Save), 1);
    CHECK_EQ(m.message(), std::string("deleted 'quick'"));
}

TEST_CASE(presets_menu_share_and_paste_round_trip) {
    PresetsMenu m;
    m.open(two(), true);
    goTo(m, "quick");
    goTo(m, "share code");
    const auto ev = m.takeEvents();
    REQUIRE(find(ev, PresetsMenuEvent::Copy) != nullptr);
    const auto code = presetShareCode(m.presets().at(find(ev, PresetsMenuEvent::Copy)->index));
    REQUIRE(code.has_value());
    m.back();
    goTo(m, "paste a code");
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Paste), 1);
    CHECK(m.paste(*code));
    CHECK_EQ(m.presets().size(), 3u);
    CHECK_EQ(m.presets().at(2).name, std::string("quick 2")); // a clash gets a number
    CHECK(m.presets().at(2).mode == ModeId::Blitz);
    CHECK(m.page() == PresetsPage::Edit);
    CHECK_EQ(count(m.takeEvents(), PresetsMenuEvent::Save), 1);
    CHECK(!m.paste("SPP1-nonsense"));
    CHECK(m.message().starts_with("not a preset code"));
    CHECK(!m.paste(""));
    CHECK(m.message().find("empty") != std::string::npos);
}

TEST_CASE(presets_menu_holds_at_most_eight) {
    Presets ps;
    for (std::size_t i = 0; i < kMaxPresets; ++i) ps.add({});
    PresetsMenu m;
    m.open(ps, true);
    CHECK(!m.menu().items()[static_cast<std::size_t>(rowOf(m, "new preset"))].enabled);
    CHECK(!m.menu().items()[static_cast<std::size_t>(rowOf(m, "paste a code"))].enabled);
    const auto code = presetShareCode(MatchPreset{});
    REQUIRE(code.has_value());
    CHECK(!m.paste(*code));
    CHECK_EQ(m.presets().size(), kMaxPresets);
}
