#pragma once

#include <algorithm>
#include <cstdint>

#include "audio/SoundId.hpp"
#include "gameplay/Playfield.hpp"
#include "gameplay/Powerups.hpp"

// Which sound a match moment plays (pure, so the tests can check the mapping).
namespace spindle::arcade {

// A needle that just stuck: the tick climbs five steps with the fire meter's combo, and the top
// step plays while the station burns. With the fire meter off it stays on the first step.
inline audio::SoundId needleSound(const gameplay::Playfield& f, std::uint64_t tick) {
    using audio::SoundId;
    constexpr SoundId kSteps[] = {SoundId::Needle1, SoundId::Needle2, SoundId::Needle3, SoundId::Needle4, SoundId::Needle5};
    if (f.onFire(tick)) return SoundId::Needle6;
    const int top = std::max(1, f.config().fireCombo - 1);
    const int step = std::clamp((std::max(0, f.combo() - 1) * 5) / top, 0, 4);
    return kSteps[step];
}

// A ring taken: each kind has its own pickup sound.
inline audio::SoundId ringSound(gameplay::PowerupKind kind) {
    using audio::SoundId;
    using gameplay::PowerupKind;
    switch (kind) {
    case PowerupKind::Shield: return SoundId::RingShield;
    case PowerupKind::Skip: return SoundId::RingSkip;
    case PowerupKind::Slim: return SoundId::RingSlim;
    case PowerupKind::Mend: return SoundId::RingMend;
    case PowerupKind::Heat: return SoundId::RingHeat;
    case PowerupKind::Purge: return SoundId::RingPurge;
    case PowerupKind::Swift: return SoundId::RingSwift;
    case PowerupKind::Gold: return SoundId::RingGold;
    case PowerupKind::Ghost: return SoundId::RingGhost;
    case PowerupKind::Magnet: return SoundId::RingMagnet;
    case PowerupKind::Twin: return SoundId::RingTwin;
    case PowerupKind::Present: return SoundId::RingPresent;
    }
    return SoundId::Powerup;
}

} // namespace spindle::arcade
