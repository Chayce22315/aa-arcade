// Colour themes and needle skins (render/Theme): the remap, the keys, and the contrast floors every
// theme is held to.

#include <algorithm>
#include <cmath>
#include <vector>

#include "Test.hpp"
#include "render/Theme.hpp"

using namespace spindle;
using render::Color;
using render::ThemeId;

namespace {

constexpr float kTextContrast = 7.0f;     // WCAG AAA for body text: white text on the background
constexpr float kDimTextContrast = 4.5f;  // WCAG AA: the dim grey labels
constexpr float kGraphicContrast = 3.0f;  // WCAG non-text: player colours, fire and gold
constexpr Color kDim{0.55f, 0.55f, 0.55f, 1.0f};
constexpr Color kFire{1.0f, 0.56f, 0.14f, 1.0f};
constexpr Color kGold{1.0f, 0.82f, 0.3f, 1.0f};
constexpr Color kBlack{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Color kWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr Color kGrey{0.5f, 0.5f, 0.5f, 1.0f};

bool same(Color a, Color b, float eps = 1e-5f) {
    return std::fabs(a.r - b.r) <= eps && std::fabs(a.g - b.g) <= eps && std::fabs(a.b - b.b) <= eps && std::fabs(a.a - b.a) <= eps;
}

// Everything text can sit on: the clear colour and, for a backdrop, both of its ends.
std::vector<Color> grounds(const render::Theme& t) {
    std::vector<Color> out{t.bg};
    if (t.backdrop != render::Backdrop::Flat) {
        out.push_back(t.backdropTop);
        out.push_back(t.backdropBottom);
    }
    return out;
}

float worstContrast(const render::Theme& t, Color c) {
    float worst = 21.0f;
    for (Color g : grounds(t)) worst = std::min(worst, render::contrastRatio(render::themeColor(t, c), g));
    return worst;
}

} // namespace

TEST_CASE(theme_keys_round_trip_and_unknown_keys_are_refused) {
    for (std::size_t i = 0; i < render::kThemeCount; ++i) {
        const auto id = static_cast<ThemeId>(i);
        CHECK(render::theme(id).id == id);
        CHECK(render::themeFromKey(render::themeKey(id)) == id);
        CHECK(!render::themeName(id).empty());
    }
    CHECK(!render::themeFromKey("Classic").has_value()); // keys are exact
    CHECK(!render::themeFromKey("").has_value());
    for (std::size_t i = 0; i < render::kNeedleSkinCount; ++i) {
        const auto s = static_cast<render::NeedleSkin>(i);
        CHECK(render::needleSkinFromKey(render::needleSkinKey(s)) == s);
    }
    CHECK(render::needleSkinFromKey("candy_cane") == render::NeedleSkin::CandyCane);
    CHECK(!render::needleSkinFromKey("candy cane").has_value());
}

TEST_CASE(theme_classic_is_the_identity) {
    const render::Theme& t = render::theme(ThemeId::Classic);
    for (Color c : {Color{0, 0, 0, 1}, Color{1, 1, 1, 0.3f}, kDim, kFire, Color{0.42f, 0.03f, 0.05f, 0.5f}})
        CHECK(same(render::themeColor(t, c), c));
}

TEST_CASE(theme_ramp_ends_map_black_and_white_and_keep_alpha) {
    for (std::size_t i = 0; i < render::kThemeCount; ++i) {
        const render::Theme& t = render::theme(static_cast<ThemeId>(i));
        CHECK(same(render::themeColor(t, Color{0, 0, 0, 1}), t.bg));
        CHECK(same(render::themeColor(t, Color{1, 1, 1, 1}), t.fg));
        CHECK(same(render::themeColor(t, Color{0.5f, 0.5f, 0.5f, 1}), t.mid));
        CHECK_NEAR(render::themeColor(t, kWhite.withAlpha(0.25f)).a, 0.25f, 1e-6);
        CHECK_NEAR(render::themeColor(t, kFire.withAlpha(0.4f)).a, 0.4f, 1e-6);
        // The ramp is monotonic in luminance on a dark theme and reversed on a light one.
        const bool light = render::relativeLuminance(t.bg) > render::relativeLuminance(t.fg);
        float last = light ? 2.0f : -1.0f;
        for (int k = 0; k <= 10; ++k) {
            const float l = render::relativeLuminance(render::themeRamp(t, static_cast<float>(k) / 10.0f));
            CHECK(light ? l <= last + 1e-6f : l >= last - 1e-6f);
            last = l;
        }
    }
}

TEST_CASE(theme_saturated_colours_pass_through_where_the_theme_keeps_accents) {
    for (std::size_t i = 0; i < render::kThemeCount; ++i) {
        const render::Theme& t = render::theme(static_cast<ThemeId>(i));
        if (t.accentValue != 1.0f || t.accentMix != 0.0f) continue;
        for (Color c : {Color{1, 0, 0, 1}, Color{0.2f, 0.6f, 1.0f, 0.7f}, kFire, kGold})
            CHECK(same(render::themeColor(t, c), c));
    }
    // Paper halves saturated colours; phosphor pulls them toward its green.
    const render::Theme& paper = render::theme(ThemeId::Paper);
    CHECK(same(render::themeColor(paper, Color{1, 0, 0, 1}), Color{0.5f, 0, 0, 1}));
    const render::Theme& phosphor = render::theme(ThemeId::Phosphor);
    const Color red = render::themeColor(phosphor, Color{1, 0, 0, 1});
    CHECK(red.g > 0.4f && red.r > red.b);
    // A near-grey follows the ramp rather than jumping to the accent path.
    const Color nearGrey = render::themeColor(paper, Color{0.51f, 0.5f, 0.5f, 1});
    CHECK(render::contrastRatio(nearGrey, paper.mid) < 1.1f);
}

TEST_CASE(theme_every_theme_meets_the_contrast_floors) {
    for (std::size_t i = 0; i < render::kThemeCount; ++i) {
        const render::Theme& t = render::theme(static_cast<ThemeId>(i));
        CHECK(worstContrast(t, Color{1, 1, 1, 1}) >= kTextContrast);
        CHECK(worstContrast(t, kDim) >= kDimTextContrast);
        CHECK(worstContrast(t, kFire) >= kGraphicContrast);
        CHECK(worstContrast(t, kGold) >= kGraphicContrast);
        for (Color p : t.players) CHECK(worstContrast(t, p) >= kGraphicContrast);
        // Black text on a white ball: the ramp's two ends against each other.
        CHECK(render::contrastRatio(render::themeColor(t, Color{0, 0, 0, 1}), render::themeColor(t, Color{1, 1, 1, 1})) >= kTextContrast);
    }
}

TEST_CASE(theme_contrast_ratio_matches_the_wcag_formula) {
    // (CHECK_NEAR's message is a format string: no braces in its arguments.)
    CHECK_NEAR(render::contrastRatio(kBlack, kWhite), 21.0, 1e-3);
    CHECK_NEAR(render::contrastRatio(kWhite, kWhite), 1.0, 1e-6);
    CHECK_NEAR(render::relativeLuminance(kGrey), 0.2140, 1e-3);
    CHECK_NEAR(render::contrastRatio(kDim, kBlack), 6.265, 1e-2);
}
