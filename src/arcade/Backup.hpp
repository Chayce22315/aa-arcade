#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "config/IniDocument.hpp"

// The spindle backup (docs/SETTINGS.md "Backups"): one plain text file that carries a cabinet's saves to
// another device. Every saved file it holds is written line by line behind "| ", so the file can be
// mailed, pasted into a chat or copied through a phone's clipboard and still be read back: line endings
// and trailing spaces may change on the way, nothing else may (a CRC-32 over the content checks that).
//
//   ; spindle backup ...
//   spindle-backup 1
//   made = 2026-12-17
//   build = 1.3.0+...
//   checksum = 1a2b3c4d
//   @ progress.ini
//   | [Stats]
//   | matches = 12
//   @ packs/my-pack.pack
//   | name = my pack
//
// Pure: no files. The app gathers the texts and writes what an import returns.
namespace spindle::arcade {

inline constexpr int kBackupFormat = 1;
inline constexpr std::size_t kMaxBackupBytes = 4u * 1024u * 1024u;
inline constexpr std::size_t kMaxBackupFiles = 64;

struct BackupFile {
    std::string name; // "progress.ini", "records.ini", "presets.ini", "settings.ini" or "packs/<file>.pack"
    std::string text;
    bool operator==(const BackupFile&) const = default;
};

struct Backup {
    std::string made;  // YYYY-MM-DD or empty
    std::string build; // the build that wrote it (shown; an import does not require a match)
    std::vector<BackupFile> files;
    const BackupFile* find(std::string_view name) const;
    bool operator==(const Backup&) const = default;
};

// A file name a backup may carry: one of the save files, or a pack under packs/ named like
// gameplay::packFileName makes them (so an import can never write outside the save folder).
bool backupNameAllowed(std::string_view name);

std::string serializeBackup(const Backup& b);
// Accepts what serializeBackup wrote after a trip through a clipboard or a mail client: CRLF or CR line
// ends, trailing spaces, text before the header and after the last file. Refuses anything else with a
// reason in *error.
std::optional<Backup> parseBackup(std::string_view text, std::string* error = nullptr);

// "spindle-backup-2026-12-17.txt" (no date: "spindle-backup.txt").
std::string backupFileName(std::string_view isoDate);

// The settings a backup carries to another device: looks, sound, feedback, accessibility and the
// keyboard keys. Display, cabinet, coin, online and input settings belong to the device and stay.
bool transferableSection(std::string_view section);
// settings.ini cut down to the transferable sections (comments dropped).
std::string transferableSettings(std::string_view settingsIni);
// Copies every key of the transferable sections in `subset` into `settings`; returns how many keys
// were set. Keys of other sections in `subset` are ignored.
int applyTransferableSettings(config::IniDocument& settings, std::string_view subset);

} // namespace spindle::arcade
