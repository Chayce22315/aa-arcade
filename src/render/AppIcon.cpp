#include "render/AppIcon.hpp"

#include <utility>

namespace spindle::render {

std::string_view appIconFor(ThemeId drawn, bool followTheme) {
    if (!followTheme || drawn == kDefaultAppIcon || drawn == ThemeId::Count) return {};
    return themeKey(drawn);
}

std::optional<std::string> AppIconSync::update(std::string_view wanted, double now) {
    if (!applied_) {
        applied_ = std::string(wanted);
        pending_.reset();
        return applied_;
    }
    if (wanted == *applied_) {
        pending_.reset();
        return std::nullopt;
    }
    if (!pending_ || *pending_ != wanted) {
        pending_ = std::string(wanted);
        pendingSince_ = now;
    }
    if (now - pendingSince_ < kSettleSeconds) return std::nullopt;
    applied_ = std::move(*pending_);
    pending_.reset();
    return applied_;
}

} // namespace spindle::render
