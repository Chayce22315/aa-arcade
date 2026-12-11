#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gameplay/LevelDef.hpp"

// Level packs (docs/RULES.md "Level packs"): hand-made rounds in a small text file, played in order by
// the gauntlet mode and made with the level editor. Pure code: no SDL, no files (the caller reads and
// writes them).
//
//   ; spindle level pack          (';' or '#' starts a comment)
//   name = my pack
//   [level]
//   needles = 8                    needles each player places
//   pins = 0, 45.5, 90             needles already in the circle, degrees (0 = right, clockwise)
//   spin = 70/0/30; -90/0.5/4      rotation segments: speed deg/s / ramp s / hold s, looping
//   start = 70                     optional: the speed the round starts at (default: the first segment's)
//   rings = 120 shield, 300 gold   optional: powerup rings, degree and kind ("present" shows only at Christmas)
namespace spindle::gameplay {

inline constexpr int kMaxPackLevels = 99;
inline constexpr std::size_t kMaxPackName = 24;

struct LevelPack {
    std::string name;
    std::vector<LevelDef> levels; // round numbers are 1..n in order
};

// Parses a pack and checks every level against `limits` (its ring kinds are ignored: a pack may use
// any ring). On failure returns nullopt and puts "line N: problem" (or "level N: problem") in *error.
std::optional<LevelPack> parseLevelPack(std::string_view text, const LevelLimits& limits, std::string* error);
// The text form; parseLevelPack(serializeLevelPack(p)) gives the same levels back (angles to 0.01 degree).
std::string serializeLevelPack(const LevelPack& pack);
// A file-name-safe form of a pack name: lower case letters, digits and '-' (at most kMaxPackName).
std::string packFileName(std::string_view name);

// The built-in pack (data/packs/starter.pack, embedded), or nullopt if it is missing or broken.
std::optional<LevelPack> starterPack();
// The Christmas advent calendar's 25 doors (data/packs/advent.pack, embedded): door N is level N.
std::optional<LevelPack> adventPack();

// Plays a pack's levels in order: round r is level r (the last level repeats if a match runs past the
// end, which the gauntlet never does).
class PackLevelProvider final : public LevelProvider {
public:
    explicit PackLevelProvider(LevelPack pack = {}) : pack_(std::move(pack)) {}
    void setPack(LevelPack pack) { pack_ = std::move(pack); }
    const LevelPack& pack() const { return pack_; }
    int size() const { return static_cast<int>(pack_.levels.size()); }
    LevelDef level(int round, std::uint32_t seed, const std::vector<PowerupKind>& powerups) override;

private:
    LevelPack pack_;
};

} // namespace spindle::gameplay
