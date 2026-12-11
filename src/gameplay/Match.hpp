#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "gameplay/LevelDef.hpp"
#include "gameplay/MatchRules.hpp"
#include "gameplay/Modes.hpp"
#include "gameplay/Playfield.hpp"
#include "gameplay/Rotor.hpp"
#include "gameplay/StyleMeter.hpp"
#include "gameplay/Scoring.hpp"

namespace spindle::gameplay {

inline constexpr int kMaxStations = 4;

enum class ParticipantKind { Human, Bot };

struct ParticipantSpec {
    int station = 0;
    ParticipantKind kind = ParticipantKind::Human;
    bool operator==(const ParticipantSpec&) const = default;
};

// One line of a station's score log (the style HUD): what scored, how much, and with what multiplier.
enum class LogKind { Needle, CloseCall, Ring, Burn, Clear, TimeBonus, FirstClear, Penalty, Spindle };
struct LogEntry {
    std::uint64_t tick = 0;
    std::int64_t points = 0;
    LogKind kind = LogKind::Needle;
    double mult = 1.0; // the rank multiplier on a needle (fire and gold are flags)
    bool onFire = false;
    bool gold = false;
};
inline constexpr std::size_t kLogSize = 8;

struct Participant {
    int station = 0;
    ParticipantKind kind = ParticipantKind::Human;
    int tries = 0;
    bool eliminated = false;
    int eliminatedRound = 0;
    std::uint64_t eliminatedTick = 0;
    int roundsCleared = 0;
    int totalPlaced = 0;
    int powerupsClaimed = 0;
    int presentsOpened = 0; // Christmas: present rings taken (each also counts in powerupsClaimed)
    int ignitions = 0;    // times this player caught fire
    int burnt = 0;        // needles their fire needles and purges burnt away
    int carriedCombo = 0; // fire-meter combo banked by clearing the previous round
    bool inRound = false; // plays the current (or upcoming) round

    // Score (docs/RULES.md "Score").
    std::int64_t score = 0;       // total over the match
    std::int64_t roundPoints = 0; // earned while playing the current round (shown at its end)
    std::int64_t roundBonus = 0;  // added at the last round end
    std::int64_t scoreBefore = 0; // total before the last round end
    int closeCalls = 0;
    int bestCombo = 0;
    int crownsWon = 0; // rounds won outright (most round points)

    // Modes (docs/RULES.md "Game modes").
    int team = -1;       // teams: 0 = P1 + P2, 1 = P3 + P4
    int raceWins = 0;    // race: rounds taken by clearing first
    int crownPoints = 0; // crown: round ends spent holding the crown

    // For the screen: when the last try was lost and the last close call landed (0 = never).
    std::uint64_t tryLostTick = 0;
    std::uint64_t closeCallTick = 0;

    // 1.2: the style meter, the round-end safe and the score log (docs/RULES.md "Style meter").
    style::StyleMeter style;
    PowerCarry carry;                    // timed powers waiting for this station's next round
    std::array<LogEntry, kLogSize> log{}; // ring buffer; `logged` counts every entry ever added
    std::uint64_t logged = 0;
    std::uint64_t rankTick = 0; // when the rank last changed (the HUD's letter pops)
    bool forfeited = false;     // left the match (online: disconnected or quit); never wins it
    void addLog(const LogEntry& e) { log[static_cast<std::size_t>(logged++ % kLogSize)] = e; }
    // The n-th most recent entry (0 = newest), if there is one.
    const LogEntry* recentLog(std::size_t n) const {
        if (n >= kLogSize || n >= logged) return nullptr;
        return &log[static_cast<std::size_t>((logged - 1 - n) % kLogSize)];
    }
};

struct MatchConfig {
    int tries = 3;
    double roundTimeLimit = 45.0;
    double readyDelay = 1.5;
    double resolveDelay = 1.75;
    int startRound = 1;
    std::uint32_t seed = 1;
    double rotationScale = 1.0;
    double needleScale = 1.0;
    std::vector<PowerupKind> powerups; // ring kinds rounds may contain; empty = powerups off

    // Fire meter (docs/RULES.md): a combo of quick placements; full = on fire for fireSeconds.
    bool fireMeter = false;
    int fireCombo = 8;
    double fireSeconds = 1.5;
    double fireChainWindow = 1.0;

    // The round end screen (tally): how long it plays. Off = a plain resolveDelay pause.
    scoring::TallyStyle tally = scoring::TallyStyle::Full;

    // The game mode: how rounds are scored and how the match ends.
    ModeRules mode{};

    // Christmas (docs/RULES.md "Christmas"): present rings join the enabled rings. Recorded in replays
    // and sent by the host online, so a match plays the same everywhere whatever the date there.
    bool christmas = false;
    bool operator==(const MatchConfig&) const = default;
};

// Tally: the round end screen (scores typed in, the crown moves) before the next round or the end.
enum class MatchPhase { Ready, Playing, Tally, Over };

enum class MatchEventType {
    RoundReady,     // value = round number
    RoundStarted,   // value = round number
    NeedleLaunched, // station
    NeedlePlaced,   // station
    StationCleared, // station
    StationFailed,  // station, value = 1 if timeout
    TryLost,        // station, value = tries left
    Eliminated,     // station
    SuddenDeath,    // value = number of players in it
    Winner,         // station
    NoWinner,
    PowerupClaimed, // station, value = PowerupKind
    TryGained,      // station, value = tries now (mend)
    ShieldBroke,    // station
    Ignited,        // station: the station is on fire
    Burned,         // station, value = needles burnt away this tick
    RoundScored,    // station, value = round points (one per player in the round, at its end)
    CrownTaken,     // station, value = previous holder (-1 = nobody)
    CrownLost,      // station: the holder was knocked out
    CloseCall,      // station: a needle stuck close to another
    RankUp,         // station, value = the new style rank
    RankDown,       // station, value = the new style rank
    SpindleStarted, // station: reached the SPINDLE rank, the buff is on
    SpindleEnded,   // station: the buff ran out (or a miss ended it)
    Bounced,        // station: the SPINDLE buff bounced a touch back
    BossRound,      // value = round number: this round is a boss round (after RoundReady)
    PresentOpened   // station, value = the PowerupKind inside (a PowerupClaimed of that kind follows)
};

struct MatchEvent {
    MatchEventType type;
    int station = -1;
    int value = 0;
};

// Runs a match: shared rotor, one playfield per station, rounds, tries, elimination and the
// tie-break rules. Fixed timestep; one call to tick() per simulation tick. Copyable: a copy is a full
// snapshot of the match (online rollback restores them); copies share the level provider.
class Match {
public:
    Match(const MatchConfig& config, const std::vector<ParticipantSpec>& participants, LevelProvider& levels);

    // fireRequests[s] = launch presses for station s during this tick (humans and bots alike).
    void tick(const std::array<int, kMaxStations>& fireRequests);

    // A station leaves the match for good at the current tick (online: a disconnect or a quit). It is
    // knocked out at once (Eliminated), never wins, and when it leaves at most one contender (or team)
    // standing, the match ends: at once between rounds, or with the round cut short when one is
    // being played (its points still count). False when there is nothing to forfeit.
    bool forfeit(int station);

    bool forfeitEnding() const { return forfeitEnd_; } // a forfeit left at most one contender
    int forfeitWinner() const { return forfeitWinner_; } // who wins then (-1 = nobody)

    void setPaused(bool paused) { paused_ = paused; }
    bool paused() const { return paused_; }

    MatchPhase phase() const { return phase_; }
    bool over() const { return phase_ == MatchPhase::Over; }
    int round() const { return round_; }
    bool suddenDeath() const { return suddenDeath_; }
    std::uint64_t tickCount() const { return tick_; }
    double phaseTime() const { return phaseTime_; }
    // The 3-2-1 shown (and counted out loud) over the ready pause; 0 outside it.
    int readyCount() const;
    double roundTime() const;
    double roundTimeLeft() const;
    const MatchConfig& config() const { return config_; }

    const Rotor& rotor() const { return rotor_; }
    const Playfield& field(int station) const { return fields_[static_cast<std::size_t>(station)]; }
    const std::optional<Participant>& participant(int station) const { return participants_[static_cast<std::size_t>(station)]; }
    int participantCount() const { return participantCount_; }
    int aliveCount() const;
    bool stationInRound(int station) const;

    int winnerStation() const { return winner_; }
    // Stations ordered best first (winner, then by later elimination, then needles placed).
    std::vector<int> standings() const;
    const RoundDecision& lastDecision() const { return lastDecision_; }
    const ModeRules& mode() const { return config_.mode; }
    int maxTries() const { return config_.mode.teams ? config_.tries * 2 : config_.tries; } // the pips a column shows
    // Teams: a team's shared tries; the winning team once the match is decided.
    int teamPool(int team) const { return team == 0 || team == 1 ? teamPools_[static_cast<std::size_t>(team)] : 0; }
    std::optional<int> winningTeam() const { return winningTeam_; }
    // Blitz: seconds left on the match clock.
    double clockLeft() const { return std::max(0.0, config_.mode.clockSeconds - clockUsed_); }
    int roundsPlayed() const { return roundsPlayed_; }
    // Chaos: this round's mutator. Sabotage: junk needles a station received for this round.
    Mutator mutator() const { return mutator_; }
    int junkFor(int station) const { return station >= 0 && station < kMaxStations ? junkThisRound_[static_cast<std::size_t>(station)] : 0; }
    // The mode's own count for a station: race wins, crown points, else 0.
    int modePoints(int station) const;

    // Crown: the station that won a round outright most recently and still holds it (-1 = nobody).
    int crownHolder() const { return crown_; }
    // The score shown during play: the total plus this round's points so far (the total alone between rounds).
    std::int64_t liveScore(int station) const;
    // Self-test and tests only: fills a station's style meter up to the SPINDLE rank at once.
    void forceSpindleForTest(int station);
    // Self-test: the next round prepared is `round` (reaches a boss round without playing nine).
    void skipToRoundForTest(int round);
    // Self-test: puts a magnet and a twin ring on the station's circle (in its widest gaps) and arms both.
    void newRingsForTest(int station);
    // Self-test: puts a present on the station's circle (in its widest gap), opening into the round's
    // first present ring. Christmas matches with rings on only.
    void presentForTest(int station);
    // The ring kinds rounds may hold: the enabled rings, plus presents in a Christmas match with rings on.
    const std::vector<PowerupKind>& ringKinds() const { return ringKinds_; }
    // What the presents of a round open into, in ring order (the same for every station). Pure: a
    // function of the seed, the round and the enabled rings, so tests can check it without a match.
    static std::vector<PowerupKind> presentContents(std::uint32_t seed, int round, const std::vector<PowerupKind>& enabled, int count);
    // A boss round: every score in it counts double (docs/RULES.md "Boss rounds").
    bool bossRound() const { return boss_; }
    // Bounty: the station whose live score reached the target first (-1 = nobody yet).
    int targetReachedBy() const { return targetReached_; }
    int crownBefore() const { return crownBefore_; } // holder before the last round end (for the crown's flight)
    // The round end screen of the last round: its timeline and who is in it.
    const scoring::TallyTiming& tallyTiming() const { return tally_; }
    bool tallied(int station) const { return station >= 0 && station < kMaxStations && tallied_[static_cast<std::size_t>(station)]; }

    std::vector<MatchEvent> takeEvents();

private:
    void prepareRound();
    void startRound();
    void resolveRound();
    void scoreRound(const std::vector<RoundOutcome>& outcomes);
    void updateCrown();
    void styleEvents(int station); // turns the style meter's changes into events
    RoundDecision decideRound(const std::vector<PlayerRecord>& players, const std::vector<RoundOutcome>& outcomes);
    void applyDecision(const RoundDecision& d);
    void sendJunk(int from, int count);
    std::vector<ScoreTotals> totals(bool aliveOnly = false) const;
    // Points as this round pays them: double in a boss round, and a needle by the bounty's crown holder doubles again.
    std::int64_t boosted(std::int64_t points, int station, bool needle) const;
    FieldConfig roundFieldConfig(Mutator m) const;
    int contenders() const;          // players (teams: teams) still able to win
    void updateForfeitWinner();      // who wins when the match ends by forfeit
    void forceForfeitDecision(RoundDecision& d);
    void finishByForfeit();          // ends the match between rounds after a forfeit
    void emit(MatchEventType type, int station = -1, int value = 0) { events_.push_back({type, station, value}); }

    MatchConfig config_;
    std::vector<PowerupKind> ringKinds_; // config_.powerups, plus Present in a Christmas match
    LevelProvider* levels_; // never null; a pointer so a Match can be copied and assigned
    FieldConfig fieldConfig_;
    std::array<std::optional<Participant>, kMaxStations> participants_{};
    std::array<Playfield, kMaxStations> fields_{};
    int participantCount_ = 0;
    Rotor rotor_;
    LevelDef level_;
    MatchPhase phase_ = MatchPhase::Ready;
    int round_ = 1;
    bool suddenDeath_ = false;
    bool boss_ = false;
    int targetReached_ = -1;
    std::vector<int> suddenDeathSet_;
    int tiedSuddenDeaths_ = 0;
    bool overAfterResolve_ = false;
    int winner_ = -1;
    bool paused_ = false;
    std::uint64_t tick_ = 0;
    std::uint64_t roundStartTick_ = 0;
    double phaseTime_ = 0.0;
    RoundDecision lastDecision_;
    int crown_ = -1;
    int crownBefore_ = -1;
    scoring::TallyTiming tally_{};
    std::array<bool, kMaxStations> tallied_{};
    std::array<int, 2> teamPools_{};
    std::optional<int> winningTeam_;
    double clockUsed_ = 0.0;
    int roundsPlayed_ = 0;
    int noClearStreak_ = 0;
    Mutator mutator_ = Mutator::None;
    std::array<int, kMaxStations> pendingJunk_{};
    std::array<int, kMaxStations> junkThisRound_{};
    std::array<int, kMaxStations> closeCallsThisRound_{};
    bool forfeitEnd_ = false; // a forfeit left at most one contender: the match ends
    int forfeitWinner_ = -1;  // the station that wins it then (-1 = nobody)
    std::vector<MatchEvent> events_;
};

} // namespace spindle::gameplay
