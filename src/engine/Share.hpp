#pragma once

#include <string>

// Handing text or a picture to the system's share sheet (an online room's code, the story card): iOS through UIKit
// (engine/ios/ShareIos.mm), Android through an ACTION_SEND chooser (ShareHelper.java, over JNI).
// Desktops have none: their lobby offers copying the code only.
namespace spindle::platform {

// On by default. The self-test turns it off: a share sheet would cover the game on a phone, so every
// function below reports "no share sheet" and callers fall back to the clipboard or the screenshots folder.
void setShareSheet(bool enabled);
bool shareSheetEnabled();

bool shareAvailable();
// Opens the share sheet with `text`; false when it could not be shown (logged).
bool shareText(const std::string& text);
// Opens the share sheet with the PNG at `pngPath` (your spindle story's card); false when it could not
// be shown (logged). Android hands it out through the app's ImageProvider; desktops have none.
bool shareImage(const std::string& pngPath);

} // namespace spindle::platform
