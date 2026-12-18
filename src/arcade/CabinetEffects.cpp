#include "arcade/CabinetEffects.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace spindle::arcade {
namespace {

// Which medals open each option (uncalibrated). Rows: score, victory, elimination, transitions; columns:
// the options in [Effects] order. Bronze is the achievement itself.
constexpr EffectUnlock kEffectUnlocks[kEffectKindCount][kEffectOptionCount] = {
    {{Tier::None, 0}, {Tier::Bronze, 3}, {Tier::Silver, 3}, {Tier::Gold, 3}},     // classic, slot roll, typewriter, pop
    {{Tier::None, 0}, {Tier::Bronze, 6}, {Tier::Silver, 6}, {Tier::Gold, 6}},     // crown, spotlight, fireworks, confetti
    {{Tier::None, 0}, {Tier::Bronze, 9}, {Tier::Silver, 9}, {Tier::Gold, 9}},     // shatter, fade, dissolve, implode
    {{Tier::None, 0}, {Tier::Bronze, 1}, {Tier::Silver, 1}, {Tier::Platinum, 1}}, // none, fade, slide, wipe
};

// Options that neither flash nor sweep: what reduce flashes leaves.
constexpr bool kCalm[kEffectKindCount][kEffectOptionCount] = {
    {true, false, true, false}, // classic, typewriter
    {true, true, false, false}, // crown, spotlight
    {true, true, false, false}, // shatter, fade
    {true, true, false, false}, // none, fade
};

bool validOption(EffectKind kind, int option) {
    return static_cast<std::size_t>(kind) < kEffectKindCount && option >= 0 && option < kEffectOptionCount;
}

std::string spaced(std::string_view key) {
    std::string s(key);
    std::replace(s.begin(), s.end(), '_', ' ');
    return s;
}

double easeOut(double t) {
    const double u = 1.0 - std::clamp(t, 0.0, 1.0);
    return 1.0 - u * u * u;
}

} // namespace

EffectUnlock effectUnlock(EffectKind kind, int option) {
    if (!validOption(kind, option)) return {};
    return kEffectUnlocks[static_cast<std::size_t>(kind)][static_cast<std::size_t>(option)];
}

MedalCounts medalCounts(const Progress& progress) {
    MedalCounts m;
    for (std::size_t t = 1; t < kTierCount; ++t) m.atLeast[t] = progress.medalCount(static_cast<Tier>(t));
    return m;
}

bool effectUnlocked(EffectKind kind, int option, const MedalCounts& medals) {
    if (!validOption(kind, option)) return false;
    const EffectUnlock u = effectUnlock(kind, option);
    if (u.tier == Tier::None) return true;
    return medals.atLeast[static_cast<std::size_t>(u.tier)] >= u.medals;
}

bool effectCalm(EffectKind kind, int option) {
    return validOption(kind, option) && kCalm[static_cast<std::size_t>(kind)][static_cast<std::size_t>(option)];
}

std::string_view effectKindName(EffectKind kind) {
    switch (kind) {
    case EffectKind::Score: return "score animation";
    case EffectKind::Victory: return "victory";
    case EffectKind::Elimination: return "knock-outs";
    case EffectKind::Transition: return "screen transitions";
    }
    return "";
}

std::string effectOptionName(EffectKind kind, int option) {
    if (!validOption(kind, option)) return {};
    switch (kind) {
    case EffectKind::Score: return spaced(config::scoreAnimationKey(static_cast<config::ScoreAnimation>(option)));
    case EffectKind::Victory: return spaced(config::victoryStyleKey(static_cast<config::VictoryStyle>(option)));
    case EffectKind::Elimination: return spaced(config::eliminationStyleKey(static_cast<config::EliminationStyle>(option)));
    case EffectKind::Transition: return spaced(config::menuTransitionKey(static_cast<config::MenuTransition>(option)));
    }
    return {};
}

std::string effectRequirement(EffectKind kind, int option) {
    const EffectUnlock u = effectUnlock(kind, option);
    if (u.tier == Tier::None) return {};
    return std::format("{} {} medal{}", u.medals, tierName(u.tier), u.medals == 1 ? "" : "s");
}

int effectOption(const config::Settings::Effects& e, EffectKind kind) {
    switch (kind) {
    case EffectKind::Score: return static_cast<int>(e.score);
    case EffectKind::Victory: return static_cast<int>(e.victory);
    case EffectKind::Elimination: return static_cast<int>(e.elimination);
    case EffectKind::Transition: return static_cast<int>(e.transitions);
    }
    return 0;
}

void setEffectOption(config::Settings::Effects& e, EffectKind kind, int option) {
    if (!validOption(kind, option)) return;
    switch (kind) {
    case EffectKind::Score: e.score = static_cast<config::ScoreAnimation>(option); break;
    case EffectKind::Victory: e.victory = static_cast<config::VictoryStyle>(option); break;
    case EffectKind::Elimination: e.elimination = static_cast<config::EliminationStyle>(option); break;
    case EffectKind::Transition: e.transitions = static_cast<config::MenuTransition>(option); break;
    }
}

config::Settings::Effects resolveEffects(const config::Settings::Effects& chosen, const MedalCounts& medals, bool reduceFlashes) {
    config::Settings::Effects out = chosen;
    for (std::size_t k = 0; k < kEffectKindCount; ++k) {
        const auto kind = static_cast<EffectKind>(k);
        const int option = effectOption(chosen, kind);
        const bool keep = effectUnlocked(kind, option, medals) && (!reduceFlashes || effectCalm(kind, option));
        setEffectOption(out, kind, keep ? option : 0);
    }
    return out;
}

std::string slotRollText(std::int64_t from, std::int64_t to, double since) {
    std::string target = std::to_string(to);
    if (from < 0 || to < 0 || since < 0.0) return target;
    const std::string before = std::to_string(from);
    const std::size_t n = target.size();
    for (std::size_t i = 0; i < n; ++i) {
        // The same place value in the old score (right-aligned); a place it did not have has changed.
        const std::size_t fromRight = n - 1 - i;
        const bool had = fromRight < before.size();
        const char old = had ? before[before.size() - 1 - fromRight] : '\0';
        if (old == target[i]) continue;
        const double stop = kSlotRollFirstStop + kSlotRollDigitStep * static_cast<double>(i);
        if (since >= stop) continue;
        const auto spin = static_cast<int>(std::floor(since * kSlotRollRate)) + static_cast<int>(i) * 3;
        target[i] = static_cast<char>('0' + ((target[i] - '0') + 1 + spin) % 10);
    }
    return target;
}

std::string typewriterText(std::int64_t to, double since) {
    const std::string target = std::to_string(to);
    if (since < 0.0) return target;
    const auto typed = std::min(target.size(), static_cast<std::size_t>(std::floor(since / kTypewriterStep)) + 1);
    if (typed >= target.size()) return target;
    return target.substr(0, typed) + "_";
}

float popScale(double since) {
    if (since < 0.0 || since >= kPopSeconds) return 1.0f;
    return 1.0f + kPopGrow * static_cast<float>(1.0 - since / kPopSeconds);
}

float eliminationProgress(double since) { return static_cast<float>(std::clamp(since / kEliminationSeconds, 0.0, 1.0)); }

bool dissolveCellGone(int cell, float progress) {
    if (progress <= 0.0f) return false;
    if (progress >= 1.0f) return true;
    // A fixed scramble of the cell number (an integer hash), as a share 0..1.
    auto h = static_cast<std::uint32_t>(cell) * 0x9E3779B1u;
    h ^= h >> 15;
    h *= 0x85EBCA77u;
    h ^= h >> 13;
    const float share = static_cast<float>(h & 0xFFFFu) / 65536.0f;
    return share < progress;
}

TransitionCover transitionCover(config::MenuTransition t, double age) {
    TransitionCover c;
    if (age < 0.0 || age >= kTransitionSeconds) return c;
    const auto left = static_cast<float>(1.0 - easeOut(age / kTransitionSeconds));
    switch (t) {
    case config::MenuTransition::None: break;
    case config::MenuTransition::Fade: c.black = left; break;
    case config::MenuTransition::Slide: c.shift = left; break;
    case config::MenuTransition::Wipe: c.cover = left; break;
    }
    return c;
}

} // namespace spindle::arcade
