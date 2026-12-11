#pragma once

#include <optional>
#include <string_view>

#include "config/Settings.hpp"

// Special events (docs/RULES.md "Christmas"). Pure code, no SDL: the app passes the device's local date
// as "YYYY-MM-DD" (the same string the daily code uses), and [Events] decides whether it counts.
namespace spindle::arcade {

struct CalendarDate {
    int year = 0;
    int month = 0; // 1..12
    int day = 0;   // 1..31
    bool operator==(const CalendarDate&) const = default;
};

// "2026-12-11" -> {2026, 12, 11}; nullopt for anything else (a bad date never switches an event on).
std::optional<CalendarDate> parseCalendarDate(std::string_view iso);

namespace christmas {
inline constexpr int kDoors = 25;      // the advent calendar: one door a day, 1 to 25 December
inline constexpr int kAdventTries = 3; // tries a door is played with
inline constexpr int kUnwrapped = 10;  // presents opened for 'unwrapped'
inline constexpr int kDoorOpener = 5;  // doors cleared for 'door opener'
} // namespace christmas

// The window: 1 December to 6 January (both included), whatever the year.
bool inChristmasWindow(const CalendarDate& date);
// Whether the event is on: forced by on and off, else the window on that date.
bool christmasActive(config::EventSwitch setting, std::string_view isoDate);
// How many advent doors are open (doors 1..n): door N opens on N December and every open door stays
// playable until 6 January. Forced on outside the window opens every door; off (or out of the window
// on auto) opens none.
int adventDoorsOpen(config::EventSwitch setting, std::string_view isoDate);

} // namespace spindle::arcade
