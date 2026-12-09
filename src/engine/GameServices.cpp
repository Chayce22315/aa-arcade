#include "engine/GameServices.hpp"

#include "engine/Platform.hpp"

// Platforms without a game service (everything but iOS, whose makeGameServices() lives in
// engine/ios/GameCenterIos.mm): a service that never signs in, so every call is dropped.
#if !defined(SDL_PLATFORM_IOS)
namespace spindle::platform {
namespace {

class NoGameServices final : public GameServices {
public:
    void authenticate(void*) override {}
    bool available() const override { return false; }
    std::uint64_t signIns() const override { return 0; }
    void reportAchievement(std::string_view) override {}
    void submitScore(std::string_view, std::int64_t) override {}
    void showDashboard() override {}
};

} // namespace

std::unique_ptr<GameServices> makeGameServices() { return std::make_unique<NoGameServices>(); }

} // namespace spindle::platform
#endif
