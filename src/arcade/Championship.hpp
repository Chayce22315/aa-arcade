#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Presets.hpp"
#include "config/IniDocument.hpp"
#include "config/Settings.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/Modes.hpp"

// The world championship (docs/RULES.md "World championship"): an offline knock-out tournament for 2..16
// entrants on one cabinet, humans by initials and CPUs. A round splits its field into ceil(n/4) balanced
// heats; each heat is one match and its winner goes through; the last heat is the final and its winner
// is the champion. Pure model: the arcade plays the heats and saves championship.ini.
namespace spindle::arcade {

inline constexpr int kMinEntrants = 2;
inline constexpr int kMaxEntrants = 16;
inline constexpr int kMaxHeatSize = gameplay::kMaxStations;
inline constexpr std::size_t kMaxEntrantName = 12;

struct Entrant {
    std::string name; // initials or a CPU's name
    bool human = false;
    config::Difficulty skill = config::Difficulty::Normal; // CPUs only
    // Over the championship so far.
    int needles = 0;
    int knockouts = 0;               // heats in which this entrant was knocked out
    std::int64_t bestHeatScore = 0;
    int heatsWon = 0;
    bool operator==(const Entrant&) const = default;
};

// One match. The entrant at position i plays at station i.
struct Heat {
    std::vector<int> entrants; // indices into Championship::entrants()
    int winner = -1;           // entrant index once played
    bool played() const { return winner >= 0; }
    std::optional<int> stationOf(int entrant) const;
    bool operator==(const Heat&) const = default;
};

struct ChampionshipRound {
    std::vector<Heat> heats;
    bool operator==(const ChampionshipRound&) const = default;
};

struct HeatStation {
    std::int64_t score = 0;
    int needles = 0;
    bool knockedOut = false;
};
// What the arcade reports when a heat's match ends.
struct HeatResult {
    std::array<HeatStation, gameplay::kMaxStations> stations{};
    int winnerStation = -1; // the match winner; -1 = the match had none
};

// The vote modes except teams (fixed pairs), gauntlet (a pack is one player's) and daily.
bool championshipModeAllowed(gameplay::ModeId mode);
// Balanced heat sizes for a field: ceil(n/4) heats, sizes differing by at most one, largest first.
std::vector<int> heatSizes(int entrants);
// Rounds a championship of n entrants takes (1 for 2..4, then 2 up to 16).
int championshipRounds(int entrants);
// Printable ASCII without the characters championship.ini uses (| ; # [ ] =), single spaces, at most
// kMaxEntrantName; empty when nothing is left.
std::string sanitizeEntrantName(std::string_view name);

class Championship {
public:
    // A new championship: the entrants are shuffled into heats by `seed` (the same seed gives the same
    // draw). With a preset its mode must be heatMode. False, leaving this championship as it was, when
    // there are not 2..16 entrants, a name is empty, or the mode is not allowed.
    bool start(std::vector<Entrant> entrants, gameplay::ModeId heatMode, std::optional<MatchPreset> preset, std::uint32_t seed);
    void clear() { *this = Championship{}; }

    bool started() const { return !rounds_.empty(); }
    bool finished() const { return champion_.has_value(); }
    bool active() const { return started() && !finished(); }

    const std::vector<Entrant>& entrants() const { return entrants_; }
    gameplay::ModeId heatMode() const { return mode_; }
    const std::optional<MatchPreset>& preset() const { return preset_; }
    std::uint32_t seed() const { return seed_; }
    // The bracket so far: every round drawn, its heats and their winners.
    const std::vector<ChampionshipRound>& rounds() const { return rounds_; }
    int totalRounds() const { return championshipRounds(static_cast<int>(entrants_.size())); }

    int roundIndex() const { return round_; } // 0-based
    int heatIndex() const { return heat_; }   // 0-based, within the round
    const Heat* currentHeat() const;          // nullptr when not started or finished
    bool finalHeat() const { return active() && rounds_[static_cast<std::size_t>(round_)].heats.size() == 1; }
    // "round 1  heat 2 of 4", "final" (the current heat); "" when there is none.
    std::string heatLabel() const;
    // "round 1" .. or "final" for a round of the bracket.
    std::string roundLabel(int round) const;
    // The level seed of the current heat: different for every heat, the same for the same championship.
    std::uint32_t heatSeed() const;

    // The current heat's match ended: its winner goes through (the match winner; with none, the best
    // score, then the lower station) and every entrant in it adds to their stats. False when there is
    // no heat to record.
    bool recordHeat(const HeatResult& result);
    std::optional<int> champion() const { return champion_; }

    std::string serialize() const;
    // A championship saved by serialize(); nullopt (with *error) for a file that does not add up.
    static std::optional<Championship> parse(const config::IniDocument& doc, std::string* error = nullptr);
    bool operator==(const Championship&) const = default;

private:
    void drawRound(std::vector<int> field);
    void advance(int winner);

    std::vector<Entrant> entrants_;
    gameplay::ModeId mode_ = gameplay::ModeId::Battle;
    std::optional<MatchPreset> preset_;
    std::uint32_t seed_ = 0;
    std::vector<ChampionshipRound> rounds_;
    int round_ = 0;
    int heat_ = 0;
    std::optional<int> champion_;
};

} // namespace spindle::arcade
