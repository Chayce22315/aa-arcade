#!/usr/bin/env bash
# Installs the debug APK on the running emulator, runs spindle's four-station self-test inside it and
# collects the report, the log and the screenshots.  Usage: android_selftest.sh APK OUTDIR
set -u
APK="$1"
OUT="$2"
PKG=io.itch.chayce22315.spindle
mkdir -p "$OUT"
adb wait-for-device
adb install -r "$APK" || exit 1
adb logcat -c
# A fresh install opens from the installed icon's launcher entry; the themes' entries stay off until the
# app icon follows a theme (AppIcons.java).
entry=$(adb shell cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.LAUNCHER "$PKG" | tr -d '\r' | tail -n 1)
echo "launcher entry: $entry"
if [ "$entry" != "$PKG/.SpindleActivity" ]; then
    echo "::error::the home screen opens $entry, not $PKG/.SpindleActivity"
    exit 1
fi
launch() { adb shell am start -W -n "$PKG/.GameActivity" --es args "--selftest"; }
# Every way spindle's main loop ends: a normal shutdown, or the system closing it while it starts.
ends() { grep -c -E "spindle shutting down|app: closed by the system" <<<"$1"; }
launch

# On a cold emulator the system sometimes closes the activity a second after launch (a system dialog or
# the launcher takes the foreground); spindle then quits cleanly before the self-test runs, while its
# process stays cached, so the process check below never fires. A launch that ends without a result is
# retried with clean app data, up to three launches.
result=""
attempts=1
base=0
for i in $(seq 1 480); do # up to 40 minutes (the self-test runs in real time; emulators are slow)
    sleep 5
    log=$(adb logcat -d 2>/dev/null)
    if grep -q "selftest: PASS" <<<"$log"; then result=PASS; break; fi
    if grep -q "selftest: FAIL" <<<"$log"; then result=FAIL; break; fi
    if [ "$(ends "$log")" -gt "$base" ]; then
        if [ "$attempts" -ge 3 ]; then result=EXITED; break; fi
        echo "launch $attempts ended before the self-test finished; clearing app data and launching again"
        adb shell pm clear "$PKG" >/dev/null 2>&1 || true
        sleep 3
        base=$(ends "$(adb logcat -d 2>/dev/null)")
        attempts=$((attempts + 1))
        launch
        continue
    fi
    if [ "$i" -gt 6 ] && ! adb shell pidof "$PKG" >/dev/null 2>&1; then result=EXITED; break; fi
done
sleep 3

adb logcat -d >"$OUT/logcat.txt"
# The app's private files (settings, log, self-test report and screenshots); readable because debuggable.
adb exec-out run-as "$PKG" tar cf - -C files . >"$OUT/files.tar" 2>/dev/null || true
(cd "$OUT" && tar xf files.tar 2>/dev/null; rm -f files.tar) || true

echo "--- spindle's log (SDL/APP) and SDL's activity messages"
grep -E "SDL/APP|[ /]SDL *:|SDLActivity" "$OUT/logcat.txt" | grep -v "selftest: ok " | tail -n 250
echo "--- relaunches and configuration changes (event log)"
adb logcat -b events -d 2>/dev/null | grep -E -i "relaunch|wm_.*$PKG|am_.*$PKG|configuration_changed" | head -n 60
echo "--- the system's lines about the app"
grep -E "$PKG|GameActivity" "$OUT/logcat.txt" | grep -v AppsFilter | head -n 80
echo "--- Android's view of the app"
grep -E "ActivityTaskManager|ActivityManager|AndroidRuntime|libc *:|DEBUG *:|Fatal|FATAL|$PKG" "$OUT/logcat.txt" | tail -n 120
if [ -f "$OUT/selftest/selftest_report.txt" ]; then cat "$OUT/selftest/selftest_report.txt"; fi
echo "self-test result: ${result:-TIMEOUT} (launches: $attempts)"
[ "$result" = PASS ]
