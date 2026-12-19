#include "arcade/Progress.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <string_view>

#include "arcade/HighScores.hpp"
#include "config/Numbers.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/StyleMeter.hpp"

namespace spindle::arcade {
namespace {

constexpr std::size_t kMaxGauntletPacks = 32;
constexpr int kRoundTen = 10;
constexpr int kRoundTwentyFive = 25;
constexpr int kCloseShaves = 5;
constexpr int kHotHands = 3;
constexpr int kRoyalty = 5;
constexpr int kRings = 5;
constexpr std::int64_t kTenThousand = 10'000;
constexpr std::int64_t kSixFigures = 100'000;
constexpr std::uint64_t kThousandNeedles = 1'000;
constexpr std::uint64_t kPurplePatch = 10; // SPINDLE ranks reached on the cabinet
constexpr double kMaxMatchSeconds = 7.0 * 24.0 * 3600.0; // a longer "match" is a broken clock, not play

// Silver, gold and platinum for every achievement, in Achievement order (uncalibrated: tune by play).
using enum TierMeasure;
constexpr std::array<TierRule, kAchievementCount> kTierRules{{
    {MatchNeedles, {50, 100, 200}, "place {} needles in one game"},                         // first pin
    {MatchRound, {12, 15, 20}, "reach round {}"},                                           // round 10
    {MatchRound, {30, 40, 50}, "reach round {}"},                                           // round 25
    {MatchCloseCalls, {10, 20, 35}, "{} close calls in one game"},                          // close shaves
    {MatchIgnitions, {5, 8, 12}, "catch fire {} times in one game"},                        // hot hands
    {LifetimeCrowns, {25, 100, 250}, "take the crown {} times"},                            // crowned
    {MatchCrowns, {7, 10, 15}, "take the crown {} times in one game"},                      // royalty
    {MatchRings, {10, 15, 25}, "take {} rings in one game"},                                // ring collector
    {MatchScore, {25'000, 50'000, 75'000}, "score {} in one game"},                         // ten thousand
    {MatchScore, {250'000, 500'000, 1'000'000}, "score {} in one game"},                    // six figures
    {HighScoreEntries, {10, 50, 100}, "shoot your initials into a table {} times"},         // on the board
    {FlawlessWins, {5, 15, 40}, "win {} games without losing a try"},                       // flawless
    {EveryModeFinished, {1, 5, 20}, "finish every vote mode {} times"},                     // tourist
    {LifetimeNeedles, {5'000, 20'000, 50'000}, "{} needles placed on this machine"},        // thousand needles
    {OnlineMatches, {10, 50, 150}, "finish {} online matches"},                             // long distance
    {LifetimeSpindles, {50, 200, 500}, "reach the SPINDLE rank {} times"},                  // purple patch
    {ChristmasMatches, {10, 25, 50}, "play {} matches during the Christmas event"},         // snowed in
    {PresentsOpened, {50, 150, 400}, "open {} presents"},                                   // unwrapped
    {DoorsCleared, {10, 15, 20}, "clear {} advent calendar doors"},                         // door opener
    {DoorScoreSum, {100'000, 250'000, 500'000}, "{} points over the 25 doors' best scores"}, // all wrapped up
    {CreditsWatched, {3, 5, 10}, "watch the credits {} times"},                             // goodbye, spindle
}};

constexpr std::uint32_t allModesMask() {
    std::uint32_t m = 0;
    for (std::size_t i = 0; i < gameplay::kVoteModeCount; ++i) m |= 1u << i;
    return m;
}

std::uint64_t nonNegative(int n) { return static_cast<std::uint64_t>(std::max(0, n)); }

std::int64_t asMeasure(std::uint64_t n) { return static_cast<std::int64_t>(std::min<std::uint64_t>(n, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))); }

// "key:count, key:count" lists (mode matches, rings per kind). Calls put(key, count) for each good pair.
template <class Put>
void readCounts(std::string_view list, Put put) {
    while (!list.empty()) {
        const std::size_t comma = list.find(',');
        const std::string_view token = config::trim(list.substr(0, comma));
        if (const std::size_t colon = token.rfind(':'); colon != std::string_view::npos) {
            const auto n = config::parseInteger(config::trim(token.substr(colon + 1)));
            if (n && *n >= 0) put(config::trim(token.substr(0, colon)), static_cast<std::uint64_t>(*n));
        }
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
}

std::string isoDateOrEmpty(std::string_view s) { return isIsoDate(s) ? std::string(s) : std::string(); }

// The earlier of two optional dates (YYYY-MM-DD sorts as text; empty means unknown).
std::string earlierDate(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return std::min(a, b);
}

template <class T>
T readNumber(const config::IniDocument& doc, std::string_view section, std::string_view key) {
    auto v = doc.get(section, key);
    if (!v) return T{};
    const std::string_view t = config::trim(*v);
    T out{};
    auto [p, ec] = std::from_chars(t.data(), t.data() + t.size(), out);
    return ec == std::errc{} && p == t.data() + t.size() ? out : T{};
}

} // namespace

AchievementInfo achievementInfo(Achievement a) {
    using render::NeedleSkin;
    using render::ThemeId;
    switch (a) {
    case Achievement::FirstPin: return {"first_pin", "first pin", "place a needle", {}};
    case Achievement::Round10: return {"round_10", "round 10", "reach round 10", {}};
    case Achievement::Round25: return {"round_25", "round 25", "reach round 25", {unlockLook(Look::Trails)}};
    case Achievement::CloseShaves: return {"close_shaves", "close shaves", "5 close calls in one game", {}};
    case Achievement::HotHands: return {"hot_hands", "hot hands", "catch fire 3 times in one game", {unlockLook(Look::BlueFlames)}};
    case Achievement::Crowned: return {"crowned", "crowned", "take the crown", {}};
    case Achievement::Royalty: return {"royalty", "royalty", "take the crown 5 times in one game", {unlockLook(Look::RoyalCrown)}};
    case Achievement::RingCollector: return {"ring_collector", "ring collector", "take 5 rings in one game", {}};
    case Achievement::TenThousand: return {"ten_thousand", "ten thousand", "score 10000 in one game", {}};
    case Achievement::SixFigures: return {"six_figures", "six figures", "score 100000 in one game", {unlockSkin(NeedleSkin::Gold)}};
    case Achievement::OnTheBoard: return {"on_the_board", "on the board", "shoot your initials into a high score table", {}};
    case Achievement::Flawless: return {"flawless", "flawless", "win a game against someone without losing a try", {}};
    case Achievement::Tourist: return {"tourist", "tourist", "finish a game in every mode", {}};
    case Achievement::ThousandNeedles: return {"thousand_needles", "thousand needles", "1000 needles placed on this machine", {}};
    case Achievement::LongDistance: return {"long_distance", "long distance", "finish an online match", {}};
    case Achievement::PurplePatch: return {"purple_patch", "purple patch", "reach the SPINDLE rank 10 times", {unlockTheme(ThemeId::Spindle)}};
    case Achievement::SnowedIn:
        return {"snowed_in", "snowed in", "play a match during the Christmas event", {unlockTheme(ThemeId::Festive), unlockSkin(NeedleSkin::CandyCane)}};
    case Achievement::Unwrapped: return {"unwrapped", "unwrapped", "open 10 presents", {}};
    case Achievement::DoorOpener: return {"door_opener", "door opener", "clear 5 advent calendar doors", {}};
    case Achievement::AllWrappedUp: return {"all_wrapped_up", "all wrapped up", "clear all 25 advent calendar doors", {}};
    case Achievement::Goodbye: return {"goodbye_spindle", "goodbye, spindle", "watch the credits to the end", {unlockTheme(ThemeId::CurtainCall)}};
    case Achievement::Count: break;
    }
    return {"", "", "", {}};
}

std::string_view tierName(Tier t) {
    switch (t) {
    case Tier::None: return "";
    case Tier::Bronze: return "bronze";
    case Tier::Silver: return "silver";
    case Tier::Gold: return "gold";
    case Tier::Platinum: return "platinum";
    }
    return "";
}

std::optional<Tier> tierFromName(std::string_view name) {
    for (std::size_t i = 1; i < kTierCount; ++i)
        if (const auto t = static_cast<Tier>(i); config::equalsIgnoreCase(tierName(t), name)) return t;
    if (name.empty() || config::equalsIgnoreCase(name, "none")) return Tier::None;
    return std::nullopt;
}

TierRule tierRule(Achievement a) {
    const auto i = static_cast<std::size_t>(a);
    return i < kAchievementCount ? kTierRules[i] : TierRule{};
}

std::string tierGoal(Achievement a, Tier t) {
    if (t != Tier::Silver && t != Tier::Gold && t != Tier::Platinum) return "";
    if (a == Achievement::Tourist && t == Tier::Silver) return "finish infinite arcade and boss rush too";
    const TierRule rule = tierRule(a);
    const std::int64_t step = rule.steps[static_cast<std::size_t>(t) - static_cast<std::size_t>(Tier::Silver)];
    std::string out(rule.goal);
    if (const std::size_t at = out.find("{}"); at != std::string::npos) out.replace(at, 2, std::to_string(step));
    return out;
}

std::string unlockName(Unlock u) {
    switch (u.kind) {
    case UnlockKind::Look: return std::string(lookName(static_cast<Look>(u.index)));
    case UnlockKind::Theme: return std::format("{} theme", render::themeName(static_cast<render::ThemeId>(u.index)));
    case UnlockKind::Skin: return std::format("{} needles", render::needleSkinName(static_cast<render::NeedleSkin>(u.index)));
    case UnlockKind::None: break;
    }
    return "";
}

std::string unlockText(const AchievementInfo& info) {
    std::string out;
    for (const Unlock& u : info.unlocks)
        if (u.kind != UnlockKind::None) out += (out.empty() ? "" : " + ") + unlockName(u);
    return out;
}

std::string_view lookKey(Look l) {
    switch (l) {
    case Look::BlueFlames: return "blue_flames";
    case Look::RoyalCrown: return "royal_crown";
    case Look::Trails: return "trails";
    case Look::BossSlayer: return "boss_slayer";
    case Look::Count: break;
    }
    return "";
}

std::string_view lookName(Look l) {
    switch (l) {
    case Look::BlueFlames: return "blue flames";
    case Look::RoyalCrown: return "royal crown";
    case Look::Trails: return "comet trails";
    case Look::BossSlayer: return "boss slayer";
    case Look::Count: break;
    }
    return "";
}

bool Progress::award(Achievement a, std::vector<Achievement>& out) {
    auto& e = earned_[static_cast<std::size_t>(a)];
    if (e) return false;
    e = true;
    out.push_back(a);
    auto& t = tiers_[static_cast<std::size_t>(a)];
    t = std::max(t, Tier::Bronze);
    for (const Unlock& u : achievementInfo(a).unlocks) // a new look starts on
        if (u.kind == UnlockKind::Look) looks_[static_cast<std::size_t>(u.index)] = true;
    return true;
}

std::vector<Achievement> Progress::update(const StationProgress& s) {
    std::vector<Achievement> out;
    if (s.needles >= 1) award(Achievement::FirstPin, out);
    if (s.round >= kRoundTen) award(Achievement::Round10, out);
    if (s.round >= kRoundTwentyFive) award(Achievement::Round25, out);
    if (s.closeCalls >= kCloseShaves) award(Achievement::CloseShaves, out);
    if (s.ignitions >= kHotHands) award(Achievement::HotHands, out);
    if (s.crowns >= 1) award(Achievement::Crowned, out);
    if (s.crowns >= kRoyalty) award(Achievement::Royalty, out);
    if (s.rings >= kRings) award(Achievement::RingCollector, out);
    if (s.score >= kTenThousand) award(Achievement::TenThousand, out);
    if (s.score >= kSixFigures) award(Achievement::SixFigures, out);
    if (s.finished && s.won && s.flawless) award(Achievement::Flawless, out);
    if (stats_.needles + static_cast<std::uint64_t>(std::max(0, s.needles)) >= kThousandNeedles) award(Achievement::ThousandNeedles, out);
    if (stats_.spindles + static_cast<std::uint64_t>(std::max(0, s.spindles)) >= kPurplePatch) award(Achievement::PurplePatch, out);
    checkTiers(&s, true);
    return out;
}

std::vector<Achievement> Progress::addMatch(const StationProgress& s, int roundsCleared) {
    stats_.needles += static_cast<std::uint64_t>(std::max(0, s.needles));
    stats_.roundsCleared += static_cast<std::uint64_t>(std::max(0, roundsCleared));
    stats_.closeCalls += static_cast<std::uint64_t>(std::max(0, s.closeCalls));
    stats_.fires += static_cast<std::uint64_t>(std::max(0, s.ignitions));
    stats_.crowns += static_cast<std::uint64_t>(std::max(0, s.crowns));
    stats_.rings += static_cast<std::uint64_t>(std::max(0, s.rings));
    stats_.spindles += static_cast<std::uint64_t>(std::max(0, s.spindles));
    stats_.bestScore = std::max(stats_.bestScore, s.score);
    stats_.bestRound = std::max(stats_.bestRound, s.round);
    const auto mode = static_cast<std::size_t>(s.mode);
    if (mode < gameplay::kModeIdCount) stats_.modesFinished |= 1u << mode;
    stats_.needlesFired += nonNegative(s.needlesFired);
    if (s.knockedOut) ++stats_.knockouts;
    for (std::size_t k = 0; k < kRingKindCount; ++k) stats_.ringsByKind[k] += nonNegative(s.ringsByKind[k]);
    stats_.bestCombo = std::max(stats_.bestCombo, s.bestCombo);
    stats_.bestRank = std::max(stats_.bestRank, std::clamp(s.bestRank, 0, gameplay::style::kRankCount - 1));
    if (s.finished && s.won && s.flawless) ++stats_.flawlessWins;
    if (stats_.firstMatchDate.empty()) stats_.firstMatchDate = isoDateOrEmpty(s.date);
    if (s.spindles > 0 && stats_.firstSpindleDate.empty()) stats_.firstSpindleDate = isoDateOrEmpty(s.date);
    std::vector<Achievement> out;
    if (stats_.needles >= kThousandNeedles) award(Achievement::ThousandNeedles, out);
    if ((stats_.modesFinished & allModesMask()) == allModesMask()) award(Achievement::Tourist, out);
    if (stats_.spindles >= kPurplePatch) award(Achievement::PurplePatch, out);
    checkTiers(&s, false);
    return out;
}

void Progress::countMatch(gameplay::ModeId mode, double seconds) {
    ++stats_.matches;
    if (const auto m = static_cast<std::size_t>(mode); m < gameplay::kModeIdCount) ++stats_.modeMatches[m];
    const std::uint64_t whole = std::isfinite(seconds) && seconds > 0.0 ? static_cast<std::uint64_t>(std::llround(std::min(seconds, kMaxMatchSeconds))) : 0;
    stats_.playSeconds += whole;
    stats_.longestMatchSeconds = std::max(stats_.longestMatchSeconds, whole);
    checkTiers(nullptr, false);
}

std::vector<Achievement> Progress::addHighScore() {
    ++stats_.highScores;
    std::vector<Achievement> out;
    award(Achievement::OnTheBoard, out);
    checkTiers(nullptr, false);
    return out;
}

std::vector<Achievement> Progress::earn(Achievement a) {
    std::vector<Achievement> out;
    if (static_cast<std::size_t>(a) < kAchievementCount) award(a, out);
    checkTiers(nullptr, false);
    return out;
}

std::vector<Achievement> Progress::addOnlineMatch() {
    ++stats_.onlineMatches;
    return earn(Achievement::LongDistance);
}

std::vector<Achievement> Progress::addChristmasMatch() {
    ++stats_.christmasMatches;
    return earn(Achievement::SnowedIn);
}

bool Progress::addBossRushClear() { return ++stats_.bossRushClears == 1; }

std::vector<Achievement> Progress::addCreditsWatched() {
    ++stats_.creditsWatched;
    return earn(Achievement::Goodbye);
}

int Progress::earnedCount() const { return static_cast<int>(std::count(earned_.begin(), earned_.end(), true)); }

int Progress::medalCount(Tier atLeast) const {
    return static_cast<int>(std::count_if(tiers_.begin(), tiers_.end(), [atLeast](Tier t) { return t != Tier::None && t >= atLeast; }));
}

bool Progress::allPlatinum() const {
    return std::all_of(tiers_.begin(), tiers_.end(), [](Tier t) { return t == Tier::Platinum; });
}

std::vector<TierUp> Progress::takeTierUps() {
    std::vector<TierUp> out;
    out.swap(pending_.list);
    return out;
}

std::int64_t Progress::measure(TierMeasure m, const StationProgress* live, bool liveInLifetime) const {
    const auto liveCount = [&](int StationProgress::*field) -> std::uint64_t {
        return live && liveInLifetime ? nonNegative(live->*field) : 0;
    };
    switch (m) {
    case MatchNeedles: return live ? live->needles : 0;
    case MatchRound: return live ? live->round : 0;
    case MatchCloseCalls: return live ? live->closeCalls : 0;
    case MatchIgnitions: return live ? live->ignitions : 0;
    case MatchCrowns: return live ? live->crowns : 0;
    case MatchRings: return live ? live->rings : 0;
    case MatchScore: return live ? live->score : 0;
    case LifetimeCrowns: return asMeasure(stats_.crowns + liveCount(&StationProgress::crowns));
    case HighScoreEntries: return asMeasure(stats_.highScores);
    case FlawlessWins: return asMeasure(stats_.flawlessWins);
    case EveryModeFinished: {
        // Both extras finished, then the fewest matches of any vote mode (a mode finished before 1.3
        // counts once, from its modes-finished bit).
        const std::uint32_t extras = (1u << gameplay::modeIndex(gameplay::ModeId::Infinite)) | (1u << gameplay::modeIndex(gameplay::ModeId::BossRush));
        if ((stats_.modesFinished & allModesMask()) != allModesMask() || (stats_.modesFinished & extras) != extras) return 0;
        std::uint64_t fewest = std::numeric_limits<std::uint64_t>::max();
        for (gameplay::ModeId v : gameplay::kVoteModes) fewest = std::min(fewest, stats_.modeMatches[gameplay::modeIndex(v)]);
        return asMeasure(std::max<std::uint64_t>(fewest, 1));
    }
    case LifetimeNeedles: return asMeasure(stats_.needles + liveCount(&StationProgress::needles));
    case OnlineMatches: return asMeasure(stats_.onlineMatches);
    case LifetimeSpindles: return asMeasure(stats_.spindles + liveCount(&StationProgress::spindles));
    case ChristmasMatches: return asMeasure(stats_.christmasMatches);
    case PresentsOpened: return asMeasure(presents_);
    case DoorsCleared: return doorsCleared();
    case DoorScoreSum: {
        std::int64_t sum = 0;
        for (const DoorResult& d : doors_) sum += std::min<std::int64_t>(d.best, std::numeric_limits<std::int64_t>::max() / christmas::kDoors);
        return sum;
    }
    case CreditsWatched: return asMeasure(stats_.creditsWatched);
    }
    return 0;
}

void Progress::checkTiers(const StationProgress* live, bool liveInLifetime) {
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        if (!earned_[i]) continue;
        const auto a = static_cast<Achievement>(i);
        const TierRule rule = kTierRules[i];
        const std::int64_t value = measure(rule.measure, live, liveInLifetime);
        Tier reached = Tier::Bronze;
        for (std::size_t k = 0; k < rule.steps.size() && value >= rule.steps[k]; ++k)
            reached = static_cast<Tier>(static_cast<std::size_t>(Tier::Silver) + k);
        if (reached <= tiers_[i]) continue;
        tiers_[i] = reached;
        if (reached > Tier::Bronze) pending_.list.push_back({a, reached});
    }
}

bool Progress::unlocked(Look l) const {
    if (l == Look::BossSlayer) return stats_.bossRushClears > 0;
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        if (earned_[i] && achievementInfo(static_cast<Achievement>(i)).grants(unlockLook(l))) return true;
    return false;
}

void Progress::setLook(Look l, bool on) { looks_[static_cast<std::size_t>(l)] = on && unlocked(l); }

bool Progress::unlocked(Unlock u) const {
    if (u.kind == UnlockKind::None) return true;
    // The boss rush's rewards: no achievement grants them, a cleared run does.
    if (u == unlockSkin(render::NeedleSkin::Obsidian) || u == unlockLook(Look::BossSlayer)) return stats_.bossRushClears > 0;
    // Every medal platinum: the platinum theme.
    if (u == unlockTheme(render::ThemeId::Platinum)) return allPlatinum();
    bool gated = false;
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        if (!achievementInfo(static_cast<Achievement>(i)).grants(u)) continue;
        if (earned_[i]) return true;
        gated = true;
    }
    return !gated;
}

bool Progress::themeAvailable(render::ThemeId t, bool christmasActive) const {
    if (static_cast<std::size_t>(t) >= render::kThemeCount) return false;
    return (christmasActive && christmasTheme(t)) || unlocked(unlockTheme(t));
}

bool Progress::skinAvailable(render::NeedleSkin s, bool christmasActive) const {
    if (static_cast<std::size_t>(s) >= render::kNeedleSkinCount) return false;
    return (christmasActive && christmasSkin(s)) || unlocked(unlockSkin(s));
}

namespace {
// The next index after `from` (in direction dir, wrapping over n) for which ok() holds; from if none.
template <class Ok>
int cycleIndex(int from, int dir, int n, Ok ok) {
    const int step = dir < 0 ? -1 : 1;
    for (int k = 1; k < n; ++k) {
        const int i = ((from + step * k) % n + n) % n;
        if (ok(i)) return i;
    }
    return from;
}
} // namespace

render::ThemeId Progress::cycleTheme(render::ThemeId from, int dir, bool christmasActive) const {
    constexpr int n = static_cast<int>(render::kThemeCount);
    return static_cast<render::ThemeId>(
        cycleIndex(static_cast<int>(from), dir, n, [&](int i) { return themeAvailable(static_cast<render::ThemeId>(i), christmasActive); }));
}

render::NeedleSkin Progress::cycleSkin(render::NeedleSkin from, int dir, bool christmasActive) const {
    constexpr int n = static_cast<int>(render::kNeedleSkinCount);
    return static_cast<render::NeedleSkin>(
        cycleIndex(static_cast<int>(from), dir, n, [&](int i) { return skinAvailable(static_cast<render::NeedleSkin>(i), christmasActive); }));
}

std::string Progress::serialize() const {
    std::string out = "; spindle progress: lifetime stats and achievements (written by the game; reset it from the service menu)\n[Stats]\n";
    out += std::format("matches = {}\nneedles = {}\nrounds_cleared = {}\nclose_calls = {}\nfires = {}\ncrowns = {}\nrings = {}\n", stats_.matches,
                       stats_.needles, stats_.roundsCleared, stats_.closeCalls, stats_.fires, stats_.crowns, stats_.rings);
    out += std::format("high_scores = {}\nspindles = {}\nbest_score = {}\nbest_round = {}\nmodes_finished = ", stats_.highScores, stats_.spindles,
                       stats_.bestScore, stats_.bestRound);
    bool first = true;
    for (std::size_t i = 0; i < gameplay::kModeIdCount; ++i)
        if (stats_.modesFinished & (1u << i)) {
            out += std::format("{}{}", first ? "" : ", ", gameplay::modeKey(static_cast<gameplay::ModeId>(i)));
            first = false;
        }
    out += std::format("\nneedles_fired = {}\nknockouts = {}\nmode_matches = ", stats_.needlesFired, stats_.knockouts);
    first = true;
    for (std::size_t i = 0; i < gameplay::kModeIdCount; ++i)
        if (stats_.modeMatches[i] > 0) {
            out += std::format("{}{}:{}", first ? "" : ", ", gameplay::modeKey(static_cast<gameplay::ModeId>(i)), stats_.modeMatches[i]);
            first = false;
        }
    out += "\nrings_by_kind = ";
    first = true;
    for (std::size_t k = 0; k < kRingKindCount; ++k)
        if (stats_.ringsByKind[k] > 0) {
            out += std::format("{}{}:{}", first ? "" : ", ", gameplay::powerupName(static_cast<gameplay::PowerupKind>(k)), stats_.ringsByKind[k]);
            first = false;
        }
    out += std::format("\nlongest_match_seconds = {}\nplay_seconds = {}\nbest_combo = {}\n", stats_.longestMatchSeconds, stats_.playSeconds,
                       stats_.bestCombo);
    out += std::format("; the style rank as a number: 0 = D ... 7 = SPINDLE\nbest_rank = {}\nflawless_wins = {}\nonline_matches = {}\n", stats_.bestRank,
                       stats_.flawlessWins, stats_.onlineMatches);
    out += std::format("christmas_matches = {}\ncredits_watched = {}\nboss_rush_clears = {}\nfirst_match_date = {}\nfirst_spindle_date = {}\n",
                       stats_.christmasMatches, stats_.creditsWatched, stats_.bossRushClears, stats_.firstMatchDate, stats_.firstSpindleDate);
    out += "\n[Achievements]\n";
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        out += std::format("{} = {}\n", achievementInfo(static_cast<Achievement>(i)).key, earned_[i] ? 1 : 0);
    out += "\n[Tiers]\n; medal tiers of the earned achievements: bronze, silver, gold or platinum\n";
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        if (earned_[i]) out += std::format("{} = {}\n", achievementInfo(static_cast<Achievement>(i)).key, tierName(tiers_[i]));
    out += "\n[Looks]\n";
    for (std::size_t i = 0; i < kLookCount; ++i) out += std::format("{} = {}\n", lookKey(static_cast<Look>(i)), looks_[i] ? 1 : 0);
    out += "\n[Gauntlet]\n; the most stages anyone got through, per level pack\nbest = ";
    for (std::size_t i = 0; i < gauntlet_.size(); ++i) out += std::format("{}{}:{}", i ? ", " : "", gauntlet_[i].first, gauntlet_[i].second);
    out += std::format("\n\n[Christmas]\n; presents opened, and each advent door played: door:best score (* = cleared)\npresents = {}\ndoors = ", presents_);
    bool firstDoor = true;
    for (std::size_t i = 0; i < doors_.size(); ++i) {
        const DoorResult& d = doors_[i];
        if (!d.cleared && d.best == 0) continue;
        out += std::format("{}{}:{}{}", firstDoor ? "" : ", ", i + 1, d.best, d.cleared ? "*" : "");
        firstDoor = false;
    }
    out += "\n";
    return out;
}

std::vector<Achievement> Progress::addPresents(int n) {
    std::vector<Achievement> out;
    if (n <= 0) return out;
    presents_ += static_cast<std::uint64_t>(n);
    if (presents_ >= static_cast<std::uint64_t>(christmas::kUnwrapped)) award(Achievement::Unwrapped, out);
    checkTiers(nullptr, false);
    return out;
}

Progress::DoorResult Progress::door(int door) const {
    if (door < 1 || door > christmas::kDoors) return {};
    return doors_[static_cast<std::size_t>(door - 1)];
}

int Progress::doorsCleared() const {
    return static_cast<int>(std::count_if(doors_.begin(), doors_.end(), [](const DoorResult& d) { return d.cleared; }));
}

std::vector<Achievement> Progress::recordDoor(int door, std::int64_t score, bool cleared) {
    std::vector<Achievement> out;
    if (door < 1 || door > christmas::kDoors) return out;
    DoorResult& d = doors_[static_cast<std::size_t>(door - 1)];
    d.best = std::max(d.best, std::max<std::int64_t>(0, score));
    d.cleared = d.cleared || cleared;
    const int n = doorsCleared();
    if (n >= christmas::kDoorOpener) award(Achievement::DoorOpener, out);
    if (n >= christmas::kDoors) award(Achievement::AllWrappedUp, out);
    checkTiers(nullptr, false);
    return out;
}

int Progress::gauntletBest(std::string_view pack) const {
    for (const auto& [name, stages] : gauntlet_)
        if (name == pack) return stages;
    return 0;
}

bool Progress::noteGauntlet(std::string_view pack, int stages) {
    if (pack.empty() || stages <= 0) return false;
    const auto it = std::lower_bound(gauntlet_.begin(), gauntlet_.end(), pack, [](const auto& e, std::string_view n) { return e.first < n; });
    if (it != gauntlet_.end() && it->first == pack) {
        if (stages <= it->second) return false;
        it->second = stages;
        return true;
    }
    if (gauntlet_.size() >= kMaxGauntletPacks) return false;
    gauntlet_.insert(it, {std::string(pack), stages});
    return true;
}

void Progress::merge(const Progress& other) {
    std::array<bool, kLookCount> unlockedBefore{};
    for (std::size_t i = 0; i < kLookCount; ++i) unlockedBefore[i] = unlocked(static_cast<Look>(i));
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        earned_[i] = earned_[i] || other.earned_[i];
        tiers_[i] = std::max(tiers_[i], other.tiers_[i]);
        if (earned_[i]) tiers_[i] = std::max(tiers_[i], Tier::Bronze);
    }
    for (std::size_t i = 0; i < kLookCount; ++i) {
        const auto l = static_cast<Look>(i);
        if (!unlockedBefore[i]) looks_[i] = other.looks_[i];
        looks_[i] = looks_[i] && unlocked(l);
    }
    LifetimeStats& s = stats_;
    const LifetimeStats& o = other.stats_;
    for (auto [mine, theirs] : {std::pair{&s.matches, &o.matches}, {&s.needles, &o.needles}, {&s.roundsCleared, &o.roundsCleared},
                                {&s.closeCalls, &o.closeCalls}, {&s.fires, &o.fires}, {&s.crowns, &o.crowns}, {&s.rings, &o.rings},
                                {&s.highScores, &o.highScores}, {&s.spindles, &o.spindles}, {&s.needlesFired, &o.needlesFired},
                                {&s.knockouts, &o.knockouts}, {&s.longestMatchSeconds, &o.longestMatchSeconds}, {&s.playSeconds, &o.playSeconds},
                                {&s.flawlessWins, &o.flawlessWins}, {&s.onlineMatches, &o.onlineMatches},
                                {&s.christmasMatches, &o.christmasMatches}, {&s.creditsWatched, &o.creditsWatched},
                                {&s.bossRushClears, &o.bossRushClears}})
        *mine = std::max(*mine, *theirs);
    for (std::size_t i = 0; i < gameplay::kModeIdCount; ++i) s.modeMatches[i] = std::max(s.modeMatches[i], o.modeMatches[i]);
    for (std::size_t k = 0; k < kRingKindCount; ++k) s.ringsByKind[k] = std::max(s.ringsByKind[k], o.ringsByKind[k]);
    s.bestScore = std::max(s.bestScore, o.bestScore);
    s.bestRound = std::max(s.bestRound, o.bestRound);
    s.bestCombo = std::max(s.bestCombo, o.bestCombo);
    s.bestRank = std::max(s.bestRank, o.bestRank);
    s.modesFinished |= o.modesFinished;
    s.firstMatchDate = earlierDate(s.firstMatchDate, o.firstMatchDate);
    s.firstSpindleDate = earlierDate(s.firstSpindleDate, o.firstSpindleDate);
    for (const auto& [pack, stages] : other.gauntlet_) noteGauntlet(pack, stages);
    presents_ = std::max(presents_, other.presents_);
    for (std::size_t i = 0; i < doors_.size(); ++i) {
        doors_[i].best = std::max(doors_[i].best, other.doors_[i].best);
        doors_[i].cleared = doors_[i].cleared || other.doors_[i].cleared;
    }
}

Progress Progress::parse(const config::IniDocument& doc) {
    Progress p;
    auto& s = p.stats_;
    s.matches = readNumber<std::uint64_t>(doc, "Stats", "matches");
    s.needles = readNumber<std::uint64_t>(doc, "Stats", "needles");
    s.roundsCleared = readNumber<std::uint64_t>(doc, "Stats", "rounds_cleared");
    s.closeCalls = readNumber<std::uint64_t>(doc, "Stats", "close_calls");
    s.fires = readNumber<std::uint64_t>(doc, "Stats", "fires");
    s.crowns = readNumber<std::uint64_t>(doc, "Stats", "crowns");
    s.rings = readNumber<std::uint64_t>(doc, "Stats", "rings");
    s.highScores = readNumber<std::uint64_t>(doc, "Stats", "high_scores");
    s.spindles = readNumber<std::uint64_t>(doc, "Stats", "spindles");
    s.bestScore = std::max<std::int64_t>(0, readNumber<std::int64_t>(doc, "Stats", "best_score"));
    s.bestRound = std::max(0, readNumber<int>(doc, "Stats", "best_round"));
    if (auto modes = doc.get("Stats", "modes_finished")) {
        std::string_view rest = *modes;
        while (!rest.empty()) {
            const std::size_t comma = rest.find(',');
            const std::string_view token = config::trim(rest.substr(0, comma));
            if (auto m = gameplay::modeFromKey(token)) s.modesFinished |= 1u << static_cast<std::size_t>(*m);
            if (comma == std::string_view::npos) break;
            rest.remove_prefix(comma + 1);
        }
    }
    s.needlesFired = readNumber<std::uint64_t>(doc, "Stats", "needles_fired");
    s.knockouts = readNumber<std::uint64_t>(doc, "Stats", "knockouts");
    if (auto counts = doc.get("Stats", "mode_matches")) {
        readCounts(*counts, [&](std::string_view key, std::uint64_t n) {
            if (auto m = gameplay::modeFromKey(key)) s.modeMatches[gameplay::modeIndex(*m)] = n;
        });
    } else {
        // An older progress.ini: each mode it finished counts as one match of it.
        for (std::size_t i = 0; i < gameplay::kModeIdCount; ++i)
            if (s.modesFinished & (1u << i)) s.modeMatches[i] = 1;
    }
    if (auto counts = doc.get("Stats", "rings_by_kind")) {
        readCounts(*counts, [&](std::string_view key, std::uint64_t n) {
            if (auto k = gameplay::parsePowerup(key); k && static_cast<std::size_t>(*k) < kRingKindCount) s.ringsByKind[static_cast<std::size_t>(*k)] = n;
        });
    }
    s.longestMatchSeconds = readNumber<std::uint64_t>(doc, "Stats", "longest_match_seconds");
    s.playSeconds = readNumber<std::uint64_t>(doc, "Stats", "play_seconds");
    s.bestCombo = std::max(0, readNumber<int>(doc, "Stats", "best_combo"));
    s.bestRank = std::clamp(readNumber<int>(doc, "Stats", "best_rank"), 0, gameplay::style::kRankCount - 1);
    s.flawlessWins = readNumber<std::uint64_t>(doc, "Stats", "flawless_wins");
    s.onlineMatches = readNumber<std::uint64_t>(doc, "Stats", "online_matches");
    s.christmasMatches = readNumber<std::uint64_t>(doc, "Stats", "christmas_matches");
    s.creditsWatched = readNumber<std::uint64_t>(doc, "Stats", "credits_watched");
    s.bossRushClears = readNumber<std::uint64_t>(doc, "Stats", "boss_rush_clears");
    s.firstMatchDate = isoDateOrEmpty(config::trim(doc.get("Stats", "first_match_date").value_or("")));
    s.firstSpindleDate = isoDateOrEmpty(config::trim(doc.get("Stats", "first_spindle_date").value_or("")));
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        p.earned_[i] = readNumber<int>(doc, "Achievements", achievementInfo(static_cast<Achievement>(i)).key) == 1;
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        if (!p.earned_[i]) continue; // a tier needs its achievement
        const auto value = doc.get("Tiers", achievementInfo(static_cast<Achievement>(i)).key);
        const auto t = value ? tierFromName(config::trim(*value)) : std::nullopt;
        p.tiers_[i] = std::max(Tier::Bronze, t.value_or(Tier::Bronze));
    }
    for (std::size_t i = 0; i < kLookCount; ++i) {
        const auto l = static_cast<Look>(i);
        p.looks_[i] = readNumber<int>(doc, "Looks", lookKey(l)) == 1 && p.unlocked(l);
    }
    if (auto best = doc.get("Gauntlet", "best")) {
        std::string_view rest = *best;
        while (!rest.empty()) {
            const std::size_t comma = rest.find(',');
            const std::string_view token = config::trim(rest.substr(0, comma));
            if (const std::size_t colon = token.rfind(':'); colon != std::string_view::npos) {
                const auto stages = config::parseInteger(token.substr(colon + 1));
                if (stages && *stages > 0 && *stages <= gameplay::kMaxPackLevels) p.noteGauntlet(config::trim(token.substr(0, colon)), static_cast<int>(*stages));
            }
            if (comma == std::string_view::npos) break;
            rest.remove_prefix(comma + 1);
        }
    }
    p.presents_ = readNumber<std::uint64_t>(doc, "Christmas", "presents");
    if (auto doors = doc.get("Christmas", "doors")) {
        std::string_view rest = *doors;
        while (!rest.empty()) {
            const std::size_t comma = rest.find(',');
            std::string_view token = config::trim(rest.substr(0, comma));
            const bool cleared = !token.empty() && token.back() == '*';
            if (cleared) token.remove_suffix(1);
            if (const std::size_t colon = token.find(':'); colon != std::string_view::npos) {
                const auto door = config::parseInteger(config::trim(token.substr(0, colon)));
                const auto best = config::parseInteger(config::trim(token.substr(colon + 1)));
                if (door && best && *door >= 1 && *door <= christmas::kDoors && *best >= 0)
                    p.doors_[static_cast<std::size_t>(*door - 1)] = {static_cast<std::int64_t>(*best), cleared};
            }
            if (comma == std::string_view::npos) break;
            rest.remove_prefix(comma + 1);
        }
    }
    return p;
}

} // namespace spindle::arcade
