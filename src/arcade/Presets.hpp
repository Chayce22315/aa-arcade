#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "config/IniDocument.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/Modes.hpp"
#include "gameplay/Powerups.hpp"

// Custom match presets (docs/RULES.md "Custom matches"): a saved set of match rules that skips the vote
// in free play, sets up championship heats and the online host's room. Saved to presets.ini, shared
// as SPP1 codes (arcade/ShareCode). The ranges are the [Gameplay] settings' own (docs/SETTINGS.md).
namespace spindle::arcade {

inline constexpr std::size_t kMaxPresets = 8;
inline constexpr std::size_t kMaxPresetName = 16;
inline constexpr int kPresetMinTries = 1, kPresetMaxTries = 9;
inline constexpr int kPresetMinRoundSeconds = 10, kPresetMaxRoundSeconds = 300;
inline constexpr int kPresetMinStartRound = 1, kPresetMaxStartRound = 50;
inline constexpr double kPresetMinScale = 0.5, kPresetMaxScale = 2.0;

struct MatchPreset {
    std::string name = "custom";
    gameplay::ModeId mode = gameplay::ModeId::Battle;
    int tries = 3;
    int roundSeconds = 45;
    int startRound = 1;
    double speed = 1.0;       // the circles' rotation speed (MatchConfig::rotationScale)
    double needleSpeed = 1.0; // needle flight speed (MatchConfig::needleScale; spindle has no needle size)
    std::vector<gameplay::PowerupKind> rings{gameplay::kAllPowerups.begin(), gameplay::kAllPowerups.end()}; // empty = rings off
    bool fireMeter = true;
    bool bossRounds = true;
    bool operator==(const MatchPreset&) const = default;
};

// The vote modes except daily (its point is the same levels for everyone today).
bool presetModeAllowed(gameplay::ModeId mode);
// Printable ASCII without the characters the file formats use (; # [ ] = |), single spaces, at most
// kMaxPresetName; "preset" when nothing is left.
std::string sanitizePresetName(std::string_view name);
// Every value brought into range: numbers clamped, speeds to three decimals, rings to known kinds in
// their canonical order, the name sanitized. The mode is left alone (check presetModeAllowed).
MatchPreset normalizedPreset(MatchPreset p);

// Use it on the config ArcadeMachine::matchConfig built for the preset's mode: it keeps what the
// arcade worked out for that mode (the gauntlet's stage count) and replaces the rules the preset holds.
// Boss rounds follow the preset; a mode that forces its tries (one shot) still forces them in the match.
void applyPreset(const MatchPreset& preset, gameplay::MatchConfig& config);

// "key = value" lines for one preset (presets.ini and championship.ini sections).
std::string presetIniBody(const MatchPreset& preset);
// A preset from an ini section; nullopt when the section is missing or its mode is unknown or not allowed.
// Other bad values are clamped or fall back to the defaults.
std::optional<MatchPreset> presetFromIni(const config::IniDocument& doc, std::string_view section);

// SPP1 codes. nullopt when the preset does not fit (it always does).
std::optional<std::string> presetShareCode(const MatchPreset& preset);
std::optional<MatchPreset> presetFromShareCode(std::string_view code, std::string* error);

class Presets {
public:
    std::size_t size() const { return list_.size(); }
    bool empty() const { return list_.empty(); }
    bool full() const { return list_.size() >= kMaxPresets; }
    const MatchPreset& at(std::size_t i) const { return list_.at(i); }
    const std::vector<MatchPreset>& all() const { return list_; }
    std::optional<std::size_t> find(std::string_view name) const; // ASCII case-insensitive

    // Adds a normalized copy whose name is made unique ("fast" -> "fast 2"); nullopt when full or the
    // mode is not allowed. Returns its index.
    std::optional<std::size_t> add(MatchPreset p);
    // Replaces preset i (its name kept unique among the others). False for a bad index or mode.
    bool replace(std::size_t i, MatchPreset p);
    bool remove(std::size_t i);
    void clear() { list_.clear(); }

    std::string serialize() const;
    // [Preset 1] .. [Preset 8]; a section that does not make a preset is skipped.
    static Presets parse(const config::IniDocument& doc);
    bool operator==(const Presets&) const = default;

private:
    std::string uniqueName(std::string_view name, std::optional<std::size_t> except) const;
    std::vector<MatchPreset> list_;
};

} // namespace spindle::arcade
