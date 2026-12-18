#include "arcade/Cabinet.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

#include "gameplay/Match.hpp"

namespace spindle::arcade {
namespace {

constexpr std::string_view kPageNames[kAttractPageCount] = {"title", "what's new", "how to play", "demo", "record game", "high scores", "stats", "christmas card", "archive card"};

std::vector<AttractPage> shownPages(std::string_view setting) { return attractOrder(setting); }

std::string format(const std::vector<AttractPage>& pages) {
    std::vector<std::string> keys;
    keys.reserve(pages.size());
    for (AttractPage p : pages) keys.emplace_back(attractPageKey(p));
    return config::formatAttractPages(keys);
}

} // namespace

std::string_view attractPageKey(AttractPage p) {
    const auto i = static_cast<std::size_t>(p);
    return i < kAttractPageCount ? config::kAttractPageKeys[i] : config::kAttractPageKeys[0];
}

std::string_view attractPageName(AttractPage p) {
    const auto i = static_cast<std::size_t>(p);
    return i < kAttractPageCount ? kPageNames[i] : kPageNames[0];
}

std::optional<AttractPage> attractPageFromKey(std::string_view key) {
    for (std::size_t i = 0; i < kAttractPageCount; ++i)
        if (config::kAttractPageKeys[i] == key) return static_cast<AttractPage>(i);
    return std::nullopt;
}

std::vector<AttractPage> attractOrder(std::string_view setting) {
    auto keys = config::parseAttractPages(setting);
    if (!keys) keys = config::parseAttractPages(config::kDefaultAttractPages);
    std::vector<AttractPage> out;
    for (const std::string& k : *keys)
        if (const auto p = attractPageFromKey(k)) out.push_back(*p);
    return out;
}

namespace {

template <class C>
auto& secondsOf(C& c, AttractPage p) {
    switch (p) {
    case AttractPage::Title: return c.titleSeconds;
    case AttractPage::WhatsNew: return c.whatsNewSeconds;
    case AttractPage::HowTo: return c.howToSeconds;
    case AttractPage::Demo: return c.demoSeconds;
    case AttractPage::Replay: return c.replaySeconds;
    case AttractPage::HighScores: return c.highScoresSeconds;
    case AttractPage::Stats: return c.statsSeconds;
    case AttractPage::Holidays: return c.holidaysSeconds;
    case AttractPage::Archive: return c.archiveSeconds;
    }
    return c.titleSeconds;
}

} // namespace

int& attractSecondsRef(config::Settings::Cabinet& c, AttractPage p) { return secondsOf(c, p); }

double attractSeconds(const config::Settings::Cabinet& c, AttractPage p) { return static_cast<double>(secondsOf(c, p)); }

AttractPage nextAttractPage(const std::vector<AttractPage>& order, std::optional<AttractPage> current,
                            const std::function<bool(AttractPage, bool)>& available) {
    const std::size_t n = order.size();
    if (n == 0) return AttractPage::Title;
    std::size_t start = 0; // the index the search begins at
    bool fromCurrent = false;
    if (current) {
        const auto it = std::find(order.begin(), order.end(), *current);
        if (it != order.end()) {
            start = static_cast<std::size_t>(it - order.begin()) + 1;
            fromCurrent = true;
        }
    }
    // One full round of the order: from the page after the current one back round to the current one.
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t at = start + k;
        const bool wrapped = fromCurrent && at >= n;
        const AttractPage candidate = order[at % n];
        if (available(candidate, wrapped)) return candidate;
    }
    return AttractPage::Title;
}

SecondsRange attractSecondsRange(AttractPage p) {
    if (p == AttractPage::Demo) return {config::kDemoSecondsMin, config::kDemoSecondsMax};
    if (p == AttractPage::Replay) return {config::kReplaySecondsMin, config::kReplaySecondsMax};
    return {config::kPageSecondsMin, config::kPageSecondsMax};
}

std::vector<AttractRow> attractRows(std::string_view setting) {
    const auto shown = shownPages(setting);
    std::vector<AttractRow> rows;
    for (std::size_t i = 0; i < shown.size(); ++i) rows.push_back({shown[i], true, static_cast<int>(i) + 1});
    for (std::size_t i = 0; i < kAttractPageCount; ++i) {
        const auto p = static_cast<AttractPage>(i);
        if (std::find(shown.begin(), shown.end(), p) == shown.end()) rows.push_back({p, false, 0});
    }
    return rows;
}

std::string toggleAttractPage(std::string_view setting, AttractPage p) {
    auto shown = shownPages(setting);
    const auto it = std::find(shown.begin(), shown.end(), p);
    if (it == shown.end())
        shown.push_back(p);
    else if (shown.size() > 1)
        shown.erase(it);
    return format(shown);
}

std::string moveAttractPage(std::string_view setting, AttractPage p, int dir) {
    auto shown = shownPages(setting);
    const auto it = std::find(shown.begin(), shown.end(), p);
    if (it == shown.end() || dir == 0) return format(shown);
    const auto i = static_cast<std::size_t>(it - shown.begin());
    if (dir < 0 && i > 0) std::swap(shown[i], shown[i - 1]);
    if (dir > 0 && i + 1 < shown.size()) std::swap(shown[i], shown[i + 1]);
    return format(shown);
}

std::optional<gameplay::ModeId> demoModeSetting(std::string_view setting) {
    if (setting == "any") return std::nullopt;
    const auto m = gameplay::modeFromKey(setting);
    if (!m) return std::nullopt;
    for (gameplay::ModeId v : gameplay::kVoteModes)
        if (v == *m) return m;
    return std::nullopt;
}

int demoCpuCount(int setting, gameplay::ModeId mode) {
    if (gameplay::modeRules(mode).teams) return gameplay::kMaxStations;
    return std::clamp(setting, kMinDemoCpus, gameplay::kMaxStations);
}

std::string_view titleTagline(std::string_view setting, std::string_view builtIn) {
    if (setting.empty()) return builtIn;
    if (setting == "-") return {};
    return setting;
}

std::string formatClock(int hour, int minute, config::ClockStyle style) {
    if (style == config::ClockStyle::Off || hour < 0 || hour > 23 || minute < 0 || minute > 59) return {};
    if (style == config::ClockStyle::H24) return std::format("{:02}:{:02}", hour, minute);
    const int h12 = hour % 12 == 0 ? 12 : hour % 12;
    return std::format("{}:{:02} {}", h12, minute, hour < 12 ? "am" : "pm");
}

float promptAlpha(config::PromptStyle style, double t) {
    switch (style) {
    case config::PromptStyle::Blink: return std::fmod(t, kBlinkPeriod) < kBlinkPeriod * kBlinkOnShare ? 1.0f : 0.0f;
    case config::PromptStyle::Fast: return std::fmod(t, kFastBlinkPeriod) < kFastBlinkPeriod * kBlinkOnShare ? 1.0f : 0.0f;
    case config::PromptStyle::Pulse: {
        const double wave = 0.5 + 0.5 * std::cos(2.0 * std::numbers::pi * t / kPulsePeriod);
        return kPulseLow + (1.0f - kPulseLow) * static_cast<float>(wave);
    }
    case config::PromptStyle::Steady: return 1.0f;
    }
    return 1.0f;
}

float dimAmount(double idleSeconds, int dimMinutes) {
    if (dimMinutes <= 0) return 0.0f;
    const double since = idleSeconds - static_cast<double>(dimMinutes) * 60.0;
    if (since <= 0.0) return 0.0f;
    return kDimAlpha * static_cast<float>(std::min(1.0, since / kDimFadeSeconds));
}

} // namespace spindle::arcade
