#include "render/Theme.hpp"

#include <algorithm>
#include <cmath>

namespace spindle::render {
namespace {

constexpr Color rgb(float r, float g, float b) { return {r, g, b, 1.0f}; }

// The palettes are picked by eye; tests/TestTheme.cpp holds every one to the contrast floors
// (text at least 7:1 on the background and on both backdrop stops).
constexpr std::array<Color, 4> kClassicPlayers{rgb(0.35f, 0.85f, 1.0f), rgb(1.0f, 0.45f, 0.8f), rgb(0.5f, 1.0f, 0.45f), rgb(1.0f, 0.65f, 0.25f)};

Theme makeClassic() {
    Theme t;
    t.id = ThemeId::Classic;
    t.key = "classic";
    t.name = "classic";
    t.players = kClassicPlayers;
    t.identity = true;
    return t;
}

Theme makeMidnight() {
    Theme t;
    t.id = ThemeId::Midnight;
    t.key = "midnight";
    t.name = "midnight";
    t.bg = rgb(0.03f, 0.05f, 0.12f);
    t.mid = rgb(0.44f, 0.50f, 0.64f);
    t.fg = rgb(0.86f, 0.94f, 1.0f);
    t.players = kClassicPlayers;
    t.backdrop = Backdrop::Gradient;
    t.backdropTop = rgb(0.06f, 0.09f, 0.20f);
    t.backdropBottom = rgb(0.02f, 0.03f, 0.08f);
    return t;
}

// The light theme: ink on paper. Saturated colours are halved in brightness so fire, gold and the
// player colours stay readable on the cream background.
Theme makePaper() {
    Theme t;
    t.id = ThemeId::Paper;
    t.key = "paper";
    t.name = "paper";
    t.bg = rgb(0.96f, 0.93f, 0.86f);
    t.mid = rgb(0.42f, 0.40f, 0.40f);
    t.fg = rgb(0.12f, 0.11f, 0.14f);
    t.accentValue = 0.5f;
    t.players = {rgb(0.1f, 0.45f, 1.0f), rgb(1.0f, 0.2f, 0.55f), rgb(0.15f, 0.8f, 0.2f), rgb(1.0f, 0.5f, 0.0f)};
    return t;
}

Theme makeSunset() {
    Theme t;
    t.id = ThemeId::Sunset;
    t.key = "sunset";
    t.name = "sunset";
    t.bg = rgb(0.12f, 0.04f, 0.12f);
    t.mid = rgb(0.68f, 0.55f, 0.56f);
    t.fg = rgb(1.0f, 0.94f, 0.86f);
    t.players = {rgb(1.0f, 0.55f, 0.3f), rgb(1.0f, 0.8f, 0.35f), rgb(0.95f, 0.4f, 0.6f), rgb(0.6f, 0.75f, 1.0f)};
    t.backdrop = Backdrop::Gradient;
    t.backdropTop = rgb(0.20f, 0.05f, 0.22f);
    t.backdropBottom = rgb(0.30f, 0.09f, 0.06f);
    return t;
}

// A green-screen monitor: every colour leans halfway to the phosphor green, under scanlines.
Theme makePhosphor() {
    Theme t;
    t.id = ThemeId::Phosphor;
    t.key = "phosphor";
    t.name = "phosphor";
    t.bg = rgb(0.01f, 0.04f, 0.02f);
    t.mid = rgb(0.24f, 0.52f, 0.29f);
    t.fg = rgb(0.62f, 1.0f, 0.66f);
    t.accentMix = 0.5f;
    t.players = {rgb(0.2f, 0.6f, 1.0f), rgb(1.0f, 0.3f, 0.8f), rgb(1.0f, 1.0f, 0.2f), rgb(1.0f, 0.5f, 0.1f)};
    t.scanlines = true;
    return t;
}

Theme makeFestive() {
    Theme t;
    t.id = ThemeId::Festive;
    t.key = "festive";
    t.name = "festive";
    t.bg = rgb(0.02f, 0.10f, 0.06f);
    t.mid = rgb(0.45f, 0.55f, 0.48f);
    t.fg = rgb(1.0f, 0.98f, 0.95f);
    t.players = {rgb(1.0f, 0.3f, 0.3f), rgb(1.0f, 0.82f, 0.3f), rgb(0.4f, 1.0f, 0.45f), rgb(0.6f, 0.9f, 1.0f)}; // red, gold, green, ice
    t.backdrop = Backdrop::Snow;
    t.backdropTop = rgb(0.03f, 0.14f, 0.08f);
    t.backdropBottom = rgb(0.01f, 0.06f, 0.04f);
    return t;
}

Theme makeSpindle() {
    Theme t;
    t.id = ThemeId::Spindle;
    t.key = "spindle";
    t.name = "spindle";
    t.bg = rgb(0.07f, 0.02f, 0.12f);
    t.mid = rgb(0.55f, 0.45f, 0.66f);
    t.fg = rgb(0.96f, 0.9f, 1.0f);
    t.players = {rgb(0.75f, 0.5f, 1.0f), rgb(1.0f, 0.4f, 0.85f), rgb(0.4f, 0.9f, 1.0f), rgb(1.0f, 0.7f, 0.45f)};
    t.backdrop = Backdrop::Gradient;
    t.backdropTop = rgb(0.16f, 0.04f, 0.26f);
    t.backdropBottom = rgb(0.05f, 0.01f, 0.09f);
    return t;
}

// 1.3: every medal platinum. Cool silver on graphite, the players in pale metal tints.
Theme makePlatinum() {
    Theme t;
    t.id = ThemeId::Platinum;
    t.key = "platinum";
    t.name = "platinum";
    t.bg = rgb(0.05f, 0.055f, 0.065f);
    t.mid = rgb(0.58f, 0.61f, 0.65f);
    t.fg = rgb(0.95f, 0.97f, 1.0f);
    t.players = {rgb(0.55f, 0.8f, 1.0f), rgb(1.0f, 0.62f, 0.75f), rgb(0.6f, 0.95f, 0.75f), rgb(1.0f, 0.85f, 0.55f)};
    t.backdrop = Backdrop::Gradient;
    t.backdropTop = rgb(0.13f, 0.14f, 0.16f);
    t.backdropBottom = rgb(0.03f, 0.035f, 0.04f);
    return t;
}

// 1.3: the last bow, earned by watching the credits to the end. Warm cream on a red velvet curtain, the
// players in stage-light tints (none of them red, so none of them hides in the velvet).
Theme makeCurtainCall() {
    Theme t;
    t.id = ThemeId::CurtainCall;
    t.key = "curtain_call";
    t.name = "curtain call";
    t.bg = rgb(0.09f, 0.02f, 0.035f);
    t.mid = rgb(0.66f, 0.50f, 0.44f);
    t.fg = rgb(1.0f, 0.93f, 0.80f);
    t.players = {rgb(1.0f, 0.78f, 0.3f), rgb(0.4f, 0.85f, 1.0f), rgb(0.6f, 1.0f, 0.6f), rgb(0.95f, 0.6f, 1.0f)}; // gold, sky, mint, orchid
    t.backdrop = Backdrop::Curtain;
    t.backdropTop = rgb(0.22f, 0.025f, 0.07f); // dark enough that the spotlight on top keeps the dim labels at 4.5:1
    t.backdropBottom = rgb(0.08f, 0.01f, 0.03f);
    return t;
}

const std::array<Theme, kThemeCount>& themes() {
    static const std::array<Theme, kThemeCount> all{makeClassic(),  makeMidnight(), makePaper(),    makeSunset(),     makePhosphor(),
                                                    makeFestive(),  makeSpindle(),  makePlatinum(), makeCurtainCall()};
    return all;
}

Color lerp(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }

float smoothstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float linearChannel(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

} // namespace

const Theme& theme(ThemeId id) {
    const auto i = static_cast<std::size_t>(id);
    return themes()[i < kThemeCount ? i : 0];
}

std::string_view themeKey(ThemeId id) { return theme(id).key; }
std::string_view themeName(ThemeId id) { return theme(id).name; }

std::optional<ThemeId> themeFromKey(std::string_view key) {
    for (const Theme& t : themes())
        if (t.key == key) return t.id;
    return std::nullopt;
}

std::string_view needleSkinKey(NeedleSkin s) {
    switch (s) {
    case NeedleSkin::Classic: return "classic";
    case NeedleSkin::Neon: return "neon";
    case NeedleSkin::CandyCane: return "candy_cane";
    case NeedleSkin::Gold: return "gold";
    case NeedleSkin::Obsidian: return "obsidian";
    case NeedleSkin::Count: break;
    }
    return "classic";
}

std::string_view needleSkinName(NeedleSkin s) {
    switch (s) {
    case NeedleSkin::Classic: return "classic";
    case NeedleSkin::Neon: return "neon";
    case NeedleSkin::CandyCane: return "candy cane";
    case NeedleSkin::Gold: return "gold";
    case NeedleSkin::Obsidian: return "obsidian";
    case NeedleSkin::Count: break;
    }
    return "classic";
}

std::optional<NeedleSkin> needleSkinFromKey(std::string_view key) {
    for (std::size_t i = 0; i < kNeedleSkinCount; ++i)
        if (needleSkinKey(static_cast<NeedleSkin>(i)) == key) return static_cast<NeedleSkin>(i);
    return std::nullopt;
}

Color themeRamp(const Theme& t, float lightness) {
    const float l = std::clamp(lightness, 0.0f, 1.0f);
    return l <= 0.5f ? lerp(t.bg, t.mid, l * 2.0f) : lerp(t.mid, t.fg, (l - 0.5f) * 2.0f);
}

Color themeColor(const Theme& t, Color c) {
    if (t.identity) return c;
    const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b});
    const Color grey = themeRamp(t, (c.r + c.g + c.b) / 3.0f);
    Color accent{c.r * t.accentValue, c.g * t.accentValue, c.b * t.accentValue, 1.0f};
    if (t.accentMix > 0.0f) accent = lerp(accent, themeRamp(t, hi * t.accentValue), t.accentMix);
    Color out = lerp(grey, accent, smoothstep(0.0f, kSaturatedChroma, hi - lo));
    out.a = c.a;
    return out;
}

float relativeLuminance(Color c) { return 0.2126f * linearChannel(c.r) + 0.7152f * linearChannel(c.g) + 0.0722f * linearChannel(c.b); }

float contrastRatio(Color a, Color b) {
    const float la = relativeLuminance(a), lb = relativeLuminance(b);
    return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
}

} // namespace spindle::render
