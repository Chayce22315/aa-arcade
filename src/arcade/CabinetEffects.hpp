#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "arcade/Progress.hpp"
#include "config/Settings.hpp"

// The cabinet's effects (docs/SETTINGS.md "[Effects]"): which looks medal tiers unlock, what reduce
// flashes leaves, and the timing of each look. Drawing only: nothing here touches a match.
namespace spindle::arcade {

enum class EffectKind { Score, Victory, Elimination, Transition };
inline constexpr std::size_t kEffectKindCount = 4;
inline constexpr int kEffectOptionCount = 4; // options per kind; option 0 is 1.2's look, never locked

// An option opens once `medals` achievements are at `tier` or above (Tier::None: always open).
struct EffectUnlock {
    Tier tier = Tier::None;
    int medals = 0;
    bool operator==(const EffectUnlock&) const = default;
};
EffectUnlock effectUnlock(EffectKind kind, int option);

// Medals the cabinet holds: atLeast[t] = achievements at tier t or above (Progress::medalCount).
struct MedalCounts {
    std::array<int, kTierCount> atLeast{};
};
MedalCounts medalCounts(const Progress& progress);

bool effectUnlocked(EffectKind kind, int option, const MedalCounts& medals);
// Calm options neither flash nor sweep across the screen; reduce flashes keeps only those.
bool effectCalm(EffectKind kind, int option);

std::string_view effectKindName(EffectKind kind);          // "score animation"
std::string effectOptionName(EffectKind kind, int option); // "slot roll"
std::string effectRequirement(EffectKind kind, int option); // "3 gold medals"; "" when always open

int effectOption(const config::Settings::Effects& e, EffectKind kind);
void setEffectOption(config::Settings::Effects& e, EffectKind kind, int option);

// What is drawn: a locked option is drawn as option 0, and with reduce flashes on an option that is not
// calm is drawn as option 0 too.
config::Settings::Effects resolveEffects(const config::Settings::Effects& chosen, const MedalCounts& medals, bool reduceFlashes);

// ---- score animations (a score that just changed; `since` = seconds since the change)
inline constexpr double kSlotRollFirstStop = 0.12; // the leftmost changed digit stops after this long
inline constexpr double kSlotRollDigitStep = 0.07; // each digit to its right stops this much later
inline constexpr double kSlotRollRate = 28.0;      // digits a rolling place shows per second
inline constexpr double kTypewriterStep = 0.06;    // seconds per typed digit
inline constexpr double kPopSeconds = 0.25;
inline constexpr float kPopGrow = 0.45f;            // the size a pop starts at, above 1
// The digits shown while the places that changed roll and stop left to right (negative scores: `to`).
std::string slotRollText(std::int64_t from, std::int64_t to, double since);
// `to` typed digit by digit, a cursor after the part typed so far.
std::string typewriterText(std::int64_t to, double since);
float popScale(double since);

// ---- eliminations (`since` = seconds since the player was knocked out)
inline constexpr double kEliminationSeconds = 0.9;
float eliminationProgress(double since); // 0..1
// Dissolve: whether square `cell` of the lane has gone at this progress (cells go in a fixed random order).
bool dissolveCellGone(int cell, float progress);

// ---- screen transitions (`age` = seconds since the screen changed)
inline constexpr double kTransitionSeconds = 0.35;
struct TransitionCover {
    float black = 0.0f; // fade: black over everything, 0..1
    float shift = 0.0f; // slide: the new screen still this share of the width to the right
    float cover = 0.0f; // wipe: this share of the width, at the right, still black
    bool active() const { return black > 0.0f || shift > 0.0f || cover > 0.0f; }
};
TransitionCover transitionCover(config::MenuTransition t, double age);

} // namespace spindle::arcade
