#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "FuzzCheck.hpp"
#include "gameplay/LevelDef.hpp"
#include "gameplay/LevelPack.hpp"

using namespace spindle;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const gameplay::LevelLimits limits = gameplay::defaultLimits();
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    std::string error;
    const std::optional<gameplay::LevelPack> pack = gameplay::parseLevelPack(text, limits, &error);
    if (!pack) {
        SPINDLE_FUZZ_CHECK(!error.empty());
        return 0;
    }
    SPINDLE_FUZZ_CHECK(!pack->levels.empty());
    SPINDLE_FUZZ_CHECK(pack->levels.size() <= static_cast<std::size_t>(gameplay::kMaxPackLevels));
    SPINDLE_FUZZ_CHECK(gameplay::packFileName(pack->name).size() <= gameplay::kMaxPackName);

    // What the editor saves it has to load again, and saving that gives the same file.
    const std::string saved = gameplay::serializeLevelPack(*pack);
    const std::optional<gameplay::LevelPack> back = gameplay::parseLevelPack(saved, limits, &error);
    SPINDLE_FUZZ_CHECK(back.has_value());
    SPINDLE_FUZZ_CHECK(back->name == pack->name);
    SPINDLE_FUZZ_CHECK(back->levels.size() == pack->levels.size());
    SPINDLE_FUZZ_CHECK(gameplay::serializeLevelPack(*back) == saved);

    gameplay::PackLevelProvider provider(*pack);
    for (int round = 1; round <= provider.size() + 1; ++round) {
        const gameplay::LevelDef level = provider.level(round, 1u, limits.powerups);
        SPINDLE_FUZZ_CHECK(level.launchCount > 0);
    }
    return 0;
}
