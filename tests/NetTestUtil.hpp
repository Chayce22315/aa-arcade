#pragma once

// Shared by the online tests: a local stand-in for the match state hash (the production hasher is
// wired in by the online session's owner), deterministic scripted presses and simple level providers.

#include <bit>
#include <cstdint>
#include <vector>

#include "gameplay/Match.hpp"

namespace nettest {

inline void mix(std::uint64_t& h, std::uint64_t v) {
    // FNV-1a over the eight bytes of v.
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (8 * i)) & 0xFFu;
        h *= 0x100000001B3ULL;
    }
}

inline std::uint64_t testHash(const spindle::gameplay::Match& m) {
    using namespace spindle::gameplay;
    std::uint64_t h = 0xCBF29CE484222325ULL;
    mix(h, m.tickCount());
    mix(h, static_cast<std::uint64_t>(m.round()));
    mix(h, static_cast<std::uint64_t>(m.phase()));
    mix(h, std::bit_cast<std::uint64_t>(m.rotor().state().angle));
    mix(h, std::bit_cast<std::uint64_t>(m.rotor().state().speed));
    mix(h, static_cast<std::uint64_t>(m.winnerStation() + 1));
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = m.participant(s);
        if (!p) continue;
        mix(h, static_cast<std::uint64_t>(p->score));
        mix(h, static_cast<std::uint64_t>(p->tries));
        mix(h, p->eliminated ? 1u : 0u);
        mix(h, static_cast<std::uint64_t>(p->style.rank()));
        const Playfield& f = m.field(s);
        mix(h, static_cast<std::uint64_t>(f.status()));
        mix(h, static_cast<std::uint64_t>(f.placed()));
        for (double a : f.attachedAngles()) mix(h, std::bit_cast<std::uint64_t>(a));
    }
    return h;
}

// Presses as a pure function of (station, tick): about one try every `period` ticks per station.
inline int scriptedPress(int station, std::uint64_t tick, std::uint64_t salt = 0, std::uint64_t period = 50) {
    std::uint64_t x = tick * 0x9E3779B97F4A7C15ULL ^ (static_cast<std::uint64_t>(station) + 1) * 0xC2B2AE3D27D4EB4FULL ^ salt;
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 29;
    return x % period == 0 ? 1 : 0;
}

class QuickLevels final : public spindle::gameplay::LevelProvider {
public:
    explicit QuickLevels(int launch = 4, double speed = 2.2) : launch_(launch), speed_(speed) {}
    spindle::gameplay::LevelDef level(int round, std::uint32_t seed, const std::vector<spindle::gameplay::PowerupKind>&) override {
        ++calls;
        spindle::gameplay::LevelDef d;
        d.round = round;
        d.launchCount = launch_ + round % 3;
        const double dir = (seed + static_cast<std::uint32_t>(round)) % 2 == 0 ? 1.0 : -1.0;
        d.rotation.initialSpeed = speed_ * dir;
        d.rotation.segments = {{speed_ * dir, 0.0, 2.0}, {-speed_ * dir * 0.8, 0.5, 2.0}};
        return d;
    }
    int calls = 0;

private:
    int launch_;
    double speed_;
};

inline spindle::gameplay::MatchConfig quickConfig(int tries = 2, std::uint32_t seed = 11) {
    spindle::gameplay::MatchConfig c;
    c.tries = tries;
    c.roundTimeLimit = 12.0;
    c.readyDelay = 0.5;
    c.resolveDelay = 0.5;
    c.tally = spindle::gameplay::scoring::TallyStyle::Off;
    c.seed = seed;
    return c;
}

} // namespace nettest
