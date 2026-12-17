#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Events.hpp"
#include "config/IniDocument.hpp"
#include "gameplay/Modes.hpp"
#include "gameplay/Powerups.hpp"
#include "render/Theme.hpp"

// The cabinet's lifetime stats, achievements, their medal tiers and what they unlock: looks, colour
// themes and needle skins (docs/RULES.md "Achievements").
// Cabinet-wide: spindle has no player accounts, so whoever earns one earns it for the machine. Humans
// only, never in the attract demo. Persisted to progress.ini.
namespace spindle::arcade {

enum class Achievement {
    FirstPin,        // place a needle
    Round10,         // reach round 10 in a match
    Round25,         // reach round 25 in a match
    CloseShaves,     // 5 close calls in one match
    HotHands,        // catch fire 3 times in one match
    Crowned,         // take the crown
    Royalty,         // take the crown 5 times in one match
    RingCollector,   // take 5 rings in one match
    TenThousand,     // score 10,000 in a match
    SixFigures,      // score 100,000 in a match
    OnTheBoard,      // shoot your initials into a high score table
    Flawless,        // win a match against someone without losing a try
    Tourist,         // finish a match in every game mode
    ThousandNeedles, // 1,000 needles placed on this cabinet
    // 1.2.1. Only purple patch is evaluated here; the others are earned through earn() by the
    // features they belong to (online play, the Christmas event).
    LongDistance, // finish an online match
    PurplePatch,  // reach the SPINDLE rank 10 times on this cabinet
    SnowedIn,     // play a match during the Christmas event
    Unwrapped,    // open 10 presents
    DoorOpener,   // clear 5 advent calendar doors
    AllWrappedUp, // clear all 25 advent calendar doors
    // 1.3, earned through earn() or addCreditsWatched() by the credits roll.
    Goodbye, // watch the credits to the end
    Count
};
inline constexpr std::size_t kAchievementCount = static_cast<std::size_t>(Achievement::Count);
// The first ones have Game Center ids in App Store Connect; the ones after them are never reported.
inline constexpr std::size_t kGameCenterAchievementCount = 20;

// Medal tiers (1.3): bronze is the achievement itself; silver, gold and platinum are harder versions of
// the same condition (tierRule). A tier never goes down.
enum class Tier : std::uint8_t { None, Bronze, Silver, Gold, Platinum };
inline constexpr std::size_t kTierCount = 5;
std::string_view tierName(Tier t); // "" for None, then "bronze" ... "platinum" (progress.ini, the UI)
std::optional<Tier> tierFromName(std::string_view name);
struct TierUp {
    Achievement achievement = Achievement::FirstPin;
    Tier tier = Tier::None;
    bool operator==(const TierUp&) const = default;
};
// What an achievement's silver, gold and platinum ask for: a measure that must reach each step.
enum class TierMeasure {
    MatchNeedles, MatchRound, MatchCloseCalls, MatchIgnitions, MatchCrowns, MatchRings, MatchScore, // one match
    LifetimeCrowns, HighScoreEntries, FlawlessWins, EveryModeFinished, LifetimeNeedles, OnlineMatches, // the cabinet's life
    LifetimeSpindles, ChristmasMatches, PresentsOpened, DoorsCleared, DoorScoreSum, CreditsWatched
};
struct TierRule {
    TierMeasure measure = TierMeasure::MatchNeedles;
    std::array<std::int64_t, 3> steps{}; // silver, gold, platinum (uncalibrated)
    std::string_view goal;               // "{}" is the step: "place {} needles in one game"
};
TierRule tierRule(Achievement a);
// "place 50 needles in one game"; "" for None and Bronze (the achievement's own blurb says that).
std::string tierGoal(Achievement a, Tier t);

enum class Look {
    BlueFlames, // fire burns blue
    RoyalCrown, // the crown gets a velvet band and jewels
    Trails,     // needles in flight leave a comet trail
    BossSlayer, // embers drift up around the circle (a boss rush cleared)
    Count
};
inline constexpr std::size_t kLookCount = static_cast<std::size_t>(Look::Count);

// Something an achievement unlocks: a look, a colour theme or a needle skin.
enum class UnlockKind { None, Look, Theme, Skin };
struct Unlock {
    UnlockKind kind = UnlockKind::None;
    int index = 0; // the Look, render::ThemeId or render::NeedleSkin
    bool operator==(const Unlock&) const = default;
};
constexpr Unlock unlockLook(Look l) { return {UnlockKind::Look, static_cast<int>(l)}; }
constexpr Unlock unlockTheme(render::ThemeId t) { return {UnlockKind::Theme, static_cast<int>(t)}; }
constexpr Unlock unlockSkin(render::NeedleSkin s) { return {UnlockKind::Skin, static_cast<int>(s)}; }
// "blue flames", "spindle theme", "gold needles".
std::string unlockName(Unlock u);

struct AchievementInfo {
    std::string_view key;   // progress.ini name
    std::string_view name;  // shown in the pop-up and lists
    std::string_view blurb; // how to earn it
    std::array<Unlock, 2> unlocks{}; // up to two (snowed in: the festive theme and candy cane needles)
    bool grants(Unlock u) const { return u.kind != UnlockKind::None && (unlocks[0] == u || unlocks[1] == u); }
    bool grantsAnything() const { return unlocks[0].kind != UnlockKind::None; }
};
AchievementInfo achievementInfo(Achievement a);
// What an achievement unlocks, for the pop-up and lists ("" when nothing).
std::string unlockText(const AchievementInfo& info);
std::string_view lookKey(Look l);
std::string_view lookName(Look l);
// Seasonal choices: open to everyone while the Christmas event runs, kept for good through snowed in.
constexpr bool christmasTheme(render::ThemeId t) { return t == render::ThemeId::Festive; }
constexpr bool christmasSkin(render::NeedleSkin s) { return s == render::NeedleSkin::CandyCane; }

// Rings counted per kind: every gameplay::PowerupKind, the Christmas present included.
inline constexpr std::size_t kRingKindCount = static_cast<std::size_t>(gameplay::PowerupKind::Present) + 1;

// One human station's match so far (what the conditions read).
struct StationProgress {
    gameplay::ModeId mode = gameplay::ModeId::Battle;
    int round = 0; // the round being played (or the round they were knocked out in)
    int needles = 0;
    int closeCalls = 0;
    int ignitions = 0;
    int crowns = 0;
    int rings = 0;
    int spindles = 0; // times this station reached the SPINDLE rank
    std::int64_t score = 0;
    // 1.3 statistics.
    int needlesFired = 0; // launched (0 where the arcade does not count them)
    std::array<int, kRingKindCount> ringsByKind{}; // by gameplay::PowerupKind, present included
    double seconds = 0.0; // match time so far (or until this station was knocked out)
    bool knockedOut = false;
    int bestCombo = 0;
    int bestRank = 0;  // gameplay::style::Rank as a number (D = 0 ... SPINDLE = 7)
    std::string date{}; // the match's local date, YYYY-MM-DD (empty when unknown)
    bool finished = false; // the match is over
    bool won = false;      // ...and this station won it outright
    bool flawless = false; // ...without losing a try, against at least one other player
};

struct LifetimeStats {
    std::uint64_t matches = 0;  // matches with at least one human
    std::uint64_t needles = 0;  // placed by humans
    std::uint64_t roundsCleared = 0;
    std::uint64_t closeCalls = 0;
    std::uint64_t fires = 0;
    std::uint64_t crowns = 0;
    std::uint64_t rings = 0;
    std::uint64_t highScores = 0; // initials shot into a table
    std::uint64_t spindles = 0;   // SPINDLE ranks reached by humans
    std::int64_t bestScore = 0;
    int bestRound = 0;
    std::uint32_t modesFinished = 0; // bit per gameplay::ModeId
    // 1.3. Counted from 1.3 on (an older progress.ini has none of them), except that a mode finished
    // before counts as one match of it.
    std::uint64_t needlesFired = 0; // launched by humans
    std::uint64_t knockouts = 0;    // times a human was knocked out
    std::array<std::uint64_t, gameplay::kModeIdCount> modeMatches{}; // matches with a human, per mode
    std::array<std::uint64_t, kRingKindCount> ringsByKind{};          // rings humans took, per kind
    std::uint64_t longestMatchSeconds = 0;
    std::uint64_t playSeconds = 0; // time in matches with a human
    int bestCombo = 0;
    int bestRank = 0; // the highest style rank a human reached (gameplay::style::Rank as a number)
    std::uint64_t flawlessWins = 0;
    std::uint64_t onlineMatches = 0;
    std::uint64_t christmasMatches = 0;
    std::uint64_t creditsWatched = 0;
    std::uint64_t bossRushClears = 0; // all ten bosses beaten (the obsidian needles and the boss slayer look)
    std::string firstMatchDate;   // YYYY-MM-DD, empty when unknown
    std::string firstSpindleDate; // the first SPINDLE rank, YYYY-MM-DD, empty when unknown
    bool operator==(const LifetimeStats&) const = default;
};

class Progress {
public:
    // Newly earned achievements for this station's match so far (each is earned once per cabinet).
    std::vector<Achievement> update(const StationProgress& s);
    // A human's finished match goes into the lifetime stats; returns achievements that completes.
    std::vector<Achievement> addMatch(const StationProgress& s, int roundsCleared);
    void countMatch() { ++stats_.matches; } // once per match, however many humans played
    // The same, and the match goes into its mode's count and the play time (1.3; replaces countMatch()).
    void countMatch(gameplay::ModeId mode, double seconds);
    std::vector<Achievement> addHighScore();
    // Earns an achievement whose condition is checked elsewhere (online play, the Christmas event);
    // returns it when newly earned.
    std::vector<Achievement> earn(Achievement a);
    // 1.3 counters for the achievements earned by an event; each also earns that achievement.
    std::vector<Achievement> addOnlineMatch();    // a human finished an online match (long distance)
    std::vector<Achievement> addChristmasMatch(); // a human played a match during the event (snowed in)
    std::vector<Achievement> addCreditsWatched(); // the credits rolled to the end (goodbye, spindle)
    // A boss rush run through all ten bosses. True the first time: its rewards unlock.
    bool addBossRushClear();

    bool earned(Achievement a) const { return earned_[static_cast<std::size_t>(a)]; }
    int earnedCount() const;
    // Medal tiers: Bronze once earned, higher as tierRule's steps are reached.
    Tier tier(Achievement a) const { return tiers_[static_cast<std::size_t>(a)]; }
    int medalCount(Tier atLeast) const; // achievements at that tier or above
    bool allPlatinum() const;
    // Tier-ups above bronze since the last call (bronze arrives as the earned achievement), oldest first.
    std::vector<TierUp> takeTierUps();
    bool unlocked(Look l) const;
    bool lookOn(Look l) const { return unlocked(l) && looks_[static_cast<std::size_t>(l)]; }
    // Turns a look on or off; a look that is still locked stays off.
    void setLook(Look l, bool on);
    // Earned through an achievement (a choice no achievement grants is free from the start).
    bool unlocked(Unlock u) const;
    // Themes and skins the cabinet may use now: free or unlocked, or seasonal while the event runs.
    bool themeAvailable(render::ThemeId t, bool christmasActive) const;
    bool skinAvailable(render::NeedleSkin s, bool christmasActive) const;
    // The pickers' step: the next available choice after `from` in direction dir (wrapping); `from`
    // itself when nothing else is available. Used by the service menu and the pause menu.
    render::ThemeId cycleTheme(render::ThemeId from, int dir, bool christmasActive) const;
    render::NeedleSkin cycleSkin(render::NeedleSkin from, int dir, bool christmasActive) const;
    const LifetimeStats& stats() const { return stats_; }
    // Gauntlet: the most stages anyone got through, per pack (by its file name; 0 = never played).
    int gauntletBest(std::string_view pack) const;
    // Records a gauntlet run; returns true when it beats the pack's best.
    bool noteGauntlet(std::string_view pack, int stages);
    // Christmas (docs/RULES.md "Christmas"). Presents humans opened, for good; returns 'unwrapped'
    // when that reaches christmas::kUnwrapped (the machine only counts presents during the event).
    std::uint64_t presentsOpened() const { return presents_; }
    std::vector<Achievement> addPresents(int n);
    // The advent calendar: each door's best score and whether it was ever cleared (doors 1..25).
    struct DoorResult {
        std::int64_t best = 0;
        bool cleared = false;
        bool operator==(const DoorResult&) const = default;
    };
    DoorResult door(int door) const;
    int doorsCleared() const;
    // A finished door: keeps the best score and the clear; returns 'door opener' and 'all wrapped up'
    // once enough doors are cleared.
    std::vector<Achievement> recordDoor(int door, std::int64_t score, bool cleared);
    void reset() { *this = Progress{}; }
    // A backup's progress joins this one: every achievement either side earned, the higher tier, the
    // larger of each counter and best, the earlier first dates. Looks already unlocked here keep this
    // side's choice. Queues no tier-ups.
    void merge(const Progress& other);

    std::string serialize() const;
    static Progress parse(const config::IniDocument& doc);
    bool operator==(const Progress&) const = default;

private:
    bool award(Achievement a, std::vector<Achievement>& out);
    // Raises tiers to what the stats (and a live match, when given) reach; queues each rise.
    // liveInLifetime: the live match is not in the lifetime stats yet (during play), so lifetime
    // measures add it; after addMatch() it is, and they must not.
    void checkTiers(const StationProgress* live, bool liveInLifetime);
    std::int64_t measure(TierMeasure m, const StationProgress* live, bool liveInLifetime) const;

    // Tier-ups waiting for takeTierUps(): not saved, and never part of equality.
    struct PendingTierUps {
        std::vector<TierUp> list;
        bool operator==(const PendingTierUps&) const { return true; }
    };

    std::array<bool, kAchievementCount> earned_{};
    std::array<bool, kLookCount> looks_{}; // chosen (only shown when unlocked)
    LifetimeStats stats_;
    std::vector<std::pair<std::string, int>> gauntlet_; // sorted by pack name, at most kMaxGauntletPacks
    std::uint64_t presents_ = 0;
    std::array<DoorResult, christmas::kDoors> doors_{};
    std::array<Tier, kAchievementCount> tiers_{};
    PendingTierUps pending_;
};

} // namespace spindle::arcade
