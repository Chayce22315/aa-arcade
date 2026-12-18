# Game Center (iOS)

On iPhone and iPad, spindle reports its achievements and match scores to Game Center. The rest of the
game doesn't change: other platforms have no game service, and every Game Center call is
fire-and-forget, so nothing ever waits on it.

## What the game does

- **Sign-in:**
  - spindle signs in once, the first time the cabinet reaches attract with no menu open, so Game
    Center's sign-in screen never covers a match
  - it never signs in during the self-test
  - if the player declines or isn't signed in, everything below is silently skipped
- **Achievements:**
  - each one is reported the moment it's earned, at 100 %, **without** the system banner (spindle
    shows its own animation)
  - after every successful sign-in (each launch, a player switch), every achievement already earned
    on this device is reported again, so achievements earned before signing in still arrive
- **Leaderboards:**
  - when a match ends, its score goes to that mode's leaderboard, but only if **exactly one human**
    played on this device (a solo game, or an online match, where each device has one player:
    the other devices' players are remote seats and never count here)
  - a shared cabinet game with two or more humans has nobody to credit, so nothing is sent
  - CPU-only games, the attract demo, editor test play and practice never send a score
- **Dashboard:** the gear's options page shows a **game center** row while signed in, which opens
  Game Center's own achievements and leaderboards screen.

The code lives in:
- `src/engine/GameServices.hpp`: the interface, with a no-op service on other platforms
- `src/engine/GameServicesIds.*`: the ids and rules, unit-tested in `tests/TestGameServices.cpp`
- `src/engine/ios/GameCenterIos.mm`: GameKit

## Setting it up in App Store Connect

1. **App ID.** In the Apple Developer portal, make sure the explicit App ID for the bundle id
   (`SPINDLE_BUNDLE_ID`, default `io.itch.chayce22315.spindle`) has the **Game Center** capability.
2. **Achievements and leaderboards.** In App Store Connect, open the app's Game Center page (under
   Features or Services, depending on the App Store Connect version), then add every achievement and
   leaderboard from the tables below.
   - The **IDs must match exactly**: the game builds them from its save-file keys.
   - Each achievement and leaderboard also needs at least one localization (name, plus the
     description and image for achievements).
3. **Turn Game Center on** for the app version you submit (the Game Center section of the version
   page).
4. **Build signed.** Configure with your team id:
   ```
   cmake -S . -B build/ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DSPINDLE_IOS_TEAM_ID=<your team id>
   ```
   - With a team id set, the app carries `ios/spindle.entitlements`
     (`com.apple.developer.game-center`).
   - Without one (CI's unsigned builds) it builds without entitlements, and Game Center can't sign
     in.
5. **Test.** Install a signed development build on a device and sign in to Game Center with a
   sandbox tester account (Settings, then Game Center). Development builds talk to the sandbox
   environment.

**Achievement images:** App Store Connect wants a 512×512 or 1024×1024 image per achievement. Once
the 1.2.1 achievement icons land, the self-test writes a 512 px PNG for each one to
`<selftest out>/ach_icons/`.

## Achievements

Game Center allows 1000 points per app and at most 100 per achievement. The suggested points add up
to 850, which leaves room for future achievements. The four Christmas achievements can only be
earned during the event, so you may want to mark them **hidden** until earned.

| ID | Name | How to earn it | Points |
|---|---|---|---|
| `spindle.ach.first_pin` | first pin | place a needle | 5 |
| `spindle.ach.round_10` | round 10 | reach round 10 | 20 |
| `spindle.ach.round_25` | round 25 | reach round 25 | 50 |
| `spindle.ach.close_shaves` | close shaves | 5 close calls in one game | 25 |
| `spindle.ach.hot_hands` | hot hands | catch fire 3 times in one game | 30 |
| `spindle.ach.crowned` | crowned | take the crown | 15 |
| `spindle.ach.royalty` | royalty | take the crown 5 times in one game | 60 |
| `spindle.ach.ring_collector` | ring collector | take 5 rings in one game | 25 |
| `spindle.ach.ten_thousand` | ten thousand | score 10000 in one game | 20 |
| `spindle.ach.six_figures` | six figures | score 100000 in one game | 75 |
| `spindle.ach.on_the_board` | on the board | shoot your initials into a high score table | 30 |
| `spindle.ach.flawless` | flawless | win a game against someone without losing a try | 75 |
| `spindle.ach.tourist` | tourist | finish a game in every mode | 80 |
| `spindle.ach.thousand_needles` | thousand needles | 1000 needles placed on this machine | 60 |
| `spindle.ach.long_distance` | long distance | finish an online match | 30 |
| `spindle.ach.purple_patch` | purple patch | reach the SPINDLE rank 10 times | 70 |
| `spindle.ach.snowed_in` | snowed in | play a match during the Christmas event | 10 |
| `spindle.ach.unwrapped` | unwrapped | open 10 presents | 30 |
| `spindle.ach.door_opener` | door opener | clear 5 advent calendar doors | 40 |
| `spindle.ach.all_wrapped_up` | all wrapped up | clear all 25 advent calendar doors | 100 |

1.3's 21st achievement, *goodbye, spindle* (watch the end credits to the end), and the medal tiers
(silver, gold and platinum, docs/RULES.md "Medal tiers") are not reported: Game Center ids exist only
once they are made in App Store Connect, so `arcade::kGameCenterAchievementCount` keeps the reported
list at the twenty above. Reporting it later needs an id (for example `spindle.ach.goodbye_spindle`,
up to 100 points, which would still fit in the 1000) and the count raised to 21.

## Leaderboards

All twelve are **classic** leaderboards with an **integer** score format and **high to low** sort order.
Game Center keeps each player's best score.

| ID | Name | Notes |
|---|---|---|
| `spindle.lb.battle` | battle | |
| `spindle.lb.marathon` | marathon | |
| `spindle.lb.blitz` | blitz | |
| `spindle.lb.race` | race | |
| `spindle.lb.crown` | crown | |
| `spindle.lb.sabotage` | sabotage | |
| `spindle.lb.teams` | teams | the player's own score, not the team's |
| `spindle.lb.chaos` | chaos | |
| `spindle.lb.daily` | daily | could instead be a **recurring** leaderboard that resets daily. Game Center resets on its own clock, not the device's local midnight that spindle's daily tables use |
| `spindle.lb.oneshot` | one shot | |
| `spindle.lb.bounty` | bounty | |
| `spindle.lb.gauntlet` | gauntlet | the match score; the cabinet's "best stage" record stays local |

A new achievement or mode gets its ID automatically: `spindle.ach.<key>` from `progress.ini`'s
`[Achievements]` key, and `spindle.lb.<mode key>` from the mode's key in `settings.ini` and
`highscores.ini`. Add the matching entry in App Store Connect when one ships.
