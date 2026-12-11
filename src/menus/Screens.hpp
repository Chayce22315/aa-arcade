#pragma once

#include "arcade/AdventMenu.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/PauseMenu.hpp"
#include "arcade/PracticeMenu.hpp"
#include "render/Layout.hpp"
#include "render/Renderer2D.hpp"

namespace spindle::menus {

struct ScreenContext {
    render::Renderer2D& r;
    const render::ScreenLayout& layout;
    const arcade::ArcadeMachine& arcade;
    double time = 0.0;      // seconds since boot, for blinking and idle animation
    double subTick = 0.0;   // seconds since the last simulation tick (rotation extrapolation)
    double exitHold = 0.0;  // seconds the exit key has been held
    double exitHoldLimit = 0.0;
    SDL_Texture* flame = nullptr; // data/art/flame.png; null if it failed to load
    bool touchUi = false;         // phones and tablets: "tap" prompts instead of buttons
};

// Draws the whole cabinet screen for the current arcade state (everything procedural).
void drawArcade(const ScreenContext& ctx);

// Themes and needle skins (docs/RULES.md "Themes and needle skins"), in screens/Appearance.cpp.
// The renderer's theme's backdrop, drawn right after Renderer2D::begin, and its overlay (phosphor
// scanlines), drawn last. Both are in the theme's final colours. eventSnow: the Christmas event's snow
// falls over a theme that has none of its own.
void drawThemeBackdrop(render::Renderer2D& r, const render::ScreenLayout& layout, double time, bool eventSnow = false);
void drawThemeOverlay(render::Renderer2D& r, const render::ScreenLayout& layout);
// One needle from a circle's centre to its ball at `tip`, in a skin (screen pixels). col is the plain
// needle colour; a skin's own colour replaces plain white, station accents and the crown rainbow stay.
void drawNeedle(render::Renderer2D& r, render::NeedleSkin skin, render::Vec2 centre, render::Vec2 tip, float thickness, float ballRadius,
                render::Color col);
// The pickers' live preview: a small turning circle with needles in `skin`, in the current theme.
void drawAppearancePreview(render::Renderer2D& r, render::NeedleSkin skin, render::Vec2 centre, float radius, double time, bool accentColors);

// An achievement's line-art icon inside a circle of `radius` (screen pixels), in screens/
// AchievementIcons.cpp: on the pop-up's medal, the stats page, and exported by the self-test.
void drawAchievementIcon(render::Renderer2D& r, arcade::Achievement a, render::Vec2 centre, float radius, render::Color col);

// Where a touch menu's rows were drawn in the last frame, for taps (arcade/PauseMenu.hpp).
using MenuRowHit = arcade::MenuRowHit;
using MenuHits = arcade::MenuHits;
using arcade::hitRow;

// The pause menu over the frozen match: the frame frosted behind a card of rows (screens/Pause.cpp).
void drawPaused(const ScreenContext& ctx, const arcade::PauseMenu& menu, MenuHits& hits);
// Practice mode's setup screen (screens/Practice.cpp).
void drawPracticeSetup(const ScreenContext& ctx, const arcade::PracticeMenu& menu, MenuHits& hits);
// The Christmas advent calendar (screens/Advent.cpp): hits get one entry per door (index = its slot)
// and one for the back button (index = -1).
void drawAdventCalendar(const ScreenContext& ctx, const arcade::AdventMenu& menu, MenuHits& hits);

} // namespace spindle::menus
