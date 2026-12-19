#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "arcade/Backup.hpp"

// Making a backup from a cabinet's saves, and merging one into them (docs/SETTINGS.md "Backups").
// Merging keeps the best of both sides where both can be kept: every achievement and the higher medal
// tier, the better of each record, the larger of each lifetime counter. Presets and the transferable
// settings are taken from the backup, and its packs are added (renamed when a file name is taken).
// Pure: the app reads the files into SaveTexts, shows summary(), then writes what changed.
namespace spindle::arcade {

// A cabinet's saves as text ("" for a file that is not there).
struct SaveTexts {
    std::string progress; // progress.ini
    std::string records;  // records.ini
    std::string presets;  // presets.ini
    std::string settings; // the whole settings.ini
    std::vector<BackupFile> packs; // name = the file name without folder or ".pack" ("my-pack")
    bool operator==(const SaveTexts&) const = default;
};

// Everything a backup carries from these saves: progress, records, presets, the transferable settings
// and every pack (up to kMaxBackupFiles in all).
Backup makeBackup(const SaveTexts& saves, std::string made, std::string build);

struct BackupMerge {
    // The new text of each save file the import changes (nullopt: that file stays as it is).
    std::optional<std::string> progress, records, presets, settings;
    std::vector<BackupFile> newPacks; // packs to add: name is the free file name, text the pack

    // What changes, for the page that asks before it happens.
    int achievementsEarned = 0; // achievements the backup has and this cabinet does not
    int tiersRaised = 0;        // medals that go up a tier (a new achievement's bronze included)
    int statsRaised = 0;        // lifetime counters that go up
    int recordsImproved = 0;    // records the backup holds better ones of
    int settingsChanged = 0;    // transferable settings that take the backup's value
    std::optional<std::size_t> backupPresets; // the backup's presets (they replace these), when it has any
    int packsAdded = 0, packsRenamed = 0, packsAlreadyHere = 0, packsBroken = 0;

    bool changes() const;
    // One line per kind of save ("achievements: 3 more earned, 4 medals up").
    std::vector<std::string> summary() const;
    // The saves as they are after the import (what the app writes, for tests and checks).
    SaveTexts applied(const SaveTexts& current) const;
};

// What importing `backup` into `current` changes. Every text is read with the same rules as at boot,
// so a damaged file in the backup counts as empty and a broken pack is skipped (counted in packsBroken).
// A pack whose levels are already here under the same file name is not added again, so importing the
// same backup twice changes nothing the second time.
BackupMerge planBackupImport(const Backup& backup, const SaveTexts& current);

} // namespace spindle::arcade
