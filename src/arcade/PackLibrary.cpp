#include "arcade/PackLibrary.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <tuple>

#include "config/IniDocument.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::arcade {
namespace {

// levelDifficulty's measures, each scaled to 0..1 at these points (uncalibrated).
constexpr double kCrowdedCircle = 0.8;  // the share of the circle the needles fill by the end
constexpr double kHardSpinSpeed = 6.0;  // rad/s, about 340 degrees a second
constexpr double kHardTurnArounds = 4.0; // changes of direction (or stops) in one loop of the spin
constexpr double kHardNeedleCount = 20.0;
constexpr double kCrowdWeight = 0.35, kSpeedWeight = 0.35, kTurnWeight = 0.15, kNeedleWeight = 0.15;
constexpr double kBossBonus = 1.0;          // a boss level, on top
constexpr double kPackAverageWeight = 0.6;  // packDifficulty: the rest is the hardest level
constexpr int kMaxNameSuffix = 999;

int signOf(double v) { return v > 0.0 ? 1 : v < 0.0 ? -1 : 0; }

std::string lower(std::string_view s) { return config::toLowerAscii(s); }

} // namespace

std::string_view packOriginName(PackOrigin o) {
    switch (o) {
    case PackOrigin::BuiltIn: return "built in";
    case PackOrigin::Mine: return "mine";
    case PackOrigin::Imported: return "imported";
    }
    return "";
}

std::string_view packSortName(PackSort s) {
    switch (s) {
    case PackSort::Name: return "name";
    case PackSort::Levels: return "levels";
    case PackSort::Difficulty: return "difficulty";
    case PackSort::Date: return "newest";
    }
    return "";
}

std::string_view packFilterName(PackFilter f) {
    switch (f) {
    case PackFilter::All: return "every pack";
    case PackFilter::BuiltIn: return "built in";
    case PackFilter::Mine: return "mine";
    case PackFilter::Broken: return "broken";
    }
    return "";
}

bool builtInPackFile(std::string_view file) { return std::find(kBuiltInPackFiles.begin(), kBuiltInPackFiles.end(), file) != kBuiltInPackFiles.end(); }

double levelDifficulty(const gameplay::LevelDef& level) {
    static const double minSeparation = gameplay::defaultLimits().minSeparation;
    const double needles = static_cast<double>(level.prepins.size()) + static_cast<double>(std::max(level.launchCount, 0));
    const double crowd = std::clamp(needles * minSeparation / gameplay::geom::kTwoPi / kCrowdedCircle, 0.0, 1.0);
    double fastest = std::abs(level.rotation.initialSpeed);
    for (const auto& s : level.rotation.segments) fastest = std::max(fastest, std::abs(s.targetSpeed));
    const double speed = std::clamp(fastest / kHardSpinSpeed, 0.0, 1.0);
    // Turn-arounds and stops in one loop: each segment whose direction differs from the one before it.
    int turns = 0;
    const auto& seg = level.rotation.segments;
    if (seg.size() > 1)
        for (std::size_t i = 0; i < seg.size(); ++i)
            if (signOf(seg[i].targetSpeed) != signOf(seg[(i + seg.size() - 1) % seg.size()].targetSpeed)) ++turns;
    const double turning = std::clamp(static_cast<double>(turns) / kHardTurnArounds, 0.0, 1.0);
    const double count = std::clamp(static_cast<double>(std::max(level.launchCount, 0)) / kHardNeedleCount, 0.0, 1.0);
    double d = kMaxDifficulty * (kCrowdWeight * crowd + kSpeedWeight * speed + kTurnWeight * turning + kNeedleWeight * count);
    if (level.boss) d += kBossBonus;
    return std::clamp(d, 0.0, kMaxDifficulty);
}

double packDifficulty(const gameplay::LevelPack& pack) {
    if (pack.levels.empty()) return 0.0;
    double sum = 0.0, hardest = 0.0;
    for (const auto& l : pack.levels) {
        const double d = levelDifficulty(l);
        sum += d;
        hardest = std::max(hardest, d);
    }
    const double average = sum / static_cast<double>(pack.levels.size());
    return std::clamp(kPackAverageWeight * average + (1.0 - kPackAverageWeight) * hardest, 0.0, kMaxDifficulty);
}

std::string_view difficultyName(double difficulty) {
    if (difficulty < 2.5) return "gentle";
    if (difficulty < 4.5) return "steady";
    if (difficulty < 6.5) return "tough";
    if (difficulty < 8.5) return "fierce";
    return "brutal";
}

std::string PackEntry::title() const { return pack ? pack->name : file; }

int PackEntry::levels() const { return pack ? static_cast<int>(pack->levels.size()) : 0; }

PackEntry packEntryFromText(std::string file, PackOrigin origin, std::string_view text, std::int64_t modified, const gameplay::LevelLimits& limits) {
    PackEntry e;
    e.file = std::move(file);
    e.origin = origin;
    e.modified = modified;
    std::string err;
    e.pack = gameplay::parseLevelPack(text, limits, &err);
    if (e.pack) e.difficulty = packDifficulty(*e.pack);
    else e.error = err.empty() ? std::string("not a level pack") : std::move(err);
    return e;
}

PackEntry builtInPackEntry(std::string file, std::optional<gameplay::LevelPack> pack) {
    PackEntry e;
    e.file = std::move(file);
    e.origin = PackOrigin::BuiltIn;
    e.pack = std::move(pack);
    if (e.pack) e.difficulty = packDifficulty(*e.pack);
    else e.error = "the built-in pack is missing from this build";
    return e;
}

std::vector<std::size_t> browseOrder(const std::vector<PackEntry>& entries, PackSort sort, PackFilter filter) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const PackEntry& e = entries[i];
        const bool shown = filter == PackFilter::All || (filter == PackFilter::BuiltIn && e.builtIn()) ||
                           (filter == PackFilter::Mine && !e.builtIn()) || (filter == PackFilter::Broken && e.broken());
        if (shown) out.push_back(i);
    }
    const auto byName = [&entries](std::size_t a, std::size_t b) {
        return std::tuple(lower(entries[a].title()), entries[a].file) < std::tuple(lower(entries[b].title()), entries[b].file);
    };
    std::stable_sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) {
        const PackEntry& x = entries[a];
        const PackEntry& y = entries[b];
        if (sort != PackSort::Name && x.broken() != y.broken()) return y.broken();
        switch (sort) {
        case PackSort::Name: break;
        case PackSort::Levels:
            if (x.levels() != y.levels()) return x.levels() > y.levels();
            break;
        case PackSort::Difficulty:
            if (x.difficulty != y.difficulty) return x.difficulty < y.difficulty;
            break;
        case PackSort::Date:
            if (x.modified != y.modified) return x.modified > y.modified;
            break;
        }
        return byName(a, b);
    });
    return out;
}

std::string freePackName(std::string_view name, const std::vector<std::string>& takenFiles) {
    std::string base(config::trim(name));
    if (base.empty()) base = "shared pack";
    if (base.size() > gameplay::kMaxPackName) base.resize(gameplay::kMaxPackName);
    while (!base.empty() && base.back() == ' ') base.pop_back();
    const auto free = [&takenFiles](const std::string& candidate) {
        const std::string file = gameplay::packFileName(candidate);
        return !builtInPackFile(file) && std::find(takenFiles.begin(), takenFiles.end(), file) == takenFiles.end();
    };
    if (free(base)) return base;
    for (int n = 2; n <= kMaxNameSuffix; ++n) {
        const std::string suffix = std::format(" {}", n);
        std::string stem = base.substr(0, std::min(base.size(), gameplay::kMaxPackName - suffix.size()));
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        const std::string candidate = stem + suffix;
        if (free(candidate)) return candidate;
    }
    return base; // a thousand packs of one name: the caller's save refuses the clash
}

std::vector<std::string> parseImportedList(std::string_view text) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = config::trim(text.substr(pos, end - pos));
        if (!line.empty() && line.front() != ';' && gameplay::packFileName(line) == line && !builtInPackFile(line) &&
            std::find(out.begin(), out.end(), line) == out.end())
            out.emplace_back(line);
        if (end == text.size()) break;
        pos = end + 1;
    }
    return out;
}

std::string serializeImportedList(const std::vector<std::string>& files) {
    std::string out = "; packs that came from a share code or a backup (the pack browser marks them imported)\n";
    for (const std::string& f : files) out += f + "\n";
    return out;
}

} // namespace spindle::arcade
