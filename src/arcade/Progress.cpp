#include "arcade/Progress.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <string_view>

#include "config/Numbers.hpp"
#include "gameplay/LevelPack.hpp"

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

constexpr std::uint32_t allModesMask() {
    std::uint32_t m = 0;
    for (std::size_t i = 0; i < gameplay::kVoteModeCount; ++i) m |= 1u << i;
    return m;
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
    case Achievement::Count: break;
    }
    return {"", "", "", {}};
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
    case Look::Count: break;
    }
    return "";
}

std::string_view lookName(Look l) {
    switch (l) {
    case Look::BlueFlames: return "blue flames";
    case Look::RoyalCrown: return "royal crown";
    case Look::Trails: return "comet trails";
    case Look::Count: break;
    }
    return "";
}

bool Progress::award(Achievement a, std::vector<Achievement>& out) {
    auto& e = earned_[static_cast<std::size_t>(a)];
    if (e) return false;
    e = true;
    out.push_back(a);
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
    std::vector<Achievement> out;
    if (stats_.needles >= kThousandNeedles) award(Achievement::ThousandNeedles, out);
    if ((stats_.modesFinished & allModesMask()) == allModesMask()) award(Achievement::Tourist, out);
    if (stats_.spindles >= kPurplePatch) award(Achievement::PurplePatch, out);
    return out;
}

std::vector<Achievement> Progress::addHighScore() {
    ++stats_.highScores;
    std::vector<Achievement> out;
    award(Achievement::OnTheBoard, out);
    return out;
}

std::vector<Achievement> Progress::earn(Achievement a) {
    std::vector<Achievement> out;
    if (static_cast<std::size_t>(a) < kAchievementCount) award(a, out);
    return out;
}

int Progress::earnedCount() const { return static_cast<int>(std::count(earned_.begin(), earned_.end(), true)); }

bool Progress::unlocked(Look l) const {
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        if (earned_[i] && achievementInfo(static_cast<Achievement>(i)).grants(unlockLook(l))) return true;
    return false;
}

void Progress::setLook(Look l, bool on) { looks_[static_cast<std::size_t>(l)] = on && unlocked(l); }

bool Progress::unlocked(Unlock u) const {
    if (u.kind == UnlockKind::None) return true;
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
    out += "\n\n[Achievements]\n";
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        out += std::format("{} = {}\n", achievementInfo(static_cast<Achievement>(i)).key, earned_[i] ? 1 : 0);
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
    for (std::size_t i = 0; i < kAchievementCount; ++i)
        p.earned_[i] = readNumber<int>(doc, "Achievements", achievementInfo(static_cast<Achievement>(i)).key) == 1;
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
