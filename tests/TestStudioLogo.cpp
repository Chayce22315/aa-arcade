// The Pixelated Studios logo (render/StudioLogo): the approved drawing's shape, checked by where its
// squares are and are not.

#include <cmath>
#include <cstddef>
#include <vector>

#include "Test.hpp"
#include "render/StudioLogo.hpp"

using namespace spindle;
using render::LogoSquare;

namespace {

// The P's top-left and cell (render/StudioLogo.cpp: a 6 x 7 P of 40-pixel cells, 30 in from the corner).
constexpr float kPx = 242.0f, kPy = 202.0f, kCell = 40.0f;

bool covers(const LogoSquare& s, float x, float y) { return x >= s.rect.x && x < s.rect.x + s.rect.w && y >= s.rect.y && y < s.rect.y + s.rect.h; }

const LogoSquare* topAt(float x, float y) {
    const LogoSquare* top = nullptr;
    for (const LogoSquare& s : render::studioLogo())
        if (covers(s, x, y)) top = &s;
    return top;
}

bool onGrid(float v, float step) { return std::fmod(v, step) == 0.0f; }

} // namespace

TEST_CASE(studio_logo_is_the_same_every_time_and_cheap_to_draw) {
    const std::vector<LogoSquare>& a = render::studioLogo();
    CHECK(&a == &render::studioLogo());
    CHECK(a.size() > std::size_t{300});
    CHECK(a.size() < std::size_t{1000}); // drawn every frame the credits show it
}

TEST_CASE(studio_logo_is_coarse_top_left_and_fine_toward_the_p) {
    const LogoSquare* corner = topAt(1.0f, 1.0f);
    CHECK(corner != nullptr);
    if (!corner) return;
    CHECK_EQ(corner->rect.w, 64.0f); // the coarsest square, light, the board's first
    CHECK(corner->color.r > 0.85f && corner->color.g > 0.85f);
    const LogoSquare* fine = topAt(kPx + 0.5f * kCell, kPy + 0.5f * kCell); // in the P's first cell: the fine board
    CHECK(fine != nullptr);
    if (fine) CHECK(fine->rect.w <= 16.0f);
}

TEST_CASE(studio_logo_turns_purple_toward_the_bottom_right) {
    // The board's first light square, and one by the P: lilac means blue well above green.
    const LogoSquare* first = topAt(1.0f, 1.0f);
    const LogoSquare* late = nullptr;
    for (const LogoSquare& s : render::studioLogo())
        if (s.rect.x < kPx && s.rect.y >= 400.0f && s.color.r > 0.5f) late = &s;
    CHECK(first != nullptr && late != nullptr);
    if (!first || !late) return;
    CHECK(late->color.b - late->color.g > first->color.b - first->color.g + 0.2f);
}

TEST_CASE(studio_logo_board_is_erased_round_the_p_and_the_counter_is_empty) {
    // The black band between the board and the P, left of it and above it.
    CHECK(topAt(kPx - 10.0f, kPy + 3.0f * kCell) == nullptr);
    CHECK(topAt(kPx + 3.0f * kCell, kPy - 10.0f) == nullptr);
    // The P's counter (its two empty middle cells in rows 2 and 3) and the space right of its stem.
    CHECK(topAt(kPx + 2.5f * kCell, kPy + 1.5f * kCell) == nullptr);
    CHECK(topAt(kPx + 3.5f * kCell, kPy + 2.5f * kCell) == nullptr);
    CHECK(topAt(kPx + 4.5f * kCell, kPy + 5.5f * kCell) == nullptr);
    // The P's stem shows the board.
    CHECK(topAt(kPx + 0.5f * kCell, kPy + 3.5f * kCell) != nullptr);
    // And the board is whole away from the P.
    CHECK(topAt(100.0f, 450.0f) != nullptr);
    CHECK(topAt(450.0f, 100.0f) != nullptr);
}

TEST_CASE(studio_logo_bits_come_loose_only_near_the_ps_bottom_right) {
    int loose = 0;
    for (const LogoSquare& s : render::studioLogo()) {
        if (onGrid(s.rect.x, 8.0f) && onGrid(s.rect.y, 8.0f) && onGrid(s.rect.w, 8.0f)) continue;
        ++loose; // drifted off the grid: down and to the right of the P's middle, and no bigger than a bit
        CHECK(s.rect.x + s.rect.y > kPx + kPy + 6.5f * kCell);
        CHECK(s.rect.w >= 3.0f && s.rect.w <= 8.0f && s.rect.w == s.rect.h);
        CHECK(s.rect.x < render::kStudioLogoSize + 100.0f && s.rect.y < render::kStudioLogoSize + 100.0f);
    }
    CHECK(loose >= 5); // the drawing has 9; most loose bits are gone rather than drifting
    // The P's top-left cell is whole: nothing comes loose there.
    for (float y = kPy; y < kPy + kCell; y += 8.0f)
        for (float x = kPx; x < kPx + kCell; x += 8.0f) CHECK(topAt(x + 4.0f, y + 4.0f) != nullptr);
}
