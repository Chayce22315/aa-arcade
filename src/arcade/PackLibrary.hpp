#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gameplay/LevelDef.hpp"
#include "gameplay/LevelPack.hpp"

// The level packs a cabinet has (docs/RULES.md "Level packs and share codes"): the built-in ones, the
// ones made with the editor and the ones that came from a code or a backup. What the pack browser
// lists, how it sorts and filters them, and how hard a pack looks. Pure: the app reads the files.
namespace spindle::arcade {

enum class PackOrigin { BuiltIn, Mine, Imported };
std::string_view packOriginName(PackOrigin o); // "built in", "mine", "imported"

enum class PackSort { Name, Levels, Difficulty, Date };
inline constexpr int kPackSortCount = 4;
std::string_view packSortName(PackSort s); // "name", "levels", "difficulty", "newest"

enum class PackFilter { All, BuiltIn, Mine, Broken };
inline constexpr int kPackFilterCount = 4;
std::string_view packFilterName(PackFilter f); // "every pack", "built in", "mine", "broken"

// The built-in packs' keys. They are never files in packs/, and a saved or imported pack never takes
// their file names.
inline constexpr std::array<std::string_view, 3> kBuiltInPackFiles{"starter", "finale", "advent"};
bool builtInPackFile(std::string_view file);

// How hard a level or a pack looks, 0 (a plain warm-up) to kMaxDifficulty, from what the level asks
// for: how full the circle ends up, the fastest spin, how often it turns round and how many needles.
// An estimate for sorting and a word on screen, not a promise (uncalibrated weights).
inline constexpr double kMaxDifficulty = 10.0;
double levelDifficulty(const gameplay::LevelDef& level);
// Mostly the average level, partly the hardest one (a pack with one wall in it is not gentle).
double packDifficulty(const gameplay::LevelPack& pack);
// "gentle", "steady", "tough", "fierce" or "brutal".
std::string_view difficultyName(double difficulty);

struct PackEntry {
    std::string file; // the file name without .pack (a built-in's key)
    PackOrigin origin = PackOrigin::Mine;
    std::optional<gameplay::LevelPack> pack; // nullopt: the file does not read as a pack
    std::string error;                       // why not, as parseLevelPack said it ("line 4: ...")
    std::int64_t modified = 0;               // larger is newer (the file's write time; built-ins 0)
    double difficulty = 0.0;                 // packDifficulty, 0 for a broken file
    bool broken() const { return !pack.has_value(); }
    bool builtIn() const { return origin == PackOrigin::BuiltIn; }
    std::string title() const; // the pack's name, or the file name of a broken one
    int levels() const;        // 0 for a broken file
};

// A saved pack's entry from its text (broken when it does not parse within `limits`).
PackEntry packEntryFromText(std::string file, PackOrigin origin, std::string_view text, std::int64_t modified, const gameplay::LevelLimits& limits);
// A built-in pack's entry (broken when the embedded pack is missing).
PackEntry builtInPackEntry(std::string file, std::optional<gameplay::LevelPack> pack);

// The entries a filter shows, in the sort's order, as indices into `entries`. Name: A to Z. Levels:
// most first. Difficulty: gentlest first. Date: newest first. Broken files go last in every sort but
// the name; ties go by name, then file.
std::vector<std::size_t> browseOrder(const std::vector<PackEntry>& entries, PackSort sort, PackFilter filter);

// A pack name whose file name is free: not one of `takenFiles` and not a built-in's. The name itself
// when it is free, else "name 2", "name 3" ... (shortened to fit kMaxPackName). An empty name becomes
// "shared pack".
std::string freePackName(std::string_view name, const std::vector<std::string>& takenFiles);

// packs/imported.txt: the file names of the packs that came from a code or a backup, one a line.
// Lines that are not a pack file name are dropped, and so are repeats.
std::vector<std::string> parseImportedList(std::string_view text);
std::string serializeImportedList(const std::vector<std::string>& files);

} // namespace spindle::arcade
