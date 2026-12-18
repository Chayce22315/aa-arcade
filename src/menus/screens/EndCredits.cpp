// The end credits (docs/RULES.md "The end credits"): the roll going up over black, the studio's logo
// small and still, and the last card staying in the middle.

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

#include "arcade/EndCredits.hpp"
#include "menus/Screens.hpp"
#include "menus/screens/Common.hpp"
#include "render/StudioLogo.hpp"

namespace spindle::menus {

namespace screens {

namespace {

constexpr Color kLabel{0.7f, 0.72f, 0.76f, 1.0f};
constexpr float kFadeRows = 1.6f;        // lines fade in and out over this much of the top and bottom
constexpr float kLogoRows = 2.9f;        // the logo's size: small, as the studio asked
constexpr float kNumberGap = 24.0f;      // reference px between a number's label and its value
constexpr float kHintRows = 1.3f;        // the strip at the bottom for the hint: lines fade out above it

// The logo's squares, `size` px wide with its top-left at o.
void drawLogo(const ScreenContext& c, Vec2 o, float size, float alpha) {
    const float k = size / render::kStudioLogoSize;
    for (const render::LogoSquare& s : render::studioLogo())
        c.r.fillRect({o.x + s.rect.x * k, o.y + s.rect.y * k, s.rect.w * k, s.rect.h * k}, s.color.withAlpha(alpha));
}

void drawRollLine(const ScreenContext& c, const arcade::RollLine& line, float top, float row, float alpha) {
    const float cx = midX(c);
    const float h = arcade::rollLineRows(line.kind) * row;
    const float width = c.layout.area.w - px(c, 160);
    const auto centred = [&](std::string_view s, float cap, Color col) {
        const float fitted = fitCap(s, width, cap);
        c.r.text(s, {cx, top + (h - fitted) * 0.5f}, fitted, col.withAlpha(alpha), Align::Center);
    };
    switch (line.kind) {
    case arcade::RollLineKind::Title: centred(line.text, capPx(c, 96), colors::kWhite); break;
    case arcade::RollLineKind::Heading: centred(line.text, capPx(c, 22), kGold); break;
    case arcade::RollLineKind::Name: centred(line.text, capPx(c, 34), colors::kWhite); break;
    case arcade::RollLineKind::Text: centred(line.text, capPx(c, 24), kLabel); break;
    case arcade::RollLineKind::End: centred(line.text, capPx(c, 64), colors::kWhite); break;
    case arcade::RollLineKind::Gap: break;
    case arcade::RollLineKind::Logo: {
        const float size = kLogoRows * row;
        drawLogo(c, {cx - size * 0.5f, top + (h - size) * 0.5f}, size, alpha);
        break;
    }
    case arcade::RollLineKind::Number: {
        const float cap = capPx(c, 24);
        const float y = top + (h - cap) * 0.5f;
        c.r.text(line.text, {cx - px(c, kNumberGap), y}, cap, kLabel.withAlpha(alpha), Align::Right);
        c.r.text(line.value, {cx + px(c, kNumberGap), y}, cap, colors::kWhite.withAlpha(alpha), Align::Left);
        break;
    }
    }
}

} // namespace

} // namespace screens

void drawEndCredits(const ScreenContext& c, const arcade::EndCredits& roll) {
    using namespace screens;
    scrim(c, 0.92f);
    const float row = c.layout.area.h / arcade::kRollVisibleRows;
    const float scroll = static_cast<float>(roll.scroll());
    for (std::size_t i = 0; i < roll.lines().size(); ++i) {
        const arcade::RollLine& line = roll.lines()[i];
        const float rows = arcade::rollLineRows(line.kind);
        const float at = arcade::kRollVisibleRows + roll.lineTop(i) - scroll; // rows from the top of the area
        if (at + rows < 0.0f || at > arcade::kRollVisibleRows) continue;
        // Fades at the edges (by the line's middle), the bottom one above the hint's strip; the last card,
        // once stopped, is never faded.
        const float mid = at + rows * 0.5f;
        float alpha = std::clamp(std::min(mid, arcade::kRollVisibleRows - kHintRows - mid) / kFadeRows, 0.0f, 1.0f);
        if (line.kind == arcade::RollLineKind::End && roll.atEnd()) alpha = 1.0f;
        if (alpha <= 0.0f) continue;
        drawRollLine(c, line, c.layout.area.y + at * row, row, alpha);
    }
    const float cx = midX(c);
    if (roll.canLeave()) {
        promptAt(c, c.touchUi ? "TAP TO LEAVE" : "PRESS ANY BUTTON", cx, areaY(c, 900), 28);
    } else if (!roll.atEnd()) {
        const std::string hint = roll.fast() ? std::string("fast forward x4") : std::string(c.touchUi ? "tap: fast forward" : "fire: fast forward   back: leave");
        textAt(c, hint, cx, areaY(c, 1030), 16, roll.fast() ? kGold : colors::kFaint);
    }
}

} // namespace spindle::menus
