// The app icon that follows the theme, on iPhone and iPad: the alternate icons AppIcon-<theme> from
// ios/Assets.xcassets. Built on iOS only, with ARC. iOS shows its own alert after every change and
// refuses one while the app is not in front; UIKit wants the main thread, where SDL runs spindle's loop.

#import <UIKit/UIKit.h>

#include <string>

#include "engine/AppIcon.hpp"
#include "engine/Log.hpp"
#include "render/Theme.hpp"

namespace spindle::platform {

bool setAppIcon(SDL_Window*, const std::string& key) {
    if (!appIconSwitching()) return false;
    if (!key.empty() && !render::themeFromKey(key)) return false;
    NSString* name = key.empty() ? nil : [[NSString alloc] initWithFormat:@"AppIcon-%s", key.c_str()];
    const std::string label = key.empty() ? std::string("the installed icon") : key;
    void (^apply)(void) = ^{
      UIApplication* app = UIApplication.sharedApplication;
      if (!app.supportsAlternateIcons) {
          spindle::log::warn("app icon: this device cannot change the app icon");
          return;
      }
      NSString* now = app.alternateIconName;
      if ((now == nil && name == nil) || [now isEqualToString:name]) return; // already showing: no alert
      [app setAlternateIconName:name
              completionHandler:^(NSError* error) {
                if (error)
                    spindle::log::warn("app icon: iOS refused {}: {}", label, error.localizedDescription.UTF8String);
                else
                    spindle::log::info("app icon: {}", label);
              }];
    };
    if ([NSThread isMainThread])
        apply();
    else
        dispatch_async(dispatch_get_main_queue(), apply);
    return true;
}

} // namespace spindle::platform
