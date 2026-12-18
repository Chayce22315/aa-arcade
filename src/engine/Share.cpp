#include "engine/Share.hpp"

#include <SDL3/SDL.h>

#include "engine/Log.hpp"
#include "engine/Platform.hpp"

#if defined(SDL_PLATFORM_ANDROID)
#include <jni.h>
#endif

namespace spindle::platform {

namespace {
bool g_shareSheet = true;
} // namespace

void setShareSheet(bool enabled) { g_shareSheet = enabled; }
bool shareSheetEnabled() { return g_shareSheet; }

#if defined(SDL_PLATFORM_ANDROID)

bool shareAvailable() { return shareSheetEnabled(); }

// io.itch.chayce22315.spindle.ShareHelper.shareText(Activity, String): an ACTION_SEND chooser.
bool shareText(const std::string& text) {
    if (!shareSheetEnabled()) return false;
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        log::warn("share: no Android activity");
        return false;
    }
    bool ok = false;
    jclass helper = env->FindClass("io/itch/chayce22315/spindle/ShareHelper");
    if (helper) {
        jmethodID share = env->GetStaticMethodID(helper, "shareText", "(Landroid/app/Activity;Ljava/lang/String;)V");
        if (share) {
            jstring jtext = env->NewStringUTF(text.c_str());
            env->CallStaticVoidMethod(helper, share, activity, jtext);
            env->DeleteLocalRef(jtext);
            ok = !env->ExceptionCheck();
        }
        env->DeleteLocalRef(helper);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(activity);
    if (!ok) log::warn("share: the Android share sheet could not be shown");
    return ok;
}

// io.itch.chayce22315.spindle.ShareHelper.shareImage(Activity, String): copies the PNG into the cache
// folder ImageProvider serves, then an ACTION_SEND chooser with its content:// address.
bool shareImage(const std::string& pngPath) {
    if (!shareSheetEnabled()) return false;
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        log::warn("share: no Android activity");
        return false;
    }
    bool ok = false;
    jclass helper = env->FindClass("io/itch/chayce22315/spindle/ShareHelper");
    if (helper) {
        jmethodID share = env->GetStaticMethodID(helper, "shareImage", "(Landroid/app/Activity;Ljava/lang/String;)Z");
        if (share) {
            jstring jpath = env->NewStringUTF(pngPath.c_str());
            ok = env->CallStaticBooleanMethod(helper, share, activity, jpath) == JNI_TRUE;
            env->DeleteLocalRef(jpath);
            ok = ok && !env->ExceptionCheck();
        }
        env->DeleteLocalRef(helper);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(activity);
    if (!ok) log::warn("share: the picture could not be shared");
    return ok;
}

#elif !defined(SDL_PLATFORM_IOS)

bool shareAvailable() { return false; }
bool shareText(const std::string&) { return false; }
bool shareImage(const std::string&) { return false; }

#endif

} // namespace spindle::platform
