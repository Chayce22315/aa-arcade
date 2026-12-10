#pragma once

#include <cstdint>

#include "gameplay/Match.hpp"

// A fingerprint of a match's simulation state (docs/DECISIONS.md "Deterministic math"). Two machines
// that ran the same match with the same presses must get the same value on the same tick; any
// difference means they disagree about something that matters. Doubles go in as their exact bits.
// Used by the determinism gate and by online play's desync check.
namespace spindle::gameplay {

// FNV-1a, 64-bit, fed little-endian fixed-width values (the same on any host).
class StateHasher {
public:
    void add(std::uint64_t v);
    void add(std::int64_t v) { add(static_cast<std::uint64_t>(v)); }
    void add(int v) { add(static_cast<std::uint64_t>(static_cast<std::int64_t>(v))); }
    void add(bool v) { add(static_cast<std::uint64_t>(v ? 1 : 0)); }
    void add(double v);
    std::uint64_t value() const { return h_; }

private:
    std::uint64_t h_ = 0xcbf29ce484222325ull;
};

std::uint64_t stateHash(const Match& match);

} // namespace spindle::gameplay
