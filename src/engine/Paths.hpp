#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace spindle {

// Where spindle reads and writes. Portable cabinet layout: everything next to spindle.exe; if that
// folder is not writable (e.g. Program Files) the writable files move to the user pref path.
struct Paths {
    std::filesystem::path base;     // folder of the executable
    std::filesystem::path writable; // settings, bookkeeping, logs, downloaded controller database
    bool portable = true;

    std::filesystem::path settings() const { return writable / "settings.ini"; }
    std::filesystem::path bookkeeping() const { return writable / "bookkeeping.ini"; }
    std::filesystem::path highscores() const { return writable / "highscores.ini"; }
    std::filesystem::path logFile() const { return writable / "logs" / "spindle.log"; }
    std::filesystem::path controllerDb() const { return writable / "gamecontrollerdb.txt"; }
    std::filesystem::path screenshots() const { return writable / "screenshots"; }
    std::filesystem::path progress() const { return writable / "progress.ini"; }
    std::filesystem::path records() const { return writable / "records.ini"; }
    std::filesystem::path presets() const { return writable / "presets.ini"; }
    std::filesystem::path championship() const { return writable / "championship.ini"; }
    std::filesystem::path replay(std::string_view modeKey) const { return writable / "replays" / (std::string(modeKey) + ".txt"); }
    // Level packs made with the editor (or copied in): packs/<file name>.pack.
    std::filesystem::path packs() const { return writable / "packs"; }
    std::filesystem::path pack(std::string_view fileName) const { return packs() / (std::string(fileName) + ".pack"); }
    // The file names of the packs that came from a share code or a backup (the pack browser's "imported").
    std::filesystem::path importedPacks() const { return packs() / "imported.txt"; }
    // Backups (docs/SETTINGS.md "Backups"): made into exports/, read from imports/ (computers; phones
    // use the share sheet and the clipboard).
    std::filesystem::path exports() const { return writable / "exports"; }
    std::filesystem::path imports() const { return writable / "imports"; }
    // Optional operator overrides of the embedded scripts.
    std::filesystem::path levelScriptOverride() const { return base / "data" / "scripts" / "levels.lua"; }
    std::filesystem::path botScriptOverride() const { return base / "data" / "scripts" / "bots" / "bot.lua"; }
    // The same overrides in the writable folder (the only place a phone user can put files).
    std::filesystem::path levelScriptUser() const { return writable / "scripts" / "levels.lua"; }
    std::filesystem::path botScriptUser() const { return writable / "scripts" / "bot.lua"; }
};

// root, when given, replaces both folders (used by --root and the self-test).
Paths resolvePaths(const std::optional<std::filesystem::path>& root);

std::filesystem::path pathFromUtf8(const char* utf8);
std::string pathToUtf8(const std::filesystem::path& p);

} // namespace spindle
