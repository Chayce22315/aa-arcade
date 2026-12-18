#pragma once

// The app icon follows the theme drawn (docs/RULES.md "Themes and needle skins"): which icon is wanted,
// and when a change is worth sending to the platform. Pure, no SDL; engine/AppIcon does the sending.

#include <optional>
#include <string>
#include <string_view>

#include "render/Theme.hpp"

namespace spindle::render {

// The icon the app is installed with, and the one shown whenever the icon does not follow the theme.
// tools/gen_art.py reads this exact line to draw the default icon: keep it in this form.
inline constexpr ThemeId kDefaultAppIcon = ThemeId::Classic;

// The icon key wanted for a drawn theme: empty for the installed (default) icon, else the theme's key,
// which names its art (data/art/icons/<key>.png, AppIcon-<key> on iOS, ic_launcher_<key> on Android).
std::string_view appIconFor(ThemeId drawn, bool followTheme);

// Turns the icon wanted on every frame into the few changes worth sending. The first wish goes at once
// (the desktop window needs its icon, a phone's may have changed while the app was closed); after that
// a change goes only once it has held for kSettleSeconds, so stepping through themes sends one change,
// not one per step (an iPhone shows an alert for every change). Never sends the same icon twice running.
class AppIconSync {
public:
    static constexpr double kSettleSeconds = 1.5;

    // `now` is in seconds on any clock that never goes backwards.
    std::optional<std::string> update(std::string_view wanted, double now);

    // The icon last handed out, if any.
    const std::optional<std::string>& applied() const { return applied_; }

private:
    std::optional<std::string> applied_;
    std::optional<std::string> pending_;
    double pendingSince_ = 0.0;
};

} // namespace spindle::render
