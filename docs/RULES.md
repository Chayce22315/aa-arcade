# spindle rules

## The circle

Each station has its own circle. A needle is fired upward from the launcher below the circle; when its
ball reaches the circle it sticks there and turns with the circle. Two balls must never touch. A round
can start with needles already in the circle. A station clears the round when its last needle is
placed. The numbered balls below the circle count down the needles left.

Needles in flight are checked continuously against every needle already in the circle (sub-stepped so
nothing moves more than a quarter of a ball radius between checks), and once more at the moment of
attachment: two balls at the needle length L with radius r touch when their angular gap is below
`2 * asin(r / L)`.

## One rotation for everyone

A round has exactly one rotor. It advances once per simulation tick (240 per second) and every
station reads that same state, so speed and direction are identical on all four circles at every tick.
The rotation can change during a round (reversals, surges, pauses) according to the level script, but
always for everyone at once. Every alive station receives the identical round definition (needles
already placed, needles to place, rotation program, seed) at the same moment.

Each station keeps its own placements, its own needles in flight and its own collision result.

## Joining and the vote

The first player to press start (with a credit) opens the **vote screen**. Others join by pressing
start in their own column while it runs; joining costs a credit as before. Nobody can join once the
match has started.

- Nine game mode cards are shown (only the ones the operator switched on). Each joined player has a
  cursor (P1-P4): **left / right** move it, **fire** (or start) votes for the card under it. A vote can
  be changed until the clock runs out. CPUs do not vote.
- The clock is `[Arcade] vote_seconds` (30 s). Once every joined player has voted it drops to 5 s; a
  player joining in the last 5 s pushes it back to 5 s so they still get a vote.
- The mode with the most votes wins. **A tie spins the wheel**: the tied modes are equal slices (50/50
  for two), a needle shoots up and the slice it sticks in wins. Nobody voting puts every mode on it.
- The chosen mode's card shows for 2 s, then the match starts.
- With only one mode switched on, the screen is for joining only: pressing start again begins.
- Touch: tap a column to join; a joined column splits into thirds (left / vote / right).

## Turf

Extras, "turf" (spindle plus): all four stations fire at once, from four sides, into one circle.
A stuck needle claims 21 degrees of the ring around it, taking it from rivals, and drops after 8 s;
the claim stays. Hitting a needle costs the throw and 1 s. The match ends when the whole ring is
claimed or after 90 s; the largest share wins. CPUs fill empty sides. Nothing is recorded. The
numbers are uncalibrated.

## One Big Spindle

Extras, "one big spindle" (spindle plus): co-op. All four stations fire at once into one boss circle.
Three phases want 18, 24 and 30 needles, each within 60 s, with a meaner spin each time. A crash costs
one of 5 shared lives and stuns that station for 1 s. CPUs fill empty sides. Local only, nothing is
recorded. The numbers are uncalibrated.

## Game modes

Every mode keeps the shared circle: all stations play the same round at the same time. Scores, the
round end screen and the crown work in all of them; each mode has its own high score tables. The
numbers are uncalibrated starting values.

| Mode | Knock-outs | Ends | Winner |
|---|---|---|---|
| battle | tries | one player left | the last one standing (T1-T11 below) |
| marathon | tries | everyone is out | the best score |
| blitz | none; a failed round costs 50 x R points | the 90 s match clock runs out (only time spent playing counts; the last round stops where it is, without a clear bonus) | the best score |
| race | none | someone has taken 5 rounds | first to 5; the first player to clear a round takes it (same tick: both) |
| crown | none | after 8 rounds | the most crown points: one for holding the crown at each round end |
| sabotage | tries | one player left | the last one standing; each clear, and every third close call in a round, sends a junk needle into every rival's next round (at most 4 per round, only where the round stays playable) |
| teams | a shared pool per team (tries x 2) | one team left | P1 + P2 against P3 + P4; CPUs fill every empty seat; a failed round costs the team one try, an empty pool knocks the whole team out |
| chaos | tries | one player left | the last one standing; every round rolls one mutator for everyone: blind (needles fade a moment after they stick), tiny balls, big balls, fast, or 2 extra needles - kept only if the round stays playable |
| daily | tries | everyone is out | the best score; the levels come from the local date, so everyone gets the same ones that day; its table keeps today's scores only |
| one shot | one try each, whatever the settings say | one player left | the last one standing; the circle turns 5% faster every round (never past the speed limit) |
| bounty | none; a failed round costs 50 x R points | someone's score reaches 20,000 | the first to get there: the score is checked every tick while playing, the round stops for everyone the moment it is reached, and two players crossing on the same tick go to the lower station (as in T11). The crown holder's needles score double |
| gauntlet | tries | the level pack's last stage, or everyone is out | the most stages cleared, then the best score; the rounds are the stages of a level pack in order (see Level packs) |

- **Score ties** (marathon, blitz, race, crown, daily, bounty, gauntlet): the mode's own count (rounds won, crown
  points), then score, then needles placed, then rounds cleared, then the lowest station.
- **Teams tie** (both pools empty in the same round): the team with the better combined score, then
  needles, then rounds cleared.
- A race nobody clears for 3 rounds in a row ends on score.
- Mend gives a try back only in modes with personal tries.
- In a blind round CPUs aim with 1.5x their usual timing error, since they read the circle as data.
- The attract demo plays a random switched-on mode each time.

### Boss rounds

In battle, marathon and one shot, every 10th round (10, 20, 30, ...) is a boss round: the circle whips
back and forth, more needles are already in it, and there are no rings. **Every score in a boss round
counts double** (needles, rings, burns and the round end bonus). A banner and a red pulse round every
circle announce it. The level comes from `boss_level(round, limits)` in `levels.lua`; a script without
one plays an ordinary round, still worth double. There are no boss rounds in sudden death.

## Singleplayer and multiplayer

| Humans | Mode | Bots added |
|---|---|---|
| 1 | singleplayer | `[Bots] singleplayer_bots` (0-3) |
| 2-4 | multiplayer | `[Bots] multiplayer_bots` (0-2), capped so humans + bots <= 4 |

Bots take the lowest free stations. Both modes use exactly the same rules. Bots obey them too: a bot's
only output is a fire press on its own station, with the same fire interval, tries and timer.

## Rounds and tries

- Every surviving player starts each round together after `ready_delay`, counted in with a 3-2-1 on
  every circle (and out loud: three beeps and a "go" chord).
- Clearing a round costs nothing; the player waits (shown as `clear`) until the round ends.
- Failing a round (a touch, or still playing when `round_time_limit` runs out) costs one try; the
  player waits for the next round.
- At zero tries a player is eliminated for the rest of the match and cannot rejoin.
- A round ends when every player in it has cleared or failed. The round number then goes up for
  everyone.
- Nobody can join a match in progress, and there are no continues.

## Winning

The match ends when exactly one player is left; that player wins. Exactly one winner is always
produced. The cases, each covered by its own unit test (`tests/TestMatchRules.cpp`,
`tests/TestMatch.cpp`) and T2/T4/T5/T10 also by the end-to-end self-test:

| Case | Situation | Result |
|---|---|---|
| T1 | one player is left after a round | that player wins |
| T2 | everyone still alive is eliminated in the same round, failing on different ticks | the player who failed **last** wins: they survived longest |
| T3 | as T2, but the latest failures happened on the same tick | of those, the player with the most needles placed in that round wins |
| T4 | as T3, and the needle counts are equal too | those tied players (only them) play a **sudden-death** round, one try each |
| T5 | sudden death: exactly one player clears | that player wins |
| T6 | sudden death: two or more clear | another sudden-death round between the ones who cleared |
| T7 | sudden death: nobody clears | T2, then T3, then T4 are applied again among them |
| T8 | everyone ran out of time on the same tick | failure ticks are equal, so T3 then T4 decide |
| T9 | some players are eliminated while others still have tries | no tie-break; the match continues |
| T10 | single participant (1 human, 0 bots) | see below |
| T11 | three sudden-death rounds in a row end in a complete tie | most needles placed over the whole match, then most rounds cleared, then the lowest station number wins |

**T10, single participant.** With one human and no bots there is nobody to beat: the same round rules
apply, the match ends when that player runs out of tries, and the game-over screen shows the rounds
cleared. No winner is declared. With the default `singleplayer_bots = 3` a singleplayer game is a
four-station battle.

**T11, abandoned match guard.** Without it, players who walk away during a sudden death would time out
identically forever (T8 -> T4 -> T7 -> T4 ...) and the cabinet would never return to attract. After
three consecutive completely tied sudden-death rounds the match is settled by match totals instead.
Real play never reaches it: a tie needs identical failure ticks and identical needle counts three
times in a row.

## Powerups

From round 3, small rings sit on the circle: they are part of the round definition, so every
station gets the same rings in the same places, and they turn with the shared rotation. A needle
that lands on a ring (within three quarters of the minimum needle gap of its centre) takes its
power. Every effect applies to the station that took it, never to the others, so the shared rotation
and the identical round conditions are untouched.

| Ring | Mark | Effect |
|---|---|---|
| shield | ring in a ring | armed for the rest of the round: the next touch bounces off instead of failing; that needle goes back to the queue and must still be placed. A halo around the core shows it is armed. |
| skip | dash | one needle fewer to place this round (can clear the round on the spot) |
| slim | dot | this station's balls shrink to 70% for the rest of the round, so tighter gaps are legal |
| mend | plus | gives back one lost try, never above the starting tries; at full tries it does nothing |
| heat | small flame | sets the station on fire at once (see the fire meter). Only appears while the fire meter is on. |
| purge | cross | burns away the two pre-placed needles nearest to where the ring was taken (never a player's own needles) |
| swift | double chevron | this station's needles fly 1.6x faster for the rest of the round, so there is less to lead |
| gold | coin | for 5 s, every needle this station places scores double (on top of the combo or fire multiplier); the needle that takes the ring is scored before it takes it |
| ghost | dashed ring | the next needle this station fires touches nothing in flight and sticks wherever it lands, even right on another needle (not a close call); once stuck it is an ordinary needle that later needles can touch. A needle fired while on fire stays a fire needle and the ghost waits for the next one |
| magnet | horseshoe | the next needle that lands slides into the middle of the gap it landed in, when that middle is within 12 degrees and free; otherwise it stays where it landed. Two poles beside the launcher show it is armed. A ghost needle is not pulled: the magnet waits for the next one |
| twin | two dots | the next needle that lands also sticks a twin exactly opposite it. The twin scores as a needle but does not come out of the queue. Its spot has to be free too: a taken spot is a miss (double the risk), unless a shield or the SPINDLE buff bounces it. A faint ball at the top of the circle shows where the twin will go |

- Rounds 3-8 have one ring, 9-15 two, 16 on three (fewer when the circle is too crowded to place
  them clear of the pre-placed needles). At most one ring per round is a mend, and at most one is a heat.
- Rings never appear in sudden death: tie-breaks are decided by skill alone.
- Operators switch powerups on or off and choose the ring types (`[Gameplay] powerups`,
  `powerup_types`, or the service menu's game settings).
- Bots take rings by the same rule: they only get a ring by landing a needle on it. With a twin armed
  they wait for a spot where both needles are safe (or the best there is when time runs short).
- An armed magnet or twin is kept by the round-end safe, like a shield or a ghost.
- During the Christmas event some rings are presents, which open into one of the switched-on rings
  (see Christmas).

## Fire meter

Each station has a flame in the bottom-left corner of its column: its fire meter. The flame is grey
when empty and fills with colour from the bottom as the combo grows.

- **Combo.** Every needle placed adds 1 to the combo; a **close call** (landing within 1.4x the
  minimum gap of the nearest needle) adds 2. The next needle has to land within the chain window
  (1 s by default) of the previous one, or the combo drops back to zero. A bar under the `xN` count
  shows how much of the window is left.
- **On fire.** When the combo reaches `fire_combo` (8 by default) the station is **on fire** for
  `fire_seconds` (1.5 s by default): the circle is ringed in flames and `on fire!` shows above it.
  Every needle *launched* while on fire is a fire needle (orange, with a flame trail): it burns away
  any needle it touches, pre-placed or the player's own, instead of failing the round. A fire needle
  launched on the last moment of the fire still burns when it lands. The meter empties on catching
  fire and does not fill while burning.
- **Losing the combo.** A touch breaks the chain, even one a shield bounces off. Failing the round
  loses the combo.
- **Banking.** Clearing a round banks the combo (at most one short of catching fire) into the next
  round; the chain clock restarts when that round starts, so the first needle still has to come
  within the window.
- **Fairness.** The meter and the fire are per station, like the rings: nobody else's circle changes.
  Needles burnt away still count as placed by the player who placed them (for T3 and the standings).
  Burning only removes needles; it never adds one or moves the round clock.
- **No fire in sudden death,** like the rings: the meter is hidden and does not fill.
- Operators set it with `[Gameplay] fire_meter`, `fire_combo`, `fire_seconds` and
  `fire_chain_window`, or in the service menu's game settings. The values are uncalibrated: tune by
  feel.
- Bots fill the meter by the same rule. When they catch fire they press fire at a human-like mashing
  rate (`mash` in the bot profiles), never faster than a person could.

## Score

Every player builds a score over the match. It counts up at the top of the style meter while you play,
and the round end screen types each new total in. All values are uncalibrated (tune by feel); R is the
round number.

| Earned while playing (round points) | Points |
|---|---|
| a needle placed | 10 x R |
| a close call (the fire meter's rule: within 1.4x the minimum gap) | +5 x R |
| style rank multiplier (see the style meter) | x1.0 at D up to x1.9 at SSS, x3.0 at SPINDLE |
| on fire | x2 (on top of the rank) |
| gold ring active | x2 (on top of the rank and fire) |
| a needle your fire needle or a purge burnt away | +5 x R each |
| a powerup ring taken | +25 x R |

| Bonus (added at the round end, cleared players only) | Points |
|---|---|
| clearing the round | 100 x R |
| time left on the round clock | +2 x R per whole second |
| the first clear, when two or more players are in the round (same tick = both) | +50 x R |

Totals are capped at 9,999,999 (seven digits). Bots score by the same rules.

## Style meter

Down the left side of every lane: the **live score** on top, the **style meter** below it and the
**score log** below both. (Scores used to stay hidden until the round end screen; since 1.2 they count
up as you play, and the round end screen still types each total in.)

- **Ranks:** `D dull`, `C clean`, `B bold`, `A ace`, `S sharp`, `SS slick`, `SSS savage`, then
  **SPINDLE**. The half-arc fills as you play well and drains slowly when you go quiet; a full arc goes up
  a rank, an empty one drops a rank. The arc is made of square cells that get bigger with every rank, so
  it looks more and more pixelated the higher you climb.
- **What fills it:** a needle +0.16, a close call +0.30, a ring +0.35, each needle burnt +0.08, a clear
  +0.50, the first clear +0.25, divided by `1 + 0.25 x rank` (higher ranks are harder). It drains
  `0.06 + 0.035 x rank` per second, only while you are playing your round.
- **Misses:** a fail drops two ranks; a shield saving you drops one.
- **Points:** your rank multiplies your needle points: x1.0 at D, x1.15, x1.3, x1.45, x1.6, x1.75, x1.9
  at SSS and x3.0 at SPINDLE. On fire (x2) and gold (x2) stack on top. (This replaces the 1.1 combo
  multiplier; the fire meter still fills the same way to set you on fire.)
- **SPINDLE:** filling SSS starts a 6 second buff: needle points x3, and your circle is **untouchable**
  (a touch bounces the needle back to the queue instead of costing a try, and your launcher waits 0.5 s
before the next needle). Your lane goes pixelated and
  purple, fading to white. When it runs out you drop to SSS, and SPINDLE cannot come back for 15 seconds
  of play. A real miss (the round timer) ends it early.
- **The score log** lists what just scored (`+30 hit` for a needle, `+60 fire` or `+60 gold` for a
  doubled one, `+15 close`, `+75 ring`, `+400 clear`, `SPINDLE!`) and fades out after a couple of seconds.
- In **sudden death** the style meter is reset to D and frozen there: tie-breaks are decided by skill
  alone.

## Round-end safe

When a station's round ends (it clears, fails or the round stops), its **timed powers freeze**: what is
left of gold, of being on fire, of the SPINDLE buff, of the combo chain, and an armed shield or ghost not
used yet. They resume exactly where they were when its next round starts. The style meter does not drain
over the round end screen or the ready pause either. Slim and swift still last one round. The two powers
that stop you failing, **fire and the SPINDLE buff, carry over once**: what is left goes into your next
round, and if it is still running when that round ends, it ends there. Carried powers are cleared when a
player is knocked out and when sudden death starts.

## Round end screen

When a round ends, every circle in it lights up, humans and CPUs alike. Ammo balls carrying the
digits of each player's new **total** fire into the core, biggest digit first, and type the number in.
Then three lines slide in under the circle: `total` (all rounds), `round +` (this round's points) and
`bonus +`. Then the crown moves. Players knocked out in earlier rounds keep showing their final total,
dimmed. The timeline comes from the core (`gameplay/Scoring.hpp`), so screen, sounds and tests agree.
`[Gameplay] round_end_screen` picks `full` (about 3 to 4.5 s), `short` (about 2 s) or `off` (a plain
pause; the numbers appear at once).

## Crown

- The player with the most **round points** (the bonus does not count) wins the round and takes the
  **crown**: a gold crown next to their station name and a rainbow rim around their circle.
- It stays with them in later rounds until someone else wins a round outright; that is how players take
  it during the match. When it changes hands it flies across on the round end screen.
- **Ties:** nobody new takes it; a holder in the tie keeps it. Nobody takes it with zero points.
- A holder who is knocked out loses it (it tumbles off); the round's outright winner among the players
  still in can take it at the same round end.
- It is cosmetic: no rule, timer or tie-break looks at it.

## Level packs

A level pack is a list of hand-made rounds in a small text file. The gauntlet plays one pack's levels
in order, one stage per round: every round is the next stage for everyone, a failed stage costs a try,
and getting through the last stage with tries left beats the pack. The cabinet remembers the most
stages anyone got through on each pack (`progress.ini`, shown on the gauntlet's card).

spindle ships with a 15-stage `starter` pack (built in). Operators can drop their own packs into the
`packs/` folder of the user folder and pick one with `[Modes] gauntlet_pack`; a pack that is missing or
broken falls back to the starter pack (logged).

```
; spindle level pack            (';' or '#' starts a comment)
name = my pack
[level]
needles = 8                     needles each player places
pins = 0, 45.5, 90              needles already in the circle, degrees (0 = right, clockwise)
spin = 70/0/30; -90/0.5/4       rotation: speed deg/s / ramp s / hold s, looping
start = 70                      optional: the starting speed (default: the first segment's)
rings = 120 shield, 300 gold    optional: powerup rings, degrees and kind
```

Every level is checked like a scripted round (counts, spacing, speeds, needles fitting round the
circle); a problem names the line or the level. A pack holds at most 99 levels. Rings a pack places
still follow the operator's ring types. Record replays are not kept for the gauntlet: a pack can change.

## Level editor

Make packs on the cabinet itself. Open it from the service menu ("level editor"), from the gear on a
phone ("make levels"), or on a desktop by pressing E on the attract screen while free play is on.

- **The circle** shows the level: its pre-placed needles (red when two are closer than the rules
  allow), its rings, and a gold cursor needle. Station 1's left / right aim the cursor (faster when
  held) and fire uses the tool there. On a phone, tap the circle where you want it.
- **Tools** (the panel's tool row): *pins* adds a needle at the cursor or takes away the one under it;
  *rings* does the same with the ring kind chosen on the ring row; *needles* adds one to the count;
  *spin* adds a rotation segment (its speed, ramp and hold are rows of their own).
- **The panel** (menu up / down to pick a row, menu left / right to change it, select to use it; or
  tap a row and its < >): the pack's name, which level, the tool, the needle count, a turning
  preview, new / copy / delete / move level, copy this level's code, paste a level code (see "Level
  packs and share codes"), undo and redo (50 steps), test play, save, play it in the gauntlet, open
  another pack, exit.
- **Validation is live**: a line under the circle says "playable" or names the first problem (the
  same checks as a scripted round). Test play and saving need every level to be playable.
- **Test play** plays the level shown right away, alone on station 1: one try, real rules, no credit
  used, nothing counted (no scores, tables, achievements or replays). Back stops it. The editor comes
  back with the result.
- **Saving** writes `packs/<name>.pack` in the user folder (the name made file-safe; "starter",
  "finale" and "advent" belong to the built-in packs). "Play it in the gauntlet" saves and sets `[Modes] gauntlet_pack` to it.
- Exiting with unsaved changes asks for a second exit.

## Pause

The pause menu stops the match where it is.

- **Who can pause:** a solo game, practice and test play always; a game of two or more players only on
  free play (pausing a coin game for everyone would be one player's call).
- **How:** the pause key (`[Keys.System] pause`, P by default), start on a playing station, the pause
  button on a phone (one touch player), or Android's back button. A phone going to the background
  pauses too, and the menu is waiting when it comes back.
- **The menu** shows the match frozen behind frosted glass, what is paused (the mode, the round, each
  player's score and tries) and its rows: *resume*; *restart* (practice, test play and free-play games;
  a game asks first, since its score is lost); *options* (volume, game sounds, music, vibration on a
  phone, gamepad rumble, reduce flashes, player colours, and the theme, stepping through the unlocked
  ones with the frozen match shown in it at once: kept when the menu closes); *how to play*;
  *quit to title* (asks first; the question starts on "no"). Menu up / down and select, a station's
  left / right and fire, or a tap pick a row; start, the pause key or back resume.
- **Resuming** counts 3-2-1 before the circle turns again. A pause in a ready pause or on a round end
  screen picks up where it stopped, with no count.
- **Quitting** keeps nothing of the game but its play time in the bookkeeping: no results, high
  scores, replays, achievements or standings. Test play goes back to the editor, practice to its setup.
- Coins inserted while the game is paused still count.
- **Online** nothing pauses: the same menu opens over the running match (docs/RULES.md "Online"), with
  *back to the game*, *options*, *how to play* and *leave room* (asks first; the others play on).

## Practice

A free game for learning rounds: no credit is used and nothing is counted.

- **Opening it** (free play only; on a coin cabinet it would be a free game): "practice" in the gear
  menu on a phone, or Shift+P on the attract screen on a desktop. The title says where it is.
- **The setup:** what to practise (*any round*, 1 to 99; *boss rounds*, 10, 20, ... 90; or *a level
  pack*, the built-in one or a saved one, from any stage), the round, the style, the circle's speed
  (50 to 150 % in steps of 10), the rings (none, as in the game, or only one kind), the aim guide and
  slow motion. Start plays it alone on station 1. The setup opens on what was practised last.
- **Drill (endless):** one round with one try, the same layout every time. A clear moves on to the
  next round, a miss plays the same round again, until you leave.
- **Run (3 tries):** a game from that round with three tries, under battle rules (a pack under
  gauntlet rules, to the pack's end). When it is over, the setup comes back with the session's numbers.
- **The aim guide** shows where the next needle would stand if thrown now: green, or red with a cross
  when it would touch.
- **Slow motion** plays at half speed; no press is lost.
- **The panel** over the empty stations counts this round's tries, clears (and the clear rate),
  streak, best and last clear times, needles thrown and close calls, and the session's clears.
- **Its pause menu** adds *restart round*, *previous round*, *next round*, the aim guide and slow
  motion; *end practice* goes back to the setup.
- Nothing is recorded: no bookkeeping, high scores, replays, achievements, standings or Game Center
  scores.

## Extras

Games outside the vote, and the pages that remember what the cabinet has seen.

- **Opening them:** X on the attract or press start screen (`[Keys.System] extras`), the *extras*
  row on a phone's gear page, or a gamepad's back button held for a second (a tap is still *online*).
- **Infinite arcade:** no last round. A boss every 5 rounds, worth double; the script's own ramp up to
  round 25, then 4 % faster every round. It goes on until everyone is out. Its own score table
  (`infinite`), record game, ghost and records.
- **Boss rush:** ten boss rounds in a row, each 6 % faster than the one before; tries carry over from
  round to round. Beating all ten unlocks the *obsidian* needles and the *boss slayer* look (embers
  round the circle). Its own table (`bossrush`).
- **The last spin:** the built-in finale pack, ten levels that use everything spindle has, ending on a
  boss, played as a gauntlet with its own table (`lastspin`). The first clear rolls the credits.
- These three wait on press start like any game (a credit each on a coin cabinet) and their vote has
  one card.

### Custom matches

- **Presets:** up to 8 saved sets of rules: the mode (any vote mode but daily), tries (1-9), round
  time (10-300 s), start round (1-50), circle speed and needle speed (50-200 %), the fire meter, boss
  rounds, and which rings can turn up. Saved in `presets.ini` as they are edited.
- A new preset is named after its mode ("battle", "battle 2") and its name follows the mode while it
  is still that automatic name.
- **Share codes:** *share code* copies the preset as an `SPP1-` code (and opens the share sheet on a
  phone); *paste a code* on another cabinet adds it. A clash of names gets a number.
- **Playing one** (free play only): *play* goes to press start with the preset's rules and no vote.
  A custom match is a *friendly*: no high scores, records, record games, ghost, achievements or
  statistics. A rematch is the same custom match.

### World championship

An offline knock-out tournament for 2 to 16 entrants on one cabinet (free play only).

- **The setup:** how many entrants, the heat mode (any vote mode but teams, gauntlet and daily), the
  rules (the cabinet's, or a preset whose mode is allowed: its mode is the heat mode), and who plays:
  each entrant is a player, by three initials, or a CPU (easy to expert) with its own name.
- **Heats:** each round splits the field into `ceil(n / 4)` heats of balanced sizes (differing by at
  most one), drawn at random. Each heat is one match; its winner goes through (the match's winner,
  else the best score, then the lower station). The last heat is the final and its winner is the
  champion. 2-4 entrants play one heat; 5-16 play two rounds.
- **Before each heat** a card says who sits at which station: pass the cabinet. Players play with
  their station's buttons; CPUs play themselves. The lanes carry the entrants' names.
- **A heat left from the pause menu** is played again; *restart* starts it over.
- **The bracket** shows every round, each heat and its winner, and the heat up next.
- **The champion** gets the cup, a spotlight and confetti (no confetti with reduce flashes), and the
  championship's numbers for everyone: heats won, needles, times knocked out and best heat score.
- A championship in progress is saved in `championship.ini` and survives a restart; *abandon* (asked
  twice) or *new championship* forgets it. Heats count only in the championship: no high scores,
  records, achievements or statistics.

### Watch

The *watch* row: a match nobody here plays, in the spectator view. Free play or not, nothing is kept:
no credits, high scores, records, record games, statistics or achievements, and no vibration.

- **A CPU exhibition:** pick the mode (any vote mode) and how many CPUs (2-4; teams always seats
  four), each with its own skill (easy to expert). *start watching* begins it from the attract or press
  start screen.
- **A record game:** pick any mode's record game (*watch: a record game*) and it plays back to its
  end, exactly as it was set.
- **The spectator view:** the lane in focus big (its circle drawn a little bigger again), the others
  small beside it (below it on a tall screen), each with its player and score; a live scoreboard (the
  winner, those still in, the mode's count, then the score, with the tries left as dots); and a feed
  of lost tries, knockouts and the winner. Left / right (a station's or the menu keys) moves the focus
  round the lanes, a tap on a lane focuses it, and when the lane in focus goes out the focus moves to
  the best player still in.
- Start (or the pause key, or a phone's corner button) opens the pause menu: *restart* plays the
  exhibition again (the same seed), *quit* leaves. At the end the result holds for 4 s, then the watch
  page comes back.
- Online rooms can be watched by their code too (docs/ONLINE.md "Watching a room").

### Rematch and the ghost

- **Rematch:** for 10 s after a local match's results come up, the humans who played press start at
  their stations (a credit each unless free play) to play it again: the same mode, settings and CPUs,
  no vote. Online rooms keep their own rematch.
- **Ghost of your best** (`[Arcade] ghost`, on by default): starting a mode alone that has a record
  game set by one human, with the same settings, races that record live, see-through, in a free
  column, on the same levels. Not in custom matches, practice or online.

### Level packs and share codes

The *packs* row lists every level pack the cabinet has: the built-in ones (`starter`, the last spin,
and the advent calendar while the Christmas event is on), the packs made in the editor, and packs that
came from somewhere else (a pasted code or a backup, marked *imported*; the list is kept in
`packs/imported.txt`).

- **The list** shows each pack's levels and a difficulty estimate (*gentle*, *steady*, *tough*,
  *fierce*, *brutal*; 0-10). The estimate weighs how crowded the circle starts, how fast it turns, how
  often it turns around and how many needles a player places; a boss level adds a point. A pack scores
  0.6 of its average level plus 0.4 of its hardest. The pack under the cursor is drawn beside the list:
  its first level, author, description and difficulty.
- **Sort by** name, levels (most first), difficulty (gentlest first) or newest file. **Show** every
  pack, the built-in ones, mine (everything not built in) or broken ones. Broken files go last.
- **A broken file** stays in the list with the parser's message and its line number ("line 7: ..."),
  so it can be fixed in a text editor. It cannot be played, practised, edited or shared.
- **A pack's page:** pick a level (the preview shows it), then *play it in the gauntlet* (free play
  only: it sets `[Modes] gauntlet_pack` and goes to press start; the gauntlet's own pack can always
  be played), *practise it*, *edit it* (a built-in pack opens as a copy), *copy this level's code*,
  or *delete* (pressed twice; built-in packs cannot be deleted). The last spin's page plays the last
  spin; the advent calendar's opens the calendar.
- **Level codes** (`SPL1-...`) hold one level and the pack's name. *Copy this level's code* puts it on
  the clipboard (a phone also opens the share sheet); *import a level code* on the list reads the
  clipboard and saves the level as a new pack of one, in `packs/`, named after the pack it came from
  (a clash of names gets a number). A code is checked like any pack file. Every built-in level fits.
- **In the editor**, *copy this level's code* copies the level shown and *paste a level code* adds
  the clipboard's level after it (undo takes it back).

### Backups

The *backup* row copies a cabinet's progress to another cabinet, or keeps it safe.

- **On a computer**, *export a backup* writes `exports/spindle-backup-<date>.txt` in the user folder.
  To bring one in, put the file in `imports/` (both folders are made when the page opens); *import a
  backup* lists the files there.
- **On a phone**, *share a backup* opens the share sheet (or copies it when there is none), and
  *import from the clipboard* reads a backup copied there.
- **A backup holds** the achievements and medals, lifetime statistics, records, presets, the settings
  that make sense on another cabinet (looks, sound, feedback, accessibility and keys; never the
  display, the coin and arcade rules or the online name) and every pack made or imported here. It is a
  plain text file, at most 4 MB.
- **Before anything changes** a summary says what the backup would do. *Merge it into this cabinet*
  then merges:
  - achievements, medals and records: the best of both cabinets;
  - lifetime statistics: the larger of each counter;
  - presets and the carried settings: the backup's replace these (a backup without presets leaves
    them alone);
  - packs: added; a pack whose levels are already here is skipped, a broken one is skipped, and a
    clash of names gets a number.
- Every save file the merge changes is first copied to `<file>.bak` beside it. Importing the same
  backup again changes nothing.
### Records

- One page per mode: the 12 vote modes, the infinite arcade and boss rush. Each shows the **fastest
  win** (match time; a won match, or a completed run), the **highest score**, the **longest survival**
  (the round reached) and the **best style rank**, with the holder's initials and the date when
  known. A record nobody has set reads *none yet*.
- Left / right (or the *mode* row) changes the mode; the page opens on the mode played last.
- Humans only, and never in a friendly, a championship heat, practice, the advent calendar or
  online. Kept in
  `records.ini`; a backup's records merge in (the better of each).

### Statistics

- Every lifetime number on five pages: *the cabinet* (games, time played, the longest game, rounds
  cleared, needles placed and fired, knock-outs, close calls, fires, crowns), *the best* (best score
  and round, longest combo, best style rank, SPINDLE ranks, flawless wins, initials on the boards,
  the first game and the first SPINDLE rank), *the modes* (games per mode, and which ones were
  finished), *the rings* (each ring taken) and *the medals* (achievements by tier, online and
  christmas games, presents opened, advent doors, boss rushes cleared, credits watched).
- **Most played** mode and **most taken** ring come from the counts; on a tie the one earlier in the
  list wins, and nothing counted shows nothing.
- In the attract loop the stats page (9 s) is followed by three of the board's pages, 6 s each.

### Archives

Spindle's own history and the cabinet's, in three sections (the *section* row switches them).

- **Spindle's history:** a page per version, from the first commit on 2026-11-25 to 1.3.0 "goodbye,
  spindle" (December 2026), each with what it added, from `data/archives.txt`.
- **This cabinet:** the first game and the first SPINDLE rank (dated), how many records stand (of
  56), who holds the most, the highest score and the oldest record still standing; then the **world
  champions**, newest first, ten to a page (CPUs marked). The newest 20 champions are kept in
  `records.ini` (`[champions]`); a championship adds its winner when the final ends.
- **Development notes:** 12 short notes from making spindle, each unlocked by a milestone. A locked
  note shows its title and what it waits for, with the count so far.

  | Note | Unlocked by |
  |---|---|
  | the first day | a game played |
  | on phones | 10 games |
  | twelve ways to play | a game finished in 3 different modes |
  | style | the SPINDLE rank |
  | the same on every machine | 1,000 needles placed |
  | the music | an hour played in all |
  | rooms and rollback | an online game finished |
  | a relay for nothing | 5 online games finished |
  | snow | a game at christmas |
  | medals | 10 achievements |
  | ten bosses | a boss rush cleared |
  | goodbye | the credits watched to the end |

- In the attract loop, after the statistics board, one archive card for 10 s: the next history page
  or unlocked note each time round.

### Your spindle story

- One card of the cabinet's life: games, needles, time played, the favourite mode, the best rank, the
  longest combo, the medals by tier, the best score and the records standing, since the first game.
- *Save the picture* (desktop) writes the card alone as `screenshots/spindle-story-YYYY-MM-DD.png`.
  On a phone *share the picture* opens the share sheet with the PNG.

### The end credits

spindle's goodbye, from `data/credits.txt`, with the farewell song (`goodbye.song`) under it.

- **What rolls:** the title; *made by* Pixelated Studios with its logo (a checkerboard that grows
  finer and more purple toward a large P, the board round the P erased and its last bits coming
  loose; drawn by code, still and small); what spindle is; what it is built with (SDL 3, Lua 5.4,
  Mbed TLS, and Mozilla's CA certificates through certifi); where the music and pictures come from;
  this cabinet's own numbers (the same as the story card); and a thank you. It ends on *goodbye,
  spindle*, which stops in the middle of the screen and stays.
- **Rolling them:** the *credits* row in extras, `G` on the attract or insert coin screen
  (`[Keys.System] credits`), or the first clear of the last spin (they roll on the attract screen
  once that game is over).
- **While they roll**, fire, start, enter or a tap fast-forwards (x4) and does it again to go back to
  the normal pace; back (`Backspace`, `Escape`, `G`, a gamepad's B or a phone's back button) leaves at
  any time. On the last card, after 2 s, any of those leaves. Opened from extras, leaving goes back to
  the credits row.
- **Watching to the end** (the last card arriving, fast-forwarded or not) earns *goodbye, spindle*,
  which opens the *curtain call* theme, and counts once per roll; leaving early counts nothing.

## Online

Up to four players, each on their own device, play one match in a room with a six-letter code
(docs/ONLINE.md "Playing online"). It is always free play.

- **Getting there:** `O` on the attract or insert coin screen, a gamepad's back button on free play,
  or **play online** in a phone's gear menu. Host a room and share its code, or join one with a code.
- **The match:** the modes are the cabinet's (no gauntlet; teams with four players), chosen by vote:
  every device votes for its own player and the host's random pick breaks a tie. The host can fill
  empty seats with CPUs. Your lane says "you".
- **Emotes:** "gg", "nice!", "oof" and ":3", between rounds on a desktop (left / right, then `O`) or
  from the bubble button on a phone. They pop over your lane on every device.
- **No pausing:** the pause key opens a menu over the running match; *leave room* leaves it.
- **Leaving:** a player who leaves is knocked out ("P3 left"). If the host leaves, the room ends.
  Nobody joins a match already running.
- **What counts:** stats, achievements (finishing an online match earns *long distance*) and Game
  Center, for this device's player. Online matches never go into the local high score tables or the
  replays.

## High scores

- Each game mode keeps an **all-time** top 10 and a **today** top 10 (today's tables empty themselves
  when the local date changes). Only humans enter them; a score has to be above zero and beat a row.
  An equal score ranks below the row already there.
- **Knocked-out players shoot their initials in their own column while the others play on**, as soon
  as the round end screen of the round they went out in is over. Survivors and the winner shoot theirs
  after the last round end screen, before the results.
- **Shooting initials:** the next ammo ball shows a letter. Left and right turn the letter wheel
  (`A-Z`, `0-9`, `<` = delete, `end` = done; hold to spin); fire (or start) shoots the letter into the
  circle. Up to 6 letters; the sixth finishes. `[Arcade] initials_seconds` (15 by default) runs down on
  a ring around the circle; when it runs out whatever was typed is saved, or the station tag (`P2`) if
  nothing was.
- The row is reserved under the station tag the moment a player qualifies, so two players qualifying
  at once can never push each other out: an unreserved row gives way instead, even one with a slightly
  higher score.
- The attract loop shows the tables; the service menu shows and clears them.

## Replays

Every match humans play is recorded: its exact settings, its line-up and every fire press of every station
(CPUs included), tick by tick. When a match puts a player at the top of its mode's table (today's table
for daily), the match is kept as that mode's record game in `replays/<mode>.txt`, with the record holder's
name. Two players topping the table in the same match: the higher score names it (it is the same game).

On the attract loop, a mode's record game plays (the first 75 seconds at most) just before that mode's
high score table, with "record game", the name and the score on screen. A replay needs no CPUs: the match
is deterministic, so the presses alone play the same game. Replays are only shown by the build that
recorded them, with the same level script (a build id of version, commit and level script hash); others
are skipped and the log says why. Clearing the high scores clears the replays too.

## Daily score code

The results of a daily game show each player a 12-character code (`XXXX-XXXX-XXXX`) that carries the
date and the score with a check made from SHA-256, so a friend (or the operator, on the service menu's
"daily code check" page) can see a typo at once. It proves nothing: spindle is open source, so anyone can
make a valid code for any score. Codes read leniently: any case, dashes optional, O read as 0 and I or L
as 1.

## Achievements

The cabinet keeps lifetime stats and 21 achievements in `progress.ini`. spindle has no player accounts,
so they belong to the machine: whoever earns one earns it for everyone. Only humans earn them, never the
attract demo. Each has a line-art icon, shown on its medal and in the stats page's list.

| Achievement | How | Unlocks |
|---|---|---|
| first pin | place a needle | |
| round 10 | reach round 10 | |
| round 25 | reach round 25 | comet trails: needles in flight leave a tail |
| close shaves | 5 close calls in one game | |
| hot hands | catch fire 3 times in one game | blue flames |
| crowned | take the crown | |
| royalty | take the crown 5 times in one game | royal crown: a velvet cap and jewels |
| ring collector | take 5 rings in one game | |
| ten thousand | score 10000 in one game | |
| six figures | score 100000 in one game | gold needles |
| on the board | shoot your initials into a high score table | |
| flawless | win a game with knock-outs against at least one other player without losing a try (not teams) | |
| tourist | finish a game in every mode | |
| thousand needles | 1000 needles placed by humans on this machine | |
| long distance | finish an online match | |
| purple patch | reach the SPINDLE rank 10 times (over the machine's lifetime) | the spindle theme |
| snowed in | play a match during the Christmas event | the festive theme and candy cane needles, for good |
| unwrapped | open 10 presents | |
| door opener | clear 5 advent calendar doors | |
| all wrapped up | clear all 25 advent calendar doors | |
| goodbye, spindle | watch the end credits to the end | the curtain call theme |

A look starts switched on when it unlocks; the service menu's progress page (and, on phones, the options
behind the gear) switches unlocked looks on and off. Looks are only drawing: they change nothing in play.
The attract loop shows the machine's stats after the high scores once a game has been played. Values are
uncalibrated.

**The pop-up.** An achievement plays out low in the column of the player who earned it, in 3 seconds:
a burst of light and sparks as a medal pops in back side up; the medal flips over to show the icon; the
name types in letter by letter under it and a shine sweeps across it (with the unlock line, if any,
once it has typed); then the medal flies up to the trophy counter in the column's top corner ("10 / 21"),
which ticks up with a bump. The medal turning over and landing each have a sound. Several earned at once
queue up and play one after another in that column. With reduce flashes on there is no burst and no
shine: the medal and card fade in gently instead.

### Medal tiers

Every achievement is a **bronze** medal when earned; **silver**, **gold** and **platinum** ask for
harder versions of the same thing. A tier never goes down. A new tier plays the same pop-up in the
tier's metal. The steps are uncalibrated.

| Achievement | silver | gold | platinum |
|---|---|---|---|
| first pin | 50 needles in one game | 100 | 200 |
| round 10 | reach round 12 | 15 | 20 |
| round 25 | reach round 30 | 40 | 50 |
| close shaves | 10 close calls in one game | 20 | 35 |
| hot hands | catch fire 5 times in one game | 8 | 12 |
| crowned | take the crown 25 times (lifetime) | 100 | 250 |
| royalty | take the crown 7 times in one game | 10 | 15 |
| ring collector | 10 rings in one game | 15 | 25 |
| ten thousand | score 25000 in one game | 50000 | 75000 |
| six figures | score 250000 in one game | 500000 | 1000000 |
| on the board | initials in a table 10 times | 50 | 100 |
| flawless | 5 flawless wins | 15 | 40 |
| tourist | finish the infinite arcade and boss rush too | every vote mode 5 times | 20 times |
| thousand needles | 5000 needles placed on this machine | 20000 | 50000 |
| long distance | 10 online matches | 50 | 150 |
| purple patch | the SPINDLE rank 50 times | 200 | 500 |
| snowed in | 10 matches during the Christmas event | 25 | 50 |
| unwrapped | open 50 presents | 150 | 400 |
| door opener | clear 10 advent doors | 15 | 20 |
| all wrapped up | 100000 points over the 25 doors' best scores | 250000 | 500000 |
| goodbye, spindle | watch the credits 3 times | 5 | 10 |

- **What tiers unlock:** the cabinet effects (docs/SETTINGS.md "[Effects]") ask for a number of medals
  at a tier or better, and **every medal platinum** unlocks the *platinum* theme.
- The stats page and the statistics board's *medals* page count achievements by tier; the medal's
  colour on every page is its tier's.
- Game Center keeps the first 20 achievements as they were (bronze); tiers and *goodbye, spindle* are
  the cabinet's own (docs/GAME_CENTER.md).

## Themes and needle skins

A theme recolours everything drawn as shapes and text (the fire's texture keeps its own colours): the
greys between black and white move onto the theme's ramp from its background to its foreground, and
strong colours (players, fire, gold, rings) keep their hue, toned to suit. Some themes add a backdrop.
Text keeps a contrast of at least 7:1 against the background in every theme.

| Theme | Look | Available |
|---|---|---|
| classic | white on black | always |
| midnight | ice blue on deep navy, a gradient sky | always |
| paper | ink on cream, the one light theme | always |
| sunset | warm cream on a plum-to-ember gradient | always |
| phosphor | green phosphor with scanlines | always |
| festive | snow falling over a pine-green gradient | during the Christmas event, or for good with snowed in |
| spindle | lilac on a violet gradient | purple patch |
| platinum | cool silver on a graphite gradient | every medal platinum |
| curtain call | warm cream and gold on a red velvet curtain: folds, a spotlight from above, footlights below | goodbye, spindle (watch the credits to the end) |

| Needle skin | Look | Available |
|---|---|---|
| classic | a plain line and ball | always |
| neon | a glowing cyan tube | always |
| candy cane | red and white stripes, a ringed ball | during the Christmas event, or for good with snowed in |
| gold | gold with a glint | six figures |
| obsidian | volcanic glass with a violet sheen and an ember in the ball | boss rush cleared |

Skins draw the needles stuck in a circle; the needle that was hit and a rival's junk stay classic so
they read as such. Both are picked in the service menu's video page and the options behind the gear,
with a live preview. A locked choice is kept in `settings.ini` but drawn as classic until it is earned.
Themes and skins are only drawing: they change nothing in play.

### The app icon

Every theme has an app icon of its own, the spindle mark dressed in the theme: classic white on black,
midnight under a moon and stars, paper inked on ruled paper, sunset over the sea, phosphor glowing with
scanlines, festive in its Christmas wreath, spindle in chunky lilac pixels coming loose, platinum in
brushed silver, curtain call in gold under a spotlight on a stage, the red curtains tied back. The app icon follows the theme the cabinet draws (the saved one, or festive while the
Christmas event dresses the cabinet), not a theme a menu is only previewing, and changes once a new
theme has held for 1.5 seconds, so stepping through themes changes it once. Classic is the installed
icon.

- **Desktops:** the window's icon changes at once (where the window manager shows one).
- **iPhone and iPad:** the home screen icon changes, and iOS shows its own note saying so each time.
- **Android:** the home screen icon changes when you leave the app (home, recents), never while you
  play. Some launchers remove a shortcut you placed on the home screen when the icon changes; the app
  stays in the app drawer with its new icon.

"App icon" in the service menu's video page and "icon follows theme" in the pause menu's options turn it
off (`[Display] theme_icon`), which brings back the installed icon.

## Christmas

From 1 December to 6 January, by the cabinet's local date, spindle holds a Christmas event. Operators
can force it on or off (`[Events] christmas`, or "christmas event" in the service menu's game settings).

- **The look.** A cabinet whose theme and needle skin were never picked wears the festive theme and
  candy cane needles while the event runs. Picking a look anywhere (the service menu, the options
  behind the gear, the pause menu) keeps that choice from then on, during the event and after it. Snow
  falls over the attract screens and behind the lanes, the circles of a Christmas match wear a wreath
  with baubles, and the crown wears a Santa hat. The attract loop adds a "happy holidays" card after the
  title page, and the attract and insert coin music is a festive tune. With reduce flashes on the
  baubles do not glint, the hat's pom-pom does not swing, and the greeting appears without dropping in
  or sparkling.
- **Presents.** In a Christmas match with rings on, some rings are presents (a red box with a bow; the
  level script weights them to about a third of the rings). A needle that takes a present opens it into
  one of the switched-on rings, which then works exactly as that ring; the claim label reads
  "present: shield", and so on. What each present holds comes from the match's seed and the round (a
  random stream of its own), so a round's presents hold the same on every station, and replays and
  online matches play them the same. Bots take presents as they take any ring. A replay records the event
  only when it was on, and an online match follows the host. Without the event nothing changes: no
  presents, and the determinism fingerprints are the same as before.
- **The advent calendar.** 25 doors, each a stage made for it (`data/packs/advent.pack`). Door N opens on
  N December, and an open door stays playable until 6 January (on 1 to 6 January every door is open, as
  they are whenever the event is forced on outside December).
  - Opening it: during the event, on free play (it is a free game, like practice). C on the attract
    screen on a desktop, or "advent calendar" in the gear menu on a phone; the holidays card says where.
  - A door is played alone on station 1, with 3 tries: a crash ends a try, a clear ends the visit. The
    best score and whether the door was cleared are kept per door in `progress.ini`, and a cleared door
    gets a gold star on the calendar. When the visit is over the calendar comes back on that door.
  - A door has no restart; quitting from the pause menu keeps the tries already finished. The calendar
    is not a vote mode, its pack is not in practice's list, and a door records no credits, bookkeeping,
    high scores, replays or standings.
- **Achievements** (earned only while the event is on, kept for good): snowed in (finish a match or an
  advent door), unwrapped (open 10 presents over the machine's lifetime), door opener (clear 5 doors) and
  all wrapped up (clear all 25). Snowed in also unlocks the festive theme and candy cane needles for good.

## Standings

The game-over screen ranks players: winner first, then by the round they were eliminated in (later is
better), then by the tick they failed on (later is better), then by needles placed over the match.
It shows each player's final score next to their rank.

## Touch (phones and tablets)

On a phone or tablet the screen is the cabinet: the four stations are its four columns.

- **Joining and voting:** tap a column to join at that station (phones default to free play, so no
  coin is needed). On the vote screen a joined column splits into thirds: left / vote / right.
- **One player** (usually a phone against bots): tap anywhere to fire.
- **Several players** (around a tablet): each player taps their own column; taps on a bot's column do
  nothing. Every finger counts on its own, so players can tap at the same time.
- **Pause:** in a match with one human, a pause button sits in the top-right corner; it opens the
  pause menu (see "Pause"), whose rows are tapped.
- **Options:** the gear in the top-right corner of attract opens the player options.
- **Leaving the app** (home button, a call) pauses a running match: the pause menu is open when the
  app comes back, and *resume* counts 3-2-1. Rules, timers and tie-breaks are unchanged.
- **Initials:** a column shooting initials splits into thirds: tap the left third for the previous
  letter, the right third for the next, the middle to shoot it. When the only human left is entering
  initials, the whole screen splits that way.
- The top-left corner is reserved for the operator gesture (see docs/SERVICE_MENU.md).

## Timing and input

The simulation runs at a fixed 240 Hz. Every input event carries SDL's nanosecond timestamp and is
applied on the tick in which it happened, not on the frame in which it was read, so frame rate never
changes when a needle is launched. Touches are timestamped the same way. Speeds and timings are uncalibrated starting values and are meant
to be tuned by feel (`[Gameplay]` scales, `data/scripts/levels.lua`).
