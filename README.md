# spindle

**spindle** is a native Windows software arcade machine: a four-station battle game in the
rotating-circle needle genre. Each station has its own circle; all four circles turn with one shared
rotation, every surviving player gets the same round at the same moment, and the last player standing
wins. Black background, white circles, white needles, nothing else.

The repository is called `aa-arcade`; the game is **spindle**. spindle is an original game inspired by
the minimalist needle-and-circle genre. It uses its own title, typography, sounds and level designs,
contains no assets from any other game, and is not affiliated with or endorsed by the makers of aa,
aa2 or any other title.

## What is in the box

- **Real arcade-machine behaviour**: actual initialization (no fake boot screen), attract mode with a
  live bot demo, virtual coins and credits, joining, a service/test menu, game over, back to attract.
  No desktop main menu and no quit item; solo, practice and free-play games have a pause menu.
- **Four stations** in fixed screen columns. One human is singleplayer, two or more is multiplayer, and
  bots (Lua, sandboxed, same rules as humans) can fill free stations in either mode.
- **Powerups**: rings on the circle (shield, skip, slim, mend, heat, purge, swift, gold, ghost, magnet, twin) that you take by
  landing a needle on them. Same rings for everyone, effects only for whoever takes them, none in
  sudden death ([docs/RULES.md](docs/RULES.md#powerups)).
- **Fire meter**: quick needles fill your flame and close calls count double; when it is full you are
  on fire for 1.5 s and your needles burn through anything they touch
  ([docs/RULES.md](docs/RULES.md#fire-meter)).
- **Twelve game modes, chosen by vote**: battle, marathon, blitz, race, crown, sabotage, teams, chaos,
  daily, one shot, bounty and gauntlet. Players vote on the join screen; a tie spins a wheel. Every 10th
  round of battle, marathon and one shot is a boss round worth double ([docs/RULES.md](docs/RULES.md#game-modes)).
- **Style meter (1.2)**: beside every lane, your live score, a rank from D to SSS that climbs with
  clean, quick play and drains when you stall, and a log of what scored. Fill SSS to reach SPINDLE:
  six seconds untouchable at x3, the lane pixelated and purple. Timed powers wait between rounds
  ([docs/RULES.md](docs/RULES.md#style-meter)).
- **Level editor (1.2)**: make level packs on the cabinet or a phone, test play a level on the spot,
  and play your pack in the gauntlet ([docs/RULES.md](docs/RULES.md#level-editor)).
- **Online with room codes (1.2.1)**: host a room, send the six-letter code to a friend and they join
  your lobby; up to four devices, CPUs for empty seats, emotes and rematches, with rollback netcode
  through a small relay server you host ([docs/ONLINE.md](docs/ONLINE.md#playing-online)).
- **Pause menu and practice (1.2.1)**: the match frozen behind frosted glass, options (volumes, theme)
  and a 3-2-1 back in ([docs/RULES.md](docs/RULES.md#pause)); practice any round or pack level with an
  aim guide, slow motion and a stats panel, recording nothing ([docs/RULES.md](docs/RULES.md#practice)).
- **Themes and needle skins (1.2.1)**: classic, midnight, paper, sunset, phosphor, festive and spindle,
  and neon, candy cane and gold needles ([docs/RULES.md](docs/RULES.md#themes-and-needle-skins)).
- **Christmas (1.2.1)**: 1 December to 6 January: snow, festive looks and music, presents in the rings
  and a 25-door advent calendar ([docs/RULES.md](docs/RULES.md#christmas)). The phone builds of 1.2.1
  also wear a festive app icon.
- **Game Center (1.2.1, iOS)**: achievements and a leaderboard for every mode
  ([docs/GAME_CENTER.md](docs/GAME_CENTER.md)).
- **Score, round end screen and crown**: every round ends with each total shot into its circle digit
  by digit, then total / round / bonus; the round's top scorer takes the crown (and a rainbow circle)
  until someone beats them ([docs/RULES.md](docs/RULES.md#score)).
- **High scores**: all-time and today tables; knocked-out players shoot their initials into their own
  column while the others play on, survivors after the last round ([docs/RULES.md](docs/RULES.md#high-scores)).
- **Phones and tablets**: Android and iOS builds of the same game. Tap your column to join and to fire
  (anywhere, when you play alone against bots), up to four players around one tablet, the pause menu when the
  app goes to the background, layout kept clear of notches ([docs/BUILDING.md](docs/BUILDING.md#android)).
- **Replays**: each mode's record game is kept and replayed on the attract loop before its table;
  daily games give a shareable score code ([docs/RULES.md](docs/RULES.md#replays)).
- **Achievements**: 20 for the machine, from "first pin" to "all wrapped up", each landing as a medal
  with its own icon in your column; several unlock looks (blue flames, a royal crown, comet trails,
  the spindle theme, gold needles) ([docs/RULES.md](docs/RULES.md#achievements)).
- **Live music**: ten songs synthesized as they play, calm on attract, building with the players' fire
  meters, with tracks for boss rounds, practice, the online lobby and Christmas, and a jukebox in the
  sound test ([docs/MUSIC.md](docs/MUSIC.md)).
- **Feel**: phones vibrate (Android and iPhone) and gamepads rumble for each player's own moments:
  needles, close calls, fails, fire, clears, the crown ([docs/SETTINGS.md](docs/SETTINGS.md#feedback)).
- **Input**: built-in, USB and Bluetooth keyboards (optionally one keyboard per station), Xbox,
  PlayStation and generic controllers through SDL3, unmapped joysticks as a fallback, hotplug,
  automatic or fixed assignment, and pause-and-reconnect on disconnect.
- **Everything procedural or embedded**: circles, needles, text (a built-in stroke font) and menus are
  drawn by code. Sounds, Lua scripts and the one image (the fire meter's flame, generated by
  `tools/gen_art.py`) are compiled into `spindle.exe`. The only download is the
  optional community controller database, pinned by SHA-256.
- **settings.ini** with commented defaults, validation and an operator service menu (F2).

## Default controls

| Action | P1 | P2 | P3 | P4 |
|---|---|---|---|---|
| Fire | Left Ctrl | A | Right Ctrl | L |
| Start / join | 1 | 2 | 3 | 4 |
| Left / right (vote, initials) | W / D | J / K | Left / Right | F / H |

Coin `5`, service coin `9`, service menu `F2`, hold `Escape` (2 s) to quit. `P` pauses a solo or
free-play game, `O` opens online play, and on the attract screen with free play on `E` opens the level
editor, `Shift+P` practice and `C` the advent calendar (during Christmas). Controllers: any face
button or shoulder fires, Start joins, Back inserts a coin, the d-pad or left stick picks letters. All of it is configurable in
`settings.ini` or in the service menu.

## Files next to spindle.exe

| File | Purpose |
|---|---|
| `settings.ini` | operator settings, created with comments on first start ([docs/SETTINGS.md](docs/SETTINGS.md)) |
| `bookkeeping.ini` | coin and game counters, recent winners |
| `highscores.ini` | the high score tables (all time and today) |
| `progress.ini` | lifetime stats, achievements and the looks they unlock |
| `replays/` | each mode's record game, replayed on the attract loop |
| `logs/spindle.log` | boot steps, warnings and errors |
| `gamecontrollerdb.txt` | optional, downloaded and verified automatically |

If that folder is not writable (for example under Program Files), these move to the user's
application data folder (`%APPDATA%\spindle\spindle\`).

## Building

Windows, Visual Studio 2022 or newer, CMake 3.25+:

```
cmake --preset msvc-x64-release
cmake --build --preset msvc-x64-release
build\msvc-x64\Release\spindle_tests.exe
build\msvc-x64\Release\spindle.exe
```

The executable is fully static (SDL3, Lua and the C runtime are linked in), so `spindle.exe` alone is
the game. See [docs/BUILDING.md](docs/BUILDING.md) for Android and iOS, MinGW cross-compiling, Linux development builds,
the headless self-test and the developer tools.

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): modules, data flow, timing
- [docs/RULES.md](docs/RULES.md): modes, rounds, tries, elimination and every tie-break case
- [docs/SETTINGS.md](docs/SETTINGS.md): every `settings.ini` key
- [docs/SERVICE_MENU.md](docs/SERVICE_MENU.md): the operator menu
- [docs/MUSIC.md](docs/MUSIC.md): the live music, the song format and the jukebox
- [docs/ONLINE.md](docs/ONLINE.md): playing online, the netcode, and hosting the relay
- [docs/GAME_CENTER.md](docs/GAME_CENTER.md): Game Center IDs and App Store Connect setup
- [docs/DECISIONS.md](docs/DECISIONS.md): engineering decisions and their reasons
- [docs/BUILDING.md](docs/BUILDING.md): toolchains, tests, tools, CI

## Licence

MIT, see [LICENSE](LICENSE). Bundled: Lua 5.4.7 (MIT, `third_party/lua-5.4.7/LICENSE`) and Mozilla's
root certificates (`data/certs/cacert.pem`, MPL-2.0). Fetched at build time: SDL 3.4.20 (zlib licence)
and Mbed TLS 3.6.8 (Apache-2.0).
