package io.itch.chayce22315.spindle;

import android.app.Activity;
import android.content.ComponentName;
import android.content.pm.PackageManager;
import android.util.Log;

/**
 * The launcher icon that follows the theme (docs/RULES.md "Themes and needle skins"). Each icon is a
 * launcher entry in AndroidManifest.xml: the installed icon keeps the name .SpindleActivity, so home
 * screen shortcuts made before 1.3 keep working, and each theme has a .Launcher_<theme> entry drawn with
 * ic_launcher_<theme>, off until it is wanted. Native code asks with request() (engine/AppIcon.cpp); the
 * entries are switched when the player leaves the app (GameActivity).
 */
public final class AppIcons {
    private static final String TAG = "spindle";
    private static final String DEFAULT_ENTRY = "SpindleActivity";
    // Every theme key (src/render/Theme.cpp), each with a launcher entry and its art (tools/gen_art.py).
    private static final String[] THEMES = {"classic", "midnight", "paper", "sunset", "phosphor", "festive", "spindle", "platinum",
            "curtain_call"};
    private static final Object LOCK = new Object();
    private static String pending; // guarded by LOCK; null = nothing asked for since the last switch

    private AppIcons() {}

    /** From native code, on SDL's thread: a theme key, or "" for the installed icon. */
    public static void request(String key) {
        if (key == null || !(key.isEmpty() || known(key))) {
            Log.w(TAG, "app icon: no launcher entry for " + key);
            return;
        }
        synchronized (LOCK) {
            pending = key;
        }
    }

    /** Switches to the icon asked for last, if any. Entries already in the right state are left alone. */
    static void applyPending(Activity activity) {
        final String key;
        synchronized (LOCK) {
            key = pending;
            pending = null;
        }
        if (key == null) return;
        final PackageManager pm = activity.getPackageManager();
        final String wanted = key.isEmpty() ? DEFAULT_ENTRY : "Launcher_" + key;
        // The wanted entry goes on first, so the app is never left without one.
        set(activity, pm, wanted, true);
        if (!wanted.equals(DEFAULT_ENTRY)) set(activity, pm, DEFAULT_ENTRY, false);
        for (String theme : THEMES) {
            final String entry = "Launcher_" + theme;
            if (!entry.equals(wanted)) set(activity, pm, entry, false);
        }
        Log.i(TAG, "app icon: launcher entry " + wanted);
    }

    private static boolean known(String key) {
        for (String theme : THEMES)
            if (theme.equals(key)) return true;
        return false;
    }

    private static void set(Activity activity, PackageManager pm, String entry, boolean on) {
        // Entries are named in the manifest relative to the code's package (the Gradle namespace), which
        // need not be the installed package's name.
        final String className = AppIcons.class.getName();
        final String cls = className.substring(0, className.lastIndexOf('.') + 1) + entry;
        final ComponentName component = new ComponentName(activity.getPackageName(), cls);
        try {
            final int state = pm.getComponentEnabledSetting(component);
            final boolean onNow = state == PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                    || (state == PackageManager.COMPONENT_ENABLED_STATE_DEFAULT && entry.equals(DEFAULT_ENTRY));
            if (onNow == on) return;
            pm.setComponentEnabledSetting(component,
                    on ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED : PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                    PackageManager.DONT_KILL_APP);
        } catch (IllegalArgumentException | SecurityException e) {
            Log.w(TAG, "app icon: cannot switch " + cls + ": " + e);
        }
    }
}
