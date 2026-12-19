// The extras: a card of rows over the turning title circle, the picked row's blurb under them.

#include <algorithm>
#include <format>
#include <optional>
#include <string>

#include "menus/screens/Common.hpp"

namespace spindle::menus {

namespace {

// The mode a row starts, for its icon (the finale is a gauntlet).
std::optional<gameplay::ModeId> rowMode(arcade::ExtrasRow row) {
    switch (row) {
    case arcade::ExtrasRow::Infinite: return gameplay::ModeId::Infinite;
    case arcade::ExtrasRow::BossRush: return gameplay::ModeId::BossRush;
    case arcade::ExtrasRow::Finale: return gameplay::ModeId::Gauntlet;
    default: return std::nullopt;
    }
}

} // namespace

void drawExtras(const ScreenContext& c, const arcade::ExtrasMenu& menu, MenuHits& hits) {
    using namespace screens;
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const MenuPage& page = menu.menu();
    float rowH = menuRowHeight(c);
    const float head = px(c, 150.0f), foot = px(c, 120.0f);
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.55f, (H - 2.0f * gap - head - foot) / rowsH0);
    const float cardH = head + foot + menuRowsHeight(c, page, rowH);
    const float cardW = std::min(px(c, 900.0f), W - 2.0f * gap);
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    drawCard(c, card, kGold.withAlpha(grow));
    const float pad = px(c, 30.0f);
    c.r.text("extras", {card.x + pad, card.y + px(c, 28.0f)}, capPx(c, 40.0f), colors::kWhite.withAlpha(grow));
    const char* note = "games outside the vote, and everything this cabinet remembers";
    c.r.text(note, {card.x + pad, card.y + px(c, 92.0f)}, fitCap(note, cardW - 2.0f * pad - px(c, 90.0f), capPx(c, 16.0f)),
             colors::kDim.withAlpha(grow));
    const arcade::ExtrasEntry* at = menu.current();
    if (at)
        if (const auto mode = rowMode(at->row)) drawModeIcon(c, *mode, {card.x + card.w - px(c, 70.0f), card.y + px(c, 70.0f)}, px(c, 34.0f), kGold.withAlpha(grow));
    const float rowsEnd = drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
    if (at) {
        const std::string blurb(arcade::extrasRowBlurb(at->row));
        c.r.text(blurb, {card.x + card.w * 0.5f, rowsEnd + px(c, 22.0f)}, fitCap(blurb, card.w - 2.0f * pad, capPx(c, 16.0f)),
                 colors::kWhite.withAlpha(0.85f * grow), Align::Center);
    }
    const std::string hint = c.touchUi ? "tap a row to start it" : "up / down: choose     enter / fire: pick     X / back: title";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, card.w - 2.0f * pad, capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
}

// Custom match: the same card, its title the page (the presets, one preset, its rings).
void drawPresets(const ScreenContext& c, const arcade::PresetsMenu& menu, MenuHits& hits) {
    using namespace screens;
    using arcade::PresetsPage;
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const MenuPage& page = menu.menu();
    const auto editing = menu.editing();
    const arcade::MatchPreset* preset = editing ? &menu.presets().at(*editing) : nullptr;
    float rowH = menuRowHeight(c);
    const float head = px(c, 150.0f), foot = px(c, 130.0f);
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.5f, (H - 2.0f * gap - head - foot) / rowsH0);
    const float cardH = head + foot + menuRowsHeight(c, page, rowH);
    const float cardW = std::min(px(c, 900.0f), W - 2.0f * gap);
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    drawCard(c, card, kGold.withAlpha(grow));
    const float pad = px(c, 30.0f);
    std::string title = "custom match";
    std::string note = "your own rules, no vote - a friendly: no high scores, records or medals";
    if (preset && menu.page() == PresetsPage::Edit) {
        title = preset->name;
        note = menu.canPlay() ? "left / right changes a rule - it is saved as you go" : "edit it now, play it when free play is on";
    } else if (preset) {
        title = std::format("{}: rings", preset->name);
        note = "which rings can turn up (none: rings off)";
    } else if (menu.presets().empty()) {
        note = "no presets yet - make one, or paste a code from another cabinet";
    }
    const float titleW = cardW - 2.0f * pad - px(c, 90.0f);
    c.r.text(title, {card.x + pad, card.y + px(c, 28.0f)}, fitCap(title, titleW, capPx(c, 40.0f)), colors::kWhite.withAlpha(grow));
    c.r.text(note, {card.x + pad, card.y + px(c, 92.0f)}, fitCap(note, titleW, capPx(c, 16.0f)), colors::kDim.withAlpha(grow));
    // The icon: the edited preset's mode, or the list's selected preset's.
    std::optional<gameplay::ModeId> icon;
    if (preset) icon = preset->mode;
    else if (const int at = page.selected(); at >= 0 && static_cast<std::size_t>(at) < menu.presets().size())
        icon = menu.presets().at(static_cast<std::size_t>(at)).mode;
    if (icon) drawModeIcon(c, *icon, {card.x + card.w - px(c, 70.0f), card.y + px(c, 70.0f)}, px(c, 34.0f), kGold.withAlpha(grow));
    const float rowsEnd = drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
    // Under the rows: what just happened, else the selected preset in one line.
    std::string line = menu.message();
    if (line.empty() && menu.page() == PresetsPage::List)
        if (const int at = page.selected(); at >= 0 && static_cast<std::size_t>(at) < menu.presets().size())
            line = arcade::presetSummary(menu.presets().at(static_cast<std::size_t>(at)));
    if (line.empty() && preset && menu.page() == PresetsPage::Edit) line = arcade::presetSummary(*preset);
    if (!line.empty())
        c.r.text(line, {card.x + card.w * 0.5f, rowsEnd + px(c, 22.0f)}, fitCap(line, card.w - 2.0f * pad, capPx(c, 16.0f)),
                 (menu.message().empty() ? colors::kWhite.withAlpha(0.85f) : kGold).withAlpha(grow), Align::Center);
    const std::string hint = c.touchUi ? "tap a row - tap a value's left half to step it back"
                                       : "up / down: choose     left / right: change     enter / fire: pick     esc: back";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, card.w - 2.0f * pad, capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
}

} // namespace spindle::menus
