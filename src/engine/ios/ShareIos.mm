// The iPhone share sheet (UIActivityViewController) for an online room's code and the story card. Built
// on iOS only, with ARC. UIKit wants the main thread; SDL runs spindle's loop there, and anything else is
// sent to it.

#import <UIKit/UIKit.h>

#include <string>

#include "engine/Log.hpp"
#include "engine/Share.hpp"

namespace {

UIViewController* topController() {
    UIWindow* window = nil;
    for (id scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) continue;
        UIWindowScene* windowScene = scene; // id converts without a cast (-Wold-style-cast)
        for (UIWindow* w in windowScene.windows)
            if (w.isKeyWindow) window = w;
    }
    UIViewController* vc = window.rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    return vc;
}

} // namespace

namespace spindle::platform {

bool shareAvailable() { return shareSheetEnabled(); }

bool shareText(const std::string& text) {
    if (!shareSheetEnabled()) return false;
    NSString* body = [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
    if (!body) return false;
    void (^show)(void) = ^{
      UIViewController* top = topController();
      if (!top) {
          spindle::log::warn("share: no window to show the share sheet over");
          return;
      }
      UIActivityViewController* sheet = [[UIActivityViewController alloc] initWithActivityItems:@[ body ] applicationActivities:nil];
      // iPad: the sheet is a popover and needs an anchor (the top of the screen, middle).
      sheet.popoverPresentationController.sourceView = top.view;
      sheet.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(top.view.bounds), 0, 1, 1);
      [top presentViewController:sheet animated:YES completion:nil];
    };
    if ([NSThread isMainThread])
        show();
    else
        dispatch_async(dispatch_get_main_queue(), show);
    return true;
}

bool shareImage(const std::string& pngPath) {
    if (!shareSheetEnabled()) return false;
    NSString* path = [[NSString alloc] initWithBytes:pngPath.data() length:pngPath.size() encoding:NSUTF8StringEncoding];
    if (!path) return false;
    UIImage* image = [UIImage imageWithContentsOfFile:path];
    if (!image) {
        spindle::log::warn("share: cannot read the picture {}", pngPath);
        return false;
    }
    void (^show)(void) = ^{
      UIViewController* top = topController();
      if (!top) {
          spindle::log::warn("share: no window to show the share sheet over");
          return;
      }
      UIActivityViewController* sheet = [[UIActivityViewController alloc] initWithActivityItems:@[ image ] applicationActivities:nil];
      sheet.popoverPresentationController.sourceView = top.view;
      sheet.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(top.view.bounds), 0, 1, 1);
      [top presentViewController:sheet animated:YES completion:nil];
    };
    if ([NSThread isMainThread])
        show();
    else
        dispatch_async(dispatch_get_main_queue(), show);
    return true;
}

} // namespace spindle::platform
