#include "engine/AppIcon.hpp"

#include <SDL3/SDL.h>

#include <format>
#include <memory>
#include <optional>
#include <string>

#include "assets/EmbeddedAssets.hpp"
#include "assets/PngInfo.hpp"
#include "engine/Log.hpp"
#include "render/AppIcon.hpp"
#include "render/Theme.hpp"

#if defined(SDL_PLATFORM_ANDROID)
#include <jni.h>
#endif

namespace spindle::platform {

namespace {

bool g_switching = true;

struct SurfaceDeleter {
    void operator()(SDL_Surface* s) const { SDL_DestroySurface(s); }
};
using SurfacePtr = std::unique_ptr<SDL_Surface, SurfaceDeleter>;

// Only theme keys name icons: anything else is refused before it reaches a path or a platform call.
bool knownKey(const std::string& key) { return key.empty() || render::themeFromKey(key).has_value(); }

SurfacePtr loadPicture(const std::string& key) {
    if (!knownKey(key)) return nullptr;
    const std::string path = std::format("art/icons/{}.png", key.empty() ? render::themeKey(render::kDefaultAppIcon) : std::string_view(key));
    const auto data = assets::findEmbedded(path);
    if (!data || !assets::readPngInfo(*data)) {
        log::warn("app icon: {} is not embedded or is damaged", path);
        return nullptr;
    }
    SDL_IOStream* io = SDL_IOFromConstMem(data->data(), data->size());
    if (!io) {
        log::warn("app icon: {}: {}", path, SDL_GetError());
        return nullptr;
    }
    SurfacePtr surface(SDL_LoadPNG_IO(io, true));
    if (!surface) log::warn("app icon: {}: {}", path, SDL_GetError());
    return surface;
}

} // namespace

void setAppIconSwitching(bool enabled) { g_switching = enabled; }
bool appIconSwitching() { return g_switching; }

bool appIconPictureLoads(const std::string& key) { return loadPicture(key) != nullptr; }

#if defined(SDL_PLATFORM_ANDROID)

// io.itch.chayce22315.spindle.AppIcons.request(String): remembered, and switched when the player leaves.
bool setAppIcon(SDL_Window*, const std::string& key) {
    if (!appIconSwitching() || !knownKey(key)) return false;
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    if (!env) {
        log::warn("app icon: no Java environment");
        return false;
    }
    bool ok = false;
    jclass icons = env->FindClass("io/itch/chayce22315/spindle/AppIcons");
    if (icons) {
        jmethodID request = env->GetStaticMethodID(icons, "request", "(Ljava/lang/String;)V");
        if (request) {
            jstring jkey = env->NewStringUTF(key.c_str());
            env->CallStaticVoidMethod(icons, request, jkey);
            env->DeleteLocalRef(jkey);
            ok = !env->ExceptionCheck();
        }
        env->DeleteLocalRef(icons);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (!ok) log::warn("app icon: the launcher icon could not be requested");
    return ok;
}

#elif !defined(SDL_PLATFORM_IOS)

bool setAppIcon(SDL_Window* window, const std::string& key) {
    if (!appIconSwitching() || !window) return false;
    const SurfacePtr picture = loadPicture(key);
    if (!picture) return false;
    if (SDL_SetWindowIcon(window, picture.get())) return true;
    static bool warned = false; // the same driver refuses every time
    if (!warned) log::warn("app icon: this video driver shows no window icon ({})", SDL_GetError());
    warned = true;
    return false;
}

#endif

} // namespace spindle::platform
