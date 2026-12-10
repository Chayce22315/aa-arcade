#include "menus/AchievementAnim.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spindle::menus {
namespace {

constexpr float kCardFadeIn = 0.15f;     // the card arriving with the burst
constexpr float kCounterFadeIn = 0.3f;   // the trophy counter appearing
constexpr float kPopPeak = 0.7f;         // share of the pop spent growing to the overshoot

float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float easeOut(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

} // namespace

AchievementFrame achievementAnim(float t, bool reduceFlashes) {
    using namespace achievement_anim;
    t = std::clamp(t, 0.0f, kTotal);
    const auto phase = [t](float from, float to) { return std::clamp((t - from) / (to - from), 0.0f, 1.0f); };
    AchievementFrame f;

    const float fadeIn = smooth(phase(0.0f, kBurstEnd));
    if (reduceFlashes) {
        f.pop = 1.0f; // no pop, no burst: everything fades in
    } else {
        f.burst = t < kBurstEnd ? phase(0.0f, kBurstEnd) : 0.0f;
        const float p = phase(0.0f, kPopEnd);
        f.pop = p < kPopPeak ? kPopOvershoot * easeOut(p / kPopPeak) : kPopOvershoot + (1.0f - kPopOvershoot) * smooth((p - kPopPeak) / (1.0f - kPopPeak));
    }

    const float flip = phase(kBurstEnd, kFlipEnd);
    f.flipScale = std::fabs(std::cos(std::numbers::pi_v<float> * flip));
    f.faceUp = flip >= 0.5f;

    f.typed = phase(kFlipEnd, kTypeEnd);
    if (!reduceFlashes && t >= kTypeEnd && t < kShineEnd) f.shine = phase(kTypeEnd, kShineEnd);

    const float cardIn = reduceFlashes ? fadeIn : smooth(phase(0.0f, kCardFadeIn));
    f.cardAlpha = cardIn * (1.0f - smooth(phase(kFlyStart, kFlyEnd)));

    f.fly = smooth(phase(kFlyStart, kFlyEnd));
    f.landed = t >= kFlyEnd;
    f.medalAlpha = f.landed ? 0.0f : (reduceFlashes ? fadeIn : 1.0f);
    f.counterBump = f.landed ? std::sin(std::numbers::pi_v<float> * phase(kFlyEnd, kBumpEnd)) : 0.0f;
    f.counterAlpha = smooth(phase(0.0f, kCounterFadeIn)) * (1.0f - smooth(phase(kBumpEnd, kTotal)));
    return f;
}

int achievementCounterValue(int earned, int queuedForStation, bool landed) {
    return std::max(0, earned - std::max(0, queuedForStation) - (landed ? 0 : 1));
}

} // namespace spindle::menus
