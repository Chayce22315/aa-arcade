// Game Center through GameKit (docs/GAME_CENTER.md). Built on iOS only, with ARC. GameKit answers on
// whatever thread it likes: the state the game reads is atomic, UIKit work goes to the main queue, and
// nothing here ever makes the game loop wait. Achievements are reported without the system banner
// (spindle shows its own animation); scores go to the mode's leaderboard.

#import <GameKit/GameKit.h>
#import <UIKit/UIKit.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "engine/GameServices.hpp"
#include "engine/Log.hpp"

// Closes the Game Center dashboard when the player is done with it.
@interface SpindleGameCenterDismisser : NSObject <GKGameCenterControllerDelegate>
@end

@implementation SpindleGameCenterDismisser
- (void)gameCenterViewControllerDidFinish:(GKGameCenterViewController*)controller {
    [controller dismissViewControllerAnimated:YES completion:nil];
}
@end

namespace {

std::atomic<bool> gAvailable{false};
std::atomic<std::uint64_t> gSignIns{0};
__weak UIWindow* gWindow = nil;                // SDL's window; GameKit's screens are shown over it
SpindleGameCenterDismisser* gDismisser = nil; // the dashboard's delegate is weak: kept alive here

void onMain(void (^block)(void)) {
    if ([NSThread isMainThread])
        block();
    else
        dispatch_async(dispatch_get_main_queue(), block);
}

// The view controller on top of SDL's window (a screen GameKit already shows, if any).
UIViewController* topController() {
    UIViewController* vc = gWindow.rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    return vc;
}

NSString* toNsString(std::string_view s) {
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
}

std::string describe(NSError* error) {
    const char* text = error ? error.localizedDescription.UTF8String : nullptr;
    return text ? std::string(text) : std::string("no reason given");
}

class GameCenter final : public spindle::platform::GameServices {
public:
    void authenticate(void* nativeWindow) override {
        UIWindow* window = (__bridge UIWindow*)nativeWindow;
        onMain(^{
          gWindow = window;
          // Called now and again whenever the sign-in state changes (a player switch, back from the
          // background). A view controller means GameKit wants to show its sign-in screen.
          GKLocalPlayer.local.authenticateHandler = ^(UIViewController* signIn, NSError* error) {
            if (signIn) {
                onMain(^{
                  UIViewController* top = topController();
                  if (top)
                      [top presentViewController:signIn animated:YES completion:nil];
                  else
                      spindle::log::warn("gamecenter: no window to show the sign-in screen on");
                });
                return;
            }
            if (GKLocalPlayer.local.isAuthenticated) {
                gAvailable = true;
                ++gSignIns;
                spindle::log::info("gamecenter: signed in");
            } else {
                gAvailable = false;
                spindle::log::info("gamecenter: not signed in ({})", describe(error));
            }
          };
        });
    }

    bool available() const override { return gAvailable; }
    std::uint64_t signIns() const override { return gSignIns; }

    void reportAchievement(std::string_view id) override {
        if (!gAvailable) return;
        NSString* ident = toNsString(id);
        if (!ident) return;
        onMain(^{
          GKAchievement* achievement = [[GKAchievement alloc] initWithIdentifier:ident];
          achievement.percentComplete = 100.0;
          achievement.showsCompletionBanner = NO;
          [GKAchievement reportAchievements:@[ achievement ]
                      withCompletionHandler:^(NSError* error) {
                        if (error) spindle::log::warn("gamecenter: achievement {} not reported ({})", ident.UTF8String, describe(error));
                      }];
        });
    }

    void submitScore(std::string_view leaderboard, std::int64_t score) override {
        if (!gAvailable) return;
        NSString* board = toNsString(leaderboard);
        if (!board) return;
        const NSInteger value = static_cast<NSInteger>(score);
        onMain(^{
          [GKLeaderboard submitScore:value
                             context:0
                              player:GKLocalPlayer.local
                      leaderboardIDs:@[ board ]
                   completionHandler:^(NSError* error) {
                     if (error) spindle::log::warn("gamecenter: score for {} not sent ({})", board.UTF8String, describe(error));
                   }];
        });
    }

    void showDashboard() override {
        if (!gAvailable) return;
        onMain(^{
          UIViewController* top = topController();
          if (!top) return;
          GKGameCenterViewController* dashboard = [[GKGameCenterViewController alloc] initWithState:GKGameCenterViewControllerStateDefault];
          if (!gDismisser) gDismisser = [[SpindleGameCenterDismisser alloc] init];
          dashboard.gameCenterDelegate = gDismisser;
          [top presentViewController:dashboard animated:YES completion:nil];
        });
    }
};

} // namespace

namespace spindle::platform {

std::unique_ptr<GameServices> makeGameServices() { return std::make_unique<GameCenter>(); }

} // namespace spindle::platform
