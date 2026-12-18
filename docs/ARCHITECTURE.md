# Architecture

spindle is one static executable built from two libraries:

- **`spindle_core`** (SDL-free): rules, gameplay, collision, bots, configuration, arcade logic, the
  stroke font and layout maths. Everything here is deterministic and covered by `spindle_tests`
  without a window, a GPU or an audio device.
- **`spindle_platform`** (SDL3): window, renderer, input devices, audio, the boot sequence, screens,
  the service menu and the self-test driver.

Dependency rule: nothing in the core includes SDL. The platform turns SDL into plain data for the core
(input actions, sizes) and turns core state into pixels and sound.

## Modules

| Module | Library | Responsibility |
|---|---|---|
| `engine/` | core: `Log`; platform: the rest | `App` main loop and phone lifecycle (background pause, back button, screen saver), `Boot` (the 10 steps), `Paths` (portable folder, user folder, or the app's data folder on phones), `Platform` (compile-time Android / iOS flags), `Haptics` (gamepad rumble, the Android vibrator through SDL, iPhone haptics through UIKit in `engine/ios/HapticsIos.mm`), `GameServices` + `GameServicesIds` (Game Center on iOS in `engine/ios/GameCenterIos.mm`, a no-op elsewhere; docs/GAME_CENTER.md), `Share` (the room code: the iOS share sheet in `engine/ios/ShareIos.mm`, an Android `ACTION_SEND`), `AppIcon` (the app icon that follows the theme: the window icon, iOS alternate icons in `engine/ios/AppIconIos.mm`, Android launcher entries), `SelfTest`, `Branding` (title, version), RAII SDL handles |
| `config/` | core | `IniDocument` (comment- and order-preserving INI), `AtomicFile` (temp + flush + rename), `Settings` (one schema drives loading, validation, saving and the default file), `Numbers` (locale-independent number parsing for settings and level packs) |
| `assets/` | core: `EmbeddedAssets`, `Sha256`, `PngInfo`, `ControllerDbPin`; platform: `Downloader`, `ControllerDb` | resources compiled into the exe (scripts, sounds, the flame image); PNG header + CRC check; the one optional download (WinHTTP, https only, size-capped, pinned SHA-256) |
| `collision/` | core | pure angular maths: wrap, separation threshold `2 asin(r/L)`, flight-time contact tests, sub-step count |
| `scripting/` | core | `LuaSandbox`: one isolated Lua 5.4 state with base/math/string/table only, a memory cap, an instruction budget per call and a seeded PCG32 `math.random` |
| `gameplay/` | core | `Rotor` (the shared rotation), `Playfield` (one station: placements, flights, collision, powerup effects, fire meter and burning), `Powerups` (ring kinds and constants), `LevelDef` + validation, `LevelScript` (Lua levels and rings with fallback), `MatchRules` (pure T1-T11 decisions), `Scoring` (points, bonuses and the round end screen's timeline), `Modes` (the twelve game modes: rule table, resolvers, junk, mutators, daily seeds, boss rounds), `StyleMeter` (the style rank, SPINDLE and its cooldown), `LevelPack` (the pack text format, the starter pack, `PackLevelProvider`), `Match` (rounds, phases including the tally, tries, elimination, mend, banked combos, scores, the crown, the score log, the round-end safe, the bounty target, forfeits; copyable for rollback), `DetMath` (sin, cos and asin from + - * / and sqrt, the same bits everywhere), `StateHash` (the match fingerprint for the determinism gate and the desync check), `CachingLevelProvider`, `AimGuide` (practice's preview of where a throw lands) |
| `players/` | core | `PlayerManager`: the mode rule and bot fill (stations keep their physical columns) |
| `bots/` | core | `BotBrain` (sandboxed `bot.lua` per bot), `BotController` (delayed observation with its own copy of the needles per moment, since burns remove needles; fire presses only); `bot.lua` keeps a reachability map of the angles its aim passes so swinging circles never stall it, chases the fire meter and mashes while burning |
| `arcade/` | core | `ArcadeMachine` (attract, insert coin, vote, playing, initials, game over), `VoteBox` (mode vote, clock rules, the wheel), `Credits`, `Bookkeeping`, `HighScores` (all-time and today tables, reservations), `InitialsEntry` (the letter wheel), `HoldRepeat`, `Haptics` (which moment feels how; the machine emits them for human stations only), `Progress` (lifetime stats, achievements, unlockable looks, gauntlet bests), `Replay` (record, play back, the text format), `DailyCode` (the daily score code), `LevelEditor` (the editor's model: tools, levels, undo / redo, validation), `GameSounds` (which sound a match moment plays), `PauseMenu`, `Practice` + `PracticeMenu` (the pause menu and practice mode), `Events` + `AdventMenu` (the Christmas window and the advent calendar), `DeterminismGate` (the recorded matches checked against `data/determinism/golden.txt`); 1.3's extras: `ExtrasMenu` (the extras' rows), `Records` (records.ini), `Boards` + `PagesMenu` (records, statistics and story pages as plain lines), `Archives` (data/archives.txt, the cabinet's history, the development notes), `Presets` + `PresetsMenu` (custom matches, presets.ini), `ShareCode` (`SPL1-` / `SPP1-` codes), `Championship` + `ChampionshipMenu` (the knock-out tournament, championship.ini), `PackLibrary` + `PackBrowser` (every pack, sorted, filtered and rated), `Backup` + `BackupMerge` + `BackupMenu` (one text file of a cabinet's saves, and the merge), `Spectate` + `WatchMenu` (the spectator view and the watch page), `Cabinet` + `CabinetEffects` (`[Cabinet]` and `[Effects]`), `ReplayIntegrity` (the service menu's replay check), `EndCredits` (the credits roll's lines and timing, from data/credits.txt); in `spindle_online`: `OnlinePlay` (the online menu, lobby and room flow) and `OnlineLinks` (a match driven by the rollback session) |
| `input/` | core: `Keybinds`, `TouchZones`; platform: `DeviceRegistry`, `InputSystem` | keyboards, gamepads, raw joysticks and touch (columns as stations, the hidden service corner), hotplug, assignment, bindings, timestamped actions |
| `audio/` | core: `Wav`, `SoundId`, `Song`, `Instrument`, `SongPlayer`, `MusicSynth`; platform: `AudioSystem` | WAV parsing and writing; a fixed 16-voice mixer on one SDL audio stream; the live music (docs/MUSIC.md: songs written as `data/music/*.song` text, played by a small synth whose scene, layers and flavour follow the arcade machine's music cue) |
| `render/` | core: `StrokeFont`, `Layout`, `Geometry2D`, `Theme`, `AppIcon` (which app icon a theme wants, and when to change it), `StudioLogo` (Pixelated Studios' logo as a list of squares); platform: `Renderer2D`, `Textures`, `DisplaySetup` | procedural drawing with 1-pixel alpha feathering plus textured quads (the flame) in the same batch, colour themes (greys remapped through the theme's ramp as vertices are written), off-screen layers (lanes, the pause menu's frost), the four-column layout, window and display modes |
| `menus/` | core: `MenuModel`, `AchievementAnim`, `Diagnostics` (the service pages' pure halves); platform: `Screens`, `screens/*`, `ServiceMenu` + `ServicePages`, `LevelEditorScreen` | every cabinet screen (one file each in `menus/screens/`: field, round end screen, initials, attract, lobby, results, pause, practice, online, advent, appearance, achievement icons; 1.3: extras, championship, pages, packs, spectator, connection monitor, end credits) and the operator menu |
| `net/` | `spindle_net` (SDL-free, links the core) | online play (docs/ONLINE.md): the wire format, UDP and in-memory transports, the reliable lobby channel, the lobby messages, `RollbackSession` (prediction, snapshots, replays, drops, hashes) and `OnlineClient` (one device's room, lobby and match), `NetMonitor` (the connection monitor's histories and grade); the pure WebSocket pieces (addresses, upgrade, frames) and `relayTarget` |
| `net/WebSocketTransport` | `spindle_wss` (links `spindle_net` and Mbed TLS) | the WebSocket transport for `ws://` and `wss://` relays: a worker thread with one TCP connection, TLS 1.2+ by Mbed TLS against the built-in Mozilla roots, reconnects with the room's token; `RelayProbe` (the service menu's relay check: name lookup, then a UDP ping or a timed connection) |
| `server/cloudflare/` | (Node, not CMake) | the relay as a Cloudflare Worker with a Durable Object per room, in TypeScript, with its own tests (docs/ONLINE.md "A Cloudflare relay") |
| `server/relay/` | `spindle_relay_core`; the `spindle_relay` server | the relay's room logic without sockets (`RelayRooms`), the same on an in-memory network (`InProcessRelay`), the server's `main`, the real-socket end-to-end check, the container and service files, the Windows start files (`windows/`) |

Phone packaging lives outside `src/`: `android/` (Gradle project, SDL's Java glue, `GameActivity`,
`AppIcons` and a launcher entry per theme's icon) and `ios/` (Info.plist template, asset catalog). CMake builds `libmain.so` for Android
and an app bundle for iOS from the same sources.

## The frame

```
SDL events ──> InputSystem ──(timestamped queue)──┐
                                                  │ drained per tick, by timestamp
fixed 240 Hz tick ────────────────────────────────┘
   ├─ stations lost / restored ──> ArcadeMachine (pause / resume)
   ├─ service menu open?  yes ──> ServiceMenu.update      (cabinet frozen)
   │                      no  ──> ArcadeMachine.tick(input)
   │                                 ├─ coins -> Credits, Bookkeeping
   │                                 ├─ state machine (attract pages, join window, game over timer)
   │                                 └─ Match.tick(fire presses per station)
   │                                       ├─ BotController.think (before the tick, delayed view)
   │                                       ├─ Rotor.advance  (once)
   │                                       ├─ Playfield.step x alive stations (shared rotor motion,
   │                                       │    rings taken -> shield / skip / slim / heat / purge / swift,
   │                                       │    mend -> tries; combo -> on fire -> fire needles burn)
   │                                       └─ MatchRules when every station is done
   └─ events ──> AudioSystem.play, haptics, bookkeeping.ini, highscores.ini, progress.ini (atomic)
render (vsync or frame cap) ──> Screens / ServiceMenu ──> Renderer2D ──> one SDL_RenderGeometry
```

- **Timestep**: the simulation always advances in 1/240 s ticks. Real time is consumed in whole ticks;
  if the machine falls more than 250 ms behind, the backlog is dropped (logged) instead of spiralling.
- **Input timing**: SDL stamps every event with a nanosecond timestamp. Events wait in a queue and are
  released to the tick whose end time they precede, so a press lands on the tick it happened in,
  independent of the frame rate.
- **Rendering**: the latest tick is drawn; the rotor angle is extrapolated by the time since that tick
  (at most 4.2 ms) so motion is smooth at any refresh rate. All geometry of a frame goes out in one
  batched `SDL_RenderGeometry` call (plus one per switch to and from the flame texture).
- **Threads**: the game runs on the main thread. The only other thread is SDL's audio callback, which
  reads clips that never change after boot and a voice table guarded by the audio stream lock;
  volumes are atomics. Online play adds one short-lived thread per relay name lookup (`net::Resolver`),
  which hands back its result and touches nothing else.

## Data and resources

| What | Where it lives | Fallback |
|---|---|---|
| level script `scripts/levels.lua` | embedded; optional override `data/scripts/levels.lua` next to the exe, else `scripts/levels.lua` in the writable folder | override errors -> embedded for that round; embedded errors -> built-in emergency round |
| bot script `scripts/bots/bot.lua` | embedded; optional override `data/scripts/bots/bot.lua` next to the exe, else `scripts/bot.lua` in the writable folder | override rejected at boot if it does not load -> embedded |
| sound effects | embedded WAVs generated by `tools/gen_sfx.py` | a clip that does not parse stays silent (logged) |
| flame image `art/flame.png` | embedded PNG generated by `tools/gen_art.py`; header checked at boot step 4, texture made at step 8 and again after a device reset | a plain procedural glow in its place (logged) |
| font, circles, needles, menus | code | - |
| `gamecontrollerdb.txt` | downloaded once, verified against the pinned SHA-256 | SDL's built-in mappings |
| `settings.ini`, `bookkeeping.ini`, `highscores.ini`, `progress.ini`, `logs/` | next to the exe, else the user folder | defaults / empty counters / empty tables / no progress |
| `replays/<mode>.txt` | the writable folder; written when a record is set, loaded at boot (other builds' are skipped) | the replay is not shown |
| "what's new" `whats_new.txt` | embedded; shown once per version on the attract loop (the version seen is kept in `bookkeeping.ini`) | - |

## Boot

`Boot.cpp` runs the ten steps in order and logs each one (`boot N/10: ...`):

1. check required files and dependencies: settings.ini (created if missing), bookkeeping, write
   access, SDL version and drivers, Lua, presence and hash of the controller database
2. download missing components (only the controller database, only if allowed)
3. verify the download against the pin
4. load resources: controller mappings, level and bot scripts, sounds, key bindings
5. detect the display
6. read the preferred resolution and mode
7. create the window (hidden) in that mode
8. display-dependent resources: renderer and layout
9. initialize the arcade: audio device, bookkeeping, the arcade state machine, the service menu
10. show the window and enter attract mode

A failure that makes the cabinet unusable (no SDL video, no renderer, no Lua) shows a message box and
exits; everything else degrades and is logged (no audio device: silent; no controller database:
built-in mappings).

## Testing

- `spindle_tests` (core): unit tests for every module of the core, including one test per rule
  case T1-T11 and bot matches at every difficulty.
- The determinism gate (`arcade/DeterminismGate`, `gameplay/StateHash`): recorded matches replayed
  against committed fingerprints, in `spindle_tests` and in the self-test, so every platform proves it
  computes the same game (docs/DECISIONS.md "Deterministic math").
- `fuzz/` (clang, `SPINDLE_BUILD_FUZZERS`): libFuzzer harnesses for the parsers of replays, level packs
  and settings.ini, each also checking that what it parsed saves and loads back unchanged (docs/BUILDING.md "Sanitizers and fuzzing").
- `spindle --selftest DIR`: drives the real executable through SDL (pushed keyboard events, SDL virtual
  joysticks for an Xbox-type pad, a PlayStation-type pad and an unmapped arcade stick), across all four
  stations, a disconnect and reconnect, the service menu (changing and saving settings), and the
  T1, T2, T4, T5 and T10 rule cases. It writes screenshots and `selftest_report.txt`, and each
  achievement's icon as a 512 x 512 image in `ach_icons/<key>.bmp` (`tools/run_selftest.py` converts
  them to PNG with the screenshots).
