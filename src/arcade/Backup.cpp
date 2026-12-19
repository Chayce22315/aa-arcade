#include "arcade/Backup.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <format>
#include <span>

#include "assets/PngInfo.hpp"
#include "gameplay/LevelPack.hpp"

namespace spindle::arcade {
namespace {

constexpr std::string_view kHeader = "spindle-backup";
constexpr std::string_view kFileMark = "@ ";
constexpr std::string_view kLineMark = "| ";
constexpr std::array<std::string_view, 4> kSaveFiles{"progress.ini", "records.ini", "presets.ini", "settings.ini"};
constexpr std::string_view kPackDir = "packs/";
constexpr std::string_view kPackExt = ".pack";

std::string_view trimRight(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The lines of a text with any line ending, trailing spaces and tabs removed.
std::vector<std::string_view> lines(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t end = text.find_first_of("\r\n", pos);
        if (end == std::string_view::npos) end = text.size();
        out.push_back(trimRight(text.substr(pos, end - pos)));
        if (end == text.size()) break;
        pos = end + (text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n' ? 2 : 1);
    }
    return out;
}

// The file part, one entry per line exactly as written, line ends normalised; the checksum covers this.
std::string body(const Backup& b) {
    std::string out;
    for (const BackupFile& f : b.files) {
        out += kFileMark;
        out += f.name;
        out += '\n';
        for (std::string_view l : lines(f.text)) {
            out += kLineMark;
            out += l;
            out += '\n';
        }
    }
    return out;
}

std::uint32_t checksum(std::string_view text) {
    return assets::crc32(std::span(reinterpret_cast<const unsigned char*>(text.data()), text.size()));
}

bool isoDateLike(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (std::size_t i = 0; i < s.size(); ++i)
        if (i != 4 && i != 7 && !std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    return true;
}

} // namespace

const BackupFile* Backup::find(std::string_view name) const {
    for (const BackupFile& f : files)
        if (f.name == name) return &f;
    return nullptr;
}

bool backupNameAllowed(std::string_view name) {
    if (std::find(kSaveFiles.begin(), kSaveFiles.end(), name) != kSaveFiles.end()) return true;
    if (!name.starts_with(kPackDir) || !name.ends_with(kPackExt)) return false;
    const std::string_view stem = name.substr(kPackDir.size(), name.size() - kPackDir.size() - kPackExt.size());
    return !stem.empty() && gameplay::packFileName(stem) == stem;
}

std::string serializeBackup(const Backup& b) {
    const std::string files = body(b);
    std::string out = "; spindle backup: keep this text whole. Import it from extras > backup on another machine.\n";
    out += std::format("{} {}\nmade = {}\nbuild = {}\nchecksum = {:08x}\n", kHeader, kBackupFormat, b.made, b.build, checksum(files));
    out += files;
    return out;
}

std::optional<Backup> parseBackup(std::string_view text, std::string* error) {
    const auto fail = [error](std::string why) -> std::optional<Backup> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (text.size() > kMaxBackupBytes) return fail("the backup is too big");
    const std::vector<std::string_view> all = lines(text);
    std::size_t i = 0;
    while (i < all.size() && !config::trim(all[i]).starts_with(kHeader)) ++i;
    if (i == all.size()) return fail("not a spindle backup");
    {
        const std::string_view head = config::trim(all[i]);
        const std::string_view version = config::trim(head.substr(kHeader.size()));
        int format = 0;
        const auto [p, ec] = std::from_chars(version.data(), version.data() + version.size(), format);
        if (ec != std::errc{} || p != version.data() + version.size()) return fail("not a spindle backup");
        if (format != kBackupFormat) return fail(std::format("backup format {} needs a newer spindle", format));
    }
    ++i;
    Backup b;
    std::optional<std::uint32_t> expected;
    for (; i < all.size() && !all[i].starts_with(kFileMark); ++i) {
        const std::string_view l = config::trim(all[i]);
        if (l.empty() || l.front() == ';') continue;
        const std::size_t eq = l.find('=');
        if (eq == std::string_view::npos) return fail("the backup header is damaged");
        const std::string_view key = config::trim(l.substr(0, eq)), value = config::trim(l.substr(eq + 1));
        if (key == "made") {
            if (!value.empty() && !isoDateLike(value)) return fail("the backup header is damaged");
            b.made = std::string(value);
        } else if (key == "build") {
            b.build = std::string(value.substr(0, 64));
        } else if (key == "checksum") {
            std::uint32_t v = 0;
            const auto [p, ec] = std::from_chars(value.data(), value.data() + value.size(), v, 16);
            if (ec != std::errc{} || p != value.data() + value.size()) return fail("the backup header is damaged");
            expected = v;
        }
    }
    if (!expected) return fail("the backup has no checksum");
    BackupFile* current = nullptr;
    for (; i < all.size(); ++i) {
        const std::string_view l = all[i];
        if (l.starts_with(kFileMark)) {
            const std::string_view name = config::trim(l.substr(kFileMark.size()));
            if (!backupNameAllowed(name)) return fail(std::format("the backup holds an unknown file '{}'", name.substr(0, 40)));
            if (b.find(name)) return fail(std::format("the backup holds '{}' twice", name));
            if (b.files.size() >= kMaxBackupFiles) return fail("the backup holds too many files");
            b.files.push_back({std::string(name), {}});
            current = &b.files.back();
        } else if (l.starts_with(kLineMark) || l == trimRight(kLineMark)) {
            if (!current) return fail("the backup is damaged");
            current->text += l.size() > kLineMark.size() ? l.substr(kLineMark.size()) : std::string_view{};
            current->text += '\n';
        } else if (!l.empty()) {
            break; // the end of the backup (a mail signature, the rest of a chat)
        }
    }
    // body() wrote one "| " line per line of the text, so the text is those lines joined by '\n': the
    // newline after the last one came from the framing.
    for (BackupFile& f : b.files)
        if (f.text.ends_with('\n')) f.text.pop_back();
    if (checksum(body(b)) != *expected) return fail("the backup is damaged (its checksum does not match)");
    return b;
}

std::string backupFileName(std::string_view isoDate) {
    return isoDateLike(isoDate) ? std::format("spindle-backup-{}.txt", isoDate) : std::string("spindle-backup.txt");
}

bool transferableSection(std::string_view section) {
    for (std::string_view s : {"Appearance", "Audio", "Feedback", "Accessibility", "Effects"})
        if (config::equalsIgnoreCase(section, s)) return true;
    return section.size() > 5 && config::equalsIgnoreCase(section.substr(0, 5), "Keys.");
}

namespace {

// Calls fn(section, key, value) for every pair of an INI text.
template <class Fn>
void eachPair(std::string_view ini, Fn fn) {
    std::string section;
    for (std::string_view raw : lines(ini)) {
        const std::string_view l = config::trim(raw);
        if (l.empty() || l.front() == ';' || l.front() == '#') continue;
        if (l.front() == '[') {
            const std::size_t close = l.find(']');
            section = close == std::string_view::npos ? std::string{} : std::string(config::trim(l.substr(1, close - 1)));
            continue;
        }
        const std::size_t eq = l.find('=');
        if (eq == std::string_view::npos || section.empty()) continue;
        fn(std::string_view(section), config::trim(l.substr(0, eq)), config::trim(l.substr(eq + 1)));
    }
}

} // namespace

std::string transferableSettings(std::string_view settingsIni) {
    std::string out;
    std::string at;
    eachPair(settingsIni, [&](std::string_view section, std::string_view key, std::string_view value) {
        if (!transferableSection(section) || key.empty()) return;
        if (!config::equalsIgnoreCase(at, section)) {
            out += std::format("{}[{}]\n", out.empty() ? "" : "\n", section);
            at = std::string(section);
        }
        out += std::format("{} = {}\n", key, value);
    });
    return out;
}

int applyTransferableSettings(config::IniDocument& settings, std::string_view subset) {
    int n = 0;
    eachPair(subset, [&](std::string_view section, std::string_view key, std::string_view value) {
        if (!transferableSection(section) || key.empty()) return;
        settings.set(section, key, value);
        ++n;
    });
    return n;
}

} // namespace spindle::arcade
