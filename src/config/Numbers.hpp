#pragma once

#include <optional>
#include <string>
#include <string_view>

// Plain numbers in the text files spindle reads and writes (settings.ini, level packs), independent of
// the system locale.
namespace spindle::config {

// A whole number ("12", "+3", "-4"); surrounding spaces are ignored.
std::optional<long long> parseInteger(std::string_view s);
// Plain decimal numbers only ("1.5", "-2", ".25", "3e-2"): no inf, nan or hex. Parsed in the classic
// locale, so a comma-decimal system locale never changes what a file means. (std::from_chars for
// floating point is missing from the C++ libraries of Android's NDK and older Apple SDKs.)
std::optional<double> parseReal(std::string_view s);
// Up to three decimals, trailing zeros dropped ("1.5", "2.0").
std::string formatReal(double v);

} // namespace spindle::config
