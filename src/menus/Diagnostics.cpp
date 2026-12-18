#include "menus/Diagnostics.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <numbers>
#include <system_error>

namespace spindle::menus {

std::string formatBytes(std::uint64_t bytes) {
    if (bytes < 1024) return std::format("{} B", bytes);
    constexpr const char* kUnits[] = {"KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes) / 1024.0;
    std::size_t unit = 0;
    while (v >= 1024.0 && unit + 1 < std::size(kUnits)) {
        v /= 1024.0;
        ++unit;
    }
    return std::format("{:.1f} {}", v, kUnits[unit]);
}

std::string shortenMiddle(std::string_view text, std::size_t maxChars) {
    if (text.size() <= maxChars) return std::string(text);
    constexpr std::string_view kDots = "...";
    if (maxChars <= kDots.size()) return std::string(kDots.substr(0, maxChars));
    const std::size_t keep = maxChars - kDots.size();
    const std::size_t head = keep / 2, tail = keep - head;
    return std::string(text.substr(0, head)) + std::string(kDots) + std::string(text.substr(text.size() - tail));
}

std::string formatMs(std::optional<double> ms) {
    if (!ms || !std::isfinite(*ms) || *ms < 0.0) return "-";
    if (*ms < 10.0) return std::format("{:.1f} ms", *ms);
    return std::format("{} ms", static_cast<long long>(std::llround(*ms)));
}

std::string normalizeGuid(std::string_view guid) {
    if (guid.size() != 32) return {};
    std::string out(guid);
    for (char& ch : out) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) return {};
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    for (std::size_t i = 4; i < 8; ++i) out[i] = '0';
    return out;
}

std::set<std::string> parseControllerDbGuids(std::string_view text, std::string_view platform) {
    std::set<std::string> out;
    const std::string wanted = "platform:" + std::string(platform);
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        while (!line.empty() && line.front() == ' ') line.remove_prefix(1);
        if (line.empty() || line.front() == '#') continue;
        const std::size_t comma = line.find(',');
        if (comma == std::string_view::npos) continue;
        const std::string guid = normalizeGuid(line.substr(0, comma));
        if (guid.empty()) continue;
        // A line for another platform is not used here; one that names none is used everywhere.
        const std::size_t at = line.find("platform:");
        if (at != std::string_view::npos) {
            std::string_view field = line.substr(at);
            field = field.substr(0, field.find(','));
            if (field != wanted) continue;
        }
        out.insert(guid);
    }
    return out;
}

MappingSource mappingSource(bool gamepad, bool inDatabase) {
    if (!gamepad) return MappingSource::None;
    return inDatabase ? MappingSource::Database : MappingSource::BuiltIn;
}

std::string_view mappingSourceName(MappingSource s) {
    switch (s) {
    case MappingSource::Database: return "gamecontrollerdb.txt";
    case MappingSource::BuiltIn: return "built into SDL";
    case MappingSource::None: return "none (raw joystick)";
    }
    return "none (raw joystick)";
}

std::string formatBattery(BatteryState state, int percent) {
    const std::string pct = percent >= 0 ? std::format(" {}%", std::min(percent, 100)) : std::string();
    switch (state) {
    case BatteryState::Unknown: return "unknown";
    case BatteryState::Wired: return "wired";
    case BatteryState::OnBattery: return "on battery" + pct;
    case BatteryState::Charging: return "charging" + pct;
    case BatteryState::Charged: return "charged";
    case BatteryState::Error: return "cannot tell";
    }
    return "unknown";
}

namespace {

// The 10 ms fade in and out of a test signal.
float fade(std::size_t i, std::size_t n, int rate) {
    const double edge = kTestFadeSeconds * static_cast<double>(rate);
    const double fromStart = static_cast<double>(i), fromEnd = static_cast<double>(n - 1 - i);
    return static_cast<float>(std::clamp(std::min(fromStart, fromEnd) / edge, 0.0, 1.0));
}

std::size_t frames(int rate, double seconds) {
    if (rate <= 0 || !(seconds > 0.0)) return 0;
    return static_cast<std::size_t>(std::llround(static_cast<double>(rate) * seconds));
}

} // namespace

std::vector<float> makeTestTone(int rate, double hz, double seconds, float gain) {
    const std::size_t n = frames(rate, seconds);
    std::vector<float> out(n);
    const double step = 2.0 * std::numbers::pi * hz / static_cast<double>(rate);
    for (std::size_t i = 0; i < n; ++i) out[i] = gain * fade(i, n, rate) * static_cast<float>(std::sin(step * static_cast<double>(i)));
    return out;
}

std::vector<float> makeSweep(int rate, double fromHz, double toHz, double seconds, float gain) {
    const std::size_t n = frames(rate, seconds);
    std::vector<float> out(n);
    if (n == 0 || !(fromHz > 0.0) || !(toHz > 0.0)) return out;
    // Phase of an exponential sweep: 2 pi f0 T / ln(f1/f0) * ((f1/f0)^(t/T) - 1).
    const double ratio = toHz / fromHz;
    const double k = std::log(ratio);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(rate);
        const double phase = std::abs(k) < 1e-9 ? 2.0 * std::numbers::pi * fromHz * t
                                                 : 2.0 * std::numbers::pi * fromHz * seconds / k * (std::pow(ratio, t / seconds) - 1.0);
        out[i] = gain * fade(i, n, rate) * static_cast<float>(std::sin(phase));
    }
    return out;
}

std::string formatAudioFormat(int rate, int framesPerBuffer) {
    if (rate <= 0) return "unknown";
    if (framesPerBuffer <= 0) return std::format("{} Hz", rate);
    return std::format("{} Hz, {} frames ({:.1f} ms)", rate, framesPerBuffer, 1000.0 * framesPerBuffer / rate);
}

StorageReport scanStorage(const std::filesystem::path& saveFolder, const std::vector<std::pair<std::string, std::filesystem::path>>& files,
                          const std::vector<std::pair<std::string, std::pair<std::filesystem::path, std::string>>>& folders) {
    namespace fs = std::filesystem;
    StorageReport r;
    r.folder = saveFolder.generic_string();
    std::error_code ec;
    const fs::space_info space = fs::space(saveFolder, ec);
    if (!ec && space.available != static_cast<std::uintmax_t>(-1)) r.freeBytes = static_cast<std::uint64_t>(space.available);
    for (const auto& [name, path] : files) {
        StorageEntry e{name, std::nullopt};
        ec.clear();
        if (fs::is_regular_file(path, ec)) {
            const auto size = fs::file_size(path, ec);
            if (!ec) e.bytes = static_cast<std::uint64_t>(size);
        }
        r.files.push_back(std::move(e));
    }
    for (const auto& [name, where] : folders) {
        StorageFolder f{name, 0, 0};
        ec.clear();
        if (fs::is_directory(where.first, ec)) {
            for (fs::directory_iterator it(where.first, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code fileEc;
                if (!it->is_regular_file(fileEc) || it->path().extension() != where.second) continue;
                const auto size = it->file_size(fileEc);
                ++f.files;
                if (!fileEc) f.bytes += static_cast<std::uint64_t>(size);
            }
        }
        r.folders.push_back(std::move(f));
    }
    return r;
}

} // namespace spindle::menus
