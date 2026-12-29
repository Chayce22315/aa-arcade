#include "gameplay/BigSpindle.hpp"

#include <algorithm>
#include <cmath>

#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::gameplay::big {

namespace {

// Each phase is meaner: steady, then reversals, then surges and fake-outs.
RotationProgram program(int phase) {
    if (phase == 0) return {0.8, {{0.8, 0.0, 8.0}, {1.3, 1.0, 4.0}, {0.8, 1.0, 0.0}}};
    if (phase == 1) return {1.1, {{1.1, 0.0, 5.0}, {-1.1, 1.5, 4.0}, {1.6, 1.5, 4.0}, {-0.9, 1.5, 5.0}, {1.1, 1.5, 0.0}}};
    return {1.3, {{1.3, 0.0, 3.0}, {0.15, 2.0, 1.0}, {2.6, 6.0, 2.0}, {-1.5, 4.0, 3.0}, {-0.2, 2.0, 1.0}, {1.9, 5.0, 3.0}, {1.3, 1.0, 0.0}}};
}

std::vector<double> anglesOf(const std::vector<Needle>& needles) {
    std::vector<double> out;
    out.reserve(needles.size());
    for (const Needle& n : needles) out.push_back(n.angle);
    return out;
}

} // namespace

BigMatch::BigMatch(unsigned humans, std::uint64_t seed) : rotor_(program(0)), random_(seed) {
    for (int s = 0; s < kStations; ++s) stations_[static_cast<std::size_t>(s)].human = (humans >> s) & 1u;
}

std::uint64_t BigMatch::ticksLeft() const {
    const std::uint64_t end = phaseStart_ + kPhaseTicks;
    return tick_ >= end ? 0 : end - std::max(tick_, phaseStart_);
}

void BigMatch::crash(int s) {
    turf::Station& st = stations_[static_cast<std::size_t>(s)];
    st.flying = false;
    st.crashed = true;
    st.crashedAt = tick_;
    st.readyAt = tick_ + turf::kStunTicks;
    ++st.crashes;
    if (--lives_ <= 0) result_ = Result::Lost;
}

// A CPU throws only when its spot is free of stuck needles and of the ones teammates have in the air.
bool BigMatch::wantsToFire(int s) const {
    const auto landing = [this](int station, double distance) {
        Rotor ahead = rotor_;
        const int flight = static_cast<int>(std::ceil((distance - turf::kNeedleLength) / (turf::kNeedleSpeed * geom::kTickSeconds)));
        for (int i = 0; i < flight; ++i) ahead.advance(geom::kTickSeconds);
        return collision::wrapAngle(turf::stationAngle(station) - ahead.state().angle);
    };
    std::vector<double> taken = anglesOf(needles_);
    for (int o = 0; o < kStations; ++o)
        if (station(o).flying) taken.push_back(landing(o, station(o).distance));
    if (static_cast<int>(taken.size()) >= kGoals[static_cast<std::size_t>(phase_)]) return false;
    const double room = collision::minSeparation(turf::kNeedleLength, turf::kBallRadius) * 1.35;
    return !collision::findAttachConflict(landing(s, turf::kLaunchDistance), taken, room);
}

void BigMatch::tick(unsigned presses) {
    if (over()) return;
    ++tick_;
    if (tick_ <= phaseStart_) return;

    const double before = rotor_.state().angle;
    rotor_.advance(geom::kTickSeconds);
    const double delta = collision::wrapAngle(rotor_.state().angle - before);
    const int goal = kGoals[static_cast<std::size_t>(phase_)];

    for (int k = 0; k < kStations && !over(); ++k) {
        const int s = static_cast<int>((tick_ + static_cast<std::uint64_t>(k)) % kStations);
        turf::Station& st = stations_[static_cast<std::size_t>(s)];
        bool press = st.human && ((presses >> s) & 1u);
        // CPUs take their time, so the people still have the fun part.
        if (!st.human && !st.flying && tick_ >= st.readyAt + 600 && (tick_ + static_cast<std::uint64_t>(s) * 60) % 24 == 0) {
            random_ = random_ * 6364136223846793005ull + 1442695040888963407ull;
            press = (random_ >> 33) % 3 == 0 && wantsToFire(s);
        }
        if (press && !st.flying && tick_ >= st.readyAt) {
            st.flying = true;
            st.distance = turf::kLaunchDistance;
        }
        if (!st.flying) continue;

        const double travel = turf::kNeedleSpeed * geom::kTickSeconds;
        const int steps = collision::substepsFor(travel, delta, turf::kNeedleLength, turf::kBallRadius);
        const std::vector<double> angles = anglesOf(needles_);
        const double turn = turf::stationAngle(s) - geom::kAttachAngle;
        for (int i = 1; i <= steps && st.flying; ++i) {
            const double angle = before + delta * i / steps;
            const double next = st.distance - travel / steps;
            if (next <= turf::kNeedleLength) {
                const double rel = collision::wrapAngle(turf::stationAngle(s) - angle);
                if (collision::findAttachConflict(rel, angles, collision::minSeparation(turf::kNeedleLength, turf::kBallRadius))) {
                    crash(s);
                } else {
                    st.flying = false;
                    st.readyAt = tick_ + turf::kReloadTicks;
                    needles_.push_back({rel, s, tick_});
                }
            } else if (collision::findFlightConflict(next, angle - turn, angles, turf::kNeedleLength, turf::kBallRadius)) {
                crash(s);
            } else {
                st.distance = next;
            }
        }
        if (static_cast<int>(needles_.size()) >= goal) break;
    }
    if (over()) return;

    if (static_cast<int>(needles_.size()) >= goal) {
        if (phase_ + 1 == kPhases) {
            result_ = Result::Won;
            return;
        }
        ++phase_;
        needles_.clear();
        for (turf::Station& st : stations_) st.flying = false;
        rotor_ = Rotor(program(phase_));
        phaseStart_ = tick_ + kBreakTicks;
    } else if (tick_ >= phaseStart_ + kPhaseTicks) {
        result_ = Result::Lost;
    }
}

} // namespace spindle::gameplay::big
