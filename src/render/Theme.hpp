#pragma once

// Colour themes and needle skins (docs/RULES.md "Themes and needle skins"). Pure data and maths, no
// SDL: the renderer passes every untextured vertex colour through themeColor, so the screens keep
// drawing in the classic black-and-white palette and never need to know which theme is on.

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

#include "render/Geometry2D.hpp"

namespace spindle::render {

enum class ThemeId { Classic, Midnight, Paper, Sunset, Phosphor, Festive, Spindle, Platinum, CurtainCall, Count };
inline constexpr std::size_t kThemeCount = static_cast<std::size_t>(ThemeId::Count);

enum class NeedleSkin { Classic, Neon, CandyCane, Gold, Obsidian, Count };
inline constexpr std::size_t kNeedleSkinCount = static_cast<std::size_t>(NeedleSkin::Count);

// What is drawn behind everything, in the theme's final colours (not remapped).
enum class Backdrop {
    Flat,     // the clear colour alone
    Gradient, // a vertical gradient from backdropTop to backdropBottom
    Snow,     // the gradient with slow falling snow
    Curtain,  // the gradient hung in velvet folds, a spotlight from above and footlights below
};

struct Theme {
    ThemeId id = ThemeId::Classic;
    std::string_view key;  // settings.ini name
    std::string_view name; // shown in the pickers
    // The grey ramp: black maps to bg, middle grey to mid, white to fg (piecewise linear between).
    Color bg = colors::kBlack;
    Color mid{0.5f, 0.5f, 0.5f, 1.0f};
    Color fg = colors::kWhite;
    float accentValue = 1.0f; // saturated colours are scaled by this (a light theme darkens them)
    float accentMix = 0.0f;   // ...then pulled this far toward the ramp colour of their brightness
    // The stations' accent colours (accent colours on). They go through the remap like every other
    // colour, so a light theme's darkening applies to them too.
    std::array<Color, 4> players{};
    Backdrop backdrop = Backdrop::Flat;
    Color backdropTop = colors::kBlack;
    Color backdropBottom = colors::kBlack;
    bool scanlines = false; // a faint CRT line pattern over the finished frame
    bool identity = false;  // classic: colours pass through untouched
};

const Theme& theme(ThemeId id);
std::string_view themeKey(ThemeId id);
std::string_view themeName(ThemeId id);
std::optional<ThemeId> themeFromKey(std::string_view key);

std::string_view needleSkinKey(NeedleSkin s);
std::string_view needleSkinName(NeedleSkin s);
std::optional<NeedleSkin> needleSkinFromKey(std::string_view key);

// Below this chroma (max - min channel) a colour counts as grey and follows the ramp; above it, it
// counts as saturated. The blend between the two is smooth so near-greys never jump.
inline constexpr float kSaturatedChroma = 0.12f;

// A classic-palette colour as the theme draws it. Alpha is kept.
Color themeColor(const Theme& t, Color c);
// The grey ramp alone: 0 = bg, 0.5 = mid, 1 = fg.
Color themeRamp(const Theme& t, float lightness);

// WCAG 2 relative luminance (sRGB channels 0..1) and contrast ratio (1..21).
float relativeLuminance(Color c);
float contrastRatio(Color a, Color b);

} // namespace spindle::render
