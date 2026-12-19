#include "arcade/Presets.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "arcade/ShareCode.hpp"
#include "config/Numbers.hpp"

namespace spindle::arcade {
namespace {

constexpr std::string_view kCodeSection = "Preset";

double round3(double v) { return std::round(v * 1000.0) / 1000.0; }

double clampScale(double v, double fallback) {
    if (!std::isfinite(v)) return fallback;
    return round3(std::clamp(v, kPresetMinScale, kPresetMaxScale));
}

std::optional<bool> parseFlag(std::string_view s) {
    const std::string v = config::toLowerAscii(config::trim(s));
    if (v == "1" || v == "yes" || v == "true" || v == "on") return true;
    if (v == "0" || v == "no" || v == "false" || v == "off") return false;
    return std::nullopt;
}

// key = value, or key=value when compact (share codes).
std::string body(const MatchPreset& p, std::string_view eq) {
    std::string out;
    const auto line = [&](std::string_view key, const std::string& value) {
        out += key;
        out += eq;
        out += value;
        out += '\n';
    };
    line("name", p.name);
    line("mode", std::string(gameplay::modeKey(p.mode)));
    line("tries", std::to_string(p.tries));
    line("round_seconds", std::to_string(p.roundSeconds));
    line("start_round", std::to_string(p.startRound));
    line("speed", config::formatReal(p.speed));
    line("needle_speed", config::formatReal(p.needleSpeed));
    line("rings", gameplay::formatPowerupList(p.rings));
    line("fire_meter", p.fireMeter ? "1" : "0");
    line("boss_rounds", p.bossRounds ? "1" : "0");
    return out;
}

} // namespace

bool presetModeAllowed(gameplay::ModeId mode) { return gameplay::isVoteMode(mode) && mode != gameplay::ModeId::Daily; }

std::string sanitizePresetName(std::string_view name) {
    std::string out;
    for (char c : name) {
        if (out.size() >= kMaxPresetName) break;
        const bool printable = c > 0x20 && c <= 0x7E;
        const bool reserved = c == ';' || c == '#' || c == '[' || c == ']' || c == '=' || c == '|';
        if (!printable || reserved) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            continue;
        }
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? std::string("preset") : out;
}

MatchPreset normalizedPreset(MatchPreset p) {
    const MatchPreset defaults;
    p.name = sanitizePresetName(p.name);
    p.tries = std::clamp(p.tries, kPresetMinTries, kPresetMaxTries);
    p.roundSeconds = std::clamp(p.roundSeconds, kPresetMinRoundSeconds, kPresetMaxRoundSeconds);
    p.startRound = std::clamp(p.startRound, kPresetMinStartRound, kPresetMaxStartRound);
    p.speed = clampScale(p.speed, defaults.speed);
    p.needleSpeed = clampScale(p.needleSpeed, defaults.needleSpeed);
    std::vector<gameplay::PowerupKind> rings;
    for (gameplay::PowerupKind k : gameplay::kAllPowerups)
        if (gameplay::contains(p.rings, k)) rings.push_back(k);
    p.rings = std::move(rings);
    return p;
}

void applyPreset(const MatchPreset& preset, gameplay::MatchConfig& config) {
    const MatchPreset p = normalizedPreset(preset);
    if (config.mode.id != p.mode) config.mode = gameplay::modeRules(p.mode);
    config.mode.bossRounds = p.bossRounds;
    config.tries = p.tries;
    config.roundTimeLimit = static_cast<double>(p.roundSeconds);
    config.startRound = config.mode.levelPack ? 1 : p.startRound; // a pack starts at its first stage
    config.rotationScale = p.speed;
    config.needleScale = p.needleSpeed;
    config.powerups = p.rings;
    config.fireMeter = p.fireMeter;
}

std::string presetIniBody(const MatchPreset& preset) { return body(normalizedPreset(preset), " = "); }

std::optional<MatchPreset> presetFromIni(const config::IniDocument& doc, std::string_view section) {
    const auto mode = doc.get(section, "mode");
    if (!mode) return std::nullopt;
    const auto id = gameplay::modeFromKey(config::toLowerAscii(config::trim(*mode)));
    if (!id || !presetModeAllowed(*id)) return std::nullopt;
    MatchPreset p;
    p.mode = *id;
    if (auto v = doc.get(section, "name")) p.name = *v;
    const auto integer = [&](std::string_view key, int& out) {
        if (auto v = doc.get(section, key))
            if (auto n = config::parseInteger(*v)) out = static_cast<int>(std::clamp<long long>(*n, -1'000'000, 1'000'000));
    };
    const auto real = [&](std::string_view key, double& out) {
        if (auto v = doc.get(section, key))
            if (auto x = config::parseReal(*v)) out = *x;
    };
    const auto flag = [&](std::string_view key, bool& out) {
        if (auto v = doc.get(section, key))
            if (auto b = parseFlag(*v)) out = *b;
    };
    integer("tries", p.tries);
    integer("round_seconds", p.roundSeconds);
    integer("start_round", p.startRound);
    real("speed", p.speed);
    real("needle_speed", p.needleSpeed);
    if (auto v = doc.get(section, "rings")) p.rings = gameplay::parsePowerupList(*v);
    flag("fire_meter", p.fireMeter);
    flag("boss_rounds", p.bossRounds);
    return normalizedPreset(std::move(p));
}

std::optional<std::string> presetShareCode(const MatchPreset& preset) {
    return encodeShareCode(kPresetCodePrefix, body(normalizedPreset(preset), "="));
}

std::optional<MatchPreset> presetFromShareCode(std::string_view code, std::string* error) {
    const auto text = decodeShareCode(kPresetCodePrefix, code, error);
    if (!text) return std::nullopt;
    const auto doc = config::IniDocument::parse(std::format("[{}]\n{}", kCodeSection, *text));
    auto p = presetFromIni(doc, kCodeSection);
    if (!p && error) *error = "the preset's game mode is not available";
    return p;
}

std::optional<std::size_t> Presets::find(std::string_view name) const {
    for (std::size_t i = 0; i < list_.size(); ++i)
        if (config::equalsIgnoreCase(list_[i].name, name)) return i;
    return std::nullopt;
}

std::string Presets::uniqueName(std::string_view name, std::optional<std::size_t> except) const {
    const std::string base = sanitizePresetName(name);
    const auto taken = [&](std::string_view n) {
        for (std::size_t i = 0; i < list_.size(); ++i)
            if (i != except && config::equalsIgnoreCase(list_[i].name, n)) return true;
        return false;
    };
    if (!taken(base)) return base;
    // "fast 2" taken too: number from "fast" again rather than making "fast 2 2".
    std::string root = base;
    if (const std::size_t sp = root.find_last_of(' '); sp != std::string::npos && sp + 1 < root.size() &&
                                                         root.find_first_not_of("0123456789", sp + 1) == std::string::npos)
        root.erase(sp);
    for (std::size_t k = 2; k <= kMaxPresets + 1; ++k) {
        const std::string suffix = std::format(" {}", k);
        std::string stem = root.substr(0, kMaxPresetName - suffix.size());
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        const std::string candidate = stem + suffix;
        if (!taken(candidate)) return candidate;
    }
    return base; // unreachable: at most kMaxPresets names can be taken
}

std::optional<std::size_t> Presets::add(MatchPreset p) {
    if (full() || !presetModeAllowed(p.mode)) return std::nullopt;
    p = normalizedPreset(std::move(p));
    p.name = uniqueName(p.name, std::nullopt);
    list_.push_back(std::move(p));
    return list_.size() - 1;
}

bool Presets::replace(std::size_t i, MatchPreset p) {
    if (i >= list_.size() || !presetModeAllowed(p.mode)) return false;
    p = normalizedPreset(std::move(p));
    p.name = uniqueName(p.name, i);
    list_[i] = std::move(p);
    return true;
}

bool Presets::remove(std::size_t i) {
    if (i >= list_.size()) return false;
    list_.erase(list_.begin() + static_cast<std::ptrdiff_t>(i));
    return true;
}

std::string Presets::serialize() const {
    std::string out = "; spindle match presets (written by the game; edit them from extras)\n";
    for (std::size_t i = 0; i < list_.size(); ++i) out += std::format("\n[Preset {}]\n{}", i + 1, presetIniBody(list_[i]));
    return out;
}

Presets Presets::parse(const config::IniDocument& doc) {
    Presets out;
    for (std::size_t i = 1; i <= kMaxPresets; ++i)
        if (auto p = presetFromIni(doc, std::format("Preset {}", i))) out.add(std::move(*p));
    return out;
}

} // namespace spindle::arcade
