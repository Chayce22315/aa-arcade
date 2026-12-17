#include "arcade/DeterminismGate.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <memory>

#include "assets/EmbeddedAssets.hpp"
#include "config/IniDocument.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/LevelScript.hpp"
#include "gameplay/StateHash.hpp"

namespace spindle::arcade {
namespace {

constexpr std::array<std::string_view, 8> kCases = {"battle", "teams", "chaos", "bounty", "boss", "gauntlet", "infinite", "bossrush"};
constexpr std::string_view kGoldenPath = "determinism/golden.txt";
// A runaway replay (a damaged end tick) stops here instead of running for hours.
constexpr std::uint64_t kMaxGateTicks = 30ull * 60ull * 240ull;

template <class T>
bool number(std::string_view text, T& out, int base = 10) {
    auto [p, ec] = std::from_chars(text.data(), text.data() + text.size(), out, base);
    return ec == std::errc{} && p == text.data() + text.size() && !text.empty();
}

} // namespace

std::span<const std::string_view> gateCaseNames() { return kCases; }

GateRun runGateCase(std::string_view name, const Replay& replay) {
    std::unique_ptr<gameplay::LevelProvider> levels;
    if (replay.config.mode.levelPack) {
        auto starter = gameplay::starterPack();
        levels = std::make_unique<gameplay::PackLevelProvider>(starter ? std::move(*starter) : gameplay::LevelPack{});
    } else {
        levels = std::make_unique<gameplay::LevelScript>();
    }
    GateRun run;
    run.name = std::string(name);
    gameplay::Match m(replay.config, replay.participants, *levels);
    ReplayPlayer player(replay);
    while (!m.over() && !player.done(m.tickCount()) && m.tickCount() < kMaxGateTicks) {
        m.tick(player.presses(m.tickCount()));
        if (m.tickCount() % kGateInterval == 0) run.checkpoints.push_back({m.tickCount(), gameplay::stateHash(m)});
    }
    if (run.checkpoints.empty() || run.checkpoints.back().tick != m.tickCount())
        run.checkpoints.push_back({m.tickCount(), gameplay::stateHash(m)});
    return run;
}

std::string formatGolden(std::span<const GateRun> runs) {
    std::string out = "; spindle determinism gate: the state fingerprint of each recorded match every 240 ticks (docs/DECISIONS.md).\n"
                      "; Regenerate after an intended gameplay change: spindle_tests --write-golden data/determinism/golden.txt\n";
    for (const GateRun& r : runs)
        for (const GateCheckpoint& c : r.checkpoints) out += std::format("{} {} {:016x}\n", r.name, c.tick, c.hash);
    return out;
}

std::optional<std::vector<GateRun>> parseGolden(std::string_view text, std::string* error) {
    std::vector<GateRun> runs;
    std::size_t pos = 0;
    int lineNo = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = config::trim(text.substr(pos, end - pos));
        pos = end + 1;
        ++lineNo;
        if (line.empty() || line.front() == ';') continue;
        const std::size_t a = line.find(' ');
        const std::size_t b = a == std::string_view::npos ? a : line.find(' ', a + 1);
        GateCheckpoint c;
        if (b == std::string_view::npos || !number(line.substr(a + 1, b - a - 1), c.tick) || !number(line.substr(b + 1), c.hash, 16)) {
            if (error) *error = std::format("golden line {}: expected 'name tick hash'", lineNo);
            return std::nullopt;
        }
        const std::string_view name = line.substr(0, a);
        if (runs.empty() || runs.back().name != name) runs.push_back({std::string(name), {}});
        runs.back().checkpoints.push_back(c);
    }
    return runs;
}

std::optional<std::vector<GateRun>> runEmbeddedGateCases(std::string* error) {
    std::vector<GateRun> runs;
    for (std::string_view name : kCases) {
        const std::string path = std::format("determinism/{}.replay", name);
        const auto text = assets::embeddedText(path);
        if (!text) {
            if (error) *error = std::format("{} is not embedded", path);
            return std::nullopt;
        }
        std::string why;
        const auto replay = Replay::parse(*text, &why);
        if (!replay) {
            if (error) *error = std::format("{}: {}", path, why);
            return std::nullopt;
        }
        runs.push_back(runGateCase(name, *replay));
    }
    return runs;
}

GateResult runDeterminismGate() {
    GateResult result;
    std::string why;
    const auto golden = assets::embeddedText(kGoldenPath);
    if (!golden) {
        result.problems.push_back(std::format("{} is not embedded", kGoldenPath));
        return result;
    }
    const auto expected = parseGolden(*golden, &why);
    if (!expected) {
        result.problems.push_back(why);
        return result;
    }
    const auto actual = runEmbeddedGateCases(&why);
    if (!actual) {
        result.problems.push_back(why);
        return result;
    }
    for (const GateRun& run : *actual) {
        ++result.cases;
        result.checkpoints += static_cast<int>(run.checkpoints.size());
        const GateRun* want = nullptr;
        for (const GateRun& e : *expected)
            if (e.name == run.name) want = &e;
        if (!want) {
            result.problems.push_back(std::format("{}: no golden fingerprints", run.name));
            continue;
        }
        const std::size_t n = std::min(want->checkpoints.size(), run.checkpoints.size());
        bool reported = false;
        for (std::size_t i = 0; i < n && !reported; ++i) {
            const GateCheckpoint& w = want->checkpoints[i];
            const GateCheckpoint& g = run.checkpoints[i];
            if (w != g) {
                result.problems.push_back(std::format("{}: first difference at tick {} (golden tick {} {:016x}, this build {:016x})", run.name, g.tick,
                                                      w.tick, w.hash, g.hash));
                reported = true;
            }
        }
        if (!reported && want->checkpoints.size() != run.checkpoints.size())
            result.problems.push_back(std::format("{}: {} fingerprints, golden has {}", run.name, run.checkpoints.size(), want->checkpoints.size()));
    }
    for (const GateRun& e : *expected) {
        bool found = false;
        for (const GateRun& run : *actual) found = found || run.name == e.name;
        if (!found) result.problems.push_back(std::format("golden case {} has no recorded match", e.name));
    }
    result.ok = result.problems.empty() && result.cases == static_cast<int>(kCases.size());
    return result;
}

} // namespace spindle::arcade
