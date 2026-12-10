#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Replay.hpp"

// The determinism gate (docs/DECISIONS.md "Deterministic math"): a few recorded matches are played back
// and fingerprinted (gameplay::stateHash) every kGateInterval ticks, and the fingerprints must equal the
// golden values committed in data/determinism/golden.txt. Every CI platform runs it (spindle_tests on
// the desktops, the self-test on the phones), so a build that would compute a different game than the
// others (and so desync online) fails before anyone plays it.
//
// The cases and the golden file are embedded (data/determinism/). After a change that is meant to change
// the game, regenerate the golden file with `spindle_tests --write-golden data/determinism/golden.txt`
// and rebuild; the diff shows which ticks moved.
namespace spindle::arcade {

inline constexpr std::uint64_t kGateInterval = 240; // one fingerprint per simulated second

struct GateCheckpoint {
    std::uint64_t tick = 0;
    std::uint64_t hash = 0;
    bool operator==(const GateCheckpoint&) const = default;
};

struct GateRun {
    std::string name;
    std::vector<GateCheckpoint> checkpoints;
    bool operator==(const GateRun&) const = default;
};

// The cases, in order: data/determinism/<name>.replay.
std::span<const std::string_view> gateCaseNames();

// Plays a replay to its end without bots: a fingerprint after every kGateInterval-th tick and one after
// the last tick. Level-pack modes play the built-in starter pack, the rest the embedded level script.
GateRun runGateCase(std::string_view name, const Replay& replay);

// golden.txt: one "name tick hash" line per checkpoint (hash in hex), ';' comments.
std::string formatGolden(std::span<const GateRun> runs);
std::optional<std::vector<GateRun>> parseGolden(std::string_view text, std::string* error);

// Plays every embedded case; nullopt (and the reason) if one is missing or does not parse.
std::optional<std::vector<GateRun>> runEmbeddedGateCases(std::string* error);

struct GateResult {
    bool ok = false;
    int cases = 0;
    int checkpoints = 0;
    std::vector<std::string> problems; // the first differing checkpoint of each failing case, and so on
};
// Runs the embedded cases against the embedded golden file.
GateResult runDeterminismGate();

} // namespace spindle::arcade
