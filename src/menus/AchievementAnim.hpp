#pragma once

// The achievement collection animation's timeline (docs/RULES.md "Achievements"). Pure and SDL-free
// so it is tested on its own; Attract.cpp draws a frame of it in the earning player's column.
//
//   0.00 - 0.35  a burst of light and sparks, the medal pops in (back side up)
//   0.35 - 0.85  the medal flips over to show the achievement's icon
//   0.85 - 1.55  the name types in letter by letter, then a shine sweeps across it
//   1.55 - 2.00  hold
//   2.00 - 2.40  the medal flies to the column's trophy counter ("n / 20"), the card fades
//   2.40 - 3.00  the counter ticks up with a bump, then fades
//
// With reduce flashes on there is no burst and no shine: the card fades in gently instead.

namespace spindle::menus {

namespace achievement_anim {
inline constexpr float kBurstEnd = 0.35f;
inline constexpr float kPopEnd = 0.25f;
inline constexpr float kFlipEnd = 0.85f;
inline constexpr float kTypeEnd = 1.55f;
inline constexpr float kShineEnd = 1.95f;
inline constexpr float kFlyStart = 2.0f;
inline constexpr float kFlyEnd = 2.4f;
inline constexpr float kBumpEnd = 2.7f;
inline constexpr float kTotal = 3.0f; // ArcadeMachine::kToastSeconds matches this
inline constexpr float kPopOvershoot = 1.12f; // the medal's scale at the top of its pop
} // namespace achievement_anim

struct AchievementFrame {
    float burst = 0.0f;      // 0..1 progress of the burst (0 = none)
    float pop = 0.0f;        // the medal's scale (overshoots a little before settling at 1)
    float flipScale = 1.0f;  // the medal's horizontal scale while it turns (1 = face on)
    bool faceUp = false;     // the icon side is showing
    float typed = 0.0f;      // 0..1 of the name's letters shown
    float shine = -1.0f;     // 0..1 position of the shine across the name, < 0 = none
    float cardAlpha = 0.0f;  // the name card
    float medalAlpha = 0.0f; // the medal (0 once it has landed)
    float fly = 0.0f;        // 0..1 of the medal's flight to the counter (eased)
    bool landed = false;     // the counter has ticked up
    float counterBump = 0.0f; // 0..1..0 after landing
    float counterAlpha = 0.0f;
};

// The frame t seconds after the pop-up appeared (t is clamped to 0..kTotal).
AchievementFrame achievementAnim(float t, bool reduceFlashes);

// The trophy counter shown while a pop-up runs: the cabinet's earned count, less this station's
// achievements still queued and, until it lands, the one showing.
int achievementCounterValue(int earned, int queuedForStation, bool landed);

} // namespace spindle::menus
