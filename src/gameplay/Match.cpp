#include "gameplay/Match.hpp"

#include <algorithm>
#include <cmath>

#include "collision/Collision.hpp"
#include "engine/Log.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::gameplay {
namespace {
bool inSet(const std::vector<int>& set, int station) { return std::find(set.begin(), set.end(), station) != set.end(); }
} // namespace

Match::Match(const MatchConfig& config, const std::vector<ParticipantSpec>& participants, LevelProvider& levels)
    : config_(config), levels_(&levels), fieldConfig_(makeFieldConfig(config.needleScale)) {
    if (config_.mode.forcedTries > 0) config_.tries = config_.mode.forcedTries; // one shot
    config_.tries = std::clamp(config_.tries, 1, 9);
    config_.fireCombo = std::clamp(config_.fireCombo, 2, 99);
    config_.fireSeconds = std::clamp(config_.fireSeconds, 0.25, 10.0);
    config_.fireChainWindow = std::clamp(config_.fireChainWindow, 0.25, 10.0);
    fieldConfig_.fireEnabled = config_.fireMeter;
    fieldConfig_.fireCombo = config_.fireCombo;
    fieldConfig_.fireTicks = static_cast<int>(std::lround(config_.fireSeconds * geom::kTickRate));
    fieldConfig_.chainWindowTicks = static_cast<int>(std::lround(config_.fireChainWindow * geom::kTickRate));
    // A heat ring does nothing without the fire meter, so rounds never get one then.
    if (!config_.fireMeter) std::erase(config_.powerups, PowerupKind::Heat);
    std::erase(config_.powerups, PowerupKind::Present); // never enabled directly: the event adds it
    ringKinds_ = config_.powerups;
    if (config_.christmas && !config_.powerups.empty()) ringKinds_.push_back(PowerupKind::Present);
    for (const ParticipantSpec& spec : participants) {
        if (spec.station < 0 || spec.station >= kMaxStations) continue;
        auto& slot = participants_[static_cast<std::size_t>(spec.station)];
        if (slot) continue; // one participant per station
        Participant p;
        p.station = spec.station;
        p.kind = spec.kind;
        p.tries = config_.tries;
        slot = p;
        ++participantCount_;
    }
    // Teams: P1 + P2 against P3 + P4, each team with one shared pool of tries (shown on every member).
    if (config_.mode.teams) {
        for (auto& p : participants_)
            if (p) p->team = p->station < 2 ? 0 : 1;
        for (int t = 0; t < 2; ++t) {
            const bool any = std::any_of(participants_.begin(), participants_.end(), [t](const auto& p) { return p && p->team == t; });
            teamPools_[static_cast<std::size_t>(t)] = any ? config_.tries * 2 : 0;
        }
        for (auto& p : participants_)
            if (p) p->tries = teamPools_[static_cast<std::size_t>(p->team)];
    }
    round_ = std::max(1, config_.startRound);
    prepareRound();
}

double Match::roundTime() const {
    if (phase_ != MatchPhase::Playing) return 0.0;
    return static_cast<double>(tick_ - roundStartTick_) * geom::kTickSeconds;
}

double Match::roundTimeLeft() const {
    if (phase_ != MatchPhase::Playing) return config_.roundTimeLimit;
    return std::max(0.0, config_.roundTimeLimit - roundTime());
}

int Match::aliveCount() const {
    int n = 0;
    for (const auto& p : participants_)
        if (p && p->tries > 0 && !p->eliminated) ++n;
    return n;
}

bool Match::stationInRound(int station) const {
    if (station < 0 || station >= kMaxStations) return false;
    const auto& p = participants_[static_cast<std::size_t>(station)];
    return p && p->inRound;
}

int Match::modePoints(int station) const {
    if (station < 0 || station >= kMaxStations) return 0;
    const auto& p = participants_[static_cast<std::size_t>(station)];
    if (!p) return 0;
    switch (config_.mode.end) {
    case MatchEnd::FirstTo: return p->raceWins;
    case MatchEnd::Rounds: return p->crownPoints;
    case MatchEnd::Stages: return p->roundsCleared;
    default: return 0;
    }
}

FieldConfig Match::roundFieldConfig(Mutator m) const {
    FieldConfig fc = fieldConfig_;
    if (suddenDeath_) fc.fireEnabled = false; // no fire in sudden death: like the rings, it is skill alone
    if (m == Mutator::Tiny || m == Mutator::Big) {
        fc.ballRadius *= m == Mutator::Tiny ? kTinyFactor : kBigFactor;
        fc.minSeparation = collision::minSeparation(fc.needleLength, fc.ballRadius);
        const double seconds = (2.0 * fc.ballRadius) / fc.needleSpeed;
        fc.minFireIntervalTicks = std::max(1, static_cast<int>(std::ceil(seconds * geom::kTickRate)));
    }
    return fc;
}

std::vector<PowerupKind> Match::presentContents(std::uint32_t seed, int round, const std::vector<PowerupKind>& enabled, int count) {
    std::vector<PowerupKind> pool;
    for (PowerupKind k : enabled)
        if (k != PowerupKind::Present && !contains(pool, k)) pool.push_back(k);
    std::vector<PowerupKind> out;
    if (pool.empty() || count <= 0) return out;
    // Its own stream (not the level script's or the junk's), so presents never move anything else.
    scripting::Pcg32 rng((static_cast<std::uint64_t>(seed) << 20) ^ (static_cast<std::uint64_t>(std::max(0, round)) << 4) ^ 0xC0FFEEU,
                         std::uint64_t{0x9E3779B97F4A7C15U});
    for (int i = 0; i < count; ++i) out.push_back(pool[rng.next() % static_cast<std::uint32_t>(pool.size())]);
    return out;
}

void Match::prepareRound() {
    // Powerup rings in normal rounds only: sudden death is decided by skill alone.
    static const std::vector<PowerupKind> kNone;
    // Boss rounds: the provider's boss level when it has one, else an ordinary round with no rings.
    const int bossEvery = config_.mode.bossEvery;
    boss_ = !suddenDeath_ && ((config_.mode.bossRounds && bossEvery > 0 && round_ % bossEvery == 0) || levels_->bossLevelAt(round_));
    // Boss rush: boss n is the script's boss of round n x kBossEvery (its tiers climb like a long match's).
    const int bossRound = config_.mode.bossTiers ? round_ * kBossEvery : round_;
    std::optional<LevelDef> bossLevel = boss_ ? levels_->bossLevel(bossRound, config_.seed) : std::nullopt;
    level_ = bossLevel ? std::move(*bossLevel) : levels_->level(round_, config_.seed, suddenDeath_ || boss_ ? kNone : ringKinds_);
    if (boss_) level_.pickups.clear();
    level_.round = round_;
    level_.junk = 0;
    std::erase_if(level_.pickups, [&](const Pickup& p) { return suddenDeath_ || !contains(ringKinds_, p.kind); });
    const auto presents = std::count_if(level_.pickups.begin(), level_.pickups.end(), [](const Pickup& p) { return p.kind == PowerupKind::Present; });
    const std::vector<PowerupKind> inside = presents > 0 ? presentContents(config_.seed, round_, config_.powerups, static_cast<int>(presents))
                                                         : std::vector<PowerupKind>{};

    // Chaos: one mutator for every station, kept only if the round stays playable with it.
    mutator_ = config_.mode.mutators && !suddenDeath_ ? rollMutator(config_.seed, round_) : Mutator::None;
    FieldConfig fieldConfig = roundFieldConfig(mutator_);
    LevelLimits limits = defaultLimits();
    limits.powerups.assign(kAllPowerups.begin(), kAllPowerups.end());
    limits.powerups.push_back(PowerupKind::Present);
    limits.minSeparation = fieldConfig.minSeparation;
    double rotationScale = config_.rotationScale;
    switch (mutator_) {
    case Mutator::Tiny:
    case Mutator::Big:
        if (validateLevel(level_, limits)) {
            mutator_ = Mutator::None;
            fieldConfig = roundFieldConfig(mutator_);
            limits.minSeparation = fieldConfig.minSeparation;
        }
        break;
    case Mutator::Fast: {
        double fastest = std::fabs(level_.rotation.initialSpeed);
        for (const auto& seg : level_.rotation.segments) fastest = std::max(fastest, std::fabs(seg.targetSpeed));
        if (fastest * kFastFactor <= limits.maxSpeed)
            rotationScale *= kFastFactor;
        else
            mutator_ = Mutator::None;
        break;
    }
    case Mutator::Extra: {
        LevelDef more = level_;
        more.launchCount += kExtraNeedles;
        if (!validateLevel(more, limits))
            level_ = std::move(more);
        else
            mutator_ = Mutator::None;
        break;
    }
    case Mutator::Blind:
    case Mutator::None: break;
    }
    // One shot, infinite, boss rush: the circle turns a little faster every round after rampAfter
    // (never past the speed limit).
    if (config_.mode.speedRamp > 0.0 && round_ > config_.mode.rampAfter) {
        double fastest = std::fabs(level_.rotation.initialSpeed);
        for (const auto& seg : level_.rotation.segments) fastest = std::max(fastest, std::fabs(seg.targetSpeed));
        double ramp = 1.0 + config_.mode.speedRamp * static_cast<double>(round_ - config_.mode.rampAfter);
        if (fastest > 0.0) ramp = std::min(ramp, limits.maxSpeed / (fastest * rotationScale));
        rotationScale *= std::max(1.0, ramp);
    }
    rotor_ = Rotor(scaled(level_.rotation, rotationScale));

    junkThisRound_.fill(0);
    closeCallsThisRound_.fill(0);
    for (int s = 0; s < kMaxStations; ++s) {
        auto& p = participants_[static_cast<std::size_t>(s)];
        Playfield& f = fields_[static_cast<std::size_t>(s)];
        if (!p) {
            f.reset();
            continue;
        }
        p->inRound = suddenDeath_ ? std::find(suddenDeathSet_.begin(), suddenDeathSet_.end(), s) != suddenDeathSet_.end()
                                  : p->tries > 0 && !p->eliminated;
        p->roundPoints = 0;
        p->roundBonus = 0;
        if (p->inRound) {
            // Sabotage: junk sent by rivals lands in this station's copy of the round only.
            LevelDef mine = level_;
            auto& pending = pendingJunk_[static_cast<std::size_t>(s)];
            if (config_.mode.junk && !suddenDeath_ && pending > 0) {
                scripting::Pcg32 rng((static_cast<std::uint64_t>(config_.seed) << 20) ^ (static_cast<std::uint64_t>(round_) << 4) ^
                                         static_cast<std::uint64_t>(s),
                                     std::uint64_t{0x2545F4914F6CDD1DU} + static_cast<std::uint64_t>(s));
                junkThisRound_[static_cast<std::size_t>(s)] = addJunk(mine, std::min(pending, kJunkCap), limits, rng);
            }
            pending = 0;
            f.begin(mine, fieldConfig);
            if (!inside.empty()) f.fillPresents(inside);
            f.setCombo(suddenDeath_ ? 0 : p->carriedCombo);
        } else {
            f.reset();
        }
    }
    phase_ = MatchPhase::Ready;
    phaseTime_ = 0.0;
    emit(MatchEventType::RoundReady, -1, round_);
    if (boss_) emit(MatchEventType::BossRound, -1, round_);
}

void Match::startRound() {
    phase_ = MatchPhase::Playing;
    phaseTime_ = 0.0;
    roundStartTick_ = tick_;
    for (int s = 0; s < kMaxStations; ++s) {
        if (!stationInRound(s)) continue;
        Playfield& f = fields_[static_cast<std::size_t>(s)];
        f.startChain(tick_);
        // Round-end safe: the timed powers frozen at the end of the last round resume now.
        auto& p = participants_[static_cast<std::size_t>(s)];
        if (!suddenDeath_) f.restoreCarry(p->carry, tick_);
        p->carry = {};
        p->style.roundStarted();
    }
    emit(MatchEventType::RoundStarted, -1, round_);
}

void Match::sendJunk(int from, int count) {
    // To every rival still in the match, capped per round.
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = participants_[static_cast<std::size_t>(s)];
        if (s == from || !p || p->eliminated || p->tries <= 0) continue;
        auto& pending = pendingJunk_[static_cast<std::size_t>(s)];
        pending = std::min(kJunkCap, pending + count);
    }
}

void Match::tick(const std::array<int, kMaxStations>& fireRequests) {
    if (paused_ || phase_ == MatchPhase::Over) return;
    ++tick_;
    phaseTime_ += geom::kTickSeconds;

    switch (phase_) {
    case MatchPhase::Ready:
        if (forfeitEnd_) return finishByForfeit();
        if (phaseTime_ >= config_.readyDelay) startRound();
        return;
    case MatchPhase::Tally:
        if (phaseTime_ >= tally_.total()) {
            if (overAfterResolve_) {
                phase_ = MatchPhase::Over;
                phaseTime_ = 0.0;
                return;
            }
            if (forfeitEnd_) return finishByForfeit();
            ++round_;
            prepareRound();
        }
        return;
    case MatchPhase::Over: return;
    case MatchPhase::Playing: break;
    }

    // A forfeit left nobody to play against: the round stops where it is (like the blitz clock) and
    // is scored; the match ends at its round end.
    if (forfeitEnd_) {
        for (int s = 0; s < kMaxStations; ++s) {
            auto& p = participants_[static_cast<std::size_t>(s)];
            Playfield& f = fields_[static_cast<std::size_t>(s)];
            if (p && p->inRound && f.status() == FieldStatus::Playing) f.stopForClock(tick_);
        }
        resolveRound();
        return;
    }

    clockUsed_ += geom::kTickSeconds;
    const double before = rotor_.state().angle;
    rotor_.advance(geom::kTickSeconds);
    const double delta = collision::wrapAngle(rotor_.state().angle - before);

    bool anyPlaying = false;
    for (int s = 0; s < kMaxStations; ++s) {
        auto& p = participants_[static_cast<std::size_t>(s)];
        if (!p || !p->inRound) continue;
        Playfield& f = fields_[static_cast<std::size_t>(s)];
        if (f.status() != FieldStatus::Playing) continue;
        f.setUntouchable(!suddenDeath_ && p->style.spindle());
        for (int k = 0; k < fireRequests[static_cast<std::size_t>(s)]; ++k) {
            if (f.fire(tick_)) emit(MatchEventType::NeedleLaunched, s);
        }
        const int placedBefore = f.placed();
        f.step(tick_, geom::kTickSeconds, before, delta);
        for (int k = placedBefore; k < f.placed(); ++k) emit(MatchEventType::NeedlePlaced, s);
        for (scoring::Placement pl : f.takePlacements()) {
            pl.styleMult = suddenDeath_ ? 1.0 : p->style.multiplier();
            const std::int64_t pts = boosted(scoring::placementPoints(pl, round_), s, true);
            p->roundPoints += pts;
            p->addLog({tick_, pts, pl.closeCall ? LogKind::CloseCall : LogKind::Needle, pl.styleMult, pl.onFire, pl.gold});
            if (!suddenDeath_) {
                p->style.gain(style::Gain::Needle);
                if (pl.closeCall) p->style.gain(style::Gain::CloseCall);
            }
            if (!pl.closeCall) continue;
            ++p->closeCalls;
            p->closeCallTick = tick_;
            emit(MatchEventType::CloseCall, s);
            // Sabotage: every third close call in a round sends junk to the rivals.
            if (config_.mode.junk && !suddenDeath_ && ++closeCallsThisRound_[static_cast<std::size_t>(s)] % kCloseCallsPerJunk == 0)
                sendJunk(s, 1);
        }
        p->bestCombo = std::max(p->bestCombo, f.combo());
        for (PowerupKind inside : f.takePresents()) {
            ++p->presentsOpened;
            emit(MatchEventType::PresentOpened, s, static_cast<int>(inside));
        }
        for (PowerupKind kind : f.takeClaims()) {
            ++p->powerupsClaimed;
            p->roundPoints += boosted(scoring::powerupPoints(round_), s, false);
            p->addLog({tick_, boosted(scoring::powerupPoints(round_), s, false), LogKind::Ring});
            if (!suddenDeath_) p->style.gain(style::Gain::Ring);
            emit(MatchEventType::PowerupClaimed, s, static_cast<int>(kind));
            if (kind == PowerupKind::Mend && !suddenDeath_ && config_.mode.knockouts && !config_.mode.teams && p->tries < config_.tries) {
                ++p->tries;
                emit(MatchEventType::TryGained, s, p->tries);
            }
        }
        for (int k = f.takeShieldBreaks(); k > 0; --k) {
            emit(MatchEventType::ShieldBroke, s);
            if (!suddenDeath_) p->style.miss(true);
        }
        for (int k = f.takeBounces(); k > 0; --k) emit(MatchEventType::Bounced, s);
        for (int k = f.takeIgnitions(); k > 0; --k) {
            ++p->ignitions;
            emit(MatchEventType::Ignited, s);
        }
        if (const int burnt = f.takeBurns(); burnt > 0) {
            p->burnt += burnt;
            p->roundPoints += boosted(scoring::burnPoints(burnt, round_), s, false);
            p->addLog({tick_, boosted(scoring::burnPoints(burnt, round_), s, false), LogKind::Burn});
            if (!suddenDeath_) p->style.gain(style::Gain::Burn, burnt);
            emit(MatchEventType::Burned, s, burnt);
        }
        if (f.status() == FieldStatus::Cleared) {
            emit(MatchEventType::StationCleared, s);
            if (!suddenDeath_) p->style.gain(style::Gain::Clear);
        }
        if (f.status() == FieldStatus::Failed) {
            emit(MatchEventType::StationFailed, s, 0);
            if (!suddenDeath_) p->style.miss(false);
        }
        if (f.status() == FieldStatus::Playing) {
            anyPlaying = true;
            if (!suddenDeath_) p->style.tick(); // drains only while the station is still playing its round
        }
        styleEvents(s);
        // Bounty: the first live score to reach the target ends the match (stations go in order, so a
        // tie on the same tick goes to the lowest station).
        if (config_.mode.end == MatchEnd::ScoreTarget && targetReached_ < 0 && !suddenDeath_ && liveScore(s) >= config_.mode.target)
            targetReached_ = s;
    }

    // Bounty: the target is reached - every circle stops where it is, like the blitz clock.
    if (anyPlaying && targetReached_ >= 0) {
        for (int s = 0; s < kMaxStations; ++s) {
            auto& p = participants_[static_cast<std::size_t>(s)];
            Playfield& f = fields_[static_cast<std::size_t>(s)];
            if (p && p->inRound && f.status() == FieldStatus::Playing) f.stopForClock(tick_);
        }
        anyPlaying = false;
    }

    // Blitz: when the match clock runs out the round stops where it is (no failure, no bonus).
    if (anyPlaying && config_.mode.end == MatchEnd::Clock && clockUsed_ >= config_.mode.clockSeconds) {
        for (int s = 0; s < kMaxStations; ++s) {
            auto& p = participants_[static_cast<std::size_t>(s)];
            Playfield& f = fields_[static_cast<std::size_t>(s)];
            if (p && p->inRound && f.status() == FieldStatus::Playing) f.stopForClock(tick_);
        }
        anyPlaying = false;
    }
    const auto limitTicks = static_cast<std::uint64_t>(std::llround(config_.roundTimeLimit * geom::kTickRate));
    if (anyPlaying && tick_ - roundStartTick_ >= limitTicks) {
        for (int s = 0; s < kMaxStations; ++s) {
            auto& p = participants_[static_cast<std::size_t>(s)];
            Playfield& f = fields_[static_cast<std::size_t>(s)];
            if (p && p->inRound && f.status() == FieldStatus::Playing) {
                f.failTimeout(tick_);
                emit(MatchEventType::StationFailed, s, 1);
                if (!suddenDeath_) {
                    p->style.miss(false);
                    styleEvents(s);
                }
            }
        }
        anyPlaying = false;
    }
    if (!anyPlaying) resolveRound();
}

std::vector<ScoreTotals> Match::totals(bool aliveOnly) const {
    std::vector<ScoreTotals> out;
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = participants_[static_cast<std::size_t>(s)];
        if (!p || (aliveOnly && (p->eliminated || p->tries <= 0))) continue;
        if (p->forfeited && !config_.mode.teams) continue; // a player who left never wins on totals (teams keep the team's sum)
        out.push_back({s, p->score, p->totalPlaced, p->roundsCleared, modePoints(s)});
    }
    return out;
}

RoundDecision Match::decideRound(const std::vector<PlayerRecord>& players, const std::vector<RoundOutcome>& outcomes) {
    const ModeRules& mode = config_.mode;
    if (mode.teams) {
        std::vector<int> teamOf;
        for (const RoundOutcome& o : outcomes) teamOf.push_back(participants_[static_cast<std::size_t>(o.id)]->team);
        TeamDecision t = resolveTeamRound(teamPools_, outcomes, teamOf, totals());
        teamPools_ = t.pools; // applyDecision copies the pools onto every member
        winningTeam_ = t.winningTeam;
        return t.decision;
    }
    switch (mode.end) {
    case MatchEnd::LastStanding: {
        RoundDecision d = suddenDeath_ ? gameplay::resolveSuddenDeath(outcomes) : gameplay::resolveRound(players, outcomes, participantCount_);
        if (suddenDeath_ && d.rule == RuleCase::T7 && d.subRule == RuleCase::T4) {
            if (++tiedSuddenDeaths_ >= kMaxTiedSuddenDeaths) {
                std::vector<MatchTotals> t;
                for (const RoundOutcome& o : outcomes) {
                    const Participant& p = *participants_[static_cast<std::size_t>(o.id)];
                    t.push_back({o.id, p.totalPlaced, p.roundsCleared});
                }
                d = matchTotalsTieBreak(t);
            }
        } else {
            tiedSuddenDeaths_ = 0;
        }
        return d;
    }
    case MatchEnd::AllOut:
    case MatchEnd::Stages: return resolveEndless(players, outcomes, totals(), participantCount_);
    case MatchEnd::Clock:
    case MatchEnd::FirstTo:
    case MatchEnd::Rounds:
    case MatchEnd::ScoreTarget: return {}; // no knock-outs; the end is checked after the crown and wins are counted
    }
    return {};
}

void Match::applyDecision(const RoundDecision& d) {
    for (int id : d.lostTry) {
        auto& p = participants_[static_cast<std::size_t>(id)];
        p->tries = std::max(0, p->tries - 1);
        p->tryLostTick = tick_;
        emit(MatchEventType::TryLost, id, p->tries);
    }
    if (config_.mode.teams)
        for (auto& p : participants_)
            if (p && p->team >= 0 && !p->forfeited) p->tries = teamPools_[static_cast<std::size_t>(p->team)];
    for (int id : d.eliminated) {
        auto& p = participants_[static_cast<std::size_t>(id)];
        p->eliminated = true;
        p->tries = 0;
        p->carry = {};
        p->style.reset();
        p->eliminatedRound = round_;
        p->eliminatedTick = fields_[static_cast<std::size_t>(id)].failTick();
        emit(MatchEventType::Eliminated, id);
    }
}

void Match::resolveRound() {
    std::vector<PlayerRecord> players;
    std::vector<RoundOutcome> outcomes;
    for (int s = 0; s < kMaxStations; ++s) {
        auto& p = participants_[static_cast<std::size_t>(s)];
        if (!p || !p->inRound) continue;
        const Playfield& f = fields_[static_cast<std::size_t>(s)];
        RoundOutcome o;
        o.id = s;
        o.cleared = f.status() == FieldStatus::Cleared;
        o.failTick = f.failTick();
        o.placed = f.placed();
        o.timedOut = f.failReason() == FailReason::Timeout;
        outcomes.push_back(o);
        players.push_back({s, p->tries});
        p->totalPlaced += f.placed();
        if (o.cleared) ++p->roundsCleared;
        // Clearing banks the combo for the next round; failing loses it.
        p->carriedCombo = o.cleared && !suddenDeath_ ? f.combo() : 0;
        // Round-end safe: timed powers freeze where they were when the station's round stopped.
        p->carry = suddenDeath_ ? PowerCarry{} : f.takeCarry();
        p->style.roundEnded();
        styleEvents(s);
    }

    scoreRound(outcomes);

    RoundDecision d = decideRound(players, outcomes);
    applyDecision(d);
    if (suddenDeath_) {
        // Sudden-death losers are ranked by how far they got in it.
        for (const RoundOutcome& o : outcomes) {
            auto& p = participants_[static_cast<std::size_t>(o.id)];
            p->eliminatedRound = round_;
            p->eliminatedTick = o.cleared ? tick_ : o.failTick;
        }
    }
    updateCrown();
    ++roundsPlayed_;

    // The modes without knock-outs end on their own counts.
    const ModeRules& mode = config_.mode;
    if (mode.end == MatchEnd::Rounds && crown_ >= 0) ++participants_[static_cast<std::size_t>(crown_)]->crownPoints;
    if (mode.end == MatchEnd::FirstTo) {
        std::optional<std::uint64_t> first;
        for (const RoundOutcome& o : outcomes) {
            if (!o.cleared) continue;
            const std::uint64_t t = fields_[static_cast<std::size_t>(o.id)].clearTick();
            if (!first || t < *first) first = t;
        }
        if (first) {
            noClearStreak_ = 0;
            for (const RoundOutcome& o : outcomes)
                if (o.cleared && fields_[static_cast<std::size_t>(o.id)].clearTick() == *first) ++participants_[static_cast<std::size_t>(o.id)]->raceWins;
        } else {
            ++noClearStreak_;
        }
    }
    const auto finishOnTotals = [&](RuleCase rule, std::vector<ScoreTotals> pool) {
        d.rule = rule;
        if (participantCount_ <= 1) {
            d.kind = DecisionKind::NoWinner;
            return;
        }
        d.kind = DecisionKind::Winner;
        d.winner = bestByTotals(pool);
    };
    switch (mode.end) {
    case MatchEnd::Clock:
        d.rule = RuleCase::Clock;
        if (clockUsed_ >= mode.clockSeconds) finishOnTotals(RuleCase::Clock, totals());
        break;
    case MatchEnd::FirstTo: {
        d.rule = RuleCase::Race;
        std::vector<ScoreTotals> reached;
        for (const ScoreTotals& t : totals())
            if (t.points >= mode.target) reached.push_back(t);
        if (!reached.empty())
            finishOnTotals(RuleCase::Race, reached);
        else if (noClearStreak_ >= kRaceNoClearGuard)
            finishOnTotals(RuleCase::Race, totals());
        break;
    }
    case MatchEnd::Rounds:
        d.rule = RuleCase::Crown;
        if (roundsPlayed_ >= mode.target) finishOnTotals(RuleCase::Crown, totals());
        break;
    case MatchEnd::ScoreTarget: {
        d.rule = RuleCase::Target;
        if (targetReached_ >= 0) {
            d.rule = RuleCase::Target;
            if (participantCount_ <= 1) {
                d.kind = DecisionKind::NoWinner;
            } else {
                d.kind = DecisionKind::Winner;
                d.winner = targetReached_;
            }
            break;
        }
        // Reached only with the round end bonus: the best of those over the line.
        std::vector<ScoreTotals> reached;
        for (const ScoreTotals& t : totals())
            if (t.score >= mode.target) reached.push_back(t);
        if (!reached.empty()) finishOnTotals(RuleCase::Target, reached);
        break;
    }
    case MatchEnd::Stages:
        // The pack is done: whoever got furthest (then the best score) wins.
        if (d.kind == DecisionKind::Continue && mode.target > 0 && roundsPlayed_ >= mode.target) finishOnTotals(RuleCase::Stages, totals());
        break;
    default: break;
    }

    if (forfeitEnd_) forceForfeitDecision(d);

    // Sabotage: each clear sends one junk needle to every rival still in.
    if (mode.junk && !suddenDeath_ && d.kind == DecisionKind::Continue)
        for (const RoundOutcome& o : outcomes)
            if (o.cleared) sendJunk(o.id, 1);

    switch (d.kind) {
    case DecisionKind::Continue:
        suddenDeath_ = false;
        suddenDeathSet_.clear();
        break;
    case DecisionKind::Winner:
        winner_ = d.winner;
        overAfterResolve_ = true;
        emit(MatchEventType::Winner, d.winner);
        break;
    case DecisionKind::NoWinner:
        overAfterResolve_ = true;
        emit(MatchEventType::NoWinner);
        break;
    case DecisionKind::SuddenDeath:
        suddenDeath_ = true;
        suddenDeathSet_ = d.suddenDeath;
        // Tie-breaks by skill alone: no carried powers, style back to D (and frozen there).
        for (auto& p : participants_)
            if (p) {
                p->carry = {};
                p->style.reset();
            }
        emit(MatchEventType::SuddenDeath, -1, static_cast<int>(d.suddenDeath.size()));
        break;
    }
    log::info("match: {} round {} resolved by {}{} -> {}", modeKey(mode.id), round_, ruleCaseName(d.rule),
              d.subRule != RuleCase::None ? std::string("/") + std::string(ruleCaseName(d.subRule)) : std::string(),
              d.kind == DecisionKind::Winner        ? "winner P" + std::to_string(d.winner + 1)
              : d.kind == DecisionKind::NoWinner    ? std::string("match over")
              : d.kind == DecisionKind::SuddenDeath ? std::string("sudden death")
                                                    : std::string("next round"));
    lastDecision_ = std::move(d);

    int digits = 1;
    for (int s = 0; s < kMaxStations; ++s)
        if (tallied_[static_cast<std::size_t>(s)]) digits = std::max(digits, scoring::digitCount(participants_[static_cast<std::size_t>(s)]->score));
    tally_ = scoring::tallyTiming(config_.tally, digits, config_.resolveDelay);
    phase_ = MatchPhase::Tally;
    phaseTime_ = 0.0;
}

void Match::scoreRound(const std::vector<RoundOutcome>& outcomes) {
    // The first clear (ties share it) earns a bonus when two or more players are in the round.
    std::optional<std::uint64_t> firstClear;
    for (const RoundOutcome& o : outcomes) {
        if (!o.cleared) continue;
        const std::uint64_t t = fields_[static_cast<std::size_t>(o.id)].clearTick();
        if (!firstClear || t < *firstClear) firstClear = t;
    }
    tallied_.fill(false);
    for (const RoundOutcome& o : outcomes) {
        auto& p = participants_[static_cast<std::size_t>(o.id)];
        const Playfield& f = fields_[static_cast<std::size_t>(o.id)];
        scoring::ClearInfo info;
        info.cleared = o.cleared;
        if (o.cleared) {
            const double used = static_cast<double>(f.clearTick() - roundStartTick_) * geom::kTickSeconds;
            info.secondsLeft = config_.roundTimeLimit - used;
            info.firstClear = outcomes.size() >= 2 && firstClear && f.clearTick() == *firstClear;
        }
        p->roundBonus = boosted(scoring::clearBonus(info, round_), o.id, false);
        if (o.cleared) {
            p->addLog({tick_, boosted(scoring::clearPart(round_), o.id, false), LogKind::Clear});
            if (const auto t = scoring::timePart(info.secondsLeft, round_); t > 0) p->addLog({tick_, boosted(t, o.id, false), LogKind::TimeBonus});
            if (info.firstClear) {
                p->addLog({tick_, boosted(scoring::firstClearPart(round_), o.id, false), LogKind::FirstClear});
                if (!suddenDeath_) p->style.gain(style::Gain::FirstClear);
                styleEvents(o.id);
            }
        }
        // Blitz: a real failure costs points (the clock running out does not).
        if (config_.mode.failPenalty && !o.cleared && f.failReason() != FailReason::Clock) {
            p->roundBonus = -scoring::failPenalty(round_);
            p->addLog({tick_, p->roundBonus, LogKind::Penalty});
        }
        p->scoreBefore = p->score;
        p->score = scoring::addCapped(p->score, p->roundPoints + p->roundBonus);
        tallied_[static_cast<std::size_t>(o.id)] = true;
        emit(MatchEventType::RoundScored, o.id, static_cast<int>(std::min<std::int64_t>(p->roundPoints, scoring::kMaxScore)));
    }
}

void Match::styleEvents(int station) {
    auto& p = participants_[static_cast<std::size_t>(station)];
    if (!p) return;
    const style::StyleMeter::Changes c = p->style.take();
    const int rank = static_cast<int>(p->style.rank());
    if (c.up > 0 || c.down > 0) p->rankTick = tick_;
    if (c.up > 0) emit(MatchEventType::RankUp, station, rank);
    if (c.down > 0) emit(MatchEventType::RankDown, station, rank);
    if (c.spindleStarted) {
        p->addLog({tick_, 0, LogKind::Spindle});
        emit(MatchEventType::SpindleStarted, station);
    }
    if (c.spindleEnded) emit(MatchEventType::SpindleEnded, station);
}

void Match::forceSpindleForTest(int station) {
    auto& p = participants_[static_cast<std::size_t>(station)];
    if (!p || suddenDeath_ || p->eliminated) return;
    for (int i = 0; i < 1000 && !p->style.spindle(); ++i) p->style.gain(style::Gain::Ring);
    styleEvents(station);
}

std::int64_t Match::boosted(std::int64_t points, int station, bool needle) const {
    std::int64_t mult = boss_ ? kBossMultiplier : 1;
    if (needle && config_.mode.crownBounty && !suddenDeath_ && crown_ >= 0 && crown_ == station) mult *= 2; // bounty
    return points * mult;
}

void Match::newRingsForTest(int station) {
    if (station < 0 || station >= kMaxStations || !participants_[static_cast<std::size_t>(station)]) return;
    Playfield& f = fields_[static_cast<std::size_t>(station)];
    if (f.status() != FieldStatus::Playing) return;
    // The two spots furthest from every needle, at least a quarter turn apart.
    const auto clearance = [&f](double a) {
        double c = geom::kPi;
        for (double n : f.attachedAngles()) c = std::min(c, collision::angularDistance(a, n));
        return c;
    };
    double first = 0.0, second = geom::kPi;
    for (int i = 0; i < 72; ++i) {
        const double a = geom::kTwoPi * i / 72.0;
        if (clearance(a) > clearance(first)) first = a;
    }
    for (int i = 0; i < 72; ++i) {
        const double a = geom::kTwoPi * i / 72.0;
        if (collision::angularDistance(a, first) >= geom::kPi * 0.5 && clearance(a) > clearance(second)) second = a;
    }
    f.addPickupForTest({first, PowerupKind::Magnet});
    f.addPickupForTest({second, PowerupKind::Twin});
    PowerCarry armed;
    armed.magnet = true;
    armed.twin = true;
    f.restoreCarry(armed, tick_);
}

void Match::presentForTest(int station) {
    if (station < 0 || station >= kMaxStations || !participants_[static_cast<std::size_t>(station)]) return;
    if (!contains(ringKinds_, PowerupKind::Present)) return;
    Playfield& f = fields_[static_cast<std::size_t>(station)];
    if (f.status() != FieldStatus::Playing) return;
    const auto inside = presentContents(config_.seed, round_, config_.powerups, 1);
    if (inside.empty()) return;
    const auto clearance = [&f](double a) {
        double c = geom::kPi;
        for (double n : f.attachedAngles()) c = std::min(c, collision::angularDistance(a, n));
        for (const PickupState& p : f.pickups()) c = std::min(c, collision::angularDistance(a, p.pickup.angle));
        return c;
    };
    double best = 0.0;
    for (int i = 0; i < 72; ++i) {
        const double a = geom::kTwoPi * i / 72.0;
        if (clearance(a) > clearance(best)) best = a;
    }
    f.addPickupForTest({best, PowerupKind::Present}, inside.front());
}

void Match::skipToRoundForTest(int round) {
    if (round > round_) round_ = round - 1; // the next round prepared is `round`
}

int Match::readyCount() const {
    if (phase_ != MatchPhase::Ready) return 0;
    const double delay = std::max(0.1, config_.readyDelay);
    const double left = std::max(0.0, config_.readyDelay - phaseTime_);
    return std::clamp(static_cast<int>(std::ceil(left / delay * 3.0)), 1, 3);
}

bool Match::forfeit(int station) {
    if (station < 0 || station >= kMaxStations || phase_ == MatchPhase::Over) return false;
    auto& p = participants_[static_cast<std::size_t>(station)];
    if (!p || p->forfeited) return false;
    const bool wasOut = p->eliminated && !(suddenDeath_ && inSet(suddenDeathSet_, station));
    p->forfeited = true;
    p->eliminated = true;
    p->tries = 0;
    p->inRound = false;
    p->carry = {};
    p->carriedCombo = 0;
    p->style.reset();
    if (!wasOut) {
        p->eliminatedRound = round_;
        p->eliminatedTick = tick_;
    }
    fields_[static_cast<std::size_t>(station)].reset();
    pendingJunk_[static_cast<std::size_t>(station)] = 0;
    std::erase(suddenDeathSet_, station);
    // Teams: the partner plays on with the team's tries; a team with nobody left is out.
    if (config_.mode.teams && (p->team == 0 || p->team == 1)) {
        const int team = p->team;
        const bool anyLeft = std::any_of(participants_.begin(), participants_.end(),
                                         [team](const auto& q) { return q && q->team == team && !q->eliminated; });
        if (!anyLeft) teamPools_[static_cast<std::size_t>(team)] = 0;
    }
    if (crown_ == station) {
        emit(MatchEventType::CrownLost, crown_);
        crown_ = -1;
    }
    if (!wasOut) emit(MatchEventType::Eliminated, station);
    updateForfeitWinner();
    if (participantCount_ >= 2 && contenders() <= 1) forfeitEnd_ = true;
    return true;
}

int Match::contenders() const {
    if (config_.mode.teams) {
        int teams = 0;
        for (int t = 0; t < 2; ++t)
            if (teamPools_[static_cast<std::size_t>(t)] > 0 &&
                std::any_of(participants_.begin(), participants_.end(), [t](const auto& q) { return q && q->team == t && !q->eliminated; }))
                ++teams;
        return teams;
    }
    int n = 0;
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = participants_[static_cast<std::size_t>(s)];
        if (!p || p->forfeited) continue;
        // Sudden-death players are marked knocked out until it resolves, but are still in it.
        if (!p->eliminated || (suddenDeath_ && inSet(suddenDeathSet_, s))) ++n;
    }
    return n;
}

void Match::updateForfeitWinner() {
    forfeitWinner_ = -1;
    std::vector<ScoreTotals> pool;
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = participants_[static_cast<std::size_t>(s)];
        if (!p || p->forfeited) continue;
        const bool in = config_.mode.teams ? teamPools_[static_cast<std::size_t>(p->team == 1 ? 1 : 0)] > 0
                                           : !p->eliminated || (suddenDeath_ && inSet(suddenDeathSet_, s));
        if (in) pool.push_back({s, p->score, p->totalPlaced, p->roundsCleared, modePoints(s)});
    }
    if (!pool.empty()) forfeitWinner_ = bestByTotals(pool);
}

void Match::forceForfeitDecision(RoundDecision& d) {
    // Whatever the round decided, the match ends: the players who left cannot be played.
    int winner = forfeitWinner_;
    if (winner < 0 && d.kind == DecisionKind::Winner && d.winner >= 0 && !participants_[static_cast<std::size_t>(d.winner)]->forfeited)
        winner = d.winner;
    d.rule = RuleCase::Forfeit;
    d.subRule = RuleCase::None;
    d.suddenDeath.clear();
    d.kind = winner >= 0 ? DecisionKind::Winner : DecisionKind::NoWinner;
    d.winner = winner;
    if (winner >= 0 && config_.mode.teams) winningTeam_ = participants_[static_cast<std::size_t>(winner)]->team;
}

void Match::finishByForfeit() {
    RoundDecision d;
    forceForfeitDecision(d);
    if (d.kind == DecisionKind::Winner) {
        winner_ = d.winner;
        emit(MatchEventType::Winner, d.winner);
    } else {
        emit(MatchEventType::NoWinner);
    }
    log::info("match: {} ended by forfeit -> {}", modeKey(config_.mode.id),
              d.kind == DecisionKind::Winner ? "winner P" + std::to_string(d.winner + 1) : std::string("no winner"));
    lastDecision_ = std::move(d);
    suddenDeath_ = false;
    suddenDeathSet_.clear();
    phase_ = MatchPhase::Over;
    phaseTime_ = 0.0;
}

std::int64_t Match::liveScore(int station) const {
    const auto& p = participants_[static_cast<std::size_t>(station)];
    if (!p) return 0;
    return phase_ == MatchPhase::Playing ? scoring::addCapped(p->score, p->roundPoints) : p->score;
}

void Match::updateCrown() {
    // A holder knocked out loses the crown; the round's outright winner among those still in takes it.
    crownBefore_ = crown_;
    if (crown_ >= 0) {
        const auto& h = participants_[static_cast<std::size_t>(crown_)];
        if (!h || h->eliminated) {
            emit(MatchEventType::CrownLost, crown_);
            crown_ = -1;
        }
    }
    std::int64_t best = 0;
    std::vector<int> top;
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = participants_[static_cast<std::size_t>(s)];
        if (!tallied_[static_cast<std::size_t>(s)] || !p || p->eliminated || p->roundPoints <= 0) continue;
        if (p->roundPoints > best) {
            best = p->roundPoints;
            top = {s};
        } else if (p->roundPoints == best) {
            top.push_back(s);
        }
    }
    if (top.size() != 1) return; // nobody scored, or a tie: the crown stays where it is
    auto& winner = participants_[static_cast<std::size_t>(top.front())];
    ++winner->crownsWon;
    if (crown_ == top.front()) return;
    const int previous = crown_;
    crown_ = top.front();
    emit(MatchEventType::CrownTaken, crown_, previous);
}

std::vector<int> Match::standings() const {
    std::vector<int> order;
    for (int s = 0; s < kMaxStations; ++s)
        if (participants_[static_cast<std::size_t>(s)]) order.push_back(s);
    const bool lastStanding = config_.mode.end == MatchEnd::LastStanding && !config_.mode.teams;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        if (a == winner_) return true;
        if (b == winner_) return false;
        const Participant& pa = *participants_[static_cast<std::size_t>(a)];
        const Participant& pb = *participants_[static_cast<std::size_t>(b)];
        if (config_.mode.teams && winningTeam_ && (pa.team == *winningTeam_) != (pb.team == *winningTeam_)) return pa.team == *winningTeam_;
        if (pa.forfeited != pb.forfeited) return !pa.forfeited; // players who left rank below everyone who stayed
        if (!lastStanding) {
            // Score modes: the mode's own count, then score, then needles placed.
            if (modePoints(a) != modePoints(b)) return modePoints(a) > modePoints(b);
            if (pa.score != pb.score) return pa.score > pb.score;
            return pa.totalPlaced > pb.totalPlaced;
        }
        if (pa.eliminated != pb.eliminated) return !pa.eliminated;
        if (pa.eliminatedRound != pb.eliminatedRound) return pa.eliminatedRound > pb.eliminatedRound;
        if (pa.eliminatedTick != pb.eliminatedTick) return pa.eliminatedTick > pb.eliminatedTick;
        return pa.totalPlaced > pb.totalPlaced;
    });
    return order;
}

std::vector<MatchEvent> Match::takeEvents() {
    std::vector<MatchEvent> out;
    out.swap(events_);
    return out;
}

} // namespace spindle::gameplay
