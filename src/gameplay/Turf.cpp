#include "gameplay/Turf.hpp"

#include <algorithm>
#include <cmath>

#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::gameplay::turf {

namespace {

RotationProgram program() {
    return {0.9, {{0.9, 0.0, 6.0}, {-1.2, 1.2, 5.0}, {1.8, 1.0, 3.0}, {-0.7, 1.0, 4.0}, {0.9, 0.8, 0.0}}};
}

int sectorOf(double rel) {
    return static_cast<int>(collision::wrapPositive(rel) / geom::kTwoPi * kSectors) % kSectors;
}

std::vector<double> anglesOf(const std::vector<Needle>& needles) {
    std::vector<double> out;
    out.reserve(needles.size());
    for (const Needle& n : needles) out.push_back(n.angle);
    return out;
}

} // namespace

double stationAngle(int station) {
    constexpr std::array<double, kStations> angles{geom::kPi, geom::kPi / 2.0, geom::kPi * 1.5, 0.0};
    return angles[static_cast<std::size_t>(station)];
}

TurfMatch::TurfMatch(unsigned humans, std::uint64_t seed) : rotor_(program()), random_(seed) {
    sectors_.fill(kNoOwner);
    for (int s = 0; s < kStations; ++s) stations_[static_cast<std::size_t>(s)].human = (humans >> s) & 1u;
}

std::uint32_t TurfMatch::random(std::uint32_t bound) {
    random_ = random_ * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<std::uint32_t>(random_ >> 33) % bound;
}

std::uint64_t TurfMatch::ticksLeft() const {
    const std::uint64_t end = kCountdownTicks + kMatchTicks;
    return tick_ >= end ? 0 : end - std::max(tick_, kCountdownTicks);
}

int TurfMatch::owned(int station) const {
    return static_cast<int>(std::count(sectors_.begin(), sectors_.end(), station));
}

int TurfMatch::claimed() const {
    return kSectors - static_cast<int>(std::count(sectors_.begin(), sectors_.end(), kNoOwner));
}

int TurfMatch::winner() const {
    if (!over_) return kNoOwner;
    int best = 0, who = kNoOwner;
    for (int s = 0; s < kStations; ++s) {
        const int n = owned(s);
        if (n > best) best = n, who = s;
        else if (n == best) who = kNoOwner;
    }
    return who;
}

void TurfMatch::stick(int s, double rel) {
    int stolen = 0;
    const int mid = sectorOf(rel);
    for (int d = -kClaimHalfWidth; d <= kClaimHalfWidth; ++d) {
        int& owner = sectors_[static_cast<std::size_t>((mid + d + kSectors) % kSectors)];
        if (owner != kNoOwner && owner != s) ++stolen;
        owner = s;
    }
    needles_.push_back({rel, s, tick_});
    claims_.push_back({rel, s, stolen, tick_});
}

void TurfMatch::crash(int s) {
    Station& st = stations_[static_cast<std::size_t>(s)];
    st.flying = false;
    st.crashed = true;
    st.crashedAt = tick_;
    st.readyAt = tick_ + kStunTicks;
    ++st.crashes;
}

int TurfMatch::gain(int s, double rel) const {
    int n = 0;
    const int mid = sectorOf(rel);
    for (int d = -kClaimHalfWidth; d <= kClaimHalfWidth; ++d)
        if (ownerAt((mid + d + kSectors) % kSectors) != s) ++n;
    return n;
}

// A CPU looks ahead to where its needle would land and throws when the spot is free and worth it.
bool TurfMatch::wantsToFire(int s) const {
    Rotor ahead = rotor_;
    const int flight = static_cast<int>(std::ceil((kLaunchDistance - kNeedleLength) / (kNeedleSpeed * geom::kTickSeconds)));
    for (int i = 0; i < flight; ++i) ahead.advance(geom::kTickSeconds);
    const double rel = collision::wrapAngle(stationAngle(s) - ahead.state().angle);
    const double room = collision::minSeparation(kNeedleLength, kBallRadius) * 1.2;
    if (collision::findAttachConflict(rel, anglesOf(needles_), room)) return false;
    return gain(s, rel) > kClaimHalfWidth;
}

void TurfMatch::tick(unsigned presses) {
    if (over_) return;
    ++tick_;
    if (tick_ <= kCountdownTicks) return;

    const double before = rotor_.state().angle;
    rotor_.advance(geom::kTickSeconds);
    const double delta = collision::wrapAngle(rotor_.state().angle - before);

    std::erase_if(needles_, [this](const Needle& n) { return tick_ - n.stuckAt >= kNeedleLife; });
    std::erase_if(claims_, [this](const Claim& c) { return tick_ - c.tick >= 240; });

    // The first station served turns every tick, so no side wins the simultaneous landings.
    for (int k = 0; k < kStations; ++k) {
        const int s = static_cast<int>((tick_ + static_cast<std::uint64_t>(k)) % kStations);
        Station& st = stations_[static_cast<std::size_t>(s)];
        bool press = st.human && ((presses >> s) & 1u);
        if (!st.human && !st.flying && tick_ >= st.readyAt) {
            std::uint64_t& planned = botAt_[static_cast<std::size_t>(s)];
            if (planned == 0) {
                // Its timing error is what lets a CPU crash and miss.
                if ((tick_ + static_cast<std::uint64_t>(s) * 3) % 12 == 0 && wantsToFire(s)) planned = tick_ + 1 + random(24);
            } else if (tick_ >= planned) {
                press = true;
                planned = 0;
            }
        }
        if (press && !st.flying && tick_ >= st.readyAt) {
            st.flying = true;
            st.distance = kLaunchDistance;
        }
        if (!st.flying) continue;

        const double travel = kNeedleSpeed * geom::kTickSeconds;
        const int steps = collision::substepsFor(travel, delta, kNeedleLength, kBallRadius);
        const std::vector<double> angles = anglesOf(needles_);
        // findFlightConflict flies up from below the circle: turn the circle instead of the flight.
        const double turn = stationAngle(s) - geom::kAttachAngle;
        for (int i = 1; i <= steps && st.flying; ++i) {
            const double angle = before + delta * i / steps;
            const double next = st.distance - travel / steps;
            if (next <= kNeedleLength) {
                const double rel = collision::wrapAngle(stationAngle(s) - angle);
                if (collision::findAttachConflict(rel, angles, collision::minSeparation(kNeedleLength, kBallRadius))) {
                    crash(s);
                } else {
                    st.flying = false;
                    st.readyAt = tick_ + kReloadTicks;
                    stick(s, rel);
                }
            } else if (collision::findFlightConflict(next, angle - turn, angles, kNeedleLength, kBallRadius)) {
                crash(s);
            } else {
                st.distance = next;
            }
        }
    }

    if (claimed() == kSectors || tick_ >= kCountdownTicks + kMatchTicks) over_ = true;
}

} // namespace spindle::gameplay::turf
