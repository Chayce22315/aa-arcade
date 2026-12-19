#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "config/Settings.hpp"
#include "gameplay/Modes.hpp"

// The operator's cabinet (docs/SETTINGS.md "[Cabinet]"): which attract pages show, in what order and
// for how long, the demo, the title's look and what idling does. Pure: the machine and the screens ask.
namespace spindle::arcade {

enum class AttractPage { Title, WhatsNew, HowTo, Demo, Replay, HighScores, Stats, Holidays, Archive };
inline constexpr std::size_t kAttractPageCount = 9;
static_assert(config::kAttractPageKeys.size() == kAttractPageCount, "every attract page has a settings name");

std::string_view attractPageKey(AttractPage p);  // "high_scores"
std::string_view attractPageName(AttractPage p); // "high scores" (the service menu)
std::optional<AttractPage> attractPageFromKey(std::string_view key);

// The [Cabinet] attract_pages setting as pages; the default loop when the text is not a valid list.
std::vector<AttractPage> attractOrder(std::string_view setting);

// How long a page stays (demo and replay: the longest they play; they end sooner with their match).
double attractSeconds(const config::Settings::Cabinet& c, AttractPage p);
int& attractSecondsRef(config::Settings::Cabinet& c, AttractPage p);
struct SecondsRange {
    int lo = 0;
    int hi = 0;
};
SecondsRange attractSecondsRange(AttractPage p); // the limits settings.ini allows

// The page after `current` in `order` that is available now, wrapping round; the title when none is.
// `current` not in the order (or nullopt) starts from the first page. available(page, wrapped): wrapped
// is true once the search went past the end of the order (a new pass of the loop).
AttractPage nextAttractPage(const std::vector<AttractPage>& order, std::optional<AttractPage> current,
                            const std::function<bool(AttractPage, bool)>& available);

// The service menu's editor of attract_pages: every page once, the shown ones first in their order.
struct AttractRow {
    AttractPage page = AttractPage::Title;
    bool shown = false;
    int position = 0; // 1.. among the shown pages, 0 when hidden
    bool operator==(const AttractRow&) const = default;
};
std::vector<AttractRow> attractRows(std::string_view setting);
// Shows a hidden page (at the end of the loop) or hides a shown one; the last shown page stays.
std::string toggleAttractPage(std::string_view setting, AttractPage p);
// Moves a shown page earlier (dir < 0) or later (dir > 0) in the loop; hidden pages do not move.
std::string moveAttractPage(std::string_view setting, AttractPage p, int dir);

// The demo: the mode it plays (nullopt = an enabled one at random) and how many CPUs (teams seats four).
std::optional<gameplay::ModeId> demoModeSetting(std::string_view setting);
int demoCpuCount(int setting, gameplay::ModeId mode);
inline constexpr int kMinDemoCpus = config::kDemoCpusMin;

// The title's line under the logo: the built-in one, none ("-"), or the operator's text.
std::string_view titleTagline(std::string_view setting, std::string_view builtIn);
// "21:07" or "9:07 pm"; empty when the clock is off or the time is not a time.
std::string formatClock(int hour, int minute, config::ClockStyle style);
// How visible the start line is at time t (0..1). Blink is 1.2's on/off blink.
float promptAlpha(config::PromptStyle style, double t);
inline constexpr double kBlinkPeriod = 1.0;
inline constexpr double kFastBlinkPeriod = 0.4;
inline constexpr double kBlinkOnShare = 0.62; // the share of a period the line is on
inline constexpr double kPulsePeriod = 1.6;
inline constexpr float kPulseLow = 0.25f;

// Dimming: after dimMinutes of an untouched attract loop the screen fades to this much black over
// kDimFadeSeconds; any input brings it back at once. 0 minutes = never.
inline constexpr float kDimAlpha = 0.65f;
inline constexpr double kDimFadeSeconds = 2.0;
float dimAmount(double idleSeconds, int dimMinutes);

} // namespace spindle::arcade
