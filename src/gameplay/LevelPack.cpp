#include "gameplay/LevelPack.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "assets/EmbeddedAssets.hpp"
#include "collision/Collision.hpp"
#include "config/IniDocument.hpp"
#include "config/Numbers.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::gameplay {
namespace {

constexpr double kDegToRad = geom::kPi / 180.0;
constexpr double kRadToDeg = 180.0 / geom::kPi;

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        std::size_t end = s.find(sep, pos);
        if (end == std::string_view::npos) end = s.size();
        const std::string_view part = config::trim(s.substr(pos, end - pos));
        if (!part.empty()) out.push_back(part);
        pos = end + 1;
    }
    return out;
}

// Degrees to the 0..360 range written in files.
double toDegrees(double rad) {
    double d = std::fmod(rad * kRadToDeg, 360.0);
    if (d < 0.0) d += 360.0;
    return std::round(d * 100.0) / 100.0;
}

std::string number(double v) { return config::formatReal(std::round(v * 1000.0) / 1000.0); }

struct Draft {
    int line = 0; // where its [level] header is
    std::optional<int> needles;
    std::vector<double> pins;
    std::vector<RotationSegment> spin;
    std::optional<double> start;
    std::vector<Pickup> rings;
    bool boss = false;
};

bool printable(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char ch) { return static_cast<unsigned char>(ch) >= 0x20 && ch != 0x7f; });
}

} // namespace

std::optional<LevelPack> parseLevelPack(std::string_view text, const LevelLimits& baseLimits, std::string* error) {
    const auto fail = [error](std::string message) -> std::optional<LevelPack> {
        if (error) *error = std::move(message);
        return std::nullopt;
    };
    LevelPack pack;
    std::vector<Draft> drafts;
    int lineNo = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++lineNo;
        if (const std::size_t c = line.find_first_of(";#"); c != std::string_view::npos && line.substr(0, c).find('=') == std::string_view::npos)
            line = line.substr(0, c); // a whole-line comment (a ';' inside a value is the spin separator)
        else if (const std::size_t h = line.find('#'); h != std::string_view::npos)
            line = line.substr(0, h);
        line = config::trim(line);
        if (line.empty()) continue;
        if (line == "[level]") {
            if (drafts.size() >= static_cast<std::size_t>(kMaxPackLevels)) return fail(std::format("line {}: more than {} levels", lineNo, kMaxPackLevels));
            drafts.push_back({});
            drafts.back().line = lineNo;
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) return fail(std::format("line {}: expected key = value", lineNo));
        const std::string key = config::toLowerAscii(config::trim(line.substr(0, eq)));
        std::string_view value = config::trim(line.substr(eq + 1));
        // A trailing "; comment" after the value (spin values use ';' themselves, so only after two spaces).
        if (const std::size_t c = value.find("  ;"); c != std::string_view::npos) value = config::trim(value.substr(0, c));
        if (drafts.empty()) {
            if (key == "name") {
                pack.name = std::string(config::trim(value.substr(0, std::min(value.size(), kMaxPackName))));
            } else if (key == "author" || key == "description") {
                const std::size_t cap = key == "author" ? kMaxPackAuthor : kMaxPackDescription;
                if (value.size() > cap) return fail(std::format("line {}: {} is longer than {} characters", lineNo, key, cap));
                if (!printable(value)) return fail(std::format("line {}: {} has a control character", lineNo, key));
                (key == "author" ? pack.author : pack.description) = std::string(value);
            } else {
                return fail(std::format("line {}: '{}' before the first [level]", lineNo, key));
            }
            continue;
        }
        Draft& d = drafts.back();
        if (key == "needles") {
            const auto n = config::parseInteger(value);
            if (!n || *n < 1 || *n > baseLimits.maxLaunch) return fail(std::format("line {}: needles must be 1..{}", lineNo, baseLimits.maxLaunch));
            d.needles = static_cast<int>(*n);
        } else if (key == "pins") {
            d.pins.clear();
            for (std::string_view p : split(value, ',')) {
                const auto deg = config::parseReal(p);
                if (!deg) return fail(std::format("line {}: '{}' is not an angle", lineNo, p));
                d.pins.push_back(collision::wrapAngle(*deg * kDegToRad));
            }
        } else if (key == "spin") {
            d.spin.clear();
            for (std::string_view seg : split(value, ';')) {
                const auto parts = split(seg, '/');
                if (parts.size() != 3) return fail(std::format("line {}: a spin segment is speed/ramp/hold, got '{}'", lineNo, seg));
                const auto speed = config::parseReal(parts[0]), ramp = config::parseReal(parts[1]), hold = config::parseReal(parts[2]);
                if (!speed || !ramp || !hold) return fail(std::format("line {}: '{}' is not three numbers", lineNo, seg));
                d.spin.push_back({*speed * kDegToRad, *ramp, *hold});
            }
        } else if (key == "start") {
            const auto v = config::parseReal(value);
            if (!v) return fail(std::format("line {}: start must be a speed in degrees per second", lineNo));
            d.start = *v * kDegToRad;
        } else if (key == "rings") {
            d.rings.clear();
            for (std::string_view r : split(value, ',')) {
                const auto parts = split(r, ' ');
                const auto deg = parts.size() == 2 ? config::parseReal(parts[0]) : std::nullopt;
                const auto kind = parts.size() == 2 ? parsePowerup(parts[1]) : std::nullopt;
                if (!deg || !kind) return fail(std::format("line {}: a ring is 'degrees kind', got '{}'", lineNo, r));
                d.rings.push_back({collision::wrapAngle(*deg * kDegToRad), *kind});
            }
        } else if (key == "boss") {
            const std::string v = config::toLowerAscii(value);
            if (v == "yes") d.boss = true;
            else if (v == "no") d.boss = false;
            else return fail(std::format("line {}: boss is yes or no", lineNo));
        } else {
            return fail(std::format("line {}: unknown key '{}'", lineNo, key));
        }
    }
    if (drafts.empty()) return fail("the pack has no [level]");
    if (pack.name.empty()) pack.name = "untitled";

    LevelLimits limits = baseLimits;
    limits.powerups.assign(kAllPowerups.begin(), kAllPowerups.end()); // a pack may use any ring
    limits.powerups.push_back(PowerupKind::Present);                     // (presents only show in a Christmas match)
    for (std::size_t i = 0; i < drafts.size(); ++i) {
        const Draft& d = drafts[i];
        if (!d.needles) return fail(std::format("level {} (line {}): needles is missing", i + 1, d.line));
        if (d.spin.empty()) return fail(std::format("level {} (line {}): spin is missing", i + 1, d.line));
        LevelDef def;
        def.round = static_cast<int>(i) + 1;
        def.launchCount = *d.needles;
        def.prepins = d.pins;
        def.rotation.initialSpeed = d.start ? *d.start : d.spin.front().targetSpeed;
        def.rotation.segments = d.spin;
        def.pickups = d.rings;
        def.boss = d.boss;
        if (auto problem = validateLevel(def, limits)) return fail(std::format("level {} (line {}): {}", i + 1, d.line, *problem));
        pack.levels.push_back(std::move(def));
    }
    return pack;
}

std::string serializeLevelPack(const LevelPack& pack) {
    std::string out = "; spindle level pack\n";
    out += std::format("name = {}\n", pack.name.empty() ? std::string("untitled") : pack.name);
    if (!pack.author.empty()) out += std::format("author = {}\n", pack.author);
    if (!pack.description.empty()) out += std::format("description = {}\n", pack.description);
    for (const LevelDef& l : pack.levels) {
        out += "\n[level]\n";
        out += std::format("needles = {}\n", l.launchCount);
        if (!l.prepins.empty()) {
            out += "pins = ";
            for (std::size_t i = 0; i < l.prepins.size(); ++i) out += (i ? ", " : "") + number(toDegrees(l.prepins[i]));
            out += "\n";
        }
        out += "spin = ";
        for (std::size_t i = 0; i < l.rotation.segments.size(); ++i) {
            const RotationSegment& s = l.rotation.segments[i];
            out += std::format("{}{}/{}/{}", i ? "; " : "", number(s.targetSpeed * kRadToDeg), number(s.rampTime), number(s.holdTime));
        }
        out += "\n";
        if (l.rotation.segments.empty() || std::fabs(l.rotation.initialSpeed - l.rotation.segments.front().targetSpeed) > 1e-9)
            out += std::format("start = {}\n", number(l.rotation.initialSpeed * kRadToDeg));
        if (!l.pickups.empty()) {
            out += "rings = ";
            for (std::size_t i = 0; i < l.pickups.size(); ++i)
                out += std::format("{}{} {}", i ? ", " : "", number(toDegrees(l.pickups[i].angle)), powerupName(l.pickups[i].kind));
            out += "\n";
        }
        if (l.boss) out += "boss = yes\n";
    }
    return out;
}

std::string packFileName(std::string_view name) {
    std::string out;
    for (char ch : name) {
        if (out.size() >= kMaxPackName) break;
        const char c = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? std::string("pack") : out;
}

std::optional<LevelPack> starterPack() {
    const auto text = assets::embeddedText("packs/starter.pack");
    if (!text) return std::nullopt;
    return parseLevelPack(*text, defaultLimits(), nullptr);
}

std::optional<LevelPack> adventPack() {
    const auto text = assets::embeddedText("packs/advent.pack");
    if (!text) return std::nullopt;
    return parseLevelPack(*text, defaultLimits(), nullptr);
}

std::optional<LevelPack> finalePack() {
    const auto text = assets::embeddedText("packs/finale.pack");
    if (!text) return std::nullopt;
    return parseLevelPack(*text, defaultLimits(), nullptr);
}

LevelDef PackLevelProvider::level(int round, std::uint32_t, const std::vector<PowerupKind>&) {
    if (pack_.levels.empty()) {
        LevelDef d;
        d.round = round;
        d.launchCount = 6;
        d.rotation.initialSpeed = 1.3;
        d.rotation.segments = {{1.3, 0.0, 30.0}};
        return d;
    }
    const std::size_t i = static_cast<std::size_t>(std::clamp(round, 1, size()) - 1);
    LevelDef d = pack_.levels[i];
    d.round = round;
    return d;
}

bool PackLevelProvider::bossLevelAt(int round) const {
    if (pack_.levels.empty()) return false;
    return pack_.levels[static_cast<std::size_t>(std::clamp(round, 1, size()) - 1)].boss;
}

} // namespace spindle::gameplay
