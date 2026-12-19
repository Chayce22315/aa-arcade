#pragma once

#include <string>

struct SDL_Window;

// Showing the app icon that follows the theme (render/AppIcon decides which; docs/RULES.md "Themes and
// needle skins"). Desktops change the window's icon; iOS switches to the alternate icon AppIcon-<key>
// (engine/ios/AppIconIos.mm; iOS shows its own alert each time); Android switches the launcher entry
// to the one drawn with ic_launcher_<key> once the player leaves the app (AppIcons.java, over JNI).
namespace spindle::platform {

// On by default. The self-test turns it off on phones: iOS's alert would cover the game, and Android
// must not move the launcher entry of an app under test. Off, setAppIcon does nothing and says so.
void setAppIconSwitching(bool enabled);
bool appIconSwitching();

// Shows the icon named `key`: a theme key, or empty for the installed icon. False when it could not be
// shown (the reason is logged once).
bool setAppIcon(SDL_Window* window, const std::string& key);

// The window icon's picture for `key` (data/art/icons/, embedded on every platform) decodes.
bool appIconPictureLoads(const std::string& key);

} // namespace spindle::platform
