#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "arcade/Archives.hpp"
#include "arcade/Bookkeeping.hpp"
#include "arcade/Cabinet.hpp"
#include "arcade/Championship.hpp"
#include "arcade/Credits.hpp"
#include "arcade/Events.hpp"
#include "arcade/Haptics.hpp"
#include "arcade/HighScores.hpp"
#include "audio/MusicSynth.hpp"
#include "arcade/Presets.hpp"
#include "arcade/Progress.hpp"
#include "arcade/Records.hpp"
#include "arcade/Replay.hpp"
#include "arcade/InitialsEntry.hpp"
#include "arcade/Practice.hpp"
#include "arcade/VoteBox.hpp"
#include "audio/SoundId.hpp"
#include "bots/BotController.hpp"
#include "config/Settings.hpp"
#include "gameplay/LevelPack.hpp"
#include "gameplay/Match.hpp"
#include "players/PlayerManager.hpp"
#include "scripting/LuaSandbox.hpp"

namespace spindle::arcade {

// Vote: players join and vote for a game mode. Initials: after the last round end screen, players who
// made a high score table shoot their initials. OnlineMenu and OnlineLobby: online play's menu (host,
// join, name) and a room's line-up (docs/ONLINE.md); its matches play in Playing, its results in GameOver.
enum class ArcadeState { Attract, InsertCoin, Vote, Playing, Initials, GameOver, OnlineMenu, OnlineLobby };
// Inside Vote: voting (joining still open), the tie-break wheel, then the chosen mode's card.
enum class VotePhase { Voting, Spin, Intro };
// AttractPage (arcade/Cabinet.hpp): the loop's pages; [Cabinet] attract_pages says which show and when.
// A match outside the coin game: the level editor's test play, practice mode, a door of the Christmas
// advent calendar, a championship heat, or a match only watched (an exhibition of CPUs, a record game).
enum class SoloSession { None, TestPlay, Practice, Advent, Championship, Watch };

struct StationButtons {
    int firePresses = 0;
    bool startPressed = false;
    int leftPresses = 0;
    int rightPresses = 0;
    bool leftHeld = false; // held at the end of the tick (for hold-to-repeat)
    bool rightHeld = false;
};

// One simulation tick worth of cabinet input (edges, not levels).
struct ArcadeInput {
    std::array<StationButtons, gameplay::kMaxStations> stations{};
    int coins = 0;
    int serviceCredits = 0;
};

// SaveAppearance: settings().appearance changed in the machine; save it. RollCredits: the last spin was
// cleared for the first time; the app shows the end credits. SaveRecords: records() changed.
enum class ArcadeEventType { Sound, SaveBookkeeping, SaveHighScores, MatchStarted, MatchEnded, JoinRefused, Haptic, SaveProgress, SaveReplay,
                             SaveAppearance, RollCredits, SaveRecords, SaveChampionship };

struct ArcadeEvent {
    ArcadeEventType type = ArcadeEventType::Sound;
    audio::SoundId sound = audio::SoundId::Coin;
    int station = -1; // Haptic: the human station that feels it, -1 = every human
    HapticKind haptic = HapticKind::Tick;
    gameplay::ModeId mode = gameplay::ModeId::Battle; // SaveReplay: whose record changed
};

struct MatchResult {
    std::string date; // the local date the match started (daily codes)
    players::GameMode mode = players::GameMode::Singleplayer;
    players::Lineup lineup;
    int winner = -1;
    std::vector<int> standings;
    int finalRound = 0;
    std::array<int, gameplay::kMaxStations> roundsCleared{};
    std::array<std::int64_t, gameplay::kMaxStations> scores{};
    gameplay::ModeId gameMode = gameplay::ModeId::Battle;
    std::array<int, gameplay::kMaxStations> points{}; // race wins / crown points
    std::optional<int> winningTeam;                   // teams
};

using BotFactory = std::function<std::unique_ptr<bots::BotController>(config::Difficulty, std::uint64_t seed)>;

// The cabinet: attract, coins and credits, joining, the match, game over, back to attract.
// Pure logic on a fixed 240 Hz tick; the platform layer feeds input and draws the state.
class ArcadeMachine {
public:
    ArcadeMachine(const config::Settings& settings, gameplay::LevelProvider& levels, BotFactory botFactory,
                  Bookkeeping bookkeeping, std::uint64_t entropy);

    void applySettings(const config::Settings& settings);
    void tick(const ArcadeInput& input);

    void setServiceOpen(bool open);
    bool serviceOpen() const { return serviceOpen_; }
    void stationDisconnected(int station);
    void stationReconnected(int station);
    // The app went to the background (phone call, home button): a running match pauses and the pause
    // menu opens, so nobody comes back to a round already in motion.
    void suspend();
    // The match is paused behind the pause menu (docs/RULES.md "Pause").
    bool suspended() const { return suspended_; }
    // Whether the pause key or a playing station's start may pause: solo, practice and test play
    // always, a match with several players only on free play.
    bool pauseAllowed() const;
    bool requestPause();
    // Closes the pause: a match in play counts 3-2-1 (resumeCount) before it moves again.
    void resume();
    bool resuming() const { return resumeLeft_ > 0.0; }
    int resumeCount() const;        // 3, 2, 1 while counting back in, else 0
    double resumeFraction() const;  // 0..1 through the number being shown
    // Practice, test play and free-play games can start over; a coin game cannot restart for free.
    bool canRestart() const;
    bool restartMatch();
    // Leaves the match without saving anything: test play goes back to the editor, practice back to
    // its setup screen, a game back to the title.
    void quitMatch();
    static constexpr double kResumeStepSeconds = 0.6; // per number of the resume count. Uncalibrated.
    static constexpr int kResumeFrom = 3;

    ArcadeState state() const { return state_; }
    AttractPage attractPage() const { return attractPage_; }
    // The "what's new" card: shown once, on the first attract loop after `version` changed.
    void setWhatsNew(std::vector<std::string> lines, std::string version);
    const std::vector<std::string>& whatsNew() const { return whatsNew_; }
    const std::string& whatsNewVersion() const { return whatsNewVersion_; }
    bool whatsNewPending() const { return !whatsNew_.empty() && bookkeeping_.seenVersion != whatsNewVersion_; }
    // The spindle archives (data/archives.txt): the extras page, and one card in the attract loop after
    // the stats (the next history entry or unlocked note each time round).
    void setArchives(Archives a) { archives_ = std::move(a); }
    const Archives& archives() const { return archives_; }
    std::size_t archiveCardIndex() const { return archiveCard_; }
    double stateTime() const { return stateTime_; }
    double pageTime() const { return pageTime_; }
    // Seconds the attract loop has run with nobody pressing anything ([Cabinet] dim_minutes); 0 outside it.
    double attractIdle() const { return state_ == ArcadeState::Attract ? attractIdle_ : 0.0; }
    // Something outside the machine's input was touched (a phone tap, a menu): the attract loop wakes.
    void noteActivity() { attractIdle_ = 0.0; }

    const Credits& credits() const { return credits_; }
    Credits& credits() { return credits_; }
    const Bookkeeping& bookkeeping() const { return bookkeeping_; }
    Bookkeeping& bookkeeping() { return bookkeeping_; }
    const config::Settings& settings() const { return settings_; }

    // The match being played or shown: the machine's own, or an online match it is linked to.
    const gameplay::Match* match() const { return linked_ ? linked_ : match_.get(); }
    gameplay::Match* matchForTest() { return match_.get(); } // the self-test's hooks
    const players::Lineup& lineup() const { return lineup_; }
    const std::array<bool, gameplay::kMaxStations>& joined() const { return joined_; }
    // The vote screen.
    double voteTimeLeft() const;
    const VoteBox& vote() const { return vote_; }
    VotePhase votePhase() const { return votePhase_; }
    double votePhaseTime() const { return votePhaseTime_; }
    const std::vector<int>& wheel() const { return wheel_; } // card indices on the tie-break wheel
    int wheelResult() const { return wheelResult_; }          // the slice it stops on
    gameplay::ModeId chosenMode() const { return chosenMode_; }
    gameplay::ModeId currentMode() const { return currentMode_; } // the match (or demo) being played
    std::vector<gameplay::ModeId> enabledModes() const;
    double gameOverTimeLeft() const;
    double needCoinFlash(int station) const { return needCoin_[static_cast<std::size_t>(station)]; }
    bool stationWaitingForReconnect(int station) const;
    bool pausedForDisconnect() const;
    const std::optional<MatchResult>& lastResult() const { return lastResult_; }
    const bots::BotController* bot(int station) const { return bots_[static_cast<std::size_t>(station)].get(); }

    // High scores. The platform loads the tables at boot and tells the machine today's local date.
    // What the live music should do now (docs/MUSIC.md): the title song on attract; in a match the
    // layers build with the humans' fire meters, the hot sections play while one of them is on fire and
    // the SPINDLE layer joins at the SPINDLE rank; boss rounds, the round end screen and the results
    // have their own songs.
    struct MusicCue {
        audio::MusicScene scene = audio::MusicScene::Off;
        float intensity = 0.0f;
        audio::MusicFlavor flavor = audio::MusicFlavor::Normal; // the mode's colour on the match music
        bool late = false;                                      // round kLateMusicRound and on: match B
    };
    static constexpr int kLateMusicRound = 10;
    MusicCue musicCue() const;

    // Replays (docs/RULES.md "Replays"): the build id written into new ones, and each mode's record game.
    void setReplayBuild(std::string build) { replayBuild_ = std::move(build); }
    const std::string& replayBuild() const { return replayBuild_; }
    // Takes a saved replay; refused (false) when another build recorded it.
    bool setReplay(Replay r);
    const std::optional<Replay>& replay(gameplay::ModeId mode) const { return replays_[static_cast<std::size_t>(mode)]; }
    void clearReplays();
    // The record being shown on the attract loop (Replay page), if any.
    const Replay* showingReplay() const { return replayShowing_ ? &*replays_[static_cast<std::size_t>(*replayShowing_)] : nullptr; }
    static constexpr double kReplayMaxTime = 75.0;

    void setProgress(Progress p) { progress_ = std::move(p); }
    // The Christmas event (docs/RULES.md "Christmas"): while it runs the seasonal theme and needle skin
    // are open to everyone, new matches carry presents and the advent calendar opens. The app sets it
    // from [Events] and the local date (arcade/Events.hpp).
    void setChristmasActive(bool on) { christmasActive_ = on; }
    bool christmasActive() const { return christmasActive_; }
    // What is drawn: the wanted theme or skin, or classic while it is locked (arcade/Progress).
    render::ThemeId resolveTheme(render::ThemeId wanted) const;
    render::NeedleSkin resolveSkin(render::NeedleSkin wanted) const;
    // What a set of looks draws as now: while the event runs and nobody has picked a look yet
    // (appearance.picked), festive with candy cane needles; otherwise resolveTheme / resolveSkin.
    render::ThemeId drawnTheme(const config::Settings::Appearance& a) const;
    render::NeedleSkin drawnSkin(const config::Settings::Appearance& a) const;
    bool eventLooks(const config::Settings::Appearance& a) const { return christmasActive_ && !a.picked; }
    render::ThemeId theme() const { return drawnTheme(settings_.appearance); }
    render::NeedleSkin needleSkin() const { return drawnSkin(settings_.appearance); }
    // A theme row outside the service menu (the pause menu): steps to the next available theme,
    // plays the switch sound and emits SaveAppearance so the platform writes settings.ini.
    render::ThemeId stepTheme(int dir);
    // The gauntlet's level pack (the built-in starter pack until the operator picks another).
    void setGauntletPack(gameplay::LevelPack pack);
    // Level editor test play (docs/RULES.md "Level editor"): station 1 plays one level alone, from the
    // attract screen only; no credits, scores, achievements or replays. The result waits to be taken.
    struct TestPlayResult {
        bool cleared = false;
        bool aborted = false;
        gameplay::FailReason reason = gameplay::FailReason::None;
        std::int64_t score = 0;
        int placed = 0;
    };
    bool startTestPlay(gameplay::LevelDef level);
    bool testPlaying() const { return session_ == SoloSession::TestPlay; }
    SoloSession soloSession() const { return session_; }
    void abortTestPlay();
    std::optional<TestPlayResult> takeTestPlayResult();
    const gameplay::LevelPack& gauntletPack() const { return packLevels_.pack(); }
    // Practice (docs/RULES.md "Practice"): from the attract screen only. A pack source needs the pack.
    bool startPractice(const PracticeSetup& setup, std::optional<gameplay::LevelPack> pack = std::nullopt);
    bool practicing() const { return session_ == SoloSession::Practice; }
    const PracticeSetup& practice() const { return practice_; }
    int practiceStages() const { return soloLevels_.size(); } // a pack source's stage count
    void setPracticeOptions(bool aimGuide, bool slowMotion);
    // Previous / next round (bosses step to the next boss); the attempt starts again there.
    bool practiceStep(int delta);
    const PracticeStats& practiceRoundStats() const { return practiceRound_; }
    const PracticeStats& practiceSessionStats() const { return practiceSession_; }
    // True once after practice ended (a run is over, or the player left): the app shows the setup again.
    bool takePracticeEnded();
    // The advent calendar (docs/RULES.md "Christmas"): how many doors are open today (the app sets it
    // from the date; none while the event is off). A door is played alone at station 1 with
    // christmas::kAdventTries tries, from the attract screen only; its result goes into progress and
    // waits to be taken (the app shows the calendar again).
    void setAdventDoorsOpen(int n) { adventDoors_ = std::clamp(n, 0, christmas::kDoors); }
    int adventDoorsOpen() const { return christmasActive_ && adventPack_ ? std::min(adventDoors_, static_cast<int>(adventPack_->levels.size())) : 0; }
    bool startAdvent(int door);
    bool adventPlaying() const { return session_ == SoloSession::Advent; }
    int adventDoor() const { return advent_.door; }
    int adventTriesLeft() const { return advent_.triesLeft; }
    std::int64_t adventBest() const { return advent_.best; } // this visit's best try so far
    struct AdventResult {
        int door = 0;
        bool cleared = false;   // this visit cleared it
        std::int64_t score = 0; // this visit's best attempt
        bool played = false;    // at least one attempt finished (false: left before the first ended)
    };
    std::optional<AdventResult> takeAdventEnded();

    // The world championship (docs/RULES.md "World championship"): the tournament in progress, saved to
    // championship.ini on SaveChampionship. Free play only: the app's championship screen sets it up and
    // plays each heat from the attract screen; a heat's end brings that screen back (takeHeatEnded).
    const Championship& championship() const { return championship_; }
    void setChampionship(Championship c) { championship_ = std::move(c); }
    bool startChampionship(std::vector<Entrant> entrants, gameplay::ModeId heatMode, std::optional<MatchPreset> preset);
    bool playChampionshipHeat();
    bool championshipPlaying() const { return session_ == SoloSession::Championship; }
    void abandonChampionship();
    // The entrant at a station in the heat under way ("" outside a heat or for an empty station).
    std::string_view heatName(int station) const;
    struct HeatEnded {
        bool recorded = false; // false: left from the pause menu; the heat is played again
        int winner = -1;       // the entrant who went through
        std::string heat;      // the heat's label ("round 1  heat 2 of 4", "final")
    };
    std::optional<HeatEnded> takeHeatEnded();

    // Watching (docs/RULES.md "Watch"): from the attract or press start screen, a match nobody plays:
    // CPUs of the chosen skills in a mode (2 to 4 of them, teams always 4), or a mode's record game
    // replayed to its end. Nothing is kept: no credits, scores, records, replays, stats or achievements.
    // The pause menu leaves it; the end holds kWatchEndHold seconds and takeWatchEnded() is set.
    bool startExhibition(gameplay::ModeId mode, const std::vector<config::Difficulty>& skills);
    bool watchRecord(gameplay::ModeId mode);
    bool watching() const { return session_ == SoloSession::Watch; }
    bool watchingRecord() const { return watching() && watch_.record; }
    const Replay* watchedRecord() const { return watchingRecord() ? &*replays_[static_cast<std::size_t>(watch_.mode)] : nullptr; }
    bool takeWatchEnded();
    static constexpr double kWatchEndHold = 4.0;
    // Toasts keep turning while a screen outside the attract loop is up (the advent calendar).
    void tickToasts(double dt);
    const Progress& progress() const { return progress_; }
    Progress& progress() { return progress_; }
    // The cabinet's personal records per mode (records.ini), and the ones each station set this match.
    const Records& records() const { return records_; }
    void setRecords(Records r) { records_ = std::move(r); }
    std::vector<RecordKind> newRecords(int station) const;
    // The boss rush just played: 0 not cleared, 1 all ten bosses beaten, 2 beaten for the first time
    // (the obsidian needles and the boss slayer look are unlocked).
    int bossRushCleared() const { return bossRushCleared_; }
    // The achievement a station just earned, shown in its column for a few seconds.
    struct Toast {
        Achievement achievement = Achievement::FirstPin;
        double timeLeft = 0.0;
        Tier tier = Tier::Bronze; // above bronze: a harder medal for an achievement already earned
    };
    const std::optional<Toast>& toast(int station) const { return toasts_[static_cast<std::size_t>(station)]; }
    int toastsQueued(int station) const { return static_cast<int>(toastQueue_[static_cast<std::size_t>(station)].size()); }
    // An achievement earned outside the match's own checks (an event, an online race, the self-test):
    // saved with progress and, if it is new, queued as that station's pop-up like any other.
    void awardAchievement(int station, Achievement a) { earned(station, progress_.earn(a)); }
    // The end credits rolled to their last card (goodbye, spindle): counted, and the pop-up queued for
    // `station` (the one that cleared the last spin, or the first).
    void creditsWatched(int station = 0) { earned(station, progress_.addCreditsWatched()); }
    // The pop-up's animation (menus/AchievementAnim.hpp): its length, and when the medal turns over and
    // lands on the trophy counter (each with its sound).
    static constexpr double kToastSeconds = 3.0;
    static constexpr double kToastFlipAt = 0.35;
    static constexpr double kToastLandAt = 2.4;
    static constexpr double kStatsTime = 9.0; // "this machine"; the statistics board's pages follow it
    static constexpr double kHolidaysTime = 7.0;
    static constexpr double kArchiveTime = 10.0;

    void setHighScores(HighScores h) { highScores_ = std::move(h); }
    const HighScores& highScores() const { return highScores_; }
    HighScores& highScores() { return highScores_; }
    void setToday(std::string_view isoDate) { highScores_.setToday(isoDate); }
    // A player shooting their initials (knocked out mid-match, or after the last round), if any.
    const std::optional<InitialsEntry>& entry(int station) const { return entries_[static_cast<std::size_t>(station)]; }
    bool entering(int station) const;
    // Table the current match's scores go into (one per game mode), and the one the attract page shows.
    // The table this game's scores go to: the mode's own, or the last spin's beside the gauntlet's.
    std::string_view scoreTable() const { return finalePlaying() ? kFinaleTable : gameplay::modeKey(currentMode_); }
    static constexpr std::string_view kFinaleTable = "lastspin";
    std::string_view attractTable() const { return gameplay::modeKey(gameplay::kEveryMode[static_cast<std::size_t>(attractTable_)]); }
    // Every table highscores.ini may hold (the mode keys, in gameplay::kEveryMode order).
    static constexpr std::array<std::string_view, gameplay::kModeIdCount> kScoreTables{
        "battle", "marathon", "blitz", "race", "crown", "sabotage", "teams", "chaos", "daily", "oneshot", "bounty", "gauntlet", "infinite", "bossrush"};

    std::vector<ArcadeEvent> takeEvents();

    // ---- online play (docs/ONLINE.md). arcade/OnlinePlay runs the room and the network; the machine
    // shows its screens and plays its matches like any other, but an online match is never paused, never
    // goes to the high score tables or replays, and only this device's player (the Human seat; the other
    // devices' players are Remote) earns progress.
    bool enterOnline();    // from the attract or insert coin screen: the online menu
    void showOnlineMenu(); // the online menu again (left a room, or it closed)
    void showOnlineLobby(); // a room's line-up (joined, or back after a match)
    void leaveOnline();    // back to the attract screen
    bool inOnline() const { return state_ == ArcadeState::OnlineMenu || state_ == ArcadeState::OnlineLobby || linked_ != nullptr; }
    // Plays a match an online session runs: `view` is the session's present (it must outlive the link,
    // which ends with the next online screen). Every device in the room plays the same match.
    void beginLinkedMatch(const gameplay::Match& view, gameplay::ModeId mode, const players::Lineup& lineup);
    // The session's presentation events (each once, in order): sounds and haptics.
    void linkedEvents(const std::vector<gameplay::MatchEvent>& events);
    // The linked match is over: to its results. Completed (it finished with every device's input in)
    // counts for progress and the long distance achievement and reports MatchEnded; out of sync or
    // abandoned keeps nothing.
    void finishLinkedMatch(bool completed);
    bool linked() const { return linked_ != nullptr; }
    // The match settings this cabinet would play `mode` with (an online host's are everyone's).
    gameplay::MatchConfig configFor(gameplay::ModeId mode) { return matchConfig(false, mode); }

    // ---- 1.3 extras (docs/RULES.md "Extras"). A game picked on the Extras screen waits on the press
    // start screen like any coin game (a credit each, free on free play); its vote shows only its card.
    // It stays picked through game over and rematches, and ends on the attract loop.
    struct ExtraGame {
        gameplay::ModeId mode = gameplay::ModeId::Infinite;
        bool finale = false; // the last spin: the gauntlet on the built-in finale pack
        // A custom match (docs/RULES.md "Custom matches"): the preset's mode and rules, free play only.
        // It is a friendly: no high scores, records, record games, ghost, achievements or stats.
        std::optional<MatchPreset> preset;
        static ExtraGame of(gameplay::ModeId m) {
            ExtraGame g;
            g.mode = m;
            return g;
        }
        static ExtraGame lastSpin() {
            ExtraGame g;
            g.finale = true;
            return g;
        }
        static ExtraGame custom(MatchPreset p) {
            ExtraGame g;
            g.preset = std::move(p);
            return g;
        }
        bool operator==(const ExtraGame&) const = default;
    };
    // From the attract or press start screen; false anywhere else (or the last spin without its pack).
    bool chooseExtra(const ExtraGame& g);
    const std::optional<ExtraGame>& extraGame() const { return extra_; }
    bool finaleAvailable() const { return finaleLevels_.size() > 0; }
    bool finalePlaying() const { return extra_ && extra_->finale; } // the extra game is the last spin
    bool friendly() const { return extra_ && extra_->preset.has_value(); } // a custom match
    const gameplay::LevelPack& finalePack() const { return finaleLevels_.pack(); }
    // The modes the next vote offers: the extra game's alone, else the enabled vote modes.
    std::vector<gameplay::ModeId> voteModes() const;

    // Rematch (docs/RULES.md "Rematch"): for kRematchSeconds after a local match's results come up, the
    // humans who played it press start at their stations (a credit each unless free play) to play it
    // again at once: same stations, CPUs, mode and settings, no vote. It starts when they are all in, or
    // when the time runs out with at least one in. Anyone else pressing start opens a new game as before.
    static constexpr double kRematchSeconds = 10.0;
    bool rematchOpen() const;
    double rematchTimeLeft() const;
    bool rematchWanted(int station) const; // played the last match as a human
    bool rematchIn(int station) const;

    // Ghost of your best (docs/RULES.md "Ghost"): a human alone in a match whose mode has a record game
    // plays the record's levels (its seed and settings) while the record holder's column replays beside
    // them, see-through, in a free column. Off with [Arcade] ghost = 0.
    const gameplay::Match* ghost() const { return ghost_.get(); }
    int ghostStation() const { return ghostStation_; } // the record holder's station in the ghost match
    int ghostColumn() const { return ghostColumn_; }   // the free column it is drawn in (-1 = none)
    const std::string& ghostName() const { return ghostName_; }
    // The levels a mode's record game plays (the service menu's replay check plays them again).
    gameplay::LevelProvider& replayLevels(gameplay::ModeId mode) { return levelsFor(mode); }

    // Durations (seconds), exposed for screens and tests.
    static constexpr double kTitleTime = 7.0;
    static constexpr double kHowToTime = 8.0;
    static constexpr double kWhatsNewTime = 9.0;
    static constexpr double kDemoMaxTime = 50.0;
    static constexpr double kDemoEndHold = 3.0;
    static constexpr double kHighScoresTime = 9.0;
    static constexpr double kInsertCoinIdle = 30.0; // [Cabinet] idle_seconds' default
    static constexpr double kInitialsHold = 1.2; // the saved names stay up this long before the results

private:
    void enter(ArcadeState s);
    void enterAttractPage(AttractPage p);
    void nextAttractPageNow(); // the page after this one in the loop ([Cabinet] attract_pages)
    AttractPage pickAttractPage(std::optional<AttractPage> from);
    std::vector<std::string> whatsNew_;
    std::string whatsNewVersion_;
    void startDemo();
    void startMatch(gameplay::ModeId mode);
    void enterVote();
    void tickVote(const ArcadeInput& input, double dt);
    void finishVote();
    void startIntro();
    bool nextAttractTable();
    void endMatch();
    void tickMatch(const ArcadeInput& input, bool demo);
    void handleCoins(const ArcadeInput& input);
    void tryJoin(int station);
    void startEntry(int station);
    void tickEntries(const ArcadeInput& input, double dt);
    void tallySounds(const gameplay::Match& m, bool demo);
    void countSounds(const gameplay::Match& m, bool demo);
    void matchFeedback(const gameplay::Match& m, const gameplay::MatchEvent& e, bool demo, bool solo);
    MatchResult resultOf(const gameplay::Match& m) const;
    void updatePause();
    void sound(audio::SoundId id, bool demo = false);
    void haptic(HapticKind kind, int station, bool demo = false); // humans only, never in the demo
    gameplay::MatchConfig matchConfig(bool demo, gameplay::ModeId mode);
    void startMatchWith(gameplay::ModeId mode, const std::optional<players::Lineup>& keep);
    void tickRematch(const ArcadeInput& input);
    void startGhost(const gameplay::MatchConfig& planned);
    void tickGhost();

    config::Settings settings_;
    gameplay::LevelProvider& levels_;
    gameplay::PackLevelProvider packLevels_;   // the gauntlet's stages
    gameplay::PackLevelProvider finaleLevels_; // the last spin's (data/packs/finale.pack)
    gameplay::PackLevelProvider& packFor() { return finalePlaying() ? finaleLevels_ : packLevels_; }
    gameplay::LevelProvider& levelsFor(gameplay::ModeId mode) { return gameplay::modeRules(mode).levelPack ? packFor() : levels_; }
    std::optional<ExtraGame> extra_;
    // Rematch: who played the last local match as a human, who pressed start for another.
    std::optional<players::Lineup> rematchLineup_;
    std::array<bool, gameplay::kMaxStations> rematchIn_{};
    // Ghost: the record game replayed beside a lone player.
    std::unique_ptr<gameplay::Match> ghost_;
    std::optional<Replay> ghostReplay_;
    std::optional<ReplayPlayer> ghostPlayer_;
    int ghostStation_ = -1;
    int ghostColumn_ = -1;
    std::string ghostName_;
    BotFactory botFactory_;
    Bookkeeping bookkeeping_;
    Credits credits_;
    scripting::Pcg32 rng_;

    ArcadeState state_ = ArcadeState::Attract;
    AttractPage attractPage_ = AttractPage::Title;
    double stateTime_ = 0.0;
    double pageTime_ = 0.0;
    double attractIdle_ = 0.0;
    double demoOverTime_ = 0.0;
    double matchSeconds_ = 0.0;

    std::array<bool, gameplay::kMaxStations> joined_{};
    std::array<double, gameplay::kMaxStations> needCoin_{};
    std::array<bool, gameplay::kMaxStations> disconnected_{};
    players::Lineup lineup_;
    std::unique_ptr<gameplay::Match> match_;
    const gameplay::Match* linked_ = nullptr; // an online session's match (arcade/OnlinePlay)
    std::array<std::unique_ptr<bots::BotController>, gameplay::kMaxStations> bots_{};
    std::optional<MatchResult> lastResult_;
    HighScores highScores_;
    Progress progress_;
    ReplayRecorder recorder_;
    std::string replayBuild_ = "unknown";
    std::array<std::optional<Replay>, gameplay::kModeIdCount> replays_{};
    std::optional<gameplay::ModeId> replayShowing_;
    std::optional<ReplayPlayer> replayPlayer_;
    std::array<bool, gameplay::kMaxStations> entryTop_{}; // finished their initials at the top of the table
    int replayKeptFor_ = -1;
    std::string matchDate_;                              // the station whose name the kept replay carries
    void maybeKeepReplay();
    std::array<std::optional<Toast>, gameplay::kMaxStations> toasts_{};
    struct QueuedToast {
        Achievement achievement = Achievement::FirstPin;
        Tier tier = Tier::Bronze;
    };
    std::array<std::vector<QueuedToast>, gameplay::kMaxStations> toastQueue_{};
    std::array<int, gameplay::kMaxStations> spindles_{}; // SPINDLE ranks reached this match (purple patch)
    std::array<int, gameplay::kMaxStations> launches_{}; // needles launched this match
    std::array<std::array<int, kRingKindCount>, gameplay::kMaxStations> ringsTaken_{}; // rings taken this match, per kind
    Records records_;
    int bossRushCleared_ = 0;
    struct PendingRecord {
        gameplay::ModeId mode = gameplay::ModeId::Battle;
        RecordKind kind = RecordKind::HighestScore;
        std::int64_t value = 0;
    };
    std::array<std::vector<PendingRecord>, gameplay::kMaxStations> newRecords_{}; // set this match, named once initials are in
    bool christmasActive_ = false;
    StationProgress stationProgress(int station) const;
    void submitRecords(int station, const StationProgress& sp);
    void nameRecords(int station, std::string_view name);
    void earned(int station, const std::vector<Achievement>& list);
    void updateProgress();
    std::array<std::optional<InitialsEntry>, gameplay::kMaxStations> entries_{};
    std::array<bool, gameplay::kMaxStations> entryPending_{}; // knocked out: entry starts when the round end screen is over
    std::array<bool, gameplay::kMaxStations> entryChecked_{}; // this match's score was already offered to the tables
    double entriesDoneTime_ = 0.0;
    VoteBox vote_;
    VotePhase votePhase_ = VotePhase::Voting;
    double votePhaseTime_ = 0.0;
    std::vector<int> wheel_;
    int wheelResult_ = 0;
    int wheelSlice_ = 0;
    std::array<HoldRepeat, gameplay::kMaxStations> voteLeft_{}, voteRight_{};
    gameplay::ModeId chosenMode_ = gameplay::ModeId::Battle;
    gameplay::ModeId currentMode_ = gameplay::ModeId::Battle;
    int attractTable_ = 0;
    Archives archives_;
    std::size_t archiveCard_ = 0;      // the card on the archive page
    std::size_t archiveCardsShown_ = 0;
    int tallyTicks_ = 0; // round end screen sounds already played this tally
    bool tallyDone_ = false;
    bool tallyCrown_ = false;
    int countSaid_ = 0; // the ready pause's 3-2-1 already counted out loud (0 = none)
    bool serviceOpen_ = false;
    SoloSession session_ = SoloSession::None;
    gameplay::PackLevelProvider soloLevels_; // test play's one level, or the pack being practised
    std::optional<TestPlayResult> testResult_;
    void finishTestPlay(bool aborted);
    void beginSoloLineup();
    void beginTestMatch();
    PracticeSetup practice_;
    PracticeStats practiceRound_;
    PracticeStats practiceSession_;
    std::uint32_t practiceSeed_ = 1;
    std::uint64_t practiceRoundStart_ = 0;
    bool practiceEnded_ = false;
    int slowPhase_ = 0;
    std::array<int, gameplay::kMaxStations> slowFire_{}; // slow motion: presses waiting for the match's next tick
    void beginPracticeAttempt();
    void practiceMatchOver();
    void finishPractice();
    void practiceEvent(const gameplay::MatchEvent& e);
    std::optional<gameplay::LevelPack> adventPack_; // the calendar's 25 doors (data/packs/advent.pack)
    int adventDoors_ = 0;
    struct AdventVisit {
        int door = 0;
        int triesLeft = 0;
        std::int64_t best = 0;
        bool cleared = false;
        bool played = false;
    } advent_;
    std::uint32_t adventSeed_ = 1;
    std::optional<AdventResult> adventEnded_;
    Championship championship_;
    std::array<int, gameplay::kMaxStations> heatEntrant_{-1, -1, -1, -1}; // the entrant at each station
    std::array<int, gameplay::kMaxStations> heatNeedles_{};
    std::optional<HeatEnded> heatEnded_;
    void beginHeat();
    void heatMatchOver();
    void finishHeat(std::optional<HeatEnded> ended);
    struct WatchPlan {
        bool record = false;
        gameplay::ModeId mode = gameplay::ModeId::Battle;
        std::vector<config::Difficulty> skills;
        std::uint32_t seed = 1;
    } watch_;
    double watchOverTime_ = 0.0;
    bool watchEnded_ = false;
    void beginWatch();
    void finishWatch();
    void beginAdventAttempt();
    void adventMatchOver();
    void finishAdvent();
    bool suspended_ = false;
    double resumeLeft_ = 0.0;
    int resumeSaid_ = 0;
    void tickResume(double dt);
    std::vector<ArcadeEvent> events_;
};

const char* arcadeStateName(ArcadeState s);
// The match music's flavour for a mode (docs/SETTINGS.md "music_volume").
audio::MusicFlavor musicFlavor(gameplay::ModeId mode);

} // namespace spindle::arcade
