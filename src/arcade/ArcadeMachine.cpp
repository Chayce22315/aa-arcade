#include "arcade/ArcadeMachine.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "arcade/GameSounds.hpp"
#include "engine/Log.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::arcade {
namespace {

CreditConfig creditConfigFrom(const config::Settings& s) {
    return {s.arcade.freePlay, s.arcade.creditsPerCoin, s.arcade.creditsPerGame, s.arcade.maxCredits};
}

} // namespace

const char* arcadeStateName(ArcadeState s) {
    switch (s) {
    case ArcadeState::Attract: return "attract";
    case ArcadeState::InsertCoin: return "insert coin";
    case ArcadeState::Vote: return "vote";
    case ArcadeState::Playing: return "playing";
    case ArcadeState::Initials: return "initials";
    case ArcadeState::GameOver: return "game over";
    case ArcadeState::OnlineMenu: return "online menu";
    case ArcadeState::OnlineLobby: return "online lobby";
    }
    return "attract";
}

ArcadeMachine::ArcadeMachine(const config::Settings& settings, gameplay::LevelProvider& levels, BotFactory botFactory,
                             Bookkeeping bookkeeping, std::uint64_t entropy)
    : settings_(settings), levels_(levels), botFactory_(std::move(botFactory)), bookkeeping_(std::move(bookkeeping)),
      credits_(creditConfigFrom(settings)), rng_(entropy, 0x5851F42D4C957F2DULL) {
    if (auto starter = gameplay::starterPack()) packLevels_.setPack(std::move(*starter));
    else log::error("arcade: the built-in starter pack is missing or broken; the gauntlet plays a fallback round");
    if (auto finale = gameplay::finalePack()) finaleLevels_.setPack(std::move(*finale));
    else log::error("arcade: the built-in finale pack is missing or broken; the last spin stays shut");
    adventPack_ = gameplay::adventPack();
    if (!adventPack_) log::error("arcade: the built-in advent pack is missing or broken; the advent calendar stays shut");
    enter(ArcadeState::Attract);
}

void ArcadeMachine::setGauntletPack(gameplay::LevelPack pack) {
    if (pack.levels.empty()) return;
    log::info("arcade: the gauntlet plays '{}' ({} stages)", pack.name, pack.levels.size());
    packLevels_.setPack(std::move(pack));
}

void ArcadeMachine::applySettings(const config::Settings& settings) {
    settings_ = settings;
    credits_.configure(creditConfigFrom(settings));
    updatePause();
}

render::ThemeId ArcadeMachine::resolveTheme(render::ThemeId wanted) const {
    return progress_.themeAvailable(wanted, christmasActive_) ? wanted : render::ThemeId::Classic;
}

render::NeedleSkin ArcadeMachine::resolveSkin(render::NeedleSkin wanted) const {
    return progress_.skinAvailable(wanted, christmasActive_) ? wanted : render::NeedleSkin::Classic;
}

render::ThemeId ArcadeMachine::drawnTheme(const config::Settings::Appearance& a) const {
    return eventLooks(a) ? render::ThemeId::Festive : resolveTheme(a.theme);
}

render::NeedleSkin ArcadeMachine::drawnSkin(const config::Settings::Appearance& a) const {
    return eventLooks(a) ? render::NeedleSkin::CandyCane : resolveSkin(a.needleSkin);
}

render::ThemeId ArcadeMachine::stepTheme(int dir) {
    const render::ThemeId next = progress_.cycleTheme(theme(), dir, christmasActive_);
    if (next != settings_.appearance.theme || !settings_.appearance.picked) {
        settings_.appearance.theme = next;
        if (eventLooks(settings_.appearance)) settings_.appearance.needleSkin = render::NeedleSkin::CandyCane; // the needles stay as they were drawn
        settings_.appearance.picked = true;
        sound(audio::SoundId::ThemeSwitch);
        ArcadeEvent e;
        e.type = ArcadeEventType::SaveAppearance;
        events_.push_back(e);
    }
    return next;
}

double ArcadeMachine::voteTimeLeft() const {
    if (state_ != ArcadeState::Vote || votePhase_ != VotePhase::Voting) return 0.0;
    return vote_.timeLeft();
}

std::vector<gameplay::ModeId> ArcadeMachine::enabledModes() const {
    std::vector<gameplay::ModeId> out;
    for (std::size_t m = 0; m < gameplay::kVoteModeCount; ++m)
        if (settings_.modes.enabled[m]) out.push_back(gameplay::kVoteModes[m]);
    if (out.empty()) out.push_back(gameplay::ModeId::Battle); // every mode off: battle stays on
    return out;
}

std::vector<gameplay::ModeId> ArcadeMachine::voteModes() const {
    if (extra_) return {extra_->mode};
    return enabledModes();
}

namespace {
// The results stay up at least as long as a rematch is offered.
double gameOverHold(const config::Settings& s, bool rematch) {
    return rematch ? std::max(static_cast<double>(s.arcade.gameOverTime), ArcadeMachine::kRematchSeconds) : static_cast<double>(s.arcade.gameOverTime);
}
} // namespace

double ArcadeMachine::gameOverTimeLeft() const {
    if (state_ != ArcadeState::GameOver) return 0.0;
    return std::max(0.0, gameOverHold(settings_, rematchLineup_.has_value()) - stateTime_);
}

bool ArcadeMachine::chooseExtra(const ExtraGame& g) {
    if (state_ != ArcadeState::Attract && state_ != ArcadeState::InsertCoin) return false;
    ExtraGame pick = g;
    if (pick.finale) {
        if (!finaleAvailable()) return false;
        pick.mode = gameplay::ModeId::Gauntlet;
        pick.preset.reset();
    }
    if (pick.preset) {
        if (!credits_.freePlay() || !presetModeAllowed(pick.preset->mode)) return false;
        pick.preset = normalizedPreset(*pick.preset);
        pick.mode = pick.preset->mode;
    }
    enter(ArcadeState::InsertCoin);
    extra_ = pick;
    if (pick.preset)
        log::info("arcade: custom match '{}' ({}) picked; waiting for players", pick.preset->name, gameplay::modeName(pick.mode));
    else
        log::info("arcade: extra game {} picked; waiting for players", pick.finale ? std::string_view("the last spin") : gameplay::modeName(pick.mode));
    return true;
}

bool ArcadeMachine::rematchOpen() const { return state_ == ArcadeState::GameOver && rematchLineup_ && stateTime_ < kRematchSeconds; }

double ArcadeMachine::rematchTimeLeft() const { return rematchOpen() ? kRematchSeconds - stateTime_ : 0.0; }

bool ArcadeMachine::rematchWanted(int station) const {
    return rematchLineup_ && station >= 0 && station < gameplay::kMaxStations &&
           rematchLineup_->seats[static_cast<std::size_t>(station)] == players::SeatKind::Human;
}

bool ArcadeMachine::rematchIn(int station) const {
    return rematchWanted(station) && rematchIn_[static_cast<std::size_t>(station)];
}

void ArcadeMachine::tickRematch(const ArcadeInput& input) {
    for (int s = 0; s < gameplay::kMaxStations && rematchOpen(); ++s) {
        const auto i = static_cast<std::size_t>(s);
        if (!input.stations[i].startPressed || !rematchWanted(s) || rematchIn_[i]) continue;
        if (!credits_.canJoin()) {
            needCoin_[i] = 1.5;
            events_.push_back({ArcadeEventType::JoinRefused, audio::SoundId::MenuMove, s});
            continue;
        }
        credits_.payForJoin();
        rematchIn_[i] = true;
        sound(audio::SoundId::Join);
        haptic(HapticKind::Select, s);
    }
    bool all = true, any = false;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        if (!rematchWanted(s)) continue;
        all = all && rematchIn_[static_cast<std::size_t>(s)];
        any = any || rematchIn_[static_cast<std::size_t>(s)];
    }
    if (!any || (!all && stateTime_ < kRematchSeconds)) return;
    players::Lineup keep = *rematchLineup_;
    if (!all) { // someone walked away: the ones who stayed play, the usual CPUs fill in
        players::BotFill fill{settings_.bots.singleplayerBots, settings_.bots.multiplayerBots};
        fill.fillAll = gameplay::modeRules(currentMode_).teams;
        keep = players::buildLineup(rematchIn_, fill);
    }
    log::info("arcade: rematch with {} human(s)", keep.humans);
    startMatchWith(currentMode_, keep);
}

bool ArcadeMachine::stationWaitingForReconnect(int station) const {
    if (station < 0 || station >= gameplay::kMaxStations) return false;
    const auto i = static_cast<std::size_t>(station);
    // An online match never waits for anyone (the other devices would stall): the player just stops firing.
    // Nor does a match only watched (a record game's players are its recording).
    return disconnected_[i] && state_ == ArcadeState::Playing && !linked_ && session_ != SoloSession::Watch &&
           lineup_.seats[i] == players::SeatKind::Human;
}

bool ArcadeMachine::pausedForDisconnect() const {
    if (settings_.input.disconnectAction != config::DisconnectAction::Pause) return false;
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (stationWaitingForReconnect(s)) return true;
    return false;
}

void ArcadeMachine::updatePause() {
    if (match_) match_->setPaused(serviceOpen_ || suspended_ || resumeLeft_ > 0.0 || pausedForDisconnect());
}

void ArcadeMachine::suspend() {
    if (state_ != ArcadeState::Playing || !match_ || match_->over()) return;
    if (!suspended_) log::info("arcade: match suspended (app in the background)");
    suspended_ = true;
    resumeLeft_ = 0.0;
    updatePause();
}

bool ArcadeMachine::pauseAllowed() const {
    if (state_ != ArcadeState::Playing || !match_ || match_->over() || serviceOpen_) return false;
    if (session_ != SoloSession::None || lineup_.humans <= 1) return true;
    return settings_.arcade.freePlay; // pausing a coin game for everyone would be one player's call
}

bool ArcadeMachine::requestPause() {
    if (suspended_ || !pauseAllowed()) return false;
    log::info("arcade: match paused");
    suspended_ = true;
    resumeLeft_ = 0.0;
    updatePause();
    return true;
}

void ArcadeMachine::resume() {
    if (!suspended_) return;
    suspended_ = false;
    resumeLeft_ = 0.0;
    resumeSaid_ = 0;
    // Only a round in play counts back in; a ready pause or a round end screen has its own timing.
    if (match_ && match_->phase() == gameplay::MatchPhase::Playing) {
        resumeLeft_ = kResumeFrom * kResumeStepSeconds;
        resumeSaid_ = kResumeFrom;
        sound(audio::SoundId::Count3);
    }
    log::info("arcade: match resumed");
    updatePause();
}

int ArcadeMachine::resumeCount() const {
    if (resumeLeft_ <= 0.0) return 0;
    return std::clamp(static_cast<int>(std::ceil(resumeLeft_ / kResumeStepSeconds)), 1, kResumeFrom);
}

double ArcadeMachine::resumeFraction() const {
    if (resumeLeft_ <= 0.0) return 0.0;
    const double into = resumeCount() * kResumeStepSeconds - resumeLeft_;
    return std::clamp(into / kResumeStepSeconds, 0.0, 1.0);
}

void ArcadeMachine::tickResume(double dt) {
    resumeLeft_ = std::max(0.0, resumeLeft_ - dt);
    const int n = resumeCount();
    if (n != resumeSaid_ && n > 0) {
        constexpr audio::SoundId kCount[] = {audio::SoundId::Count1, audio::SoundId::Count2, audio::SoundId::Count3};
        sound(kCount[n - 1]);
    }
    resumeSaid_ = n;
    if (resumeLeft_ <= 0.0) {
        sound(audio::SoundId::CountGo);
        updatePause();
    }
}

bool ArcadeMachine::canRestart() const {
    if (state_ != ArcadeState::Playing || !match_ || session_ == SoloSession::Advent) return false;
    return session_ != SoloSession::None || settings_.arcade.freePlay;
}

bool ArcadeMachine::restartMatch() {
    if (!canRestart()) return false;
    suspended_ = false;
    resumeLeft_ = 0.0;
    switch (session_) {
    case SoloSession::TestPlay: beginTestMatch(); break;
    case SoloSession::Practice: beginPracticeAttempt(); break;
    case SoloSession::Championship: beginHeat(); break;
    case SoloSession::Watch: beginWatch(); break;
    case SoloSession::Advent: return false; // a door's tries are its own: no free restarts
    case SoloSession::None:
        log::info("arcade: match restarted");
        bookkeeping_.playSeconds += static_cast<std::uint64_t>(matchSeconds_);
        startMatch(currentMode_);
        break;
    }
    return true;
}

void ArcadeMachine::quitMatch() {
    if (state_ != ArcadeState::Playing) return;
    switch (session_) {
    case SoloSession::TestPlay: finishTestPlay(true); return;
    case SoloSession::Practice: finishPractice(); return;
    case SoloSession::Advent: finishAdvent(); return; // the attempts already over still count
    case SoloSession::Championship: finishHeat(HeatEnded{false, -1, championship_.heatLabel()}); return; // played again
    case SoloSession::Watch: finishWatch(); return;
    case SoloSession::None: break;
    }
    // Nothing from an abandoned game is kept but the time it was played.
    log::info("arcade: match abandoned from the pause menu");
    bookkeeping_.playSeconds += static_cast<std::uint64_t>(matchSeconds_);
    events_.push_back({ArcadeEventType::SaveBookkeeping, audio::SoundId::Coin, -1});
    enter(ArcadeState::Attract);
}

void ArcadeMachine::setServiceOpen(bool open) {
    serviceOpen_ = open;
    updatePause();
}

void ArcadeMachine::stationDisconnected(int station) {
    if (station < 0 || station >= gameplay::kMaxStations) return;
    disconnected_[static_cast<std::size_t>(station)] = true;
    if (stationWaitingForReconnect(station)) log::warn("arcade: station {} lost its controller during a match", station + 1);
    updatePause();
}

void ArcadeMachine::stationReconnected(int station) {
    if (station < 0 || station >= gameplay::kMaxStations) return;
    if (disconnected_[static_cast<std::size_t>(station)]) log::info("arcade: station {} input restored", station + 1);
    disconnected_[static_cast<std::size_t>(station)] = false;
    updatePause();
}

void ArcadeMachine::sound(audio::SoundId id, bool demo) {
    if (demo && !settings_.audio.attractSound) return;
    events_.push_back({ArcadeEventType::Sound, id, -1});
}

void ArcadeMachine::haptic(HapticKind kind, int station, bool demo) {
    if (demo || session_ == SoloSession::Watch || station >= gameplay::kMaxStations) return; // nobody holds a pad while watching
    if (station < 0) { // every human station
        for (int s = 0; s < gameplay::kMaxStations; ++s) haptic(kind, s);
        return;
    }
    // On the vote screen the match's line-up does not exist yet: joined stations are the humans.
    const auto i = static_cast<std::size_t>(station);
    const bool human = state_ == ArcadeState::Vote ? joined_[i] : lineup_.seats[i] == players::SeatKind::Human;
    if (!human) return;
    ArcadeEvent e;
    e.type = ArcadeEventType::Haptic;
    e.station = station;
    e.haptic = kind;
    events_.push_back(e);
}

std::vector<ArcadeEvent> ArcadeMachine::takeEvents() {
    std::vector<ArcadeEvent> out;
    out.swap(events_);
    return out;
}

void ArcadeMachine::enter(ArcadeState s) {
    state_ = s;
    stateTime_ = 0.0;
    linked_ = nullptr; // a linked match starts and ends without enter(); any other screen leaves it
    rematchLineup_.reset(); // the results go straight to Initials and GameOver without enter()
    rematchIn_.fill(false);
    ghost_.reset();
    ghostPlayer_.reset();
    ghostReplay_.reset();
    ghostColumn_ = -1;
    if (s == ArcadeState::Attract) extra_.reset();
    if (s != ArcadeState::Playing) {
        suspended_ = false;
        resumeLeft_ = 0.0;
    }
    // A record game belongs to the attract loop: leaving it (a coin, a start) ends the replay, so the
    // next match takes its players' presses, not the replay's.
    replayPlayer_.reset();
    replayShowing_.reset();
    if (s != ArcadeState::GameOver && s != ArcadeState::Playing && s != ArcadeState::Initials) {
        match_.reset();
        for (auto& b : bots_) b.reset();
    }
    const bool online = s == ArcadeState::OnlineMenu || s == ArcadeState::OnlineLobby;
    if (s == ArcadeState::Attract || s == ArcadeState::InsertCoin || s == ArcadeState::Vote || online) {
        for (auto& e : entries_) e.reset();
        entryPending_.fill(false);
        entryChecked_.fill(false);
    }
    if (s == ArcadeState::Attract || s == ArcadeState::Vote || s == ArcadeState::InsertCoin || online) {
        joined_.fill(false);
        disconnected_.fill(false);
    }
    if (s == ArcadeState::Attract) {
        attractIdle_ = 0.0;
        enterAttractPage(pickAttractPage(std::nullopt));
        for (auto& t : toasts_) t.reset();
        for (auto& q : toastQueue_) q.clear();
    }
    log::debug("arcade: state -> {}", arcadeStateName(s));
}

void ArcadeMachine::setWhatsNew(std::vector<std::string> lines, std::string version) {
    whatsNew_ = std::move(lines);
    whatsNewVersion_ = std::move(version);
}

void ArcadeMachine::enterAttractPage(AttractPage p) {
    attractPage_ = p;
    pageTime_ = 0.0;
    if (p == AttractPage::Archive) archiveCard_ = archiveCardsShown_++;
    replayPlayer_.reset();
    replayShowing_.reset();
    if (p == AttractPage::WhatsNew) { // seen once is enough
        bookkeeping_.seenVersion = whatsNewVersion_;
        ArcadeEvent e;
        e.type = ArcadeEventType::SaveBookkeeping;
        events_.push_back(e);
    }
    if (p == AttractPage::Demo) startDemo();
    if (p == AttractPage::Holidays) sound(audio::SoundId::Sleigh, true); // an attract sound: quiet when they are off
    if (p != AttractPage::Demo) {
        match_.reset();
        for (auto& b : bots_) b.reset();
    }
    if (p == AttractPage::Replay) {
        const auto mode = static_cast<gameplay::ModeId>(attractTable_);
        const auto& r = replays_[static_cast<std::size_t>(mode)];
        if (r) {
            currentMode_ = mode;
            lineup_ = players::Lineup{};
            lineup_.mode = players::GameMode::Demo;
            for (const auto& spec : r->participants) {
                lineup_.seats[static_cast<std::size_t>(spec.station)] =
                    spec.kind == gameplay::ParticipantKind::Bot ? players::SeatKind::Bot : players::SeatKind::Human;
                ++(spec.kind == gameplay::ParticipantKind::Bot ? lineup_.bots : lineup_.humans);
            }
            match_ = std::make_unique<gameplay::Match>(r->config, r->participants, levelsFor(mode));
            replayPlayer_.emplace(*r);
            replayShowing_ = mode;
            demoOverTime_ = 0.0;
            updatePause();
        }
    }
}

// The loop's next page ([Cabinet] attract_pages): a page shows when it has something to show. The record
// game and the high scores share a table: a new one is picked when the loop comes to them afresh (not
// when it goes from one straight on to the other).
AttractPage ArcadeMachine::pickAttractPage(std::optional<AttractPage> from) {
    std::optional<bool> picked;
    const bool fromTable = from && (*from == AttractPage::Replay || *from == AttractPage::HighScores);
    const auto tableReady = [&](bool wrapped) {
        if (fromTable && !wrapped) return true;
        if (!picked) picked = nextAttractTable();
        return *picked;
    };
    return nextAttractPage(attractOrder(settings_.cabinet.attractPages), from, [&](AttractPage p, bool wrapped) {
        switch (p) {
        case AttractPage::Title:
        case AttractPage::HowTo:
        case AttractPage::Demo: return true;
        case AttractPage::Holidays: return christmasActive_;
        case AttractPage::WhatsNew: return whatsNewPending();
        case AttractPage::Stats: return progress_.stats().matches > 0;
        case AttractPage::Archive: return archiveCard(archives_, progress_, archiveCardsShown_).has_value();
        case AttractPage::Replay: return tableReady(wrapped) && replays_[static_cast<std::size_t>(attractTable_)].has_value();
        case AttractPage::HighScores: return tableReady(wrapped);
        }
        return false;
    });
}

void ArcadeMachine::nextAttractPageNow() { enterAttractPage(pickAttractPage(attractPage_)); }

gameplay::MatchConfig ArcadeMachine::matchConfig(bool demo, gameplay::ModeId mode) {
    gameplay::MatchConfig c;
    c.mode = gameplay::modeRules(mode);
    c.tries = demo ? 1 : settings_.gameplay.tries;
    c.roundTimeLimit = settings_.gameplay.roundTimeLimit;
    c.readyDelay = settings_.gameplay.readyDelay;
    c.startRound = demo ? 1 + static_cast<int>(rng_.range(0, 7)) : settings_.gameplay.startRound;
    c.seed = settings_.gameplay.seed != 0 ? settings_.gameplay.seed : (rng_.next() | 1u);
    c.rotationScale = settings_.gameplay.rotationSpeedScale;
    c.needleScale = settings_.gameplay.needleSpeedScale;
    if (settings_.gameplay.powerups) c.powerups = gameplay::parsePowerupList(settings_.gameplay.powerupTypes);
    c.christmas = christmasActive_; // presents join the rings (docs/RULES.md "Christmas")
    c.fireMeter = settings_.gameplay.fireMeter;
    c.fireCombo = settings_.gameplay.fireCombo;
    c.fireSeconds = settings_.gameplay.fireSeconds;
    c.fireChainWindow = settings_.gameplay.fireChainWindow;
    switch (settings_.gameplay.roundEndScreen) {
    case config::RoundEndScreen::Full: c.tally = gameplay::scoring::TallyStyle::Full; break;
    case config::RoundEndScreen::Short: c.tally = gameplay::scoring::TallyStyle::Short; break;
    case config::RoundEndScreen::Off: c.tally = gameplay::scoring::TallyStyle::Off; break;
    }
    // Daily: everyone gets the same levels today, whatever the operator's seed.
    if (c.mode.dailySeed && !demo) c.seed = gameplay::dailySeed(highScores_.today());
    // Gauntlet: the pack's stages from the first, one round each.
    if (c.mode.levelPack) {
        c.mode.target = std::max(1, packFor().size());
        c.startRound = 1;
    }
    return c;
}

void ArcadeMachine::startDemo() {
    // Each demo shows off one of the enabled modes, or the one [Cabinet] demo_mode names.
    if (const auto fixed = demoModeSetting(settings_.cabinet.demoMode)) {
        currentMode_ = *fixed;
    } else {
        const auto modes = enabledModes();
        currentMode_ = modes[static_cast<std::size_t>(rng_.range(0, static_cast<std::int64_t>(modes.size()) - 1))];
    }
    lineup_ = players::demoLineup(demoCpuCount(settings_.cabinet.demoCpus, currentMode_));
    match_ = std::make_unique<gameplay::Match>(matchConfig(true, currentMode_), lineup_.participants(), levelsFor(currentMode_));
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const std::uint64_t seed = (static_cast<std::uint64_t>(rng_.next()) << 8) | static_cast<std::uint64_t>(s);
        const bool seated = lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Bot;
        bots_[static_cast<std::size_t>(s)] = botFactory_ && seated ? botFactory_(settings_.bots.demoDifficulty, seed) : nullptr;
    }
    demoOverTime_ = 0.0;
    updatePause();
}

void ArcadeMachine::startMatch(gameplay::ModeId mode) { startMatchWith(mode, std::nullopt); }

void ArcadeMachine::startMatchWith(gameplay::ModeId mode, const std::optional<players::Lineup>& keep) {
    currentMode_ = mode;
    if (keep) {
        lineup_ = *keep;
    } else {
        players::BotFill fill{settings_.bots.singleplayerBots, settings_.bots.multiplayerBots};
        fill.fillAll = gameplay::modeRules(mode).teams; // teams always seats four
        lineup_ = players::buildLineup(joined_, fill);
    }
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        joined_[static_cast<std::size_t>(s)] = lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Human;
    rematchLineup_.reset();
    rematchIn_.fill(false);
    gameplay::MatchConfig config = matchConfig(false, mode);
    if (friendly()) applyPreset(*extra_->preset, config);
    startGhost(config);
    if (ghostReplay_) config.seed = ghostReplay_->config.seed; // the record's seed: the same levels
    match_ = std::make_unique<gameplay::Match>(config, lineup_.participants(), levelsFor(mode));
    recorder_.begin(match_->config(), lineup_.participants(), mode, replayBuild_);
    matchDate_ = std::string(highScores_.today());
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        auto& b = bots_[static_cast<std::size_t>(s)];
        b.reset();
        if (lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Bot && botFactory_) {
            b = botFactory_(settings_.bots.difficulty, (static_cast<std::uint64_t>(rng_.next()) << 8) | static_cast<std::uint64_t>(s));
            if (!b) log::error("arcade: bot for station {} could not be created; it will not fire", s + 1);
        }
    }
    if (lineup_.mode == players::GameMode::Multiplayer)
        ++bookkeeping_.gamesMultiplayer;
    else
        ++bookkeeping_.gamesSingleplayer;
    log::info("arcade: {} {} match started: {} human(s), {} bot(s), seed {}", gameplay::modeKey(mode), players::gameModeName(lineup_.mode),
              lineup_.humans, lineup_.bots, match_->config().seed);
    matchSeconds_ = 0.0;
    spindles_.fill(0);
    launches_.fill(0);
    for (auto& r : ringsTaken_) r.fill(0);
    for (auto& n : newRecords_) n.clear();
    bossRushCleared_ = 0;
    lastResult_.reset();
    for (auto& e : entries_) e.reset();
    entryPending_.fill(false);
    entryChecked_.fill(false);
    entryTop_.fill(false);
    replayKeptFor_ = -1;
    events_.push_back({ArcadeEventType::MatchStarted, audio::SoundId::RoundStart, -1});
    events_.push_back({ArcadeEventType::SaveBookkeeping, audio::SoundId::Coin, -1});
    state_ = ArcadeState::Playing;
    stateTime_ = 0.0;
    updatePause();
}

// The ghost races only a record played with this match's settings (all but the seed): otherwise the
// operator's start round, tries or speed would quietly give way to the record's.
void ArcadeMachine::startGhost(const gameplay::MatchConfig& planned) {
    ghost_.reset();
    ghostPlayer_.reset();
    ghostReplay_.reset();
    ghostColumn_ = -1;
    ghostStation_ = -1;
    if (!settings_.arcade.ghost || session_ != SoloSession::None || friendly() || lineup_.humans != 1) return;
    const auto& record = replays_[gameplay::modeIndex(currentMode_)];
    if (!record || record->station < 0 || record->station >= gameplay::kMaxStations || record->presses.empty()) return;
    const bool holderPlayed = std::any_of(record->participants.begin(), record->participants.end(),
                                          [&](const gameplay::ParticipantSpec& p) { return p.station == record->station; });
    if (!holderPlayed) return;
    gameplay::MatchConfig same = record->config;
    same.seed = planned.seed;
    if (!(same == planned)) {
        log::info("arcade: no ghost - the {} record was played with other settings", gameplay::modeKey(currentMode_));
        return;
    }
    for (int s = 0; s < gameplay::kMaxStations && ghostColumn_ < 0; ++s)
        if (lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Empty) ghostColumn_ = s;
    if (ghostColumn_ < 0) return; // every column is taken: nowhere to show it
    ghostReplay_ = *record;
    ghostStation_ = record->station;
    ghostName_ = record->name;
    ghost_ = std::make_unique<gameplay::Match>(ghostReplay_->config, ghostReplay_->participants, levelsFor(currentMode_));
    ghostPlayer_.emplace(*ghostReplay_);
    log::info("arcade: racing {}'s {} record ({}) in column {}", ghostName_, gameplay::modeKey(currentMode_), ghostReplay_->score, ghostColumn_ + 1);
}

void ArcadeMachine::tickGhost() {
    if (!ghost_ || !ghostPlayer_ || ghost_->over() || ghostPlayer_->done(ghost_->tickCount())) return;
    ghost_->tick(ghostPlayer_->presses(ghost_->tickCount()));
    (void)ghost_->takeEvents(); // the ghost is silent
}

void ArcadeMachine::beginSoloLineup() {
    lineup_ = players::Lineup{};
    lineup_.mode = players::GameMode::Singleplayer;
    lineup_.seats[0] = players::SeatKind::Human;
    lineup_.humans = 1;
    for (auto& b : bots_) b.reset();
    suspended_ = false;
    resumeLeft_ = 0.0;
    countSaid_ = 0;
    slowPhase_ = 0;
    slowFire_.fill(0);
}

bool ArcadeMachine::startTestPlay(gameplay::LevelDef level) {
    if (state_ != ArcadeState::Attract || serviceOpen_) return false;
    gameplay::LevelPack one;
    one.name = "test play";
    level.round = 1;
    one.levels.push_back(std::move(level));
    soloLevels_.setPack(std::move(one));
    enter(ArcadeState::Playing);
    session_ = SoloSession::TestPlay;
    testResult_.reset();
    beginTestMatch();
    log::info("arcade: test play of a level from the editor");
    return true;
}

void ArcadeMachine::beginTestMatch() {
    currentMode_ = gameplay::ModeId::Gauntlet;
    beginSoloLineup();
    gameplay::MatchConfig c = matchConfig(false, gameplay::ModeId::Gauntlet);
    c.mode.target = 1;
    c.tries = 1;
    c.startRound = 1;
    match_ = std::make_unique<gameplay::Match>(c, lineup_.participants(), soloLevels_);
    updatePause();
}

void ArcadeMachine::abortTestPlay() {
    if (session_ == SoloSession::TestPlay) finishTestPlay(true);
}

bool ArcadeMachine::startPractice(const PracticeSetup& setup, std::optional<gameplay::LevelPack> pack) {
    if (state_ != ArcadeState::Attract || serviceOpen_) return false;
    if (setup.source == PracticeSource::Pack) {
        if (!pack || pack->levels.empty()) return false;
        soloLevels_.setPack(std::move(*pack));
    }
    enter(ArcadeState::Playing);
    session_ = SoloSession::Practice;
    practice_ = normalized(setup, soloLevels_.size());
    practiceRound_ = {};
    practiceSession_ = {};
    practiceEnded_ = false;
    practiceSeed_ = settings_.gameplay.seed != 0 ? settings_.gameplay.seed : (rng_.next() | 1u);
    beginPracticeAttempt();
    log::info("arcade: practice: {} {}, {}", practiceSourceName(practice_.source), practiceRoundName(practice_), practiceStyleName(practice_.style));
    return true;
}

void ArcadeMachine::beginPracticeAttempt() {
    currentMode_ = practiceMode(practice_);
    beginSoloLineup();
    gameplay::MatchConfig c = practiceConfig(practice_, matchConfig(false, currentMode_), soloLevels_.size());
    c.seed = practiceSeed_; // the same seed every attempt: the same round again
    gameplay::LevelProvider& levels = practice_.source == PracticeSource::Pack ? static_cast<gameplay::LevelProvider&>(soloLevels_) : levels_;
    match_ = std::make_unique<gameplay::Match>(c, lineup_.participants(), levels);
    updatePause();
}

void ArcadeMachine::setPracticeOptions(bool aimGuide, bool slowMotion) {
    practice_.aimGuide = aimGuide;
    practice_.slowMotion = slowMotion;
    slowPhase_ = 0;
}

bool ArcadeMachine::practiceStep(int delta) {
    if (!practicing() || state_ != ArcadeState::Playing) return false;
    const int round = practiceRound(practice_, delta, soloLevels_.size());
    if (round == practice_.round) return false;
    practice_.round = round;
    practiceRound_ = {};
    beginPracticeAttempt();
    return true;
}

bool ArcadeMachine::takePracticeEnded() {
    const bool ended = practiceEnded_;
    practiceEnded_ = false;
    return ended;
}

bool ArcadeMachine::startAdvent(int door) {
    if (state_ != ArcadeState::Attract || serviceOpen_ || door < 1 || door > adventDoorsOpen()) return false;
    gameplay::LevelPack one;
    one.name = "advent";
    gameplay::LevelDef level = adventPack_->levels[static_cast<std::size_t>(door - 1)];
    level.round = 1;
    one.levels.push_back(std::move(level));
    soloLevels_.setPack(std::move(one));
    enter(ArcadeState::Playing);
    session_ = SoloSession::Advent;
    advent_ = {door, christmas::kAdventTries, 0, false, false};
    adventEnded_.reset();
    adventSeed_ = settings_.gameplay.seed != 0 ? settings_.gameplay.seed : (rng_.next() | 1u); // every try: the same presents
    beginAdventAttempt();
    log::info("arcade: advent calendar, door {}", door);
    return true;
}

// One try at the door: a one-round match whose pips show the tries left.
void ArcadeMachine::beginAdventAttempt() {
    currentMode_ = gameplay::ModeId::Gauntlet;
    beginSoloLineup();
    gameplay::MatchConfig c = matchConfig(false, gameplay::ModeId::Gauntlet);
    c.mode.target = 1;
    c.tries = advent_.triesLeft;
    c.startRound = 1;
    c.seed = adventSeed_;
    c.christmas = true;
    match_ = std::make_unique<gameplay::Match>(c, lineup_.participants(), soloLevels_);
    updatePause();
}

void ArcadeMachine::adventMatchOver() {
    const gameplay::Participant* p = match_ && match_->participant(0) ? &*match_->participant(0) : nullptr;
    const bool cleared = p && p->roundsCleared > 0;
    advent_.played = true;
    advent_.cleared = advent_.cleared || cleared;
    advent_.best = std::max(advent_.best, p ? p->score : 0);
    --advent_.triesLeft;
    if (!cleared && advent_.triesLeft > 0) {
        beginAdventAttempt();
        return;
    }
    finishAdvent();
}

// The door's visit is over (cleared, out of tries, or left from the pause menu): the best attempt goes
// into progress and the calendar comes back. Pop-ups earned on the way keep playing over it.
void ArcadeMachine::finishAdvent() {
    if (advent_.played) {
        earned(0, progress_.recordDoor(advent_.door, advent_.best, advent_.cleared));
        if (christmasActive_) earned(0, progress_.addChristmasMatch());
        events_.push_back({ArcadeEventType::SaveProgress, audio::SoundId::Coin, 0});
    }
    adventEnded_ = AdventResult{advent_.door, advent_.cleared, advent_.best, advent_.played};
    log::info("arcade: advent door {} {} (best {})", advent_.door, advent_.cleared ? "cleared" : "not cleared", advent_.best);
    session_ = SoloSession::None;
    const auto toasts = toasts_;
    const auto queued = toastQueue_;
    enter(ArcadeState::Attract);
    toasts_ = toasts;
    toastQueue_ = queued;
}

std::optional<ArcadeMachine::AdventResult> ArcadeMachine::takeAdventEnded() {
    auto r = std::move(adventEnded_);
    adventEnded_.reset();
    return r;
}

// ------------------------------------------------------------------ world championship

bool ArcadeMachine::startChampionship(std::vector<Entrant> entrants, gameplay::ModeId heatMode, std::optional<MatchPreset> preset) {
    if ((state_ != ArcadeState::Attract && state_ != ArcadeState::InsertCoin) || serviceOpen_ || !credits_.freePlay()) return false;
    const std::uint32_t seed = settings_.gameplay.seed != 0 ? settings_.gameplay.seed : (rng_.next() | 1u);
    Championship c;
    if (!c.start(std::move(entrants), heatMode, std::move(preset), seed)) return false;
    championship_ = std::move(c);
    events_.push_back({ArcadeEventType::SaveChampionship, audio::SoundId::MenuSelect, -1});
    log::info("arcade: world championship of {} in {} drawn ({} round(s))", championship_.entrants().size(), gameplay::modeKey(heatMode),
              championship_.totalRounds());
    return true;
}

bool ArcadeMachine::playChampionshipHeat() {
    if ((state_ != ArcadeState::Attract && state_ != ArcadeState::InsertCoin) || serviceOpen_ || !credits_.freePlay() || !championship_.active())
        return false;
    enter(ArcadeState::Playing);
    session_ = SoloSession::Championship;
    heatEnded_.reset();
    beginHeat();
    log::info("arcade: championship {}", championship_.heatLabel());
    return true;
}

void ArcadeMachine::abandonChampionship() {
    if (!championship_.started()) return;
    championship_.clear();
    events_.push_back({ArcadeEventType::SaveChampionship, audio::SoundId::MenuMove, -1});
    log::info("arcade: the championship was abandoned");
}

std::string_view ArcadeMachine::heatName(int station) const {
    if (session_ != SoloSession::Championship || station < 0 || station >= gameplay::kMaxStations) return {};
    const int e = heatEntrant_[static_cast<std::size_t>(station)];
    if (e < 0 || static_cast<std::size_t>(e) >= championship_.entrants().size()) return {};
    return championship_.entrants()[static_cast<std::size_t>(e)].name;
}

// The heat's entrants at stations 1..n in the drawn order: humans play their station's buttons, CPUs
// get a bot of their own skill. The preset (or the operator's rules) and the heat's own level seed.
void ArcadeMachine::beginHeat() {
    const Heat* heat = championship_.currentHeat();
    if (!heat) return;
    currentMode_ = championship_.heatMode();
    lineup_ = players::Lineup{};
    heatEntrant_.fill(-1);
    heatNeedles_.fill(0);
    for (auto& b : bots_) b.reset();
    for (std::size_t i = 0; i < heat->entrants.size() && i < static_cast<std::size_t>(gameplay::kMaxStations); ++i) {
        const int index = heat->entrants[i];
        const Entrant& e = championship_.entrants()[static_cast<std::size_t>(index)];
        heatEntrant_[i] = index;
        if (e.human) {
            lineup_.seats[i] = players::SeatKind::Human;
            ++lineup_.humans;
        } else {
            lineup_.seats[i] = players::SeatKind::Bot;
            ++lineup_.bots;
            if (botFactory_) bots_[i] = botFactory_(e.skill, (static_cast<std::uint64_t>(championship_.heatSeed()) << 8) | i);
        }
    }
    lineup_.mode = lineup_.humans >= 2 ? players::GameMode::Multiplayer : players::GameMode::Singleplayer;
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        joined_[static_cast<std::size_t>(s)] = lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Human;
    gameplay::MatchConfig c = matchConfig(false, currentMode_);
    if (championship_.preset()) applyPreset(*championship_.preset(), c);
    c.seed = championship_.heatSeed();
    match_ = std::make_unique<gameplay::Match>(c, lineup_.participants(), levelsFor(currentMode_));
    suspended_ = false;
    resumeLeft_ = 0.0;
    countSaid_ = 0;
    lastResult_.reset();
    events_.push_back({ArcadeEventType::MatchStarted, audio::SoundId::RoundStart, -1});
    updatePause();
}

// The heat is over: its winner goes through, everyone in it adds to their championship stats, and the
// championship screen comes back with the next heat (or the champion).
void ArcadeMachine::heatMatchOver() {
    const Heat* heat = championship_.currentHeat();
    if (!heat || !match_) {
        finishHeat(std::nullopt);
        return;
    }
    const std::string label = championship_.heatLabel();
    const int round = championship_.roundIndex(), heatIndex = championship_.heatIndex();
    HeatResult result;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& p = match_->participant(s);
        if (!p) continue;
        auto& st = result.stations[static_cast<std::size_t>(s)];
        st.score = p->score;
        st.needles = heatNeedles_[static_cast<std::size_t>(s)];
        st.knockedOut = p->eliminated;
    }
    result.winnerStation = resultOf(*match_).winner;
    bookkeeping_.playSeconds += static_cast<std::uint64_t>(static_cast<double>(match_->tickCount()) * gameplay::geom::kTickSeconds);
    championship_.recordHeat(result);
    const int winner = championship_.rounds()[static_cast<std::size_t>(round)].heats[static_cast<std::size_t>(heatIndex)].winner;
    log::info("arcade: championship {}: {} goes through", label,
              winner >= 0 ? championship_.entrants()[static_cast<std::size_t>(winner)].name : std::string("nobody"));
    if (const auto champ = championship_.champion()) {
        const Entrant& e = championship_.entrants()[static_cast<std::size_t>(*champ)];
        log::info("arcade: {} is the world champion", e.name);
        // The archives remember every champion (records.ini).
        if (records_.addChampion({e.name, e.human, std::string(highScores_.today()), static_cast<int>(championship_.entrants().size()), championship_.heatMode()}))
            events_.push_back({ArcadeEventType::SaveRecords, audio::SoundId::Coin, -1});
    }
    events_.push_back({ArcadeEventType::SaveChampionship, audio::SoundId::Winner, -1});
    events_.push_back({ArcadeEventType::SaveBookkeeping, audio::SoundId::Coin, -1});
    finishHeat(HeatEnded{true, winner, label});
}

void ArcadeMachine::finishHeat(std::optional<HeatEnded> ended) {
    heatEnded_ = std::move(ended);
    session_ = SoloSession::None;
    heatEntrant_.fill(-1);
    const auto toasts = toasts_;
    const auto queued = toastQueue_;
    enter(ArcadeState::Attract);
    toasts_ = toasts;
    toastQueue_ = queued;
}

std::optional<ArcadeMachine::HeatEnded> ArcadeMachine::takeHeatEnded() {
    auto r = std::move(heatEnded_);
    heatEnded_.reset();
    return r;
}

// ------------------------------------------------------------------ watching

bool ArcadeMachine::startExhibition(gameplay::ModeId mode, const std::vector<config::Difficulty>& skills) {
    if ((state_ != ArcadeState::Attract && state_ != ArcadeState::InsertCoin) || serviceOpen_ || !gameplay::isVoteMode(mode)) return false;
    if (skills.size() < 2 || skills.size() > static_cast<std::size_t>(gameplay::kMaxStations)) return false;
    watch_ = WatchPlan{};
    watch_.mode = mode;
    watch_.skills = skills;
    if (gameplay::modeRules(mode).teams) // teams always seats four: the last skill fills the rest
        while (watch_.skills.size() < static_cast<std::size_t>(gameplay::kMaxStations)) watch_.skills.push_back(watch_.skills.back());
    watch_.seed = settings_.gameplay.seed != 0 ? settings_.gameplay.seed : (rng_.next() | 1u);
    enter(ArcadeState::Playing);
    session_ = SoloSession::Watch;
    watchEnded_ = false;
    beginWatch();
    log::info("arcade: watching {} CPUs play {}", watch_.skills.size(), gameplay::modeKey(mode));
    return true;
}

bool ArcadeMachine::watchRecord(gameplay::ModeId mode) {
    if ((state_ != ArcadeState::Attract && state_ != ArcadeState::InsertCoin) || serviceOpen_) return false;
    if (gameplay::modeIndex(mode) >= replays_.size() || !replays_[gameplay::modeIndex(mode)]) return false;
    watch_ = WatchPlan{};
    watch_.record = true;
    watch_.mode = mode;
    enter(ArcadeState::Playing);
    session_ = SoloSession::Watch;
    watchEnded_ = false;
    beginWatch();
    log::info("arcade: watching the {} record game ({})", gameplay::modeKey(mode), replays_[gameplay::modeIndex(mode)]->name);
    return true;
}

// The watched match from its start: CPUs with brains of their own skill, or the record's own presses.
void ArcadeMachine::beginWatch() {
    currentMode_ = watch_.mode;
    lineup_ = players::Lineup{};
    lineup_.mode = players::GameMode::Demo;
    for (auto& b : bots_) b.reset();
    joined_.fill(false);
    replayPlayer_.reset();
    suspended_ = false;
    resumeLeft_ = 0.0;
    countSaid_ = 0;
    watchOverTime_ = 0.0;
    lastResult_.reset();
    if (watch_.record) {
        const Replay& r = *replays_[gameplay::modeIndex(watch_.mode)];
        for (const auto& spec : r.participants) {
            lineup_.seats[static_cast<std::size_t>(spec.station)] = spec.kind == gameplay::ParticipantKind::Bot ? players::SeatKind::Bot : players::SeatKind::Human;
            ++(spec.kind == gameplay::ParticipantKind::Bot ? lineup_.bots : lineup_.humans);
        }
        match_ = std::make_unique<gameplay::Match>(r.config, r.participants, levelsFor(watch_.mode));
        replayPlayer_.emplace(r); // the presses are the record's, its CPUs' included
    } else {
        for (std::size_t i = 0; i < watch_.skills.size() && i < bots_.size(); ++i) {
            lineup_.seats[i] = players::SeatKind::Bot;
            ++lineup_.bots;
            if (botFactory_) bots_[i] = botFactory_(watch_.skills[i], (static_cast<std::uint64_t>(watch_.seed) << 8) | i);
        }
        gameplay::MatchConfig c = matchConfig(false, watch_.mode);
        c.seed = watch_.seed; // a restart plays the same levels again
        match_ = std::make_unique<gameplay::Match>(c, lineup_.participants(), levelsFor(watch_.mode));
    }
    updatePause();
}

void ArcadeMachine::finishWatch() {
    session_ = SoloSession::None;
    watchEnded_ = true;
    log::info("arcade: watching over");
    enter(ArcadeState::Attract);
}

bool ArcadeMachine::takeWatchEnded() {
    const bool ended = watchEnded_;
    watchEnded_ = false;
    return ended;
}

// A drill attempt is over: a clear moves on to the next round, a miss plays this one again. A run that
// is over ends practice.
void ArcadeMachine::practiceMatchOver() {
    if (practice_.style == PracticeStyle::Run) {
        finishPractice();
        return;
    }
    const bool cleared = match_ && match_->participant(0) && match_->participant(0)->roundsCleared > 0;
    if (cleared) {
        const int next = practiceRound(practice_, 1, soloLevels_.size());
        if (next != practice_.round) {
            practice_.round = next;
            practiceRound_ = {};
        }
    }
    beginPracticeAttempt();
}

void ArcadeMachine::finishPractice() {
    log::info("arcade: practice over: {} clears in {} attempts", practiceSession_.clears, practiceSession_.attempts);
    session_ = SoloSession::None;
    practiceEnded_ = true;
    enter(ArcadeState::Attract);
}

// The practice panel's numbers come from the match's events (station 1 only).
void ArcadeMachine::practiceEvent(const gameplay::MatchEvent& e) {
    const auto both = [&](auto fn) {
        fn(practiceRound_);
        fn(practiceSession_);
    };
    switch (e.type) {
    case gameplay::MatchEventType::RoundReady:
        if (e.value != practice_.round) { // a run moved on
            practice_.round = e.value;
            practiceRound_ = {};
        }
        break;
    case gameplay::MatchEventType::RoundStarted:
        practiceRoundStart_ = match_->tickCount();
        both([](PracticeStats& s) { ++s.attempts; });
        break;
    case gameplay::MatchEventType::NeedleLaunched:
        if (e.station == 0) both([](PracticeStats& s) { ++s.throws; });
        break;
    case gameplay::MatchEventType::NeedlePlaced:
        if (e.station == 0) both([](PracticeStats& s) { ++s.placed; });
        break;
    case gameplay::MatchEventType::CloseCall:
        if (e.station == 0) both([](PracticeStats& s) { ++s.closeCalls; });
        break;
    case gameplay::MatchEventType::StationCleared:
        if (e.station == 0) {
            const double seconds = static_cast<double>(match_->tickCount() - practiceRoundStart_) * gameplay::geom::kTickSeconds;
            both([&](PracticeStats& s) { s.cleared(seconds); });
        }
        break;
    case gameplay::MatchEventType::StationFailed:
        if (e.station == 0) both([](PracticeStats& s) { s.missed(); });
        break;
    default: break;
    }
}

std::optional<ArcadeMachine::TestPlayResult> ArcadeMachine::takeTestPlayResult() {
    auto r = std::move(testResult_);
    testResult_.reset();
    return r;
}

void ArcadeMachine::finishTestPlay(bool aborted) {
    TestPlayResult r;
    r.aborted = aborted;
    if (match_ && match_->participant(0)) {
        const gameplay::Participant& p = *match_->participant(0);
        r.cleared = !aborted && p.roundsCleared > 0;
        r.reason = match_->field(0).failReason();
        r.score = p.score;
        r.placed = p.totalPlaced + (aborted ? match_->field(0).placed() : 0);
    }
    testResult_ = r;
    session_ = SoloSession::None;
    log::info("arcade: test play {}", aborted ? "stopped" : r.cleared ? "cleared" : "failed");
    enter(ArcadeState::Attract);
}

MatchResult ArcadeMachine::resultOf(const gameplay::Match& m) const {
    MatchResult r;
    r.mode = lineup_.mode;
    r.lineup = lineup_;
    r.winner = m.winnerStation();
    r.standings = m.standings();
    r.finalRound = m.round();
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (const auto& p = m.participant(s)) {
            r.roundsCleared[static_cast<std::size_t>(s)] = p->roundsCleared;
            r.scores[static_cast<std::size_t>(s)] = p->score;
            r.points[static_cast<std::size_t>(s)] = m.modePoints(s);
        }
    r.gameMode = currentMode_;
    r.winningTeam = m.winningTeam();
    r.date = matchDate_;
    return r;
}

void ArcadeMachine::endMatch() {
    // Test play and practice never reach the results, the tables, the progress or MatchEnded.
    if (session_ == SoloSession::TestPlay) {
        finishTestPlay(false);
        return;
    }
    if (session_ == SoloSession::Practice) {
        practiceMatchOver();
        return;
    }
    if (session_ == SoloSession::Advent) {
        adventMatchOver();
        return;
    }
    if (session_ == SoloSession::Championship) {
        heatMatchOver();
        return;
    }
    if (session_ == SoloSession::Watch) { // the end stays up a moment, then the watch screen comes back
        watchOverTime_ += gameplay::geom::kTickSeconds;
        if (watchOverTime_ >= kWatchEndHold) finishWatch();
        return;
    }
    MatchResult r = resultOf(*match_);
    if (r.winner >= 0) {
        const bool bot = lineup_.seats[static_cast<std::size_t>(r.winner)] == players::SeatKind::Bot;
        bookkeeping_.addWinner({r.winner, bot, r.finalRound});
        if (bot)
            ++bookkeeping_.botWins;
        else
            ++bookkeeping_.humanWins;
    }
    bookkeeping_.playSeconds += static_cast<std::uint64_t>(matchSeconds_);
    if (lineup_.humans > 0 && !friendly()) {
        progress_.countMatch(currentMode_, matchSeconds_);
        bool christmasCounted = false;
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            if (lineup_.seats[static_cast<std::size_t>(s)] != players::SeatKind::Human || !match_->participant(s)) continue;
            const StationProgress sp = stationProgress(s);
            earned(s, progress_.update(sp));
            earned(s, progress_.addMatch(sp, match_->participant(s)->roundsCleared));
            if (christmasActive_ && !christmasCounted) { // a match during the event (counted once)
                earned(s, progress_.addChristmasMatch());
                christmasCounted = true;
            }
            if (session_ == SoloSession::None) submitRecords(s, sp);
            if (currentMode_ == gameplay::ModeId::BossRush && match_->over() && !match_->participant(s)->eliminated) {
                const bool first = progress_.addBossRushClear();
                bossRushCleared_ = first ? 2 : std::max(bossRushCleared_, 1);
                log::info("arcade: P{} beat all ten bosses{}", s + 1, first ? " - the obsidian needles and the boss slayer look unlock" : "");
            }
            if (gameplay::modeRules(currentMode_).levelPack) { // the pack's best run: stages got through
                const gameplay::Participant& p = *match_->participant(s);
                const int stages = p.eliminated ? std::max(0, p.eliminatedRound - 1) : match_->roundsPlayed();
                const std::string pack = gameplay::packFileName(packFor().pack().name);
                const bool firstClear = finalePlaying() && stages >= packFor().size() && progress_.gauntletBest(pack) < packFor().size();
                progress_.noteGauntlet(pack, stages);
                if (firstClear) {
                    log::info("arcade: the last spin is cleared for the first time; the credits roll");
                    events_.push_back({ArcadeEventType::RollCredits, audio::SoundId::Winner, s});
                }
            }
        }
        events_.push_back({ArcadeEventType::SaveProgress, audio::SoundId::Coin, -1});
    }
    log::info("arcade: match over after round {}: {}", r.finalRound,
              r.winner >= 0 ? "winner P" + std::to_string(r.winner + 1) : std::string("no winner (single participant)"));
    lastResult_ = std::move(r);
    recorder_.finish(*match_);
    maybeKeepReplay();
    if (lineup_.humans > 0) { // a rematch is offered over the results
        rematchLineup_ = lineup_;
        rematchIn_.fill(false);
    }
    events_.push_back({ArcadeEventType::MatchEnded, audio::SoundId::Winner, -1});
    events_.push_back({ArcadeEventType::SaveBookkeeping, audio::SoundId::Coin, -1});
    // Everyone still to be offered a table (survivors, the winner, the last round's knock-outs) gets
    // their chance now; the results wait while anyone is shooting initials.
    for (int s = 0; s < gameplay::kMaxStations; ++s) startEntry(s);
    const bool anyEntering = std::any_of(entries_.begin(), entries_.end(), [](const auto& e) { return e && !e->done(); });
    state_ = anyEntering ? ArcadeState::Initials : ArcadeState::GameOver;
    stateTime_ = 0.0;
    entriesDoneTime_ = 0.0;
}

// ------------------------------------------------------------------ online play

bool ArcadeMachine::enterOnline() {
    if (state_ != ArcadeState::Attract && state_ != ArcadeState::InsertCoin) return false;
    enter(ArcadeState::OnlineMenu);
    return true;
}

void ArcadeMachine::showOnlineMenu() { enter(ArcadeState::OnlineMenu); }

void ArcadeMachine::showOnlineLobby() { enter(ArcadeState::OnlineLobby); }

void ArcadeMachine::leaveOnline() {
    if (inOnline()) enter(ArcadeState::Attract);
}

void ArcadeMachine::beginLinkedMatch(const gameplay::Match& view, gameplay::ModeId mode, const players::Lineup& lineup) {
    enter(ArcadeState::Playing); // clears what the last screen left (entries, the machine's own match)
    linked_ = &view;
    currentMode_ = mode;
    lineup_ = lineup;
    matchDate_ = std::string(highScores_.today());
    matchSeconds_ = 0.0;
    spindles_.fill(0);
    launches_.fill(0);
    for (auto& r : ringsTaken_) r.fill(0);
    for (auto& n : newRecords_) n.clear();
    bossRushCleared_ = 0;
    lastResult_.reset();
    entryTop_.fill(false);
    countSaid_ = 0;
    tallyTicks_ = 0;
    tallyDone_ = false;
    tallyCrown_ = false;
    log::info("arcade: online {} match started: {} player(s), {} CPU(s), seed {}", gameplay::modeKey(mode), view.participantCount(), lineup.bots,
              view.config().seed);
    events_.push_back({ArcadeEventType::MatchStarted, audio::SoundId::RoundStart, -1});
}

void ArcadeMachine::linkedEvents(const std::vector<gameplay::MatchEvent>& events) {
    if (!linked_ || state_ != ArcadeState::Playing) return;
    if (!linked_->paused() && !linked_->over()) matchSeconds_ += gameplay::geom::kTickSeconds;
    tallySounds(*linked_, false);
    countSounds(*linked_, false);
    for (const gameplay::MatchEvent& e : events) matchFeedback(*linked_, e, false, false);
}

void ArcadeMachine::finishLinkedMatch(bool completed) {
    if (!linked_ || state_ != ArcadeState::Playing) return;
    MatchResult r = resultOf(*linked_);
    if (completed && lineup_.humans > 0) {
        progress_.countMatch(currentMode_, matchSeconds_);
        bool onlineCounted = false;
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            if (lineup_.seats[static_cast<std::size_t>(s)] != players::SeatKind::Human || !linked_->participant(s)) continue;
            const StationProgress sp = stationProgress(s);
            earned(s, progress_.update(sp));
            earned(s, progress_.addMatch(sp, linked_->participant(s)->roundsCleared));
            if (!onlineCounted) {
                earned(s, progress_.addOnlineMatch());
                onlineCounted = true;
            }
        }
        events_.push_back({ArcadeEventType::SaveProgress, audio::SoundId::Coin, -1});
    }
    log::info("arcade: online match over after round {}{}", r.finalRound, completed ? "" : " (not counted)");
    lastResult_ = std::move(r);
    if (completed) events_.push_back({ArcadeEventType::MatchEnded, audio::SoundId::Winner, -1});
    state_ = ArcadeState::GameOver; // linked_ stays: the results show the match the room played
    stateTime_ = 0.0;
}

bool ArcadeMachine::setReplay(Replay r) {
    if (r.build != replayBuild_) {
        log::info("replays: the {} record was made by build '{}' (this is '{}'); not shown", gameplay::modeKey(r.mode), r.build, replayBuild_);
        return false;
    }
    const auto i = static_cast<std::size_t>(r.mode);
    replays_[i] = std::move(r);
    return true;
}

void ArcadeMachine::clearReplays() {
    for (auto& r : replays_) r.reset();
}

// The finished match becomes its mode's record game when one of its humans finished typing their name
// at the top of the mode's table (today's for a today-only table). Two such players in one match: the
// higher score is the record, and it is the same game either way.
void ArcadeMachine::maybeKeepReplay() {
    if (!recorder_.finished()) return;
    if (gameplay::modeRules(currentMode_).levelPack) return; // a record replays only with the same pack, which may change
    int best = -1;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto i = static_cast<std::size_t>(s);
        if (!entries_[i] || !entries_[i]->done() || !entryTop_[i]) continue;
        if (best < 0 || recorder_.replay().finalScores[i] > recorder_.replay().finalScores[static_cast<std::size_t>(best)]) best = s;
    }
    if (best >= 0 && best != replayKeptFor_) {
        const int s = best;
        replayKeptFor_ = s;
        const auto& e = entries_[static_cast<std::size_t>(s)];
        Replay r = recorder_.replay();
        r.name = e->name();
        r.station = s;
        r.score = r.finalScores[static_cast<std::size_t>(s)];
        log::info("replays: {} is the new {} record ({}), keeping its replay ({} presses)", r.name, scoreTable(), r.score, r.presses.size());
        replays_[static_cast<std::size_t>(currentMode_)] = std::move(r);
        ArcadeEvent ev;
        ev.type = ArcadeEventType::SaveReplay;
        ev.mode = currentMode_;
        events_.push_back(ev);
    }
}

ArcadeMachine::MusicCue ArcadeMachine::musicCue() const {
    using audio::MusicScene;
    if (serviceOpen_) return {MusicScene::Off, 0.0f};
    switch (state_) {
    case ArcadeState::Attract:
    case ArcadeState::InsertCoin:
        if (!settings_.audio.attractSound) return {MusicScene::Off, 0.0f};
        return {christmasActive_ ? MusicScene::Festive : MusicScene::Title, 0.0f};
    case ArcadeState::GameOver:
    case ArcadeState::Initials: return {MusicScene::Results, 0.0f};
    case ArcadeState::Vote: return {MusicScene::Match, 0.3f};
    case ArcadeState::OnlineMenu:
    case ArcadeState::OnlineLobby: return {MusicScene::Lobby, 0.0f};
    case ArcadeState::Playing: break;
    }
    const audio::MusicFlavor flavor = musicFlavor(currentMode_);
    const gameplay::Match* cur = match(); // the machine's own match, or the linked online one
    const bool late = cur && cur->round() >= kLateMusicRound;
    // Practice has its own calm track; paused or counting back in, the track drops to its quietest layers.
    const MusicScene scene = practicing() ? MusicScene::Practice : cur && cur->bossRound() ? MusicScene::Boss : MusicScene::Match;
    if (!cur || suspended_ || resuming() || pausedForDisconnect()) return {practicing() ? scene : MusicScene::Match, 0.0f, flavor, late};
    if (cur->over()) return {MusicScene::Results, 0.0f, flavor, late};
    if (cur->phase() == gameplay::MatchPhase::Tally) return {MusicScene::Tally, 0.0f, flavor, late};
    const std::uint64_t now = cur->tickCount();
    float heat = 0.0f;
    bool onFire = false;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        if (lineup_.seats[static_cast<std::size_t>(s)] != players::SeatKind::Human || !cur->stationInRound(s)) continue;
        if (cur->participant(s) && cur->participant(s)->style.spindle()) return {scene, audio::kSpindleIntensity, flavor, late};
        const gameplay::Playfield& f = cur->field(s);
        onFire = onFire || f.onFire(now);
        heat = std::max(heat, static_cast<float>(f.comboFill()));
    }
    if (onFire) return {scene, audio::kOnFireIntensity, flavor, late};
    return {scene, 0.4f + 0.38f * heat, flavor, late};
}

audio::MusicFlavor musicFlavor(gameplay::ModeId mode) {
    switch (mode) {
    case gameplay::ModeId::Blitz: return audio::MusicFlavor::Blitz;
    case gameplay::ModeId::Chaos: return audio::MusicFlavor::Chaos;
    case gameplay::ModeId::Daily: return audio::MusicFlavor::Daily;
    case gameplay::ModeId::OneShot: return audio::MusicFlavor::Tense;
    case gameplay::ModeId::Bounty: return audio::MusicFlavor::Heavy;
    default: return audio::MusicFlavor::Normal;
    }
}

StationProgress ArcadeMachine::stationProgress(int station) const {
    StationProgress sp;
    const gameplay::Match* cur = match(); // the machine's own match, or the linked online one
    if (!cur) return sp;
    const auto& p = cur->participant(station);
    if (!p) return sp;
    sp.mode = currentMode_;
    sp.round = p->eliminated ? p->eliminatedRound : cur->round();
    sp.needles = p->totalPlaced;
    sp.closeCalls = p->closeCalls;
    sp.ignitions = p->ignitions;
    sp.crowns = p->crownsWon;
    sp.rings = p->powerupsClaimed;
    sp.spindles = spindles_[static_cast<std::size_t>(station)];
    sp.score = p->score;
    sp.finished = cur->over();
    sp.won = sp.finished && cur->winnerStation() == station;
    int players = 0;
    for (int s = 0; s < gameplay::kMaxStations; ++s) players += cur->participant(s) ? 1 : 0;
    const gameplay::ModeRules rules = gameplay::modeRules(currentMode_);
    sp.flawless = sp.won && players >= 2 && rules.knockouts && !rules.teams && p->tries >= cur->config().tries;
    // 1.3 statistics: launches and rings per kind are counted from the match's events.
    sp.needlesFired = launches_[static_cast<std::size_t>(station)];
    sp.ringsByKind = ringsTaken_[static_cast<std::size_t>(station)];
    sp.knockedOut = p->eliminated;
    sp.seconds = static_cast<double>(p->eliminated ? p->eliminatedTick : cur->tickCount()) * gameplay::geom::kTickSeconds;
    sp.bestCombo = p->bestCombo;
    // The style meter keeps no peak: a SPINDLE rank reached this match, else the rank it holds now.
    sp.bestRank = sp.spindles > 0 ? static_cast<int>(gameplay::style::Rank::Spindle) : static_cast<int>(p->style.rank());
    sp.date = matchDate_;
    return sp;
}

// A human's finished local match against the cabinet's records for the mode. The holder's initials
// come later, from the high score entry (nameRecords), when they make a table.
void ArcadeMachine::submitRecords(int station, const StationProgress& sp) {
    const gameplay::Match* m = match_.get();
    if (!m || !m->participant(station)) return;
    const gameplay::Participant& p = *m->participant(station);
    const gameplay::ModeRules rules = gameplay::modeRules(currentMode_);
    RecordCandidate c;
    c.score = p.score;
    c.rounds = sp.round;
    c.seconds = static_cast<double>(m->tickCount()) * gameplay::geom::kTickSeconds;
    // A win, or a run through every stage of a pack or a boss rush.
    c.won = sp.won || (rules.end == gameplay::MatchEnd::Stages && m->over() && !p.eliminated);
    c.bestRank = sp.bestRank;
    c.date = matchDate_;
    const std::vector<RecordKind> kinds = records_.submit(currentMode_, c);
    if (kinds.empty()) return;
    auto& pending = newRecords_[static_cast<std::size_t>(station)];
    for (RecordKind k : kinds) {
        pending.push_back({currentMode_, k, records_.get(currentMode_, k).value});
        log::info("arcade: P{} set the {} record for {}: {}", station + 1, recordName(k), gameplay::modeKey(currentMode_),
                  records_.get(currentMode_, k).value);
    }
    events_.push_back({ArcadeEventType::SaveRecords, audio::SoundId::Coin, station});
}

void ArcadeMachine::nameRecords(int station, std::string_view name) {
    if (station < 0 || station >= gameplay::kMaxStations || name.empty()) return;
    bool named = false;
    for (const PendingRecord& r : newRecords_[static_cast<std::size_t>(station)]) named = records_.name(r.mode, r.kind, r.value, name) || named;
    if (named) events_.push_back({ArcadeEventType::SaveRecords, audio::SoundId::Coin, station});
}

std::vector<RecordKind> ArcadeMachine::newRecords(int station) const {
    std::vector<RecordKind> out;
    if (station < 0 || station >= gameplay::kMaxStations) return out;
    for (const PendingRecord& r : newRecords_[static_cast<std::size_t>(station)]) out.push_back(r.kind);
    return out;
}

// Achievements the last progress call earned, and any medal it raised (they are the station's too).
void ArcadeMachine::earned(int station, const std::vector<Achievement>& list) {
    const std::vector<TierUp> ups = progress_.takeTierUps();
    if (list.empty() && ups.empty()) return;
    const bool here = station >= 0 && station < gameplay::kMaxStations;
    for (Achievement a : list) {
        log::info("arcade: P{} earned '{}'", station + 1, achievementInfo(a).name);
        if (here) toastQueue_[static_cast<std::size_t>(station)].push_back({a, Tier::Bronze});
    }
    for (const TierUp& u : ups) {
        log::info("arcade: P{} raised '{}' to {}", station + 1, achievementInfo(u.achievement).name, tierName(u.tier));
        if (here) toastQueue_[static_cast<std::size_t>(station)].push_back({u.achievement, u.tier});
    }
    sound(audio::SoundId::Achievement);
    events_.push_back({ArcadeEventType::SaveProgress, audio::SoundId::Coin, station});
}

void ArcadeMachine::updateProgress() {
    if (!match_ || friendly()) return;
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Human && match_->participant(s))
            earned(s, progress_.update(stationProgress(s)));
}

void ArcadeMachine::tickToasts(double dt) {
    for (std::size_t i = 0; i < toasts_.size(); ++i) {
        auto& t = toasts_[i];
        if (t) {
            const double before = kToastSeconds - t->timeLeft;
            t->timeLeft -= dt;
            const double after = kToastSeconds - t->timeLeft;
            if (before < kToastFlipAt && after >= kToastFlipAt) sound(audio::SoundId::AchievementFlip);
            if (before < kToastLandAt && after >= kToastLandAt) sound(audio::SoundId::AchievementLand);
            if (t->timeLeft <= 0.0) t.reset();
        }
        if (!t && !toastQueue_[i].empty()) {
            t = Toast{toastQueue_[i].front().achievement, kToastSeconds, toastQueue_[i].front().tier};
            toastQueue_[i].erase(toastQueue_[i].begin());
        }
    }
}

bool ArcadeMachine::entering(int station) const {
    if (station < 0 || station >= gameplay::kMaxStations) return false;
    const auto& e = entries_[static_cast<std::size_t>(station)];
    return e && !e->done();
}

void ArcadeMachine::startEntry(int station) {
    const auto i = static_cast<std::size_t>(station);
    entryPending_[i] = false;
    if (entryChecked_[i] || !match_ || friendly() || lineup_.seats[i] != players::SeatKind::Human) return;
    const auto& p = match_->participant(station);
    if (!p) return;
    entryChecked_[i] = true;
    const int round = p->eliminated ? p->eliminatedRound : match_->round();
    const std::string fallback = std::format("P{}", station + 1);
    const std::uint32_t token = highScores_.reserve(scoreTable(), p->score, round, fallback, gameplay::modeRules(currentMode_).todayOnly);
    if (token == 0) return;
    entries_[i].emplace(station, token, static_cast<double>(settings_.arcade.initialsSeconds), fallback);
    events_.push_back({ArcadeEventType::SaveHighScores, audio::SoundId::Coin, station}); // the row is held under the fallback name
    log::info("arcade: station {} made the {} table with {} - shooting initials", station + 1, scoreTable(), p->score);
}

void ArcadeMachine::tickEntries(const ArcadeInput& input, double dt) {
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        auto& e = entries_[static_cast<std::size_t>(s)];
        if (!e || e->done()) continue;
        const int shotsBefore = e->shots();
        e->tick(input.stations[static_cast<std::size_t>(s)], dt);
        if (e->shots() != shotsBefore) haptic(HapticKind::Letter, s);
        if (e->shots() != shotsBefore && !e->done()) sound(audio::SoundId::LetterShot);
        if (e->done()) {
            // The token goes when the name is filled in: note now whether this row heads the table.
            const auto rank = highScores_.rankOf(scoreTable(), e->token(), gameplay::modeRules(currentMode_).todayOnly);
            entryTop_[static_cast<std::size_t>(s)] = rank && *rank == 0;
            highScores_.finish(e->token(), e->name());
            nameRecords(s, e->name());
            earned(s, progress_.addHighScore());
            maybeKeepReplay();
            events_.push_back({ArcadeEventType::SaveProgress, audio::SoundId::Coin, s});
            sound(audio::SoundId::InitialsDone);
            events_.push_back({ArcadeEventType::SaveHighScores, audio::SoundId::Coin, s});
            log::info("arcade: station {} saved '{}'{}", s + 1, e->name(), e->timedOut() ? " (time ran out)" : "");
        }
    }
}

void ArcadeMachine::handleCoins(const ArcadeInput& input) {
    bool any = false;
    for (int i = 0; i < input.coins; ++i) {
        credits_.insertCoin();
        ++bookkeeping_.coins;
        sound(audio::SoundId::Coin);
        any = true;
    }
    for (int i = 0; i < input.serviceCredits; ++i) {
        credits_.serviceCredit();
        ++bookkeeping_.serviceCredits;
        sound(audio::SoundId::Coin);
        any = true;
    }
    if (!any) return;
    events_.push_back({ArcadeEventType::SaveBookkeeping, audio::SoundId::Coin, -1});
    if (state_ == ArcadeState::Attract) enter(ArcadeState::InsertCoin);
    if (state_ == ArcadeState::InsertCoin) stateTime_ = 0.0;
}

void ArcadeMachine::tryJoin(int station) {
    const auto i = static_cast<std::size_t>(station);
    if (state_ == ArcadeState::Vote && (joined_[i] || votePhase_ != VotePhase::Voting)) return;
    if (!credits_.canJoin()) {
        needCoin_[i] = 1.5;
        events_.push_back({ArcadeEventType::JoinRefused, audio::SoundId::MenuMove, station});
        return;
    }
    if (state_ != ArcadeState::Vote) {
        // Rematch players who already paid keep their seat in the new game's vote.
        const auto paid = rematchOpen() ? rematchIn_ : std::array<bool, gameplay::kMaxStations>{};
        enterVote();
        for (int p = 0; p < gameplay::kMaxStations; ++p)
            if (paid[static_cast<std::size_t>(p)] && p != station) {
                joined_[static_cast<std::size_t>(p)] = true;
                vote_.join(p);
            }
    }
    credits_.payForJoin();
    joined_[i] = true;
    vote_.join(station);
    sound(audio::SoundId::Join);
    log::info("arcade: station {} joined", station + 1);
}

void ArcadeMachine::enterVote() {
    enter(ArcadeState::Vote);
    vote_ = VoteBox(voteModes(), static_cast<double>(settings_.arcade.voteSeconds));
    votePhase_ = VotePhase::Voting;
    votePhaseTime_ = 0.0;
    wheel_.clear();
    for (auto& h : voteLeft_) h.reset();
    for (auto& h : voteRight_) h.reset();
}

void ArcadeMachine::startIntro() {
    votePhase_ = VotePhase::Intro;
    votePhaseTime_ = 0.0;
    sound(audio::SoundId::ModeIntro);
    log::info("arcade: game mode {}", gameplay::modeKey(chosenMode_));
}

void ArcadeMachine::finishVote() {
    const std::vector<int> leaders = vote_.leaders();
    if (leaders.size() == 1) {
        chosenMode_ = vote_.modes()[static_cast<std::size_t>(leaders.front())];
        startIntro();
        return;
    }
    // A tie (or nobody voted): the tied modes go on the wheel as equal slices.
    wheel_ = leaders;
    wheelResult_ = static_cast<int>(rng_.range(0, static_cast<std::int64_t>(wheel_.size()) - 1));
    wheelSlice_ = wheelSliceAt(0.0, static_cast<int>(wheel_.size()));
    votePhase_ = VotePhase::Spin;
    votePhaseTime_ = 0.0;
    log::info("arcade: vote tied between {} modes - spinning the wheel", wheel_.size());
}

void ArcadeMachine::tickVote(const ArcadeInput& input, double dt) {
    switch (votePhase_) {
    case VotePhase::Voting:
        for (int s = 0; s < gameplay::kMaxStations && votePhase_ == VotePhase::Voting; ++s) {
            const auto i = static_cast<std::size_t>(s);
            const StationButtons& st = input.stations[i];
            if (!vote_.joined(s)) {
                if (st.startPressed) tryJoin(s);
                continue;
            }
            const int steps = voteRight_[i].update(st.rightPresses, st.rightHeld, dt) - voteLeft_[i].update(st.leftPresses, st.leftHeld, dt);
            if (steps != 0 && vote_.modes().size() > 1) {
                vote_.move(s, steps);
                sound(audio::SoundId::VoteTick);
                haptic(HapticKind::Select, s);
            }
            if (st.firePresses > 0 || st.startPressed) {
                if (vote_.modes().size() == 1) { // one mode on: pressing again simply starts
                    finishVote();
                    break;
                }
                vote_.cast(s);
                sound(audio::SoundId::VoteCast);
                haptic(HapticKind::Select, s);
            }
        }
        if (votePhase_ != VotePhase::Voting) break;
        vote_.tick(dt);
        if (vote_.expired()) finishVote();
        break;
    case VotePhase::Spin: {
        votePhaseTime_ += dt;
        const int n = static_cast<int>(wheel_.size());
        const int slice = wheelSliceAt(wheelAngle(votePhaseTime_, n, wheelResult_), n);
        if (slice != wheelSlice_) {
            wheelSlice_ = slice;
            sound(audio::SoundId::WheelTick);
        }
        if (votePhaseTime_ >= VoteBox::kSpinSeconds) {
            sound(audio::SoundId::WheelStop);
            chosenMode_ = vote_.modes()[static_cast<std::size_t>(wheel_[static_cast<std::size_t>(wheelResult_)])];
            startIntro();
        }
        break;
    }
    case VotePhase::Intro:
        votePhaseTime_ += dt;
        if (votePhaseTime_ >= VoteBox::kIntroSeconds) startMatch(chosenMode_);
        break;
    }
}

bool ArcadeMachine::nextAttractTable() {
    for (std::size_t k = 1; k <= gameplay::kModeIdCount; ++k) {
        const std::size_t m = (static_cast<std::size_t>(attractTable_) + k) % gameplay::kModeIdCount;
        const auto& t = highScores_.tables(kScoreTables[m]);
        if (!t.allTime.empty() || !t.today.empty()) {
            attractTable_ = static_cast<int>(m);
            return true;
        }
    }
    return false;
}

// The round end screen's sounds, on the core's timeline: a rising tick per digit, a chord when the
// number is in, the crown fanfare when it changes hands.
void ArcadeMachine::tallySounds(const gameplay::Match& m, bool demo) {
    if (m.phase() != gameplay::MatchPhase::Tally) {
        tallyTicks_ = 0;
        tallyDone_ = false;
        tallyCrown_ = false;
        return;
    }
    const auto& t = m.tallyTiming();
    const double e = m.phaseTime();
    if (t.perDigit > 0.0) {
        int landed = 0;
        for (int k = 0; k < t.digits; ++k)
            if (e >= t.digitLand(k)) ++landed;
        constexpr audio::SoundId kTicks[] = {audio::SoundId::TallyTick1, audio::SoundId::TallyTick2, audio::SoundId::TallyTick3,
                                             audio::SoundId::TallyTick4};
        for (; tallyTicks_ < landed; ++tallyTicks_) {
            sound(kTicks[std::min(tallyTicks_, 3)], demo);
            haptic(HapticKind::Digit, -1, demo);
        }
        if (!tallyDone_ && e >= t.breakdownStart()) {
            tallyDone_ = true;
            sound(audio::SoundId::TallyDone, demo);
        }
    }
    const int holder = m.crownHolder();
    if (!tallyCrown_ && e >= t.crownStart() && holder >= 0 && holder != m.crownBefore()) {
        tallyCrown_ = true;
        sound(audio::SoundId::Crown, demo);
        haptic(HapticKind::Crown, holder, demo);
    }
}

void ArcadeMachine::tickMatch(const ArcadeInput& input, bool demo) {
    if (!match_) return;
    std::array<int, gameplay::kMaxStations> fire{};
    if (match_->phase() == gameplay::MatchPhase::Playing && !match_->paused()) {
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            const auto i = static_cast<std::size_t>(s);
            if (!demo && lineup_.seats[i] == players::SeatKind::Human) fire[i] = input.stations[i].firePresses;
            if (bots_[i] && match_->stationInRound(s))
                fire[i] += bots_[i]->think(match_->rotor().state(), match_->field(s), match_->roundTime(), match_->roundTimeLeft(),
                                           match_->tickCount() + 1);
        }
    }
    // The attract loop shows a record game, and so does watching one.
    if ((demo || session_ == SoloSession::Watch) && replayPlayer_) fire = replayPlayer_->presses(match_->tickCount());
    const bool solo = session_ != SoloSession::None; // test play and practice keep nothing
    if (!demo && !solo && !match_->paused() && !match_->over()) recorder_.record(match_->tickCount(), fire);
    match_->tick(fire);
    if (!demo && !match_->paused()) tickGhost();
    if (!match_->paused() && !demo && !solo) matchSeconds_ += gameplay::geom::kTickSeconds;
    if (!demo && !solo) updateProgress();
    tallySounds(*match_, demo);
    countSounds(*match_, demo);
    for (const gameplay::MatchEvent& e : match_->takeEvents()) {
        if (!demo && session_ == SoloSession::Practice) practiceEvent(e);
        matchFeedback(*match_, e, demo, solo);
    }
}

void ArcadeMachine::countSounds(const gameplay::Match& m, bool demo) {
    // The ready pause's 3-2-1, counted out loud once per number (the "go" comes with RoundStarted).
    if (const int n = m.readyCount(); n != countSaid_) {
        constexpr audio::SoundId kCount[] = {audio::SoundId::Count1, audio::SoundId::Count2, audio::SoundId::Count3};
        if (n > 0) sound(kCount[n - 1], demo);
        countSaid_ = n;
    }
}

void ArcadeMachine::matchFeedback(const gameplay::Match& m, const gameplay::MatchEvent& e, bool demo, bool solo) {
    // Rank sounds only for the humans' own lanes (four CPUs climbing would never stop chirping).
    const auto human = [&](int s) { return s >= 0 && s < gameplay::kMaxStations && lineup_.seats[static_cast<std::size_t>(s)] == players::SeatKind::Human; };
    switch (e.type) {
    case gameplay::MatchEventType::RoundStarted:
        for (auto& b : bots_)
            if (b) b->beginRound(m.mutator() == gameplay::Mutator::Blind);
        sound(audio::SoundId::CountGo, demo);
        break;
    case gameplay::MatchEventType::NeedlePlaced:
        sound(needleSound(m.field(e.station), m.tickCount()), demo);
        haptic(HapticKind::Tick, e.station, demo);
        break;
    case gameplay::MatchEventType::NeedleLaunched: {
        if (!demo && !solo && human(e.station)) ++launches_[static_cast<std::size_t>(e.station)];
        if (!demo && session_ == SoloSession::Championship && e.station >= 0 && e.station < gameplay::kMaxStations)
            ++heatNeedles_[static_cast<std::size_t>(e.station)];
        // A fire needle whooshes, a ghost needle woos (the launch just happened, so it is the last in flight).
        const gameplay::Playfield& f = m.field(e.station);
        if (!f.flying().empty() && f.flying().back().fire) sound(audio::SoundId::FireWhoosh, demo);
        else if (!f.flying().empty() && f.flying().back().ghost) sound(audio::SoundId::GhostWoo, demo);
        break;
    }
    case gameplay::MatchEventType::CloseCall:
        sound(audio::SoundId::CloseCall, demo);
        haptic(HapticKind::CloseCall, e.station, demo);
        break;
    case gameplay::MatchEventType::RankUp:
        if (human(e.station) || demo) sound(audio::SoundId::RankUp, demo);
        break;
    case gameplay::MatchEventType::RankDown:
        if (human(e.station) || demo) sound(audio::SoundId::RankDown, demo);
        break;
    case gameplay::MatchEventType::SpindleStarted:
        sound(audio::SoundId::Spindle, demo);
        haptic(HapticKind::Crown, e.station, demo);
        if (!demo && !solo && human(e.station)) ++spindles_[static_cast<std::size_t>(e.station)];
        break;
    case gameplay::MatchEventType::SpindleEnded: sound(audio::SoundId::SpindleEnd, demo); break;
    case gameplay::MatchEventType::Bounced: sound(audio::SoundId::Shield, demo); break;
    case gameplay::MatchEventType::StationFailed:
        sound(audio::SoundId::Fail, demo);
        if (e.value == 0) sound(audio::SoundId::Shatter, demo); // a touch, not the round timer
        haptic(HapticKind::Fail, e.station, demo);
        break;
    case gameplay::MatchEventType::StationCleared:
        sound(audio::SoundId::Clear, demo);
        haptic(HapticKind::Clear, e.station, demo);
        break;
    case gameplay::MatchEventType::SuddenDeath: sound(audio::SoundId::Drumroll, demo); break;
    case gameplay::MatchEventType::BossRound: sound(audio::SoundId::BossRound, demo); break;
    case gameplay::MatchEventType::Winner: sound(audio::SoundId::WinnerSting, demo); break;
    case gameplay::MatchEventType::NoWinner: sound(audio::SoundId::Fail, demo); break;
    case gameplay::MatchEventType::PowerupClaimed:
        if (!demo && !solo && human(e.station) && e.value >= 0 && static_cast<std::size_t>(e.value) < kRingKindCount)
            ++ringsTaken_[static_cast<std::size_t>(e.station)][static_cast<std::size_t>(e.value)];
        sound(ringSound(static_cast<gameplay::PowerupKind>(e.value)), demo);
        break;
    case gameplay::MatchEventType::PresentOpened:
        sound(audio::SoundId::RingPresent, demo);
        haptic(HapticKind::Tick, e.station, demo);
        // Presents count toward 'unwrapped' for humans in a game or an advent door, while the event runs.
        if (!demo && christmasActive_ && human(e.station) && !friendly() && (session_ == SoloSession::None || session_ == SoloSession::Advent)) {
            earned(e.station, progress_.addPresents(1));
            events_.push_back({ArcadeEventType::SaveProgress, audio::SoundId::Coin, e.station});
        }
        break;
    case gameplay::MatchEventType::ShieldBroke: sound(audio::SoundId::Shield, demo); break;
    case gameplay::MatchEventType::Ignited:
        sound(audio::SoundId::Ignite, demo);
        haptic(HapticKind::Fire, e.station, demo);
        break;
    case gameplay::MatchEventType::Burned: sound(audio::SoundId::Burn, demo); break;
    case gameplay::MatchEventType::Eliminated:
        // A knocked-out player may have a high score: they shoot their initials once this round's
        // end screen is over, in their own column, while the others play on.
        if (!demo && !solo && !linked_ && e.station >= 0 && lineup_.seats[static_cast<std::size_t>(e.station)] == players::SeatKind::Human)
            entryPending_[static_cast<std::size_t>(e.station)] = true;
        break;
    default: break;
    }
}

void ArcadeMachine::tick(const ArcadeInput& input) {
    if (serviceOpen_) return;
    constexpr double dt = gameplay::geom::kTickSeconds;
    stateTime_ += dt;
    pageTime_ += dt;
    {
        bool touched = input.coins > 0 || input.serviceCredits > 0;
        for (const StationButtons& b : input.stations)
            touched = touched || b.firePresses > 0 || b.startPressed || b.leftPresses > 0 || b.rightPresses > 0 || b.leftHeld || b.rightHeld;
        attractIdle_ = touched ? 0.0 : attractIdle_ + dt;
    }
    for (double& t : needCoin_) t = std::max(0.0, t - dt);
    tickToasts(dt);
    handleCoins(input);

    switch (state_) {
    case ArcadeState::Attract: {
        // [Cabinet]: each page stays its time; the demo and the record game end sooner with their match.
        double pageSeconds = attractSeconds(settings_.cabinet, attractPage_);
        if (attractPage_ == AttractPage::Stats) pageSeconds += kAttractBoardPages * kAttractBoardPageSeconds; // the board follows
        bool done = pageTime_ >= pageSeconds;
        if (attractPage_ == AttractPage::Demo || attractPage_ == AttractPage::Replay) {
            tickMatch(input, true);
            if (match_ && match_->over()) demoOverTime_ += dt;
            done = done || demoOverTime_ >= kDemoEndHold || (attractPage_ == AttractPage::Replay && !match_);
        }
        if (done) nextAttractPageNow();
        for (int s = 0; s < gameplay::kMaxStations && state_ == ArcadeState::Attract; ++s)
            if (input.stations[static_cast<std::size_t>(s)].startPressed) tryJoin(s);
        // A start that opened the vote screen may be followed by others in the same tick.
        if (state_ == ArcadeState::Vote)
            for (int s = 0; s < gameplay::kMaxStations; ++s)
                if (input.stations[static_cast<std::size_t>(s)].startPressed && !joined_[static_cast<std::size_t>(s)]) tryJoin(s);
        break;
    }
    case ArcadeState::OnlineMenu:
    case ArcadeState::OnlineLobby: break; // arcade/OnlinePlay has the controls
    case ArcadeState::InsertCoin:
    case ArcadeState::GameOver: {
        if (linked_) break; // an online match's results wait for the room (rematch or leave)
        if (state_ == ArcadeState::GameOver && rematchLineup_) {
            tickRematch(input); // takes presses while open, and starts the rematch when it closes
            if (state_ != ArcadeState::GameOver) break;
        }
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            if (!input.stations[static_cast<std::size_t>(s)].startPressed) continue;
            if (state_ == ArcadeState::Vote && joined_[static_cast<std::size_t>(s)]) continue;
            if (state_ == ArcadeState::GameOver && rematchWanted(s) && rematchOpen()) continue; // the rematch took it
            tryJoin(s);
        }
        if (state_ == ArcadeState::InsertCoin && stateTime_ >= static_cast<double>(settings_.cabinet.idleSeconds)) enter(ArcadeState::Attract);
        if (state_ == ArcadeState::GameOver && stateTime_ >= gameOverHold(settings_, rematchLineup_.has_value())) {
            const bool canPlay = credits_.freePlay() || credits_.credits() > 0;
            enter(canPlay ? ArcadeState::InsertCoin : ArcadeState::Attract);
        }
        break;
    }
    case ArcadeState::Vote: tickVote(input, dt); break;
    case ArcadeState::Playing: {
        if (linked_) break;    // the online session runs the match (arcade/OnlinePlay)
        if (suspended_) break; // the pause menu has the controls
        if (resumeLeft_ > 0.0) {
            tickResume(dt);
            break;
        }
        for (int s = 0; s < gameplay::kMaxStations && !suspended_; ++s) {
            const auto i = static_cast<std::size_t>(s);
            if (!input.stations[i].startPressed) continue;
            // Pressing start at a station whose controller vanished hands it to that station's keys;
            // start at a station still playing pauses (where pausing is allowed).
            if (stationWaitingForReconnect(s))
                stationReconnected(s);
            else if (session_ == SoloSession::Watch) // any start opens the pause menu: the way out of watching
                requestPause();
            else if (lineup_.seats[i] == players::SeatKind::Human && !entering(s) && match_ && match_->participant(s) &&
                     !match_->participant(s)->eliminated)
                requestPause();
        }
        if (suspended_) break;
        tickEntries(input, dt);
        if (practicing() && practice_.slowMotion) {
            // Slow motion: the match moves on every kPracticeSlowEvery-th tick, with the presses saved up.
            for (std::size_t i = 0; i < slowFire_.size(); ++i) slowFire_[i] += input.stations[i].firePresses;
            if (++slowPhase_ < kPracticeSlowEvery) break;
            slowPhase_ = 0;
            ArcadeInput slowed = input;
            for (std::size_t i = 0; i < slowFire_.size(); ++i) {
                slowed.stations[i].firePresses = slowFire_[i];
                slowFire_[i] = 0;
            }
            tickMatch(slowed, false);
        } else {
            tickMatch(input, false);
        }
        if (state_ != ArcadeState::Playing) break;
        if (match_ && match_->phase() != gameplay::MatchPhase::Tally)
            for (int s = 0; s < gameplay::kMaxStations; ++s)
                if (entryPending_[static_cast<std::size_t>(s)]) startEntry(s);
        if (match_ && match_->over()) endMatch();
        break;
    }
    case ArcadeState::Initials: {
        tickEntries(input, dt);
        const bool anyEntering = std::any_of(entries_.begin(), entries_.end(), [](const auto& e) { return e && !e->done(); });
        if (!anyEntering) entriesDoneTime_ += dt;
        if (entriesDoneTime_ >= kInitialsHold) {
            state_ = ArcadeState::GameOver;
            stateTime_ = 0.0;
        }
        break;
    }
    }
}

} // namespace spindle::arcade
