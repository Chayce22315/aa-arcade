# Service / test menu

Press the service key (default `F2`) in any state. The cabinet freezes (a match pauses, coins are not
taken) until the menu is closed.

## Controls

| Key | Default | Action |
|---|---|---|
| menu up / down | `Up` / `Down` | move |
| menu left / right | `Left` / `Right` | change the value |
| menu select | `Return` | open / confirm / change |
| menu back | `Backspace` | back to the main page (on the main page: jump to Save & Exit) |
| service | `F2` | sub-page: back to the main page; main page: save & exit |

Any controller also navigates: D-pad to move and change, south button (A / cross) to select, east
button (B / circle) for back. Cabinets with only player buttons can use P1 start to move down and
P1 fire to select / change.

### On a phone or tablet

There is no service key, so the menu hides behind a gesture: **hold one finger on the top-left corner
of the screen for 3 seconds** (the corner is the top-left 7 % x 12 % of the screen; taps there never
count as game input, so players cannot open it by accident). The menu then shows touch controls:

- tap a row to choose it; tap the chosen row again to open it or run it;
- on the chosen row, tap `<` (the left end of the value) or `>` (the right end) to change the value;
- the **back** button at the top right (or Android's back button) returns to the main page; on the
  main page it jumps to **save & exit**, which you then tap to save and close.

The same gesture works on any touch screen, including a touch monitor on a Windows cabinet.

## Player options (phones)

On a phone or tablet a gear sits in the top-right corner of the attract and insert-coin screens. Tapping
it opens a single **options** page for players: **play online** first (docs/ONLINE.md "Playing online"), then volume, game sounds, menu sounds, theme and needles (with a live preview), reduce flashes,
player colours, **practice** (on free play, from the title: docs/RULES.md "Practice"), **advent calendar** (during
the Christmas event, on free play, from the title: docs/RULES.md "Christmas") and **make levels**
(the level editor, docs/RULES.md "Level editor"). Leaving it (done, back, or the back button) saves. It never shows the operator pages.

During the Christmas event, while no look has been picked, the theme and needles rows read "festive (for
christmas)" and "candy cane (for christmas)": what the cabinet draws. Changing either keeps the other as
drawn and marks the looks as picked (`[Display] looks_picked`), here, on the video page and in the pause menu.

## Pages

| Page | What it does |
|---|---|
| input test | Live state of every station's fire, start, left and right, every system key, every connected device (type, name, assigned station, buttons and axes) and the last input event. Hold back for 1 s or press service to leave. |
| controller assignment | Assignment mode (`auto` / `fixed`), what a disconnect does (`pause` / `continue`), the controller on each station (select, then press any button on the controller to assign it; left clears the station), and "remember these for fixed mode" to store the current controllers' GUIDs. |
| keybinds | Select an action (fire, start, left, right per station, then the cabinet keys), then press the new key. Also "keyboard per station" and, per station, the keyboard it listens to (select, then press any key on that keyboard; left resets it to any keyboard). |
| display test | Square grid, diagonals, the four station circles with moving needles, resolution, renderer, vsync and frame time. |
| video | Resolution (auto or any mode the monitor reports), fullscreen mode, vsync, reduce flashes, player colours, theme and needles (previewed live; a locked one reads "(locked: classic)"), monitor, frame cap; "apply now" previews it. |
| sound test | Plays each sound (including the powerup, shield, ignite and burn sounds); the jukebox ("music: ..." rows) plays each song, the match songs at a few intensities, until chosen again or the page is left; shows the audio device or "unavailable (silent)". |
| volumes | Master, game sounds, coin and menu sounds (heard while changing), attract sound. |
| game settings | Tries, round time limit, rotation speed, needle speed, ready delay, start round, level seed, powerups on/off and each ring type (shield, skip, slim, mend, heat, purge, swift, gold, ghost) on/off, the fire meter on/off, the combo to catch fire, seconds on fire, the combo chain window, the round end screen (full / short / off), and the christmas event (auto, which shows whether it is on today / on / off: `[Events] christmas`). |
| coin settings | Free play, credits per coin, credits per player, max credits, vote time, game over time, initials time, exit hold (0 = locked cabinet). |
| bot settings | Bots with one player, bots with two or more players, bot difficulty, demo difficulty. |
| game modes | Vote time and each of the twelve game modes on/off (with every mode off, battle stays on). The gauntlet's pack is `[Modes] gauntlet_pack` in settings.ini, or set from the level editor. |
| bookkeeping | Coins, service credits, singleplayer and multiplayer games, wins by players and by bots, play time, the last five winners; "clear bookkeeping" (press twice). |
| daily code check | Type a daily score code (position and character) and see the date and score it carries, or "not a valid code". A typo check, not proof. |
| level editor | Opens the level editor (leaves the service menu, saving its changes). See docs/RULES.md "Level editor". |
| progress | Lifetime stats, every achievement (earned, or how to earn it), the unlockable looks (on / off once unlocked, saved at once) and "reset progress" (press twice). Saved in progress.ini. |
| high scores | Every mode's tables (all time and today) with name, score, round and date; "clear high scores" (press twice), which also clears the record replays. Saved in highscores.ini. |
| cabinet | `[Cabinet]` (docs/SETTINGS.md): the attract loop's pages (select shows or hides a page, left / right moves a shown one earlier or later; the loop keeps at least one page), how long each page stays, the demo's mode and CPUs, the title's logo, tagline (built in, none, or the text settings.ini has) and clock, how the start prompt blinks, the insert coin screen's idle wait, dimming after N minutes of untouched attract, the attract sound, and "cabinet defaults" (press twice). |
| effects | `[Effects]` (docs/SETTINGS.md): the medals the cabinet holds, then the score animation, victory, knock-out and screen transition looks. A look still locked reads "locked: N tier medals" (it is drawn as the first until then); with reduce flashes on, a look that is not calm reads "off: reduce flashes". Below, every look with what unlocks it. |
| controller diagnostics | One controller at a time (left / right picks it): its name, GUID, type, serial, station, where its mapping comes from (gamecontrollerdb.txt, built into SDL, or none for a raw joystick), its battery (wired, on battery with the percentage when the device reports it, charging, charged or unknown), the buttons held, the sticks and triggers live (a raw joystick shows its first four axes), and a rumble test (half a second). |
| audio diagnostics | Whether a device is playing, its name and own format (rate, buffer frames and milliseconds), spindle's mixer (44100 Hz mono, 16 voices), the voices busy now and the last buffer the device asked for; a 1 kHz test tone (1 s) and a sweep from 100 Hz to 8 kHz (3 s), both at the master volume. |
| network diagnostics | The relay in use (`[Online] server`, or the one built in). "run check" runs on its own thread, so the screen never waits: it times the relay name's DNS lookup, then a UDP relay gets three pings (the best round trip and how many answered) and a ws:// or wss:// relay a timed visit (TCP, TLS and the relay's HTTP answer to a plain GET; nothing is upgraded and no room is made). The page shows the status, each time, and the last error (kept through later good checks). Nothing runs until asked. |
| storage | The save folder, its disk's free space, each save file's size (or "not saved yet"), and how many level packs, record replays and screenshots there are and their size; "refresh" reads them again. |
| replay check | "run check" plays every saved record game again, headless, a slice at a time (60 match ticks per update, about 60 times real time) so frames never stall, and compares the final scores with the saved ones: ok, mismatch (which player differed), other build (recorded by another version or level script, so not played), or unreadable. |
| reset defaults | Loads all defaults into the menu (press twice); Save & Exit keeps them. |
| save & exit | Applies every change at once (input, audio, display, credits, bots) and writes settings.ini, keeping its comments. |
| exit without saving | Discards every change, including previewed video and volume changes. |
| shut down | Quits spindle (press twice). The only way out of a locked cabinet. |

The footer shows the settings health (number of invalid values in settings.ini, see the log), the
controller database state, and the most recent warning from the log.
