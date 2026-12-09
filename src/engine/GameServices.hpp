#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

// The platform's online game services: Game Center on iOS (engine/ios/GameCenterIos.mm), nothing
// elsewhere (docs/GAME_CENTER.md). Every call is fire-and-forget: the service may answer later, on
// another thread, or never; the game never waits on it. No SDL here: the window arrives as a native
// pointer (the UIWindow on iOS).
namespace spindle::platform {

class GameServices {
public:
    virtual ~GameServices() = default;

    // Starts signing in; the service may show its own sign-in screen over nativeWindow. Call once.
    virtual void authenticate(void* nativeWindow) = 0;
    // Signed in: the calls below reach the service (they are dropped while this is false).
    virtual bool available() const = 0;
    // Goes up by one on every successful sign-in (also after a player switch); everything earned is
    // reported again then.
    virtual std::uint64_t signIns() const = 0;
    virtual void reportAchievement(std::string_view id) = 0; // completes it (100 %), no system banner
    virtual void submitScore(std::string_view leaderboard, std::int64_t score) = 0;
    virtual void showDashboard() = 0; // the service's own achievements and leaderboards screen
};

// Game Center on iOS; a service that is never available everywhere else.
std::unique_ptr<GameServices> makeGameServices();

} // namespace spindle::platform
