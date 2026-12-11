#include "arcade/Events.hpp"

#include <algorithm>
#include <charconv>

namespace spindle::arcade {
namespace {

bool digits(std::string_view s, int& out) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && end == s.data() + s.size();
}

int daysIn(int year, int month) {
    static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : kDays[month - 1];
}

} // namespace

std::optional<CalendarDate> parseCalendarDate(std::string_view iso) {
    if (iso.size() != 10 || iso[4] != '-' || iso[7] != '-') return std::nullopt;
    CalendarDate d;
    if (!digits(iso.substr(0, 4), d.year) || !digits(iso.substr(5, 2), d.month) || !digits(iso.substr(8, 2), d.day)) return std::nullopt;
    if (d.month < 1 || d.month > 12 || d.day < 1 || d.day > daysIn(d.year, d.month)) return std::nullopt;
    return d;
}

bool inChristmasWindow(const CalendarDate& date) { return date.month == 12 || (date.month == 1 && date.day <= 6); }

bool christmasActive(config::EventSwitch setting, std::string_view isoDate) {
    switch (setting) {
    case config::EventSwitch::On: return true;
    case config::EventSwitch::Off: return false;
    case config::EventSwitch::Auto: break;
    }
    const auto date = parseCalendarDate(isoDate);
    return date && inChristmasWindow(*date);
}

int adventDoorsOpen(config::EventSwitch setting, std::string_view isoDate) {
    if (!christmasActive(setting, isoDate)) return 0;
    const auto date = parseCalendarDate(isoDate);
    if (date && date->month == 12) return std::min(date->day, christmas::kDoors);
    return christmas::kDoors; // 1 to 6 January, or forced on outside the window
}

} // namespace spindle::arcade
