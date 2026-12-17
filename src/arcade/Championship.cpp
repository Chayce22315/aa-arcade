#include "arcade/Championship.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "config/Numbers.hpp"
#include "scripting/LuaSandbox.hpp"

namespace spindle::arcade {
namespace {

constexpr std::uint64_t kDrawStream = 0x5D1E6C4A3B2F1E0DULL; // the draw's own Pcg32 stream
constexpr int kMaxStat = 100'000'000;

std::uint32_t mix(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

std::string removeSpaces(std::string_view s) {
    std::string out;
    for (char c : s)
        if (c != ' ' && c != '\t') out += c;
    return out;
}

// "1 4 2 > 4 | 3 5 6 > -": each heat's entrants (1-based, by station) and its winner.
std::string bracketLine(const ChampionshipRound& round) {
    std::string out;
    for (std::size_t h = 0; h < round.heats.size(); ++h) {
        const Heat& heat = round.heats[h];
        if (h) out += " | ";
        for (std::size_t i = 0; i < heat.entrants.size(); ++i) out += std::format("{}{}", i ? " " : "", heat.entrants[i] + 1);
        out += heat.played() ? std::format(" > {}", heat.winner + 1) : std::string(" > -");
    }
    return out;
}

std::optional<long long> integerIn(const config::IniDocument& doc, std::string_view section, std::string_view key, long long lo, long long hi) {
    const auto v = doc.get(section, key);
    if (!v) return std::nullopt;
    const auto n = config::parseInteger(*v);
    if (!n || *n < lo || *n > hi) return std::nullopt;
    return n;
}

} // namespace

std::optional<int> Heat::stationOf(int entrant) const {
    for (std::size_t i = 0; i < entrants.size(); ++i)
        if (entrants[i] == entrant) return static_cast<int>(i);
    return std::nullopt;
}

bool championshipModeAllowed(gameplay::ModeId mode) {
    return gameplay::isVoteMode(mode) && mode != gameplay::ModeId::Teams && mode != gameplay::ModeId::Gauntlet && mode != gameplay::ModeId::Daily;
}

std::vector<int> heatSizes(int entrants) {
    std::vector<int> out;
    if (entrants < 1) return out;
    const int heats = (entrants + kMaxHeatSize - 1) / kMaxHeatSize;
    const int base = entrants / heats, extra = entrants % heats;
    for (int h = 0; h < heats; ++h) out.push_back(base + (h < extra ? 1 : 0));
    return out;
}

int championshipRounds(int entrants) {
    if (entrants < kMinEntrants) return 0;
    int rounds = 1;
    for (int n = entrants; n > kMaxHeatSize; n = (n + kMaxHeatSize - 1) / kMaxHeatSize) ++rounds;
    return rounds;
}

std::string sanitizeEntrantName(std::string_view name) {
    std::string out;
    for (char c : name) {
        if (out.size() >= kMaxEntrantName) break;
        const bool printable = c > 0x20 && c <= 0x7E;
        const bool reserved = c == '|' || c == ';' || c == '#' || c == '[' || c == ']' || c == '=';
        if (!printable || reserved) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            continue;
        }
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool Championship::start(std::vector<Entrant> entrants, gameplay::ModeId heatMode, std::optional<MatchPreset> preset, std::uint32_t seed) {
    const int n = static_cast<int>(entrants.size());
    if (n < kMinEntrants || n > kMaxEntrants || !championshipModeAllowed(heatMode)) return false;
    if (preset && preset->mode != heatMode) return false;
    for (Entrant& e : entrants) {
        e.name = sanitizeEntrantName(e.name);
        if (e.name.empty()) return false;
        e.needles = 0;
        e.knockouts = 0;
        e.bestHeatScore = 0;
        e.heatsWon = 0;
    }
    Championship c;
    c.entrants_ = std::move(entrants);
    c.mode_ = heatMode;
    if (preset) c.preset_ = normalizedPreset(std::move(*preset));
    c.seed_ = seed;
    std::vector<int> order(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) order[static_cast<std::size_t>(i)] = i;
    scripting::Pcg32 rng(seed, kDrawStream);
    for (int i = n - 1; i > 0; --i) std::swap(order[static_cast<std::size_t>(i)], order[static_cast<std::size_t>(rng.range(0, i))]);
    c.drawRound(std::move(order));
    *this = std::move(c);
    return true;
}

void Championship::drawRound(std::vector<int> field) {
    ChampionshipRound r;
    std::size_t next = 0;
    for (int size : heatSizes(static_cast<int>(field.size()))) {
        Heat h;
        for (int k = 0; k < size; ++k) h.entrants.push_back(field[next++]);
        r.heats.push_back(std::move(h));
    }
    rounds_.push_back(std::move(r));
}

void Championship::advance(int winner) {
    auto& round = rounds_[static_cast<std::size_t>(round_)];
    round.heats[static_cast<std::size_t>(heat_)].winner = winner;
    ++heat_;
    if (heat_ < static_cast<int>(round.heats.size())) return;
    if (round.heats.size() == 1) {
        champion_ = winner;
        return;
    }
    std::vector<int> winners;
    for (const Heat& h : round.heats) winners.push_back(h.winner);
    ++round_;
    heat_ = 0;
    drawRound(std::move(winners));
}

const Heat* Championship::currentHeat() const {
    if (!active()) return nullptr;
    return &rounds_[static_cast<std::size_t>(round_)].heats[static_cast<std::size_t>(heat_)];
}

std::string Championship::roundLabel(int round) const {
    if (round < 0) return "";
    return round == totalRounds() - 1 ? std::string("final") : std::format("round {}", round + 1);
}

std::string Championship::heatLabel() const {
    if (!active()) return "";
    if (finalHeat()) return "final";
    return std::format("{}  heat {} of {}", roundLabel(round_), heat_ + 1, rounds_[static_cast<std::size_t>(round_)].heats.size());
}

std::uint32_t Championship::heatSeed() const {
    std::uint32_t h = mix(seed_ ^ 0x9E3779B9U);
    h = mix(h ^ (static_cast<std::uint32_t>(round_ + 1) * 0x85EBCA6BU));
    h = mix(h ^ (static_cast<std::uint32_t>(heat_ + 1) * 0xC2B2AE35U));
    return h | 1U; // never 0: a match seed of 0 means "pick one"
}

bool Championship::recordHeat(const HeatResult& result) {
    const Heat* heat = currentHeat();
    if (!heat) return false;
    const int size = static_cast<int>(heat->entrants.size());
    int winner = result.winnerStation;
    if (winner < 0 || winner >= size) {
        winner = 0;
        for (int s = 1; s < size; ++s)
            if (result.stations[static_cast<std::size_t>(s)].score > result.stations[static_cast<std::size_t>(winner)].score) winner = s;
    }
    for (int s = 0; s < size; ++s) {
        const HeatStation& st = result.stations[static_cast<std::size_t>(s)];
        Entrant& e = entrants_[static_cast<std::size_t>(heat->entrants[static_cast<std::size_t>(s)])];
        e.needles = std::min(kMaxStat, e.needles + std::max(0, st.needles));
        if (st.knockedOut) ++e.knockouts;
        e.bestHeatScore = std::max(e.bestHeatScore, st.score);
        if (s == winner) ++e.heatsWon;
    }
    advance(heat->entrants[static_cast<std::size_t>(winner)]);
    return true;
}

std::string Championship::serialize() const {
    std::string out = "; spindle world championship in progress (written by the game; deleted when it ends)\n[Championship]\n";
    out += std::format("mode = {}\nseed = {}\nentrants = {}\nwinners = ", gameplay::modeKey(mode_), seed_, entrants_.size());
    // Every heat won so far, in the order they were played: with the seed this rebuilds the bracket.
    bool first = true;
    for (const ChampionshipRound& r : rounds_)
        for (const Heat& h : r.heats)
            if (h.played()) {
                out += std::format("{}{}", first ? "" : ", ", h.winner + 1);
                first = false;
            }
    out += "\n";
    for (std::size_t i = 0; i < entrants_.size(); ++i) {
        const Entrant& e = entrants_[i];
        out += std::format("\n[Entrant {}]\nname = {}\nhuman = {}\nskill = {}\nneedles = {}\nknockouts = {}\nbest_heat_score = {}\nheats_won = {}\n", i + 1,
                           e.name, e.human ? 1 : 0, config::difficultyName(e.skill), e.needles, e.knockouts, e.bestHeatScore, e.heatsWon);
    }
    if (preset_) out += std::format("\n[Preset]\n{}", presetIniBody(*preset_));
    out += "\n[Bracket]\n; each heat's entrants by station, then its winner (- = not played yet)\n";
    for (std::size_t r = 0; r < rounds_.size(); ++r) out += std::format("round_{} = {}\n", r + 1, bracketLine(rounds_[r]));
    return out;
}

std::optional<Championship> Championship::parse(const config::IniDocument& doc, std::string* error) {
    const auto fail = [error](std::string why) -> std::optional<Championship> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    const auto modeText = doc.get("Championship", "mode");
    const auto mode = modeText ? gameplay::modeFromKey(config::toLowerAscii(config::trim(*modeText))) : std::nullopt;
    if (!mode || !championshipModeAllowed(*mode)) return fail("no championship mode");
    const auto seed = integerIn(doc, "Championship", "seed", 0, 0xFFFFFFFFLL);
    if (!seed) return fail("bad seed");
    const auto count = integerIn(doc, "Championship", "entrants", kMinEntrants, kMaxEntrants);
    if (!count) return fail("bad entrant count");

    std::vector<Entrant> entrants, stats;
    for (long long i = 1; i <= *count; ++i) {
        const std::string section = std::format("Entrant {}", i);
        Entrant e;
        const auto name = doc.get(section, "name");
        if (!name || sanitizeEntrantName(*name) != *name || name->empty()) return fail(std::format("entrant {}: bad name", i));
        e.name = *name;
        const auto human = integerIn(doc, section, "human", 0, 1);
        if (!human) return fail(std::format("entrant {}: bad human flag", i));
        e.human = *human == 1;
        const auto skillText = doc.get(section, "skill");
        const auto skill = skillText ? config::parseDifficulty(*skillText) : std::nullopt;
        if (!skill) return fail(std::format("entrant {}: bad skill", i));
        e.skill = *skill;
        entrants.push_back(e);
        const auto needles = integerIn(doc, section, "needles", 0, kMaxStat);
        const auto knockouts = integerIn(doc, section, "knockouts", 0, kMaxEntrants);
        const auto best = integerIn(doc, section, "best_heat_score", 0, gameplay::scoring::kMaxScore);
        const auto won = integerIn(doc, section, "heats_won", 0, kMaxEntrants);
        if (!needles || !knockouts || !best || !won) return fail(std::format("entrant {}: bad stats", i));
        e.needles = static_cast<int>(*needles);
        e.knockouts = static_cast<int>(*knockouts);
        e.bestHeatScore = *best;
        e.heatsWon = static_cast<int>(*won);
        stats.push_back(e);
    }
    std::optional<MatchPreset> preset;
    if (doc.has("Preset", "mode")) {
        preset = presetFromIni(doc, "Preset");
        if (!preset) return fail("bad preset");
    }

    Championship c;
    if (!c.start(std::move(entrants), *mode, preset, static_cast<std::uint32_t>(*seed))) return fail("the championship does not start");
    if (const auto winners = doc.get("Championship", "winners")) {
        std::string_view rest = *winners;
        while (!config::trim(rest).empty()) {
            const std::size_t comma = rest.find(',');
            const auto w = config::parseInteger(config::trim(rest.substr(0, comma)));
            const Heat* heat = c.currentHeat();
            if (!w || !heat || !heat->stationOf(static_cast<int>(*w - 1))) return fail("the winners do not fit the bracket");
            c.advance(static_cast<int>(*w - 1));
            if (comma == std::string_view::npos) break;
            rest.remove_prefix(comma + 1);
        }
    }
    for (std::size_t r = 0; r < c.rounds_.size(); ++r) {
        const auto line = doc.get("Bracket", std::format("round_{}", r + 1));
        if (!line || removeSpaces(*line) != removeSpaces(bracketLine(c.rounds_[r]))) return fail(std::format("bracket round {} does not match", r + 1));
    }
    if (doc.has("Bracket", std::format("round_{}", c.rounds_.size() + 1))) return fail("the bracket has rounds nobody played");
    for (std::size_t i = 0; i < stats.size(); ++i) {
        int won = 0;
        for (const ChampionshipRound& r : c.rounds_)
            for (const Heat& h : r.heats)
                if (h.winner == static_cast<int>(i)) ++won;
        if (won != stats[i].heatsWon) return fail(std::format("entrant {}: heats won does not match the bracket", i + 1));
        c.entrants_[i] = stats[i];
    }
    return c;
}

} // namespace spindle::arcade
