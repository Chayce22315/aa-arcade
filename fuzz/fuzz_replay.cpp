#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "FuzzCheck.hpp"
#include "arcade/Replay.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/Match.hpp"

namespace {

using namespace spindle;

// Enough to get through a round intro and the first launches without making every input slow.
constexpr std::uint64_t kSimTicks = 2400;

gameplay::PackLevelProvider& levels() {
    static gameplay::PackLevelProvider provider([] {
        auto pack = gameplay::starterPack();
        SPINDLE_FUZZ_CHECK(pack.has_value());
        return *pack;
    }());
    return provider;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    const std::optional<arcade::Replay> replay = arcade::Replay::parse(text);
    if (!replay) return 0;

    const std::string saved = replay->serialize();
    const std::optional<arcade::Replay> back = arcade::Replay::parse(saved);
    SPINDLE_FUZZ_CHECK(back.has_value());
    SPINDLE_FUZZ_CHECK(*back == *replay);
    SPINDLE_FUZZ_CHECK(back->serialize() == saved);

    // Whatever a replay file says, the match it describes has to run.
    gameplay::Match match(replay->config, replay->participants, levels());
    arcade::ReplayPlayer player(*replay);
    const std::uint64_t stop = std::min(replay->endTick, kSimTicks);
    while (!match.over() && !player.done(match.tickCount()) && match.tickCount() < stop) match.tick(player.presses(match.tickCount()));
    return 0;
}
