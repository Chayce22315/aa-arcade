#pragma once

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

// Where a touch menu's rows were drawn in the last frame, for taps (arcade/PauseMenu.hpp).
using MenuRowHit = arcade::MenuRowHit;
using MenuHits = arcade::MenuHits;
using arcade::hitRow;

// The pause menu over the frozen match: the frame frosted behind a card of rows (screens/Pause.cpp).
void drawPaused(const ScreenContext& ctx, const arcade::PauseMenu& menu, MenuHits& hits);
// Practice mode's setup screen (screens/Practice.cpp).
void drawPracticeSetup(const ScreenContext& ctx, const arcade::PracticeMenu& menu, MenuHits& hits);

} // namespace spindle::menus
