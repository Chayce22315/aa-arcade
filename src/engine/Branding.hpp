#pragma once

#include <string_view>

#include "spindle/Version.hpp"

namespace spindle {

// The one place the product identity lives. The repository is aa-arcade; the game is spindle.
inline constexpr std::string_view kTitle = "spindle";
// Names the save folder (SDL_GetPrefPath's organization), so it stays "spindle" for good: changing it
// would leave every cabinet's saves behind.
inline constexpr std::string_view kOrganization = "spindle";
// Who made spindle (the end credits, the about lines).
inline constexpr std::string_view kStudio = "Pixelated Studios";
inline constexpr std::string_view kVersion = SPINDLE_VERSION_STRING;
inline constexpr std::string_view kGitCommit = SPINDLE_GIT_COMMIT;
inline constexpr std::string_view kTagline = "a four station needle battle";

} // namespace spindle
