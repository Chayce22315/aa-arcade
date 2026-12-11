#pragma once

#include <cstdint>

#include "gameplay/Playfield.hpp"
#include "gameplay/Rotor.hpp"

namespace spindle::gameplay {

// Where a needle fired on the next tick would stick, worked out by playing the station's field and the
// rotor forward on copies exactly as the match does (practice mode's aim guide).
struct ThrowPreview {
    bool valid = false;    // the field could launch a needle on the next tick
    double relAngle = 0.0; // where it sticks, relative to the rotor (or roughly where it touched)
    bool touches = false;  // it, or a needle already in flight, would touch: a failed round or a used shield
    int ticks = 0;         // ticks until it sticks or touches
};

// Longest flight the preview follows (two seconds; needles land well inside that at any speed setting).
inline constexpr int kPreviewTickLimit = 480;

// tick is the match tick that has just been played (Match::tick()); a press is handled on the next one.
ThrowPreview previewThrow(const Playfield& field, const Rotor& rotor, std::uint64_t tick);

} // namespace spindle::gameplay
