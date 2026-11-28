#include "gameplay/StyleMeter.hpp"

#include <algorithm>
#include <cmath>

#include "gameplay/Geometry.hpp"

namespace spindle::gameplay::style {
namespace {

constexpr int idx(Rank r) { return static_cast<int>(r); }
constexpr Rank fromIdx(int i) { return static_cast<Rank>(std::clamp(i, 0, kRankCount - 1)); }

} // namespace

std::string_view rankLetter(Rank r) {
    constexpr std::string_view k[kRankCount] = {"D", "C", "B", "A", "S", "SS", "SSS", "SPINDLE"};
    return k[idx(r)];
}

std::string_view rankWord(Rank r) {
    constexpr std::string_view k[kRankCount] = {"dull", "clean", "bold", "ace", "sharp", "slick", "savage", ""};
    return k[idx(r)];
}

double rankMultiplier(Rank r) {
    constexpr double k[kRankCount] = {1.0, 1.15, 1.3, 1.45, 1.6, 1.75, 1.9, 3.0};
    return k[idx(r)];
}

double gainAmount(Gain g) {
    switch (g) {
    case Gain::Needle: return 0.16;
    case Gain::CloseCall: return 0.30;
    case Gain::Ring: return 0.35;
    case Gain::Burn: return 0.08;
    case Gain::Clear: return 0.50;
    case Gain::FirstClear: return 0.25;
    }
    return 0.0;
}

double drainPerSecond(Rank r) { return 0.06 + 0.035 * idx(r); }

void StyleMeter::setRank(Rank r) {
    const int from = idx(rank_), to = idx(r);
    if (to > from) pending_.up += to - from;
    if (to < from) pending_.down += from - to;
    rank_ = r;
}

void StyleMeter::gain(Gain g, int count) {
    if (spindle() || count <= 0) return; // locked full during the buff
    gauge_ += gainAmount(g) * count / (1.0 + 0.25 * idx(rank_));
    while (gauge_ >= 1.0) {
        if (rank_ == Rank::SSS && cooldownTicks_ > 0) { // SPINDLE has to wait: the gauge stays just short
            gauge_ = 0.999;
            return;
        }
        if (rank_ == Rank::SSS) {
            setRank(Rank::Spindle);
            gauge_ = 1.0;
            spindleTicks_ = static_cast<std::uint32_t>(std::llround(kSpindleSeconds * geom::kTickRate));
            pending_.spindleStarted = true;
            return;
        }
        gauge_ -= 1.0;
        setRank(fromIdx(idx(rank_) + 1));
    }
}

void StyleMeter::miss(bool half) {
    if (spindle()) {
        if (half) return; // the buff makes the station untouchable: a bounce costs nothing
        spindleTicks_ = 0;
        cooldownTicks_ = static_cast<std::uint32_t>(std::llround(kSpindleCooldownSeconds * geom::kTickRate));
        pending_.spindleEnded = true;
    }
    setRank(fromIdx(idx(rank_) - (half ? 1 : 2)));
    gauge_ = kMissRefill;
}

void StyleMeter::tick() {
    if (spindle()) {
        if (--spindleTicks_ == 0) {
            setRank(Rank::SSS);
            gauge_ = kAfterSpindle;
            cooldownTicks_ = static_cast<std::uint32_t>(std::llround(kSpindleCooldownSeconds * geom::kTickRate));
            pending_.spindleEnded = true;
        }
        return;
    }
    if (cooldownTicks_ > 0) --cooldownTicks_;
    gauge_ -= drainPerSecond(rank_) * geom::kTickSeconds;
    if (gauge_ >= 0.0) return;
    if (rank_ == Rank::D) {
        gauge_ = 0.0;
        return;
    }
    setRank(fromIdx(idx(rank_) - 1));
    gauge_ = kDropRefill;
}

void StyleMeter::roundEnded() {
    if (spindle() && carried_) { // carried once already: it ends with this round
        spindleTicks_ = 0;
        setRank(Rank::SSS);
        gauge_ = kAfterSpindle;
        cooldownTicks_ = static_cast<std::uint32_t>(std::llround(kSpindleCooldownSeconds * geom::kTickRate));
        pending_.spindleEnded = true;
    }
    carried_ = false;
}

void StyleMeter::restoreSpindle(std::uint32_t ticksLeft) {
    if (ticksLeft == 0) return;
    rank_ = Rank::Spindle;
    gauge_ = 1.0;
    spindleTicks_ = ticksLeft;
}

StyleMeter::Changes StyleMeter::take() {
    Changes c = pending_;
    pending_ = {};
    return c;
}

} // namespace spindle::gameplay::style
