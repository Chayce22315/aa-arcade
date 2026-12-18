# Engineering decisions

Each entry: the decision, then why.

**Original game in the genre, title "spindle".** The core mechanic (needles fired into a turning circle)
is kept; the title, typography, sounds, level designs and presentation are spindle's own, and nothing
implies affiliation with any existing game. The repository keeps its name.

**C++20, MSVC x64 first; MinGW and Linux as secondary toolchains.** MSVC is the Windows reference
compiler and is built in CI; MinGW-w64 cross-compiles the same sources from Linux; Linux builds run the
unit tests and the headless self-test during development.

**SDL 3.4.20 from the official release tarball, pinned by SHA-256, linked statically with a static CRT
(`/MT`).** A cabinet should need one file, not an installer or a redistributable. Pinning the tarball
hash makes the build reproducible; `-DSPINDLE_SYSTEM_SDL3=ON` uses an installed SDL3 instead.

**Lua 5.4.7 vendored.** Small, MIT, no network needed at build time. Taken from the `lua/lua` git tag
`v5.4.7` (lua.org was not reachable from the build environment), minus the interpreter and test files.

**SDL_Renderer with `SDL_RenderGeometry`, no shaders.** The look is white geometry on black. A
one-pixel alpha feather on every edge gives clean anti-aliasing on every SDL backend (Direct3D 11/12,
OpenGL, Vulkan, software) without GLSL or a GPU-specific path. GLSL was listed as optional in the
brief; nothing in this visual style needs it, so it is not used.

**Built-in stroke font.** Text is drawn as polylines with the same anti-aliased lines as the needles:
crisp at any resolution, no font file, no font licence, one consistent minimal style. Lowercase for
the title and descriptive text, uppercase for the classic arcade prompts (INSERT COIN, PRESS START,
CREDIT, GAME OVER).

**Fixed 240 Hz simulation with timestamped input.** Collision and fairness should not depend on the
monitor. 240 Hz keeps a launch quantized to 4.2 ms; event timestamps put each press on the tick it
happened.

**One shared rotor object per round.** Identical rotation on every station is guaranteed by
construction (one object, read by all), not by keeping four copies in sync.

**Exact rotor integration.** Speed changes are piecewise linear, so the angle is integrated exactly
(`v t + a t^2 / 2`) with segment boundaries split inside a tick; results are deterministic for a given
seed.

**Collision by geometry, not by pixels.** A ball in flight is tested against every attached ball with
sub-steps of at most a quarter radius of movement, plus the exact angular threshold at attachment.
Pure functions, unit-tested.

**Levels and bots in Lua, sandboxed.** The brief asks for Lua for bots and gameplay scripting. Each
script gets its own state with only base, math, string and table; no file, OS or module access; a
memory cap; an instruction budget per call; a seeded deterministic `math.random`. C++ validates every
level and enforces the bot rules, so a bad script cannot break fairness or freeze the cabinet.

**Bots see a delayed world.** The reaction delay is applied in C++ (a ring buffer of snapshots); the
script never sees the present or the rotation program, and its only output is a fire press through
the same station input path as a human.

**Rule additions beyond the brief, both documented in RULES.md.** A round timer (a timeout is a failed
attempt), because otherwise an idle player stalls a round forever; and the T11 abandoned-match guard,
because otherwise idle players in a sudden death would tie forever and the cabinet would never return
to attract.

**A disconnect pauses the whole match.** Pausing one station would let the others keep playing on a
shared rotor the missing player could not see; pausing everyone keeps the round identical for all.
Reconnecting the same controller model re-attaches it automatically; a station's keyboard Start also
resumes. `disconnect_action = continue` is available for venues that prefer it.

**Everything essential embedded; one optional, pinned download.** Lua scripts and sounds are compiled
into the executable, so the game runs offline from a single file. The only thing downloaded is the
community controller database, which improves generic-controller support; it is accepted only if its
size and SHA-256 match the pin, written atomically, and the game works without it.

**WinHTTP for the download.** It ships with Windows, uses the system proxy and certificate store, and
adds no dependency. Non-Windows builds have no downloader and say so in the log.

**Portable cabinet files.** settings.ini, bookkeeping.ini and logs live next to the exe; if that folder
is read-only they move to the user's application data folder. All writes are atomic.

**settings.ini is never silently rewritten.** Invalid values fall back to defaults and are reported;
only Save & Exit in the service menu writes the file, keeping the operator's comments.

**Service key as the operator entry point.** F2 opens the menu from any state and freezes the
cabinet; inside the menu, the service key returns to the main page, and on the main page it saves and
exits. A locked cabinet (`exit_hold_seconds = 0`) also ignores window-close requests; Shut Down in the
service menu is then the way out.

**Sound effects synthesized by a Python tool and committed.** Deterministic recipes
(`tools/gen_sfx.py`), checked in CI with `--check`; the build itself never needs Python.

**Self-test drives SDL, not a mock.** Keyboard events go through SDL's event queue and controllers are
SDL virtual joysticks, so hotplug, gamepad type detection, assignment and disconnect handling are the
real code paths. Physical hardware (real pads, Bluetooth, multiple keyboards, monitors, speakers) still
has to be checked on the cabinet.

**Powerups are earned on the circle and only help the one who earns them.** The rings come from the
level script, so every station gets identical rings and identical chances; taking one is a timing
skill (land a needle on it). No effect touches the shared rotation or another station, which keeps
the brief's guarantees: one rotation for all, identical round conditions, independent collisions.
No rings in sudden death, so tie-breaks stay pure.

**One image, generated and committed like the sounds.** The fire meter's flame is the only picture in
spindle: `data/art/flame.png` (128 x 256 RGBA, 12.8 KB). A flame drawn from triangles at meter size
looked like a cone, and a soft orange glow is exactly what a texture does cheaply. It is produced by
`tools/gen_art.py` (stdlib only, deterministic, checked in CI with `--check`), embedded in the exe,
header-checked at boot step 4 (pure `PngInfo`, unit-tested) and turned into a texture at step 8 with
SDL 3.4's built-in `SDL_LoadPNG_IO` (no image library). It is recreated on a render-device reset, and
if it ever fails to load the screens draw a plain glow instead, so it is never required to play.
Textured quads share the shape batch (`Renderer2D::sprite`); a texture change flushes it, which keeps
draw order.

**The fire meter rewards fast, close play and is strong on purpose.** It is the combo the brief asked
for: quick needles chain, close calls count double, a full meter sets the station on fire for 1.5 s
and fire needles burn through whatever they touch. Burning is a real advantage (a player who catches
fire late in a round can often finish it), so the meter is tuned to need sustained risk: 8 points
within 1 s gaps, a touch or a fail empties it, it never fills while burning, and only a cleared round
banks it. Everything is per station (identical conditions for all), there is none in sudden death,
and bots press fire while burning at a human mashing rate rather than the game's minimum interval.
All four values are operator settings and uncalibrated.

**Bots judge gaps by reachability, not by size alone.** On rounds where the circle swings back and
forth, the widest gap can sit where the circle turns around and never reach the launcher; bots that
waited for "the big gap" stalled until the round timer ran out. The bot now records which angles its
own aim (timing error included) actually passes, aims for the best of those, sizes its safety margin
from its own skill, and with patience settles for any spot it can make. A regression test replays
the swing rounds with the seeds that used to stall.

**Phones and tablets are the same game, not a port.** Android and iOS build the same core and
platform layer; only a thin mobile layer differs: a pure touch mapper (`input/TouchZones`), lifecycle
handling, the safe area, the system log, and `engine/Platform.hpp` for the few compile-time branches.
Touch maps to the existing actions (start, fire, service), so the arcade machine, rules and bots never
learn that a phone exists. The four stations stay four columns: a tablet seats four players, a phone
plays one human against bots (tap anywhere). Free play is the phone default because there is no coin
slot; the operator menu hides behind a 3-second hold on the top-left corner, which nobody hits by
accident. A match pauses in the background and waits in the pause menu, so a phone call never costs a
try.

**Android loads SDL as its own library.** SDL's Java side expects `libSDL3.so` next to `libmain.so`, so
Android is the one platform where SDL is linked dynamically. SDL's Java files are vendored at exactly
the pinned SDL version; `GameActivity` only names the libraries, passes test arguments and switches the launcher icon. Builds
are 64-bit (arm64-v8a, x86_64): 32-bit Android was never compiled or tested, so it is not shipped.
Android may destroy and re-create the activity for changes no app can opt out of (the emulator showed
configuration bit `0x80000000`, the assets-path change made when a fresh install is indexed); SDL's
default is to end the process, so `GameActivity` lets SDL run main again instead, and spindle keeps no
state between runs of main.

**On iOS the process ends when main returns.** SDL keeps UIKit's loop alive after main, which would
leave a running app with nothing on screen after an operator shut-down or a finished self-test.

**iOS targets 16.4.** Apple's C++ library marks floating-point `std::format` unavailable before iOS
16.3, and spindle formats numbers everywhere; iOS 16 runs on every iPhone from the iPhone 8 on.

**Phone builds are checked in CI, in emulators.** The Android APK runs the full self-test on an
emulator and the iOS app in a simulator, on every push. Real devices (touch feel, notches, audio
latency, performance) still have to be checked by hand.


**Scores are hidden until the round end.** The round end screen is the reveal: ammo balls type each
total into its circle. Showing a running score during play would spoil that and add another number to
columns that already carry a queue, a fire meter and a clock.

**The round end screen's timeline lives in the core.** `scoring::tallyTiming` decides when each digit
lands, when the lines appear and when the crown moves; the screen draws from it, the arcade machine
times the sounds from it and the tests check it. The match simply stays in its `Tally` phase that long.

**A reserved high score row is never pushed out.** A player who qualifies gets a row under their station
tag at once and then shoots their initials. If someone else qualifies meanwhile, an unreserved row gives
way, even one slightly above the reserved row, so nobody types a name into a row that then vanishes.
Today's tables use the platform's local date, passed in by the app; the core never reads a clock.

**Station keys never auto-repeat; the letter wheel repeats on the tick.** Operating-system key repeat
would also repeat fire, so `HoldRepeat` (0.35 s, then every 0.09 s) repeats left / right in the core.

**Every game mode keeps the shared circle.** The nine modes change only how rounds are scored and how a
match ends; every station still plays the same round on the same rotor at the same moment. That is why
race is "first to clear takes the round" rather than players racing through rounds at their own pace
(which would need one rotor per station), and why sabotage junk and chaos mutators are pure functions
of the round that re-check the level: a station's copy of the round can gain junk needles, never a
different rotation. The mode rules (`gameplay/Modes`) and the vote (`arcade/VoteBox`) are core code
with their own tests; the wheel's spin is drawn from the same function the tests check.

**The vote replaces the join window.** The first start opens one screen where players join and vote;
the clock rules (5 s once everyone voted, a late joiner pushes it back to 5 s) keep it short without
locking anyone out. Votes, ties and the wheel are deterministic for a seed, so they are tested like
the rules.

**Screen feedback never touches the shared circle.** A fail shakes only the failing column (that player
is done for the round), the clear burst, close-call pop and try pip are drawn from match state the core
already keeps (`tryLostTick`, `closeCallTick`), and the iris between screens is purely drawn. Small text
has a minimum size and is bumped up on phones; overlay text sits on a scrim. "Reduce flashes" softens
the fail flash and turns the shakes and sparks off; "player colours" tints each station.

**Haptics are moments from the core, feel from the platform.** The arcade machine emits a `Haptic`
event (what happened, to which station) for human stations only, never in the demo; `arcade/Haptics`
says how long and how strong each moment is on a plain rumble motor. The app routes it: a station with
a gamepad rumbles that pad (`SDL_RumbleGamepad`), a touch player buzzes the phone. Android's vibrator
is SDL's haptic device for `VIBRATOR_SERVICE`, which needs `android.permission.VIBRATE` (a normal
permission, never prompted). SDL has no iPhone haptics, so `engine/ios/HapticsIos.mm` uses UIKit's
impact, notification and selection feedback generators, which feel better than a plain buzz anyway.
Pads are looked up again for each pulse, so a pad unplugged in the middle of a double tap is skipped.

**CPUs have names from the bot script.** Each difficulty in `bot.lua` lists a `names` pool; the bot's
seed picks one, so the same seed always gives the same name. Names are sanitised to lowercase letters
and digits (10 at most), and a script without names falls back to `cpu`.

**Achievements belong to the cabinet.** There are no accounts and initials are not identities, so the
stats and achievements are the machine's, kept apart from the operator's bookkeeping in `progress.ini`.
They are checked every tick from the match's own participant numbers, so a pop-up appears the moment a
threshold is crossed. The plan's third look was an inverted theme; it became comet trails instead,
because inverting means re-colouring every screen while the three looks now each touch one drawing
(the flames, the crown, needles in flight). A hand-edited `progress.ini` cannot switch on a look whose
achievement is not earned.

**"What's new" is shown once per version.** The card's lines are embedded (`data/whats_new.txt`) and the
version that was shown is kept in `bookkeeping.ini`, where clearing the counters leaves it alone.

**The music is synthesized live.** Songs render in the audio callback, so they cost no WAV loops in the
executable and react the moment a player catches fire. The arcade machine only says where the music should
head (`musicCue`: a scene, an intensity from the humans' fire meters, the mode's flavour); the synth
crossfades to that scene's song and fades its layers towards the intensity. It is pure code, so the tests
render every song to check it never clips, stays finite and has no DC offset. The mix is tuned by ear.

**Songs are data, the synth is small (1.2.1).** Each song is a `.song` text (docs/MUSIC.md) of sections,
one chord per bar, and per-instrument step patterns that name chord tones rather than notes where they
can. Chord tones let one pattern serve many bars, let a mode's chord colour apply everywhere, and let the
SPINDLE layer be one short file merged into three songs at load time, following their chords and clock.
The match songs resume after a round end screen instead of starting over, so the music carries the
match; everything else starts at its top. A soft limiter on the music bus keeps the rare peak below 1
without touching the normal mix. Voices that take over a sounding voice keep its level and phase, so a
retriggered bass never clicks.

**Replays record every press, CPUs included.** Re-running the CPUs would make a replay depend on the bot
script and its random numbers staying the same; recording their presses means the match itself (already
deterministic for its seed, config and presses, which the tests check) is all a replay needs. Doubles in
the replay file are written as their bits so nothing is lost to rounding. The build id (version, commit,
level script hash) keeps a replay from playing on a build whose rules might differ; replays are not
re-simulated at boot, which would cost seconds on a phone. A record row loses its reservation token when
the name is typed, so the machine notes at that moment whether the row heads the table. On the attract
loop a replay is cut at 75 s so a long record game does not hold the loop.

**The daily code is a typo check.** Twelve base32 characters hold 60 bits: 16 for the day since
2024-01-01, 24 for the score (the score cap fits) and 20 from SHA-256 of the date and score. Without a
secret it cannot prove anything, and spindle is open source, so the docs say so plainly.

**Scores show during play (1.2).** 1.1 kept scores hidden until the round end screen as a reveal; the
style meter needs a live number next to it, so the total now counts up as you play. The round end screen
still types the total in and shows the breakdown, so the reveal moment stays.

**The style rank replaces the combo multiplier.** Two stacking "play fast" multipliers would double count
the same thing, so the 1.1 combo multiplier (x1 to x2 by fire-meter fill) became the rank multiplier
(x1.0 to x1.9, x3.0 at SPINDLE). The fire meter still fills by quick needles and sets you on fire.

**SPINDLE is untouchable, with a cooldown and a bounce lock.** The buff bounces touches back instead of
costing a try. The self-test found two ways to abuse it: a player who only spammed fire could chain
SPINDLE forever (the bounced needles refilled the meter), and because the round-end safe freezes the buff
between rounds, spamming cleared each round in a fraction of a second and stretched 6 seconds of buff over
about twenty rounds. So after the buff SPINDLE waits 15 seconds of play, and every bounce locks the
launcher for 0.5 s.

**Fire and SPINDLE carry over once.** The round-end safe counts a power down only while its station is
playing. Fire and the SPINDLE buff stop you failing, and a burning or untouchable player who mashes clears
a round in a fraction of a second, so a 1.5 s fire or a 6 s buff would last many rounds (the self-test's
elimination match ran past round 25). They now carry into the next round only once; gold, an armed shield
or ghost and the combo chain carry fully, which is what the safe is for: a power is not wasted because the
round ended.

**Sudden death resets and freezes the style meter.** A tie-break never turns on a buff.

**The SPINDLE lane is drawn through a layer.** The renderer draws the lane into a small render-target
texture and draws it back up with nearest-neighbour sampling under a purple-to-white vertex gradient:
real pixelation without shaders. Where render targets are missing the lane is drawn as usual under the
purple wash, and the log says so.

**Effects are drawn from match state, not spawned as particles (1.2).** Sparks, the close-call arc,
shards, confetti, embers and the crown's sparkles are computed every frame from what the match already
keeps (when a needle stuck, the last close call, when the station failed or cleared) with noise seeded by
the tick. There is no particle list to keep in sync, a replay or the self-test shows exactly the same
effects every time, and nothing in the core changes for the look.

**A sound for most moments, but rank sounds only for humans.** Needles tick up a pentatonic scale with the
combo, each ring has its own pickup, the ready pause counts in, and a touch shatters. The style meter's
rank-up and rank-down chirps play only for human stations (and in the demo): four CPUs climbing ranks
would never stop chirping. The SPINDLE sting plays for everyone; it is rare and it should be heard.

**The songs are coloured per mode.** Whatever plays takes a flavour: blitz is faster, chaos wobbles, the
daily challenge is slower with brighter chords and a swing. A flavour changes on a step boundary so the
beat never stumbles, and swing evens out over each pair of steps, so a bar keeps its length.

**Boss rounds pay double instead of being a separate mode (1.2).** Every 10th round of battle, marathon
and one shot is harder (fast reversals, more needles in, no rings) and every score in it doubles, so a
long run has peaks to aim for. They come from an optional `boss_level` in the level script; without one
the round is ordinary but still doubled. No boss rounds in sudden death: tie-breaks stay plain skill.

**Bounty ends mid-round, the way blitz does.** "First to 20,000" is checked every tick against the live
score, and when someone crosses it every circle stops where it is, exactly as when the blitz clock runs
out (no try lost, no penalty, no clear bonus). Stations are processed in order within a tick, so two
players crossing on the same tick go to the lower station, matching T11.

**The gauntlet moves on every round.** All stations share one rotation, so they cannot be on different
stages: every round is the next stage for everyone, a failed stage costs a try, and the furthest stage
wins. A cabinet keeps the best run per pack. Gauntlet games are not kept as record replays, because the
pack they need may have changed by the time attract shows them.

**Twin is double the risk, magnet only helps.** A twin's opposite spot must be free or the needle misses
(a shield or the SPINDLE buff still bounces it), which makes it a gamble rather than a free needle. A
magnet slides a needle only to a free spot within 12 degrees, so it can save a shot but never cause a
miss. Bots aim twin shots with a twin-aware clearance map (both spots), and take the best pair there is
when time runs short instead of sitting out the round.

**Level packs are plain text in degrees.** Pins, rings and speeds use degrees (and degrees per second),
the same units as `levels.lua`, so a pack is readable and editable by hand; the number parsing ignores
the system locale. Every level goes through the same validation as a scripted round.

**The editor's test play is a real arcade match.** Rather than a second, editor-only game loop, test
play asks the arcade to start a one-human, one-level gauntlet match from the attract screen with every
side effect switched off (credits, bookkeeping, tables, achievements, replays). It is drawn and played
exactly like a game, so what you test is what the gauntlet will play.

**The editor never spins under the cursor by default.** Pins and rings are placed relative to the
circle, which is easiest on a still circle; a "preview turning" row runs the level's rotation when you
want to see it move. The cursor stays relative to the circle either way.

## Deterministic math (1.2.1)

**The simulation computes the same bits on every platform.** Replays already needed the match to be
deterministic on one machine; online play needs a phone and a PC to agree exactly, tick after tick, or
their games drift apart. Three things could make them disagree, and each is closed:

- **libm.** `sin`, `cos` and `asin` from MSVC, glibc, Apple and Bionic differ in their last bits. The
  collision code (the only place the simulation used them) calls `spindle::det` versions instead
  (`src/gameplay/DetMath.hpp`): Cody-Waite range reduction and fixed Taylor polynomials built from
  `+ - * /` and `sqrt` only, all correctly rounded by IEEE 754. They are within about 2 ulp of libm.
  `fmod`, `sqrt`, `floor` and `ceil` are exact everywhere and stay.
- **Fused multiply-add.** clang contracts `a * b + c` into one FMA on arm64 by default, which rounds
  once instead of twice. `cmake/Determinism.cmake` builds every spindle target and the Lua VM with
  `-ffp-contract=off` (`/fp:precise` on MSVC), and configuring fails if a fast-math flag shows up.
  `TestDetMath` pins exact bit patterns, one of which changes under FMA, so a lost flag is caught.
- **Ordering.** The simulation uses no unordered containers, no `std::sort` on ties that matter, and
  Lua level scripts read only arrays (never `pairs()`), whose order Lua randomises per run.

**A gate proves it on every CI platform.** Six CPU matches recorded once (battle, teams, chaos, bounty,
a boss round and gauntlet; `data/determinism/`) are played back and fingerprinted every 240 ticks by
`gameplay::stateHash`, and the fingerprints must equal `data/determinism/golden.txt`. The cases and the
golden file are embedded, so `spindle_tests` runs the gate on Windows, Linux and macOS, and the game's
self-test runs it on the Android emulator and the iOS simulator (arm64), which never run the unit tests.
A gameplay change that is meant to change the game regenerates the golden file (docs/BUILDING.md), and
the diff shows which ticks moved. Android arm64 hardware is not in CI; the iOS simulator covers arm64
clang code generation.


## Christmas event (1.2.1)
**Events follow the local date.** The Christmas window (1 December to 6 January) and the advent doors
(door N on N December) are read from the cabinet's own local date, the same date the daily tables use,
not from a server or UTC. spindle runs offline, so there is nothing else to ask, and a door that opens at
local midnight is what players expect from a calendar on the wall. The date is read once a second, so
the event starts, ends and opens doors on a running cabinet without a restart. `[Events] christmas`
forces it on or off for operators, and for tests: the unit tests and the self-test pin it (off for
everything else, on through a test hook in the Christmas steps), so a December CI run plays exactly
what a July one does. Two machines that disagree about the date (or force the event differently) can
play different matches from one daily code, since the event adds presents to the rings; online play
does not have that problem, because the room plays the host's `christmas` flag (sent with the match
setup, like a replay).

**Determinism is untouched without the event.** The event is a field of the match config. Presents
draw their contents from a random stream of their own (seeded from the match seed and the round), the
level script draws its rings exactly as before when presents are not among the kinds, the state hash
adds a ring's contents only for presents, and a replay writes `christmas = 1` only when it is on. So
every match, replay and fingerprint without the event is bit-for-bit what it was, and
`data/determinism/golden.txt` did not change.

**The event dresses only an unpicked cabinet.** The festive theme and candy cane needles are the event's
look, but a player's own choice wins. Settings could not tell "classic because nobody chose" from "classic
because someone chose it", so the video settings gained `[Display] looks_picked`: 0 until a theme or
needle skin is picked in any picker (service menu, gear options, pause menu), then 1 for good. While it
is 0 and the event runs, the cabinet draws festive with candy canes; the stored theme and skin are not
changed, so when the event ends the cabinet goes back to them by itself. Picking during the event
starts from what is drawn and keeps the other look as drawn, so changing only the needles keeps the
festive theme on screen. Themes and skins are new in 1.2.1, so no earlier settings.ini holds a chosen
look: an upgraded cabinet starts unpicked and dresses up for Christmas, the friendlier default for an
arcade that nobody configures. A hand-edited `theme` without `looks_picked = 1` is drawn festive during
the event; the setting's comment says so.

**The app icon is festive for the whole 1.2.1 release, not by date.** Swapping icons at run time
would show iOS's "you have changed the icon" alert in the middle of play, and on some Android
launchers switching an activity alias removes the home-screen shortcut. A store release is the clean
switch: 1.2.1 ships the festive icon (pine night, a Santa hat, the wreath, candy-cane needles and
peppermints, echoing the event's looks in the game), and the next release sets `APP_ICON` back
to `classic`. (1.3 made the icon follow the theme on request, with those two costs kept small: see
"The app icon follows the theme" below.)

## Online play (1.2.1)

**One human per device.** A room has four seats, and each device fills one of them (the host can add
CPUs). Several people on one cabinet joining a room as several seats would need a second input path
for guests' stations, a per-device seat count in the protocol and a way to tell their names apart,
for a case online play is not for: players in one room play the cabinet locally. One human per device
also makes the counting rules simple: the other devices' players are `SeatKind::Remote` (a human, but
not this device's), so achievements, stats and Game Center credit exactly one local player.

**Online matches never write the local high score tables or replays.** The tables are the cabinet's:
who stood at this machine and how they did. An online match mixes players who were never here, lags
and drops can knock players out, and the tables' initials entry would stall a room that wants its
rematch. Replays have the same problem and one more: a replay is one device's view of presses that
came from four. Stats and achievements do count (they are about this device's player), and finishing
an online match has its own achievement, *long distance*.

**No host migration.** When the host leaves, the room closes and everyone is told "the host left".
The host holds the roster, runs the CPU seats and settles drops; moving that mid-match would mean
agreeing on a new host over the same lossy links the match runs on, re-sending CPU state and replaying
the drop history, for a rare case that a rematch in a new room handles in a few seconds. Joining a
match already running is refused for a similar reason: a newcomer would have to be given the whole
match so far.

**The vote happens in the lobby.** The cabinet's vote screen is a timed, shared screen for players
standing together. Online, each device sets its vote on the lobby's *vote* row (which also marks it
ready), the roster shows everyone's, and the host's *start* counts them, a tie going to the host's
random pick. Nobody waits for a countdown, and the host can still start before everyone has voted.

**The relay runs on Windows too, and loopback sources are limited per port.** A first relay is often
a home PC: no server, no card, and the PC is already on while its owner plays. Docker on Windows
needs WSL2 and a few GB of memory for a program that needs a few MB, so the relay builds as a plain
`.exe` (the same sockets code the game uses, `BCryptGenRandom` for codes and tokens) and each release
ships it with start files. Home PCs often sit behind CGNAT, and a tunnel app on the same PC
(playit.gg and the like) gets around it by forwarding every player from `127.0.0.1`, each on its own
local port. Per-address limits would then count all players as one, so loopback sources are counted
per address and port; the internet cannot send from a loopback address, so this opens nothing to it.

**A Cloudflare relay over WebSocket, next to UDP.** A relay at home is only up while the PC is, and
free UDP hosting without a card barely exists. Cloudflare's Workers Free plan has Durable Objects
(one small server per room, started on demand, idle rooms costing nothing) but takes only HTTP and
WebSocket, not UDP. So the game gained a second transport instead of a second protocol: the same relay
packets, one per binary WebSocket message, and `server/cloudflare` runs `RelayRooms`' rules ported to
TypeScript. Both relays stay: UDP has no head-of-line blocking and no daily budget; the Worker needs
no PC. The free plan counts incoming WebSocket messages (20 to a request, 100,000 requests a day), so
over WebSocket inputs go out 20 times a second instead of 60; rollback hides the extra delay, and it
roughly triples the play time the free plan carries.

**Mbed TLS with the Mozilla roots built in, on every platform.** `wss://` needs TLS on Windows,
Linux, Android and iOS from one SDL-free library. The systems' own stacks differ on each (SChannel,
OpenSSL or none in the NDK, Network.framework) and would mean four code paths to test; Mbed TLS 3.6 LTS
is small, Apache-2.0, built with the rest by CMake, and behaves the same everywhere. Certificates are
checked against Mozilla's root list compiled into the game (`data/certs/cacert.pem`), so trust does
not depend on what a phone's or a PC's store happens to hold, and a connection that does not verify is
refused rather than tolerated. The bundle is refreshed with `tools/update_ca_bundle.py`.

**A dropped WebSocket comes back to its seat.** TCP connections break where UDP just loses a packet
(a phone switching networks, a Cloudflare restart). The relay keeps a seat for the 10 s a silent
player is allowed anyway, and the game reconnects on its own and proves who it is with its token, so a
blip costs a hitch, not the match. Only a close with code 1000, the relay's deliberate end, is final.

## The last update (1.3)

**Twelve modes in the vote, fourteen in storage.** The infinite arcade and boss rush are modes like the
others (rules, tables, records, replays), but the vote, online play, the tourist achievement and the
daily code keep the twelve: `gameplay::kVoteModes` is that list, and storage sized by mode grew to
fourteen. The determinism golden file kept every line it had and gained cases for the two new modes, so
1.2.1's matches still check out bit for bit.

**Saves that older builds can still read.** Records, presets and the championship got files of their
own (`records.ini`, `presets.ini`, `championship.ini`) instead of new sections in old files, and
`progress.ini` only gained keys, which 1.2.1 ignores. All of them go through `writeFileAtomic`. A backup
is one text file with a checksum, and merging one keeps the best of both sides and copies every file it
touches to `.bak` first, because a merge is the one place a mistake would cost someone their medals.

**Share codes are text.** A level or a preset travels as `SPL1-` / `SPP1-` plus base64url, with its
length and a CRC-32 inside, capped at 700 characters: it survives a chat app, a typo is refused instead
of read as another level, and an imported level is checked by the same parser as a pack file.

**Watching needed no relay change.** A watcher is a device in the room with no seat and no stations; the
relay already forwards to every device. Players never wait on a watcher (time sync and drop handling
leave watchers out), and a watcher plays a quarter of a second behind so it never has to roll back.
Nothing was redeployed: the 1.2.1 Worker carries 1.3 rooms unchanged.

**The self-test never opens a share sheet.** On a phone the backup and share code steps would open the
system sheet over the game, and a headless run cannot dismiss it. The self-test switches the sheet off
(`platform::setShareSheet(false)`), so every share falls back to the clipboard, and the steps check the
clipboard instead. A real player always gets the sheet.

**The end credits are data, the logo is code.** `data/credits.txt` is plain lines with a one-character
kind (title, heading, name, text, the logo, the cabinet's numbers, the end), so the words can change
without touching the roll; `arcade::EndCredits` is the roll's pure model (timing, fast forward, the
last card, when leaving is allowed) with unit tests. Pixelated Studios' logo is a list of squares made
by `render::studioLogo()` from the same rules as the approved drawing (a fixed hash for the loose bits,
so it is the same picture on every device), tested square by square, and drawn still and small: a
board that grows finer toward the P would shimmer if it moved.

**The credits key is G.** `C` on the attract screen already opens the advent calendar during the
Christmas event, and that chord is checked before the key bindings, so a credits key on `C` would do
nothing for six weeks a year.

**Game Center stays at twenty.** New achievements on Game Center need ids made in App Store Connect,
which only the owner can do. *goodbye, spindle* and the medal tiers are the cabinet's own until ids
exist; `kGameCenterAchievementCount` keeps the list at the first twenty.

**The platinum theme closes the tiers.** Each lower tier unlocks a cabinet effect; every medal at
platinum, the hardest thing spindle asks for, unlocks a theme of its own. It is drawing only, like every
look, and kept at a 7:1 text contrast like the others (`TestTheme`).

**1.3's own theme is a curtain call.** The last update ends with a bow: red velvet folds, a spotlight
from above and footlights below (`Backdrop::Curtain`, drawn in `menus/screens/Appearance.cpp` with
plain gradients, so it costs a few dozen quads), cream and gold text, and players in stage-light tints,
none of them red. It opens with *goodbye, spindle*, so watching the credits to the end is what earns
it, and it is held to the same contrast floors as every theme (`TestTheme`). That test checks only the
gradient's two ends, so the spotlight and sheen on top are kept faint enough that the brightest spot
(a fold's crest at the top centre) still holds the dim labels at 4.5:1, measured on the self-test's
screenshots. Its icon frames the motif with a stage, so on Android its background layer is drawn at
the motif's scale (`FRAMING_BACKGROUNDS` in `tools/gen_art.py`) to keep the drapes inside the mask.

**The app icon follows the theme, and classic is the installed icon again.** Every icon is drawn by
`tools/gen_art.py` from the same geometry (CI checks the files with `--check`); the installed icon is
whichever theme `render::kDefaultAppIcon` names, which the tool reads from the header, and it went back
from festive to classic because the Christmas event now shows festive through the follow. Which icon is
wanted, and when, is pure (`render::AppIconSync`, unit-tested): the first wish goes at once, a change
only after 1.5 s, because an iPhone shows an alert for every change and a player stepping through
themes should see one. It follows the drawn theme, never a menu's preview, for the same reason.

**Android switches launcher entries, and only as the player leaves.** Android has no API to change an
app's icon; the one way is several launcher entries (`activity-alias`) with one on at a time. The
game's activity became `GameActivity`, and the installed icon's entry kept the old name
`.SpindleActivity`, so home screen shortcuts from earlier versions still open the game. Some launchers
close the app or drop its shortcut when the entry changes, so `AppIcons` switches on the way out
(`onUserLeaveHint`), never during play. The self-test leaves the real icon alone on phones
(`platform::setAppIconSwitching(false)`) and checks the choice instead; CI checks that a fresh install
opens from `.SpindleActivity` and that the iOS app carries all eight alternate icons.
