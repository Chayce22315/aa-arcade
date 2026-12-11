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
#include "render/Theme.hpp"

// The cabinet's lifetime stats, achievements and what they unlock: looks, colour themes and needle
// skins (docs/RULES.md "Achievements").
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
    Count
};
inline constexpr std::size_t kAchievementCount = static_cast<std::size_t>(Achievement::Count);

enum class Look {
    BlueFlames, // fire burns blue
    RoyalCrown, // the crown gets a velvet band and jewels
    Trails,     // needles in flight leave a comet trail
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
    bool operator==(const LifetimeStats&) const = default;
};

class Progress {
public:
    // Newly earned achievements for this station's match so far (each is earned once per cabinet).
    std::vector<Achievement> update(const StationProgress& s);
    // A human's finished match goes into the lifetime stats; returns achievements that completes.
    std::vector<Achievement> addMatch(const StationProgress& s, int roundsCleared);
    void countMatch() { ++stats_.matches; } // once per match, however many humans played
    std::vector<Achievement> addHighScore();
    // Earns an achievement whose condition is checked elsewhere (online play, the Christmas event);
    // returns it when newly earned.
    std::vector<Achievement> earn(Achievement a);

    bool earned(Achievement a) const { return earned_[static_cast<std::size_t>(a)]; }
    int earnedCount() const;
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

    std::string serialize() const;
    static Progress parse(const config::IniDocument& doc);
    bool operator==(const Progress&) const = default;

private:
    bool award(Achievement a, std::vector<Achievement>& out);

    std::array<bool, kAchievementCount> earned_{};
    std::array<bool, kLookCount> looks_{}; // chosen (only shown when unlocked)
    LifetimeStats stats_;
    std::vector<std::pair<std::string, int>> gauntlet_; // sorted by pack name, at most kMaxGauntletPacks
    std::uint64_t presents_ = 0;
    std::array<DoorResult, christmas::kDoors> doors_{};
};

} // namespace spindle::arcade
