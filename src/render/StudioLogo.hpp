#pragma once

#include <vector>

#include "render/Geometry2D.hpp"

// The Pixelated Studios logo, drawn by code from squares (docs/DECISIONS.md "The studio's logo"): a
// checkerboard, coarse at the top-left and finer and more purple toward the bottom-right, cut away round
// a large P in the bottom-right corner so the P is a window onto the board, with bits of the P coming
// loose and drifting off near its own bottom-right corner. Fixed: the same squares every time, so it
// is shown still, never animated. Pure code.
namespace spindle::render {

// The squares' coordinates run from 0 to this on both axes (a drifting bit can end a little past it).
inline constexpr float kStudioLogoSize = 512.0f;

struct LogoSquare {
    Rect rect;
    Color color;
};

// Back to front. Black is the background (not listed): draw them over a dark backdrop.
const std::vector<LogoSquare>& studioLogo();

} // namespace spindle::render
