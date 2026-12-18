#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The pure halves of the service menu's diagnostics pages (docs/SERVICE_MENU.md): formatting, the
// controller database's GUIDs, the audio test signals and the storage scan. No SDL.
namespace spindle::menus {

// ---- formatting
std::string formatBytes(std::uint64_t bytes);                  // "0 B", "512 B", "1.5 KB", "12.0 MB"
std::string shortenMiddle(std::string_view text, std::size_t maxChars); // "/home/.../saves"
std::string formatMs(std::optional<double> ms);                // "-", "0.8 ms", "42 ms"

// ---- controllers
// A joystick GUID as SDL prints it (32 hex digits), lower case, with its CRC (hex digits 4..7) zeroed:
// SDL matches database entries with or without the CRC. Empty when it is not a GUID.
std::string normalizeGuid(std::string_view guid);
// The GUIDs of gamecontrollerdb.txt's mappings for this platform ("Windows", "Linux", ...): lines of
// guid,name,mapping...,platform:X; comments and other platforms' lines are skipped. Normalised.
std::set<std::string> parseControllerDbGuids(std::string_view text, std::string_view platform);
enum class MappingSource { Database, BuiltIn, None };
// Where a device's buttons come from: the database file, SDL's own mappings, or none (a raw joystick).
MappingSource mappingSource(bool gamepad, bool inDatabase);
std::string_view mappingSourceName(MappingSource s);

enum class BatteryState { Unknown, Wired, OnBattery, Charging, Charged, Error };
std::string formatBattery(BatteryState state, int percent); // percent < 0: unknown

// ---- audio
// A test tone and a sweep for the mixer (mono floats at `rate`), each with 10 ms fades so they never click.
inline constexpr double kTestToneHz = 1000.0;
inline constexpr double kTestToneSeconds = 1.0;
inline constexpr double kSweepFromHz = 100.0;
inline constexpr double kSweepToHz = 8000.0;
inline constexpr double kSweepSeconds = 3.0;
inline constexpr float kTestGain = 0.3f;
inline constexpr double kTestFadeSeconds = 0.01;
std::vector<float> makeTestTone(int rate, double hz, double seconds, float gain);
// Exponential: equal time per octave.
std::vector<float> makeSweep(int rate, double fromHz, double toHz, double seconds, float gain);
// "48000 Hz, 512 frames (10.7 ms)"; "unknown" when the rate is not known.
std::string formatAudioFormat(int rate, int frames);

// What the audio page shows (the host fills it in).
struct AudioStats {
    bool open = false;          // a device is playing
    std::string device;
    int deviceRate = 0;         // the device's own format (0 = unknown)
    int deviceFrames = 0;
    int mixRate = 0;            // spindle's mixer
    int voices = 0;
    int busyVoices = 0;
    int lastCallbackFrames = 0; // the last buffer the device asked for
};

// ---- storage
struct StorageEntry {
    std::string name;                  // "settings.ini"
    std::optional<std::uint64_t> bytes; // nullopt: not there
};
struct StorageFolder {
    std::string name; // "packs"
    int files = 0;
    std::uint64_t bytes = 0;
};
struct StorageReport {
    std::string folder;
    std::optional<std::uint64_t> freeBytes;
    std::vector<StorageEntry> files;
    std::vector<StorageFolder> folders;
};
// Sizes of the named files and, for each folder, how many files with the extension it holds and their
// size (a folder that is not there counts none). Free space of the save folder's disk when known.
StorageReport scanStorage(const std::filesystem::path& saveFolder, const std::vector<std::pair<std::string, std::filesystem::path>>& files,
                          const std::vector<std::pair<std::string, std::pair<std::filesystem::path, std::string>>>& folders);

} // namespace spindle::menus
