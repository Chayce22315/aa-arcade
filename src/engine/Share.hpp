#pragma once

#include <string>

// Handing text to the system's share sheet (an online room's code): iOS through UIKit
// (engine/ios/ShareIos.mm), Android through an ACTION_SEND chooser (ShareHelper.java, over JNI).
// Desktops have none: their lobby offers copying the code only.
namespace spindle::platform {

bool shareAvailable();
// Opens the share sheet with `text`; false when it could not be shown (logged).
bool shareText(const std::string& text);

} // namespace spindle::platform
