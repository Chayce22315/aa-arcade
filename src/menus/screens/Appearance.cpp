// Theme backdrops and overlays, needle skins and the pickers' preview (docs/RULES.md "Themes and
// needle skins").

#include <algorithm>
#include <cmath>
#include <vector>

#include "menus/screens/Common.hpp"

namespace spindle::menus {

using screens::kTau;
using render::Color;
using render::Vec2;

namespace {

// Curtain call: velvet folds the full height, a spotlight from above the top edge, footlights below.
constexpr float kCurtainFold = 72.0f;        // one fold's width at the 1080p scale (folds fit the width exactly)
constexpr float kCurtainShade = 0.34f;       // black at this alpha where two folds meet
// The sheen and spotlight stack on the backdrop's top colour; at these alphas the brightest spot (a crest at
// the top centre) still holds the dim labels at 4.5:1. Raise them only after measuring that spot again.
constexpr float kCurtainSheen = 0.03f;       // a warm sheen down each fold's crest
constexpr int kSpotlightRings = 6;           // concentric discs, each adding kSpotlightAlpha of warm light
constexpr float kSpotlightAlpha = 0.012f;
constexpr float kFootlightsHeight = 0.18f;   // share of the screen height the footlights' glow reaches
constexpr float kFootlightsAlpha = 0.10f;
constexpr Color kStageLight{1.0f, 0.8f, 0.55f, 1.0f};

void drawCurtain(render::Renderer2D& r, const render::ScreenLayout& l) {
    const int folds = std::max(1, static_cast<int>(std::ceil(l.width / std::max(24.0f, kCurtainFold * l.scale))));
    const float w = l.width / static_cast<float>(folds);
    const Color shade{0.0f, 0.0f, 0.0f, kCurtainShade}, clear{0.0f, 0.0f, 0.0f, 0.0f};
    const Color sheen = kStageLight.withAlpha(kCurtainSheen), noSheen = kStageLight.withAlpha(0.0f);
    for (int i = 0; i < folds; ++i) {
        const float x = static_cast<float>(i) * w;
        r.gradientRectH({x, 0.0f, w * 0.5f, l.height}, shade, clear);
        r.gradientRectH({x + w * 0.5f, 0.0f, w * 0.5f, l.height}, clear, shade);
        r.gradientRectH({x + w * 0.3f, 0.0f, w * 0.2f, l.height}, noSheen, sheen);
        r.gradientRectH({x + w * 0.5f, 0.0f, w * 0.2f, l.height}, sheen, noSheen);
    }
    for (int i = 0; i < kSpotlightRings; ++i) {
        const float k = static_cast<float>(i + 1) / static_cast<float>(kSpotlightRings);
        r.fillCircle({l.width * 0.5f, -0.15f * l.height}, l.height * (0.35f + 0.6f * k), kStageLight.withAlpha(kSpotlightAlpha));
    }
    const float footH = l.height * kFootlightsHeight;
    r.gradientRect({0.0f, l.height - footH, l.width, footH}, kStageLight.withAlpha(0.0f), kStageLight.withAlpha(kFootlightsAlpha));
}

// Phosphor: one dark line every few output pixels.
constexpr float kScanlineAlpha = 0.2f;
constexpr float kScanlinesPer1080 = 360.0f;

// Skin colours (classic palette; the theme maps them like everything else).
constexpr Color kNeonGlow{0.25f, 0.95f, 1.0f, 1.0f};
constexpr Color kCandyRed{0.92f, 0.12f, 0.18f, 1.0f};
constexpr Color kGoldNeedle{1.0f, 0.8f, 0.28f, 1.0f};
constexpr Color kGoldHighlight{1.0f, 0.95f, 0.72f, 1.0f};
constexpr Color kObsidian{0.17f, 0.13f, 0.22f, 1.0f};
constexpr Color kObsidianSheen{0.66f, 0.5f, 1.0f, 1.0f};
constexpr Color kObsidianEmber{1.0f, 0.45f, 0.12f, 1.0f};
constexpr float kCandyStripe = 5.0f;    // stripe length in needle thicknesses
constexpr float kNeonGlowWide = 4.2f;   // the outer glow's width in needle thicknesses
constexpr float kNeonGlowNarrow = 2.2f;

bool plainWhite(Color c) { return std::min({c.r, c.g, c.b}) > 0.9f; }

Vec2 lerpV(Vec2 a, Vec2 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

} // namespace

void drawThemeBackdrop(render::Renderer2D& r, const render::ScreenLayout& l, double time, bool eventSnow) {
    const render::Theme& t = r.theme();
    const bool snow = t.backdrop == render::Backdrop::Snow || eventSnow;
    if (t.backdrop == render::Backdrop::Flat && !snow) return;
    r.setRemap(false);
    if (t.backdrop != render::Backdrop::Flat) r.gradientRect({0.0f, 0.0f, l.width, l.height}, t.backdropTop, t.backdropBottom);
    if (t.backdrop == render::Backdrop::Curtain) drawCurtain(r, l);
    // The festive theme's snow, or the Christmas event's over any other theme (a little lighter there).
    if (snow) screens::drawSnow(r, l, time, t.backdrop == render::Backdrop::Snow ? screens::kSnowFlakes : screens::kSnowFlakes * 3 / 4, t.fg);
    r.setRemap(true);
}

void drawThemeOverlay(render::Renderer2D& r, const render::ScreenLayout& l) {
    const render::Theme& t = r.theme();
    if (!t.scanlines) return;
    r.setRemap(false);
    const float step = std::max(2.0f, std::round(l.height / kScanlinesPer1080));
    for (float y = 0.0f; y < l.height; y += step) r.fillRect({0.0f, y, l.width, 1.0f}, Color{0.0f, 0.0f, 0.0f, kScanlineAlpha});
    r.setRemap(true);
}

void drawNeedle(render::Renderer2D& r, render::NeedleSkin skin, Vec2 centre, Vec2 tip, float t, float ball, Color col) {
    switch (skin) {
    case render::NeedleSkin::Classic: break;
    case render::NeedleSkin::Neon: {
        const Color glow = (plainWhite(col) ? kNeonGlow : col).withAlpha(col.a);
        r.line(centre, tip, t * kNeonGlowWide, glow.withAlpha(0.14f * col.a));
        r.line(centre, tip, t * kNeonGlowNarrow, glow.withAlpha(0.3f * col.a));
        r.line(centre, tip, std::max(1.0f, t * 0.8f), col);
        r.fillCircle(tip, ball * 1.9f, glow.withAlpha(0.12f * col.a));
        r.fillCircle(tip, ball * 1.35f, glow.withAlpha(0.28f * col.a));
        r.fillCircle(tip, ball, glow);
        r.fillCircle(tip, ball * 0.5f, col);
        return;
    }
    case render::NeedleSkin::CandyCane: {
        const float len = std::hypot(tip.x - centre.x, tip.y - centre.y);
        const int stripes = std::clamp(static_cast<int>(len / (t * kCandyStripe)), 4, 40);
        const float wide = t * 1.6f;
        for (int i = 0; i < stripes; ++i) {
            const Vec2 a = lerpV(centre, tip, static_cast<float>(i) / static_cast<float>(stripes));
            const Vec2 b = lerpV(centre, tip, static_cast<float>(i + 1) / static_cast<float>(stripes));
            r.line(a, b, wide, i % 2 ? kCandyRed.withAlpha(col.a) : col);
        }
        r.fillCircle(tip, ball, col); // a peppermint: a white ball with a red band
        r.ring(tip, ball * 0.6f, ball * 0.32f, kCandyRed.withAlpha(col.a));
        return;
    }
    case render::NeedleSkin::Gold: {
        const Color gold = plainWhite(col) ? kGoldNeedle.withAlpha(col.a) : col;
        r.line(centre, tip, t * 1.2f, gold);
        r.line(centre, tip, std::max(1.0f, t * 0.35f), kGoldHighlight.withAlpha(0.8f * col.a));
        r.fillCircle(tip, ball, gold);
        r.ring(tip, ball * 0.98f, std::max(1.0f, ball * 0.14f), kGoldHighlight.withAlpha(0.7f * col.a));
        r.fillCircle({tip.x - ball * 0.32f, tip.y - ball * 0.32f}, ball * 0.24f, kGoldHighlight.withAlpha(0.9f * col.a)); // a glint
        return;
    }
    case render::NeedleSkin::Obsidian: { // volcanic glass: near black, a violet sheen along it, an ember in the ball
        const Color glass = kObsidian.withAlpha(col.a);
        r.line(centre, tip, t * 1.3f, glass);
        r.line(centre, tip, std::max(1.0f, t * 0.3f), kObsidianSheen.withAlpha(0.7f * col.a));
        r.fillCircle(tip, ball * 1.05f, glass);
        r.ring(tip, ball * 0.98f, std::max(1.0f, ball * 0.16f), (plainWhite(col) ? kObsidianSheen : col).withAlpha(0.85f * col.a));
        r.fillCircle(tip, ball * 0.34f, kObsidianEmber.withAlpha(0.9f * col.a));
        return;
    }
    case render::NeedleSkin::Count: break;
    }
    r.line(centre, tip, t, col);
    r.fillCircle(tip, ball, col);
}

void drawAppearancePreview(render::Renderer2D& r, render::NeedleSkin skin, Vec2 centre, float radius, double time, bool accentColors) {
    constexpr int kNeedles = 8;
    const render::Theme& theme = r.theme();
    const float core = radius * 0.3f, ball = std::max(2.0f, radius * 0.1f), t = std::max(1.2f, radius * 0.035f);
    for (int i = 0; i < kNeedles; ++i) {
        const float a = static_cast<float>(time) * 0.9f + kTau * static_cast<float>(i) / kNeedles;
        const Color col = accentColors ? theme.players[static_cast<std::size_t>(i % 4)] : render::colors::kWhite;
        drawNeedle(r, skin, centre, {centre.x + radius * std::cos(a), centre.y + radius * std::sin(a)}, t, ball, col);
    }
    r.fillCircle(centre, core, render::colors::kWhite);
}

} // namespace spindle::menus
