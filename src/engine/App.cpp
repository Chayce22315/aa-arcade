#include "engine/App.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <string>

#include <SDL3/SDL_time.h>

#include "arcade/CabinetEffects.hpp"
#include "arcade/Boards.hpp"
#include "assets/ControllerDbPin.hpp"
#include "assets/EmbeddedAssets.hpp"
#include "arcade/PackLibrary.hpp"
#include "config/AtomicFile.hpp"
#include "engine/Branding.hpp"
#include "engine/Log.hpp"
#include "engine/Platform.hpp"
#include "engine/SelfTest.hpp"
#include "engine/Share.hpp"
#include "engine/AppIcon.hpp"
#include "input/TouchZones.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelPack.hpp"
#include "menus/Screens.hpp"

namespace spindle {

namespace {
constexpr std::uint64_t kTickNs = std::uint64_t{1'000'000'000} / static_cast<std::uint64_t>(gameplay::geom::kTickRate);
constexpr int kMaxCatchUpTicks = 60; // 250 ms; beyond that the simulation drops time instead of spiralling

// A press that is also a menu key (a pad's d-pad and face buttons, player 3's arrow keys) has already
// moved the menu this tick: the station's copy of it is not a second press.
bool menuKeysPressed(const input::TickInput& in) {
    for (input::Action a : {input::Action::MenuUp, input::Action::MenuDown, input::Action::MenuLeft, input::Action::MenuRight, input::Action::MenuSelect,
                            input::Action::MenuBack})
        if (in.systemPressed[static_cast<std::size_t>(a)]) return true;
    return false;
}
} // namespace

std::string localIsoDate() {
    SDL_Time now = 0;
    SDL_DateTime dt{};
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &dt, true)) return {};
    return std::format("{:04}-{:02}-{:02}", dt.year, dt.month, dt.day);
}

App::App(AppOptions options) : options_(std::move(options)) {}

App::~App() {
    // Stop the audio callback before the clips it reads are destroyed.
    audio_.close();
    log::close();
}

int App::run() {
    if (!boot()) return 1;
    if (options_.selftest) {
        selftest_ = std::make_unique<SelfTest>(*this, options_.selftestOut.value_or(paths_.writable / "selftest"));
        input_.setUseTimestamps(false);
        platform::setShareSheet(false);
        if constexpr (platform::kMobile) platform::setAppIconSwitching(false);
    }
    running_ = true;
    simTimeNs_ = SDL_GetTicksNS();
    lastFrameNs_ = simTimeNs_;
    loop();
    saveBookkeeping();
    log::info("{} shutting down (exit code {})", kTitle, exitCode_);
    return exitCode_;
}

void App::requestQuit(int code) {
    exitCode_ = code;
    running_ = false;
}

void App::updateLayout() {
    const auto [w, h] = display_.pixelSize();
    // Keep the stations clear of notches and rounded corners (the safe area is in window points).
    render::Rect safe{};
    SDL_Rect area{};
    int ww = 0, wh = 0;
    if (display_.window() && SDL_GetWindowSafeArea(display_.window(), &area) && SDL_GetWindowSize(display_.window(), &ww, &wh) && ww > 0 && wh > 0) {
        const float sx = static_cast<float>(w) / static_cast<float>(ww), sy = static_cast<float>(h) / static_cast<float>(wh);
        if (area.w < ww || area.h < wh)
            safe = {static_cast<float>(area.x) * sx, static_cast<float>(area.y) * sy, static_cast<float>(area.w) * sx, static_cast<float>(area.h) * sy};
    }
    layout_ = render::computeLayout(w, h, safe);
}

config::Settings App::defaultSettings() const { return platform::kMobile ? config::Settings::mobileDefaults() : config::Settings::defaults(); }

bool App::touchUi() const { return platform::kMobile; }

input::TouchContext App::touchContext() const {
    input::TouchContext c;
    if (!arcade_ || (service_ && service_->isOpen()) || pause_.isOpen() || practiceMenu_.isOpen() || adventMenu_.isOpen() || extrasOpen() ||
        (online_ && online_->takesMenuInput())) {
        c.screen = input::TouchScreen::Ignore;
        return c;
    }
    for (std::size_t i = 0; i < 4; ++i) c.columnEdges[i] = layout_.columns[i].x / layout_.width;
    c.columnEdges[4] = (layout_.columns[3].x + layout_.columns[3].w) / layout_.width;
    if (arcade_->state() == arcade::ArcadeState::Playing || arcade_->state() == arcade::ArcadeState::Initials) {
        c.screen = input::TouchScreen::Playing;
        const gameplay::Match* m = arcade_->match();
        for (std::size_t i = 0; i < 4; ++i) {
            const int s = static_cast<int>(i);
            c.entering[i] = arcade_->entering(s);
            const bool human = arcade_->lineup().seats[i] == players::SeatKind::Human;
            const bool stillIn = m && m->participant(s) && !m->participant(s)->eliminated && !m->over();
            c.humans[i] = human && stillIn && arcade_->state() == arcade::ArcadeState::Playing;
        }
        c.pause = touchUi() && arcade_->pauseAllowed() && !arcade_->suspended() && !arcade_->resuming() &&
                  std::count(c.humans.begin(), c.humans.end(), true) == 1;
        // An online match: the corner opens the live menu, and the emote button sits beside it (a
        // watcher has no emotes).
        const bool online = arcade_->linked() && arcade_->state() == arcade::ArcadeState::Playing;
        if (online && touchUi()) {
            c.pause = true;
            c.emote = !online_->watching();
            c.emoteOpen = c.emote && online_->phoneEmotesOpen();
        }
        // Watching a match here: nobody plays, taps pick the lane in focus, the corner opens the pause menu.
        if (arcade_->watching()) {
            c.humans.fill(false);
            c.pause = touchUi() && arcade_->pauseAllowed() && !arcade_->suspended() && !arcade_->resuming();
        }
        c.netInfo = touchUi() && netInfoAvailable();
    } else {
        c.screen = input::TouchScreen::Lobby;
        c.gear = touchUi() && (arcade_->state() == arcade::ArcadeState::Attract || arcade_->state() == arcade::ArcadeState::InsertCoin);
        // On the vote screen a joined column picks and votes (with one mode on, a tap simply starts).
        if (arcade_->state() == arcade::ArcadeState::Vote && arcade_->votePhase() == arcade::VotePhase::Voting && arcade_->vote().modes().size() > 1)
            for (std::size_t i = 0; i < 4; ++i) c.voting[i] = arcade_->vote().joined(static_cast<int>(i));
    }
    return c;
}

void App::handleLifecycle(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        log::info("app: going to the background");
        if (arcade_) arcade_->suspend();
        saveBookkeeping();
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        // The loop did not run while away: start the clock again from now instead of catching up.
        simTimeNs_ = SDL_GetTicksNS();
        log::info("app: back in the foreground");
        break;
    case SDL_EVENT_TERMINATING:
        log::info("app: the system is terminating the app");
        saveBookkeeping();
        break;
    case SDL_EVENT_LOW_MEMORY: log::warn("app: the system is low on memory"); break;
    default: break;
    }
}

void App::updateScreenSaver() {
    if (!platform::kMobile || !arcade_) return;
    // A phone may sleep while the cabinet idles in attract, never while people are playing.
    const auto st = arcade_->state();
    const int allow = (st == arcade::ArcadeState::Attract || st == arcade::ArcadeState::InsertCoin) ? 1 : 0;
    if (allow == screenSaverAllowed_) return;
    screenSaverAllowed_ = allow;
    if (allow)
        SDL_EnableScreenSaver();
    else
        SDL_DisableScreenSaver();
}

void App::pumpEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        // [Cabinet] dim_minutes: any key, button or touch wakes a dimmed attract loop at once.
        if (arcade_ && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_FINGER_DOWN ||
                        e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN))
            arcade_->noteActivity();
        switch (e.type) {
        case SDL_EVENT_QUIT:
            log::info("app: quit requested by the system");
            if (settings_.arcade.exitHoldSeconds == 0 && !options_.selftest && !platform::kMobile)
                log::info("app: quit request ignored (cabinet locked: exit_hold_seconds = 0)");
            else
                requestQuit(0);
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            updateLayout();
            break;
        case SDL_EVENT_RENDER_DEVICE_RESET: {
            // Shapes are rebuilt every frame; the one texture (and the layers) have to be made again.
            if (renderer_) renderer_->releaseLayers();
            std::string err;
            if (textures_.load(display_.renderer(), &err))
                log::warn("render: device reset; textures reloaded");
            else
                log::warn("render: device reset; {}", err);
            updateLayout();
            break;
        }
        case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED: updateLayout(); break;
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_FOREGROUND:
        case SDL_EVENT_TERMINATING:
        case SDL_EVENT_LOW_MEMORY: handleLifecycle(e); break;
        case SDL_EVENT_KEY_DOWN:
            // Android's back button: leaves a service page, or the app when nobody is playing.
            if (e.key.scancode == SDL_SCANCODE_AC_BACK && !e.key.repeat) {
                if (service_ && service_->isOpen()) {
                    service_->back();
                } else if (turfOpen_) {
                    closeTurf();
                } else if (endCredits_.isOpen()) {
                    endCredits_.back();
                } else if (practiceMenu_.isOpen()) {
                    practiceMenu_.back();
                } else if (adventMenu_.isOpen()) {
                    adventMenu_.back();
                } else if (presetsMenu_.isOpen()) {
                    presetsMenu_.back();
                } else if (championshipMenu_.isOpen()) {
                    championshipMenu_.back();
                } else if (packBrowser_.isOpen()) {
                    packBrowser_.back();
                } else if (backupMenu_.isOpen()) {
                    backupMenu_.back();
                } else if (pagesMenu_.isOpen()) {
                    pagesMenu_.back();
                } else if (watchMenu_.isOpen()) {
                    watchMenu_.back();
                } else if (extrasMenu_.isOpen()) {
                    extrasMenu_.back();
                } else if (pause_.isOpen()) {
                    pause_.back();
                } else if (online_ && online_->takesMenuInput()) {
                    online_->back();
                } else if (arcade_ && arcade_->linked() && arcade_->state() == arcade::ArcadeState::Playing) {
                    openPauseMenu(true); // online: the live menu, the match runs on
                } else if (arcade_ && arcade_->state() == arcade::ArcadeState::Playing && arcade_->pauseAllowed()) {
                    arcade_->requestPause(); // the menu opens on the next tick
                } else if (editor_ && editor_->isOpen()) {
                    if (editor_->testPlaying()) arcade_->abortTestPlay();
                    else editor_->pressBack();
                } else if (arcade_ && arcade_->state() != arcade::ArcadeState::Playing) {
                    log::info("app: back button, leaving");
                    requestQuit(0);
                }
                break;
            }
            // Online: typing a room code or a name (letters and digits; ctrl+V pastes). The keys go to the
            // page, not to the stations bound to them.
            if (online_ && service_ && !service_->isOpen() && !pause_.isOpen() && !adventMenu_.isOpen() &&
                (online_->page() == arcade::OnlinePage::Code || online_->page() == arcade::OnlinePage::Name)) {
                const SDL_Keycode k = e.key.key;
                if (k == SDLK_V && (e.key.mod & SDL_KMOD_CTRL) != 0) {
                    if (char* text = SDL_GetClipboardText()) {
                        online_->paste(text);
                        SDL_free(text);
                    }
                    break;
                }
                if ((k >= SDLK_A && k <= SDLK_Z) || (k >= SDLK_0 && k <= SDLK_9)) {
                    online_->typeChar(static_cast<char>(k));
                    break;
                }
            }
            // Desktop: E on the attract screen opens the level editor while free play is on.
            if (e.key.scancode == SDL_SCANCODE_E && !e.key.repeat && arcade_ && editor_ && !editor_->isOpen() && service_ && !service_->isOpen() &&
                !extrasOpen() && arcade_->state() == arcade::ArcadeState::Attract && settings_.arcade.freePlay) {
                openLevelEditor();
                break;
            }
            // Desktop: Shift+P on the attract screen opens practice while free play is on (a fixed chord:
            // keybinds are single keys, and the pause key stays bindable on its own).
            if (e.key.scancode == SDL_SCANCODE_P && (e.key.mod & SDL_KMOD_SHIFT) != 0 && !e.key.repeat && arcade_ && editor_ && !editor_->isOpen() &&
                service_ && !service_->isOpen() && !practiceMenu_.isOpen() && !extrasOpen() && arcade_->state() == arcade::ArcadeState::Attract &&
                settings_.arcade.freePlay) {
                openPractice();
                break;
            }
            // Desktop: C on the attract screen opens the advent calendar during the Christmas event (free play).
            if (e.key.scancode == SDL_SCANCODE_C && (e.key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_CTRL | SDL_KMOD_ALT)) == 0 && !e.key.repeat && arcade_ &&
                editor_ && !editor_->isOpen() && service_ && !service_->isOpen() && !practiceMenu_.isOpen() && !adventMenu_.isOpen() &&
                !extrasOpen() && adventAvailable()) {
                openAdvent();
                break;
            }
            input_.handleEvent(e);
            break;
        case SDL_EVENT_RENDER_TARGETS_RESET:
            log::warn("render: targets reset; geometry is rebuilt every frame so nothing to reload");
            updateLayout();
            break;
        default: input_.handleEvent(e); break;
        }
    }
}

void App::loop() {
    while (running_) {
        pumpEvents();
        if (selftest_) {
            // Virtual clock: a fixed number of ticks per frame, as fast as the machine allows.
            for (int i = 0; i < SelfTest::kTicksPerFrame && running_; ++i) {
                selftest_->beforeTick();
                pumpEvents();
                tick(0);
            }
            render();
            continue;
        }
        const std::uint64_t now = SDL_GetTicksNS();
        int n = 0;
        while (simTimeNs_ + kTickNs <= now && n < kMaxCatchUpTicks && running_) {
            simTimeNs_ += kTickNs;
            tick(simTimeNs_);
            ++n;
        }
        if (n == kMaxCatchUpTicks && simTimeNs_ + kTickNs <= now) {
            log::warn("app: simulation fell {} ms behind; skipping ahead", (now - simTimeNs_) / 1'000'000);
            simTimeNs_ = now;
        }
        render();
        if (!display_.vsyncActive() && settings_.display.maxFps > 0) {
            const auto fps = static_cast<std::uint64_t>(std::max(30, settings_.display.maxFps));
            const std::uint64_t frameNs = std::uint64_t{1'000'000'000} / fps;
            const std::uint64_t spent = SDL_GetTicksNS() - now;
            if (spent < frameNs) SDL_DelayPrecise(frameNs - spent);
        }
    }
}

void App::tick(std::uint64_t tickEndNs) {
    constexpr double dt = gameplay::geom::kTickSeconds;
    ++ticks_;
    clockSeconds_ += dt;
    input::TickInput in = input_.drain(tickEndNs);
    if (ticks_ % static_cast<std::uint64_t>(gameplay::geom::kTickRate) == 1) {
        arcade_->setToday(localIsoDate()); // today's tables roll over at midnight
        updateEvents();                    // and the Christmas event starts and ends with the date
    }
    // The icon follows what the cabinet draws (saved settings and events), never a menu's preview.
    if (const auto icon = appIconSync_.update(render::appIconFor(arcade_->theme(), arcade_->settings().appearance.themeIcon), clockSeconds_)) {
        log::info("app icon: {}", icon->empty() ? std::string("the installed icon") : *icon);
        platform::setAppIcon(display_.window(), *icon);
    }
    for (int s : in.stationsLost) arcade_->stationDisconnected(s);
    for (int s : in.stationsRestored) arcade_->stationReconnected(s);

    int onlinePresses = 0; // this device's fire presses for an online match (none while a menu has the buttons)
    if (service_->isOpen()) {
        service_->update(in, dt);
    } else {
        if (in.systemPressed[static_cast<std::size_t>(input::Action::Service)]) {
            service_->open(in.serviceByTouch);
            audio_.play(audio::SoundId::MenuSelect);
        } else if (editor_->isOpen() && !editor_->testPlaying()) {
            editor_->update(in, dt);
        } else if (turfOpen_) {
            updateTurf(in);
        } else if (endCredits_.isOpen()) {
            updateEndCredits(in, dt);
        } else if (practiceMenu_.isOpen()) {
            updatePracticeMenu(in, dt);
        } else if (adventMenu_.isOpen()) {
            updateAdventMenu(in, dt);
        } else if (presetsMenu_.isOpen()) {
            updatePresetsMenu(in, dt);
        } else if (championshipMenu_.isOpen()) {
            updateChampionshipMenu(in, dt);
        } else if (packBrowser_.isOpen()) {
            updatePackBrowser(in, dt);
        } else if (backupMenu_.isOpen()) {
            updateBackupMenu(in, dt);
        } else if (pagesMenu_.isOpen()) {
            updatePagesMenu(in, dt);
        } else if (watchMenu_.isOpen()) {
            updateWatchMenu(in, dt);
        } else if (extrasMenu_.isOpen()) {
            updateExtrasMenu(in, dt);
        } else if (pause_.isOpen()) {
            updatePauseMenu(in, dt);
        } else if (in.systemPressed[static_cast<std::size_t>(input::Action::Options)]) {
            service_->openPlayerOptions();
            audio_.play(audio::SoundId::MenuSelect);
        } else if (online_->takesMenuInput()) {
            updateOnline(in);
        } else {
            const bool online = arcade_->linked() && arcade_->state() == arcade::ArcadeState::Playing;
            const bool onlineKey = in.systemPressed[static_cast<std::size_t>(input::Action::Online)];
            if (in.systemPressed[static_cast<std::size_t>(input::Action::Pause)]) {
                if (online)
                    openPauseMenu(true);
                else
                    arcade_->requestPause();
            }
            if (online) {
                updateNetInfo(in);
                // Between rounds the stations' left / right pick an emote and the online key says it;
                // phones have the emote button (taps beside the corner never fire).
                if (online_->emotesBetweenRounds()) {
                    for (const auto& st : in.stationPressed) {
                        if (st[static_cast<std::size_t>(input::Action::Left)]) online_->moveEmote(-1);
                        if (st[static_cast<std::size_t>(input::Action::Right)]) online_->moveEmote(1);
                    }
                    if (onlineKey) online_->sendChosenEmote();
                }
                if (touchUi() && !online_->watching())
                    for (const auto& [tx, ty] : in.taps) {
                        if (input::inEmoteButton(tx, ty))
                            online_->togglePhoneEmotes();
                        else if (const auto i = online_->phoneEmotesOpen() ? input::emoteChoiceAt(tx, ty) : std::nullopt)
                            online_->sendEmote(arcade::kEmoteOrder[static_cast<std::size_t>(*i)]);
                    }
                for (const auto& st : in.arcade.stations) onlinePresses += st.firePresses;
            } else if (onlineKey && !editor_->isOpen() &&
                       (arcade_->state() == arcade::ArcadeState::Attract || arcade_->state() == arcade::ArcadeState::InsertCoin)) {
                openOnline();
            } else if (in.systemPressed[static_cast<std::size_t>(input::Action::Extras)] && !editor_->isOpen()) {
                openExtras();
            } else if (in.systemPressed[static_cast<std::size_t>(input::Action::Credits)] && !editor_->isOpen() &&
                       (arcade_->state() == arcade::ArcadeState::Attract || arcade_->state() == arcade::ArcadeState::InsertCoin)) {
                openCredits(false);
            }
            if (spectating()) updateSpectator(in);
            // Test play from the editor: back or exit stops it; its result returns to the editor.
            if (editor_->testPlaying() && (in.systemPressed[static_cast<std::size_t>(input::Action::MenuBack)] ||
                                           in.systemPressed[static_cast<std::size_t>(input::Action::Exit)]))
                arcade_->abortTestPlay();
            arcade_->tick(in.arcade);
        }
        if (editor_->testPlaying())
            if (auto r = arcade_->takeTestPlayResult()) editor_->testPlayDone(*r);
        // A paused match (the pause key, a station's start, the app going to the background) shows the menu.
        if (!pause_.isOpen() && arcade_->suspended()) openPauseMenu();
        if (pause_.isOpen() && !pause_.context().live && !arcade_->suspended()) closePauseMenu();
        // The live menu over an online match closes when the match does (or the room went away).
        if (pause_.isOpen() && pause_.context().live && !(arcade_->linked() && arcade_->state() == arcade::ArcadeState::Playing)) closePauseMenu();
        // Practice that ended (a run is over, or the player left it) comes back to its setup screen.
        if (arcade_->takePracticeEnded()) {
            if (lastPractice_.style == arcade::PracticeStyle::Drill) lastPractice_.round = arcade_->practice().round;
            lastPractice_.aimGuide = arcade_->practice().aimGuide;
            lastPractice_.slowMotion = arcade_->practice().slowMotion;
            practiceMenu_.open(lastPractice_, practicePacks(), arcade_->practiceSessionStats());
        }
        // A door of the advent calendar is over (or was left): the calendar comes back on that door.
        if (auto r = arcade_->takeAdventEnded()) adventMenu_.open(arcade_->adventDoorsOpen(), r->door);
        // A championship heat is over (or was left): the championship comes back on the next heat.
        if (auto h = arcade_->takeHeatEnded()) {
            std::string message;
            if (!h->recorded)
                message = std::format("{} was left - it is played again", h->heat);
            else if (h->winner >= 0 && static_cast<std::size_t>(h->winner) < arcade_->championship().entrants().size())
                message = std::format("{}: {} goes through", h->heat, arcade_->championship().entrants()[static_cast<std::size_t>(h->winner)].name);
            openChampionship(std::move(message));
        }
        // A watched match is over (or was left): back to the watch page.
        if (arcade_->takeWatchEnded()) openWatch();
        // The last spin's first clear: the credits roll once the machine is back on attract and nothing
        // else is up (after the results and the initials).
        if (creditsDue_ && arcade_->state() == arcade::ArcadeState::Attract && !endCredits_.isOpen() && !extrasOpen() && !pause_.isOpen() &&
            !practiceMenu_.isOpen() && !adventMenu_.isOpen() && !editor_->isOpen() && !online_->takesMenuInput())
            openCredits(false);
    }
    // The network and an online match run every tick, whatever menu is open.
    const std::uint64_t wallUs = (tickEndNs != 0 ? tickEndNs : SDL_GetTicksNS()) / 1000;
    online_->tick(wallUs, onlinePresses);
    // The monitor keeps time by the simulation's ticks: a sample every quarter second of play.
    sampleMonitor(static_cast<std::uint64_t>(static_cast<double>(ticks_) * 1e6 / gameplay::geom::kTickRate));
    // The spectator view follows the match it shows (and forgets it when there is none).
    if (spectating())
        spectator_.observe(*arcade_->match());
    else if (spectator_.focus() >= 0)
        spectator_.reset();
    handleOnlineEvents();
    handleArcadeEvents();
    if (progressDirty_) saveProgress();
    updateGameServices();
    {
        // The service menu's jukebox plays over whatever the cabinet would.
        const auto jukebox = service_ && service_->isOpen() ? service_->jukeboxCue() : std::nullopt;
        // The end credits play the farewell song.
        const auto cue = jukebox                 ? *jukebox
                         : endCredits_.isOpen() ? arcade::ArcadeMachine::MusicCue{audio::MusicScene::Credits, 0.0f}
                                                : arcade_->musicCue();
        audio_.setMusic(cue.scene, cue.intensity, cue.flavor, cue.late);
    }
    haptics_.update(SDL_GetTicksNS());
    updateScreenSaver();

    exitHeld_ = input_.systemHeld(input::Action::Exit) ? exitHeld_ + dt : 0.0;
    if (settings_.arcade.exitHoldSeconds > 0 && exitHeld_ >= settings_.arcade.exitHoldSeconds) {
        log::info("app: exit key held for {} s", settings_.arcade.exitHoldSeconds);
        requestQuit(0);
    }
    if (selftest_) selftest_->afterTick();
}

bool App::stationUsesPhone(int station) const { return touchUi() && !input_.devices().stationHasController(station); }

void App::handleArcadeEvents() {
    // Several touch players share one phone: it buzzes once per kind of moment per tick.
    std::array<bool, 16> phoneBuzzed{};
    const std::uint64_t now = SDL_GetTicksNS();
    for (const arcade::ArcadeEvent& e : arcade_->takeEvents()) {
        switch (e.type) {
        case arcade::ArcadeEventType::Haptic: {
            const auto k = static_cast<std::size_t>(e.haptic);
            bool phone = e.station >= 0 && stationUsesPhone(e.station) && k < phoneBuzzed.size() && !phoneBuzzed[k];
            if (phone) phoneBuzzed[k] = true;
            haptics_.play(e.haptic, e.station, phone, now);
            break;
        }
        case arcade::ArcadeEventType::Sound: audio_.play(e.sound); break;
        case arcade::ArcadeEventType::SaveBookkeeping: saveBookkeeping(); break;
        case arcade::ArcadeEventType::SaveHighScores: saveHighScores(); break;
        case arcade::ArcadeEventType::SaveRecords: saveRecords(); break;
        case arcade::ArcadeEventType::SaveChampionship: saveChampionship(); break;
        case arcade::ArcadeEventType::SaveProgress: progressDirty_ = true; break; // once per tick, however many
        case arcade::ArcadeEventType::SaveReplay: saveReplay(e.mode); break;
        case arcade::ArcadeEventType::SaveAppearance: { // a theme chosen outside the service menu: only that changes
            settings_.appearance = arcade_->settings().appearance;
            config::storeSettings(settings_, settingsDoc_);
            std::string err;
            if (!config::writeFileAtomic(paths_.settings(), settingsDoc_.serialize(), &err)) log::error("settings: save failed: {}", err);
            break;
        }
        case arcade::ArcadeEventType::JoinRefused: audio_.play(audio::SoundId::MenuMove); break;
        case arcade::ArcadeEventType::RollCredits: creditsDue_ = e.station; break;
        case arcade::ArcadeEventType::MatchEnded:
            if (const auto& result = arcade_->lastResult())
                if (auto submission = platform::scoreSubmission(*result)) gameServices_->submitScore(submission->leaderboard, submission->score);
            break;
        default: break;
        }
    }
}

void App::updateGameServices() {
    // Signs in once, on attract with no menu open: the service's sign-in screen never covers a match.
    // Never in the self-test, whose screenshots must not get a system prompt over them.
    if (!gameSignInStarted_ && !options_.selftest && arcade_->state() == arcade::ArcadeState::Attract && !service_->isOpen() &&
        !editor_->isOpen() && !practiceMenu_.isOpen() && !adventMenu_.isOpen() && !extrasOpen()) {
        gameSignInStarted_ = true;
        gameServices_->authenticate(SDL_GetPointerProperty(SDL_GetWindowProperties(display_.window()), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr));
    }
    if (!gameServices_->available()) return;
    if (const std::uint64_t signIns = gameServices_->signIns(); signIns != gameSignIns_) {
        gameSignIns_ = signIns; // a new sign-in: the service hears about everything earned so far
        achievementSync_.reset();
    }
    for (arcade::Achievement a : achievementSync_.take(arcade_->progress())) gameServices_->reportAchievement(platform::achievementId(a));
}

void App::drawFrame(double subTick) {
    // The menus preview a theme before it is saved: the service menu's pickers, the pause menu's row.
    const render::ThemeId theme = service_->isOpen() ? service_->previewTheme()
                                  : pause_.isOpen()  ? arcade_->drawnTheme(pause_.settings().appearance)
                                                     : arcade_->theme();
    renderer_->setTheme(&render::theme(theme));
    renderer_->begin(render::colors::kBlack);
    // Christmas: snow over the attract loop and behind the lanes, whatever the theme (none in the menus).
    const bool snow = arcade_->christmasActive() && !service_->isOpen() && !(editor_->isOpen() && !editor_->testPlaying());
    menus::drawThemeBackdrop(*renderer_, layout_, clockSeconds_, snow);
    // [Effects] screen transitions: the age of the screen now showing (drawing only).
    const std::string key = screenKey();
    if (key != screenKey_) {
        screenKey_ = key;
        screenShownAt_ = clockSeconds_;
    }
    const config::Settings::Effects& chosen = service_->isOpen() ? service_->edited().effects : settings_.effects;
    const bool calm = service_->isOpen() ? service_->edited().accessibility.reduceFlashes : settings_.accessibility.reduceFlashes;
    const auto drawn = arcade::resolveEffects(chosen, arcade::medalCounts(arcade_->progress()), calm);
    const arcade::TransitionCover cover = arcade::transitionCover(drawn.transitions, clockSeconds_ - screenShownAt_);
    if (cover.shift > 0.0f) renderer_->pushTransform(1.0f, {cover.shift * layout_.width, 0.0f});
    if (service_->isOpen()) {
        service_->draw(*renderer_, layout_, clockSeconds_);
    } else if (editor_->isOpen() && !editor_->testPlaying()) {
        editor_->draw(*renderer_, layout_, clockSeconds_);
    } else {
        menus::ScreenContext ctx{*renderer_, layout_, *arcade_, clockSeconds_, subTick, exitHeld_, static_cast<double>(settings_.arcade.exitHoldSeconds),
                                textures_.flame(), touchUi()};
        ctx.online = online_.get();
        ctx.onlineHits = &onlineHits_;
        if (spectating()) ctx.spectator = &spectator_;
        if (netInfo_ && netInfoAvailable()) ctx.monitor = &monitor_;
        ctx.netInfoButton = touchUi() && netInfoAvailable();
        onlineHits_.clear();
        if (turfOpen_)
            coop_ ? menus::drawBigSpindle(ctx, big_ ? &*big_ : nullptr, turfJoined_)
                  : menus::drawTurf(ctx, turf_ ? &*turf_ : nullptr, turfJoined_);
        else if (endCredits_.isOpen())
            menus::drawEndCredits(ctx, endCredits_);
        else if (practiceMenu_.isOpen())
            menus::drawPracticeSetup(ctx, practiceMenu_, practiceHits_);
        else if (adventMenu_.isOpen())
            menus::drawAdventCalendar(ctx, adventMenu_, adventHits_);
        else if (presetsMenu_.isOpen())
            menus::drawPresets(ctx, presetsMenu_, presetsHits_);
        else if (championshipMenu_.isOpen())
            menus::drawChampionship(ctx, championshipMenu_, championshipHits_);
        else if (packBrowser_.isOpen())
            menus::drawPackBrowser(ctx, packBrowser_, packHits_);
        else if (backupMenu_.isOpen())
            menus::drawBackup(ctx, backupMenu_, backupHits_);
        else if (pagesMenu_.isOpen())
            menus::drawPages(ctx, pagesMenu_, pagesHits_, storyCapture_);
        else if (watchMenu_.isOpen())
            menus::drawWatch(ctx, watchMenu_, watchHits_);
        else if (extrasMenu_.isOpen())
            menus::drawExtras(ctx, extrasMenu_, extrasHits_);
        else if (pause_.isOpen())
            menus::drawPaused(ctx, pause_, pauseHits_);
        else
            menus::drawArcade(ctx);
    }
    if (cover.shift > 0.0f) renderer_->popTransform();
    if (cover.black > 0.0f) renderer_->fillRect({0.0f, 0.0f, layout_.width, layout_.height}, render::colors::kBlack.withAlpha(cover.black));
    if (cover.cover > 0.0f)
        renderer_->fillRect({layout_.width * (1.0f - cover.cover), 0.0f, layout_.width * cover.cover, layout_.height}, render::colors::kBlack);
    // [Cabinet] dim_minutes: an attract loop nobody has touched for a while dims.
    if (key.starts_with("arcade:") && arcade_->state() == arcade::ArcadeState::Attract)
        if (const float dim = arcade::dimAmount(arcade_->attractIdle(), settings_.cabinet.dimMinutes); dim > 0.0f)
            renderer_->fillRect({0.0f, 0.0f, layout_.width, layout_.height}, render::colors::kBlack.withAlpha(dim));
    menus::drawThemeOverlay(*renderer_, layout_);
    renderer_->end();
}

std::string App::screenKey() const {
    if (service_->isOpen()) return "service:" + service_->pageTitle();
    if (editor_->isOpen() && !editor_->testPlaying()) return "editor";
    if (turfOpen_) return coop_ ? "one big spindle" : "turf";
    if (endCredits_.isOpen()) return "credits";
    if (practiceMenu_.isOpen()) return "practice";
    if (adventMenu_.isOpen()) return "advent";
    if (presetsMenu_.isOpen()) return "presets";
    if (championshipMenu_.isOpen()) return "championship";
    if (extrasMenu_.isOpen()) return "extras";
    if (pause_.isOpen()) return "pause";
    const auto state = arcade_->state();
    std::string key = std::format("arcade:{}", static_cast<int>(state));
    if (state == arcade::ArcadeState::Attract) key += std::format(":{}", static_cast<int>(arcade_->attractPage()));
    return key;
}

void App::render() {
    const std::uint64_t now = SDL_GetTicksNS();
    frameMs_ = static_cast<double>(now - lastFrameNs_) / 1e6;
    lastFrameNs_ = now;
    // A paused match stands still: no extrapolating its rotation past the last tick.
    const bool frozen = selftest_ || (pause_.isOpen() && !pause_.context().live) || (arcade_ && (arcade_->suspended() || arcade_->resuming()));
    drawFrame(frozen ? 0.0 : static_cast<double>(now > simTimeNs_ ? now - simTimeNs_ : 0) / 1e9);
    SDL_RenderPresent(display_.renderer());
}

void App::renderNow() { render(); }

bool App::saveScreenshot(const std::filesystem::path& file) {
    // Re-draw into the back buffer, read it back before presenting.
    drawFrame(0.0);
    sdl::SurfacePtr surface(SDL_RenderReadPixels(display_.renderer(), nullptr));
    SDL_RenderPresent(display_.renderer());
    if (!surface) {
        log::warn("screenshot: read failed: {}", SDL_GetError());
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    const std::string path = pathToUtf8(file);
    // A .png is a PNG (the story card); anything else a BMP (the self-test converts its own).
    const bool png = file.extension() == ".png";
    if (!(png ? SDL_SavePNG(surface.get(), path.c_str()) : SDL_SaveBMP(surface.get(), path.c_str()))) {
        log::warn("screenshot: cannot write {}: {}", path, SDL_GetError());
        return false;
    }
    return true;
}

void App::commitSettings(const config::Settings& s) {
    const bool displayChanged = !(s.display == settings_.display);
    settings_ = s;
    config::storeSettings(settings_, settingsDoc_);
    std::string err;
    if (!config::writeFileAtomic(paths_.settings(), settingsDoc_.serialize(), &err))
        log::error("settings: save failed: {}", err);
    else
        log::info("settings: saved {}", pathToUtf8(paths_.settings()));
    settingsIssues_ = static_cast<std::size_t>(input_.configure(settings_));
    audio_.setVolumes(settings_.audio);
    haptics_.configure(settings_.feedback);
    arcade_->applySettings(settings_);
    online_->configure(onlineSetup());
    loadGauntletPack();
    log::setLevel(static_cast<log::Level>(static_cast<int>(settings_.system.logLevel)));
    if (displayChanged) previewDisplay(settings_.display);
}

void App::previewDisplay(const config::Settings::Display& d) {
    config::Settings::Display wanted = d;
    if (options_.forceWindowed) wanted.fullscreen = config::FullscreenMode::Windowed;
    std::string err;
    if (!display_.apply(wanted, &err)) log::warn("display: {}", err);
    updateLayout();
}

void App::previewVolumes(const config::Settings::Audio& a) { audio_.setVolumes(a); }

void App::previewFeedback(const config::Settings::Feedback& f) {
    haptics_.configure(f);
    const std::uint64_t now = SDL_GetTicksNS();
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (input_.devices().stationHasController(s)) haptics_.play(arcade::HapticKind::Clear, s, false, now);
    if (touchUi()) haptics_.play(arcade::HapticKind::Clear, -1, true, now);
    haptics_.configure(settings_.feedback); // only a preview: the saved settings stay in force
}

void App::openLevelEditor() {
    if (service_->isOpen()) service_->back(); // the editor is a screen of its own
    editor_->open();
}

void App::openPractice() {
    if (service_->isOpen()) service_->back(); // the setup is a screen of its own
    if (!arcade_ || arcade_->state() != arcade::ArcadeState::Attract) return;
    practiceMenu_.open(lastPractice_, practicePacks());
    audio_.play(audio::SoundId::MenuSelect);
}

void App::updateEvents(std::optional<std::string> date) {
    const std::string today = date ? *date : localIsoDate();
    const bool christmas = arcade::christmasActive(settings_.events.christmas, today);
    const int doors = arcade::adventDoorsOpen(settings_.events.christmas, today);
    // Only changes reach the machine, so a test hook that switched the event stays as it set it.
    if (eventChristmas_ != christmas) {
        if (eventChristmas_ || christmas) log::info("events: christmas {}", christmas ? "on" : "off");
        eventChristmas_ = christmas;
        arcade_->setChristmasActive(christmas);
    }
    if (eventDoors_ != doors) {
        eventDoors_ = doors;
        arcade_->setAdventDoorsOpen(doors);
    }
    if (adventMenu_.isOpen()) {
        adventMenu_.setDoorsOpen(arcade_->adventDoorsOpen());
        if (!arcade_->christmasActive()) adventMenu_.close(); // the event ended while it was up
    }
}

// The advent calendar is a free game, like practice: from the title, on free play, while the event runs.
bool App::adventAvailable() const {
    return arcade_ && arcade_->christmasActive() && arcade_->adventDoorsOpen() > 0 && arcade_->state() == arcade::ArcadeState::Attract &&
           settings_.arcade.freePlay;
}

void App::openAdvent() {
    if (service_->isOpen()) service_->back(); // the calendar is a screen of its own
    if (!adventAvailable()) return;
    adventMenu_.open(arcade_->adventDoorsOpen());
    audio_.play(audio::SoundId::Sleigh);
}

void App::updateAdventMenu(const input::TickInput& in, double dt) {
    adventMenu_.update(dt);
    arcade_->tickToasts(dt); // pop-ups from the last door keep playing over the calendar
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(adventHits_, tx * layout_.width, ty * layout_.height)) {
            if (hit->first < 0) adventMenu_.back();
            else adventMenu_.tapSlot(hit->first);
        }
    if (pressed(input::Action::MenuUp)) adventMenu_.move(0, -1);
    if (pressed(input::Action::MenuDown)) adventMenu_.move(0, 1);
    if (pressed(input::Action::MenuLeft)) adventMenu_.move(-1, 0);
    if (pressed(input::Action::MenuRight)) adventMenu_.move(1, 0);
    if (pressed(input::Action::MenuSelect)) adventMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) adventMenu_.back();
    // A station's buttons: left / right walk the doors, fire or start plays.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) adventMenu_.step(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) adventMenu_.step(1);
        if (!nav && (st[static_cast<std::size_t>(input::Action::Fire)] || st[static_cast<std::size_t>(input::Action::Start)])) adventMenu_.select();
    }
    for (const arcade::AdventMenuAction& a : adventMenu_.takeEvents()) {
        switch (a.type) {
        case arcade::AdventMenuEvent::Play:
            audio_.play(a.sound);
            if (arcade_->startAdvent(a.door)) {
                adventMenu_.close();
                return;
            }
            log::warn("advent: door {} cannot start", a.door);
            break;
        case arcade::AdventMenuEvent::Close:
            adventMenu_.close();
            audio_.play(a.sound);
            return;
        case arcade::AdventMenuEvent::Sound: audio_.play(a.sound); break;
        }
    }
}

// Every pack practice can pick: the built-in one, then the saved ones, each with its stage count.
std::vector<arcade::PracticePack> App::practicePacks() {
    std::vector<std::string> files{"starter"};
    for (std::string& f : packFiles()) files.push_back(std::move(f));
    std::vector<arcade::PracticePack> out;
    for (const std::string& f : files)
        if (auto pack = loadPack(f)) out.push_back({f, static_cast<int>(pack->levels.size())});
    return out;
}

void App::startPracticeFromMenu() {
    const arcade::PracticeSetup setup = practiceMenu_.setup();
    std::optional<gameplay::LevelPack> pack;
    if (setup.source == arcade::PracticeSource::Pack) pack = loadPack(setup.pack);
    if (!arcade_->startPractice(setup, std::move(pack))) {
        log::warn("practice: cannot start ({})", arcade::practiceSourceName(setup.source));
        audio_.play(audio::SoundId::MenuMove);
        return;
    }
    lastPractice_ = setup;
    practiceMenu_.close();
}

// ---- the extras: the games outside the vote, and (as they come) the cabinet's pages.
void App::openExtras() {
    if (!arcade_ || (arcade_->state() != arcade::ArcadeState::Attract && arcade_->state() != arcade::ArcadeState::InsertCoin)) return;
    extrasMenu_.open(extrasEntries());
    audio_.play(audio::SoundId::MenuSelect);
}

std::vector<arcade::ExtrasEntry> App::extrasEntries() const {
    using arcade::ExtrasRow;
    std::vector<arcade::ExtrasEntry> rows;
    const auto best = [this](std::string_view table) {
        const auto& top = arcade_->highScores().tables(table).allTime.rows();
        return top.empty() ? std::string() : std::format("best {}  {}", top.front().score, top.front().name);
    };
    rows.push_back({ExtrasRow::Infinite, true, best(gameplay::modeKey(gameplay::ModeId::Infinite))});
    rows.push_back({ExtrasRow::BossRush, true, best(gameplay::modeKey(gameplay::ModeId::BossRush))});
    if (arcade_->finaleAvailable()) {
        const int stages = static_cast<int>(arcade_->finalePack().levels.size());
        const int reached = arcade_->progress().gauntletBest(gameplay::packFileName(arcade_->finalePack().name));
        std::string note = reached >= stages ? std::string("cleared") : reached > 0 ? std::format("stage {} of {}", reached, stages) : std::string();
        rows.push_back({ExtrasRow::Finale, true, std::move(note)});
    } else {
        rows.push_back({ExtrasRow::Finale, false, "missing"});
    }
    // The championship: set up any time; drawing and playing it needs free play (the screen says so).
    {
        const arcade::Championship& c = arcade_->championship();
        std::string note;
        if (c.finished() && c.champion())
            note = std::format("champion {}", c.entrants()[static_cast<std::size_t>(*c.champion())].name);
        else if (c.active())
            note = c.heatLabel();
        rows.push_back({ExtrasRow::Championship, true, std::move(note)});
    }
    // Custom match: the presets can be edited any time; playing one needs free play (the screen says so).
    rows.push_back({ExtrasRow::CustomMatch, true,
                    presets_.empty() ? std::string("no presets yet") : std::format("{} preset{}", presets_.size(), presets_.size() == 1 ? "" : "s")});
    // The reading pages: always open.
    {
        int standing = 0;
        for (gameplay::ModeId m : gameplay::kEveryMode)
            for (arcade::RecordKind k : arcade::kAllRecordKinds)
                if (arcade_->records().get(m, k).set) ++standing;
        rows.push_back({ExtrasRow::Records, true, standing == 0 ? std::string("none yet") : std::format("{} standing", standing)});
        const auto games = arcade_->progress().stats().matches;
        rows.push_back({ExtrasRow::Statistics, true, std::format("{} game{}", games, games == 1 ? "" : "s")});
        rows.push_back({ExtrasRow::Archives, true,
                        std::format("{} of {} notes", arcade::devNotesUnlocked(arcade_->progress()), arcade::kDevNoteCount)});
        rows.push_back({ExtrasRow::Story, true, std::string()});
    }
    // The level packs: the built-in ones and every saved file (counted, not read, every second).
    {
        std::size_t files = 0;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(paths_.packs(), ec))
            if (entry.path().extension() == ".pack" && !arcade::builtInPackFile(pathToUtf8(entry.path().stem()))) ++files;
        const std::size_t packs = files + (arcade_->christmasActive() ? 3u : 2u);
        rows.push_back({ExtrasRow::Packs, true, std::format("{} packs", packs)});
    }
    rows.push_back({ExtrasRow::Turf, true, "plus"});
    rows.push_back({ExtrasRow::BigSpindle, true, "plus"});
    rows.push_back({ExtrasRow::Backup, true, touchUi() ? std::string() : std::string("exports/ and imports/")});
    // Watch: a CPU exhibition any time, and the record games there are.
    {
        int records = 0;
        for (gameplay::ModeId mode : gameplay::kEveryMode)
            if (arcade_->replay(mode)) ++records;
        rows.push_back({ExtrasRow::Watch, true, records == 0 ? std::string("cpu exhibitions") : std::format("{} record game{}", records, records == 1 ? "" : "s")});
    }
    {
        const auto watched = arcade_->progress().stats().creditsWatched;
        rows.push_back({ExtrasRow::Credits, true, watched == 0 ? std::string() : std::format("watched {}", watched == 1 ? std::string("once") : std::format("{} times", watched))});
    }
    return rows;
}

void App::updateExtrasMenu(const input::TickInput& in, double dt) {
    extrasMenu_.update(dt);
    if (ticks_ % static_cast<std::uint64_t>(gameplay::geom::kTickRate) == 0) extrasMenu_.refresh(extrasEntries()); // free play switched, say
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(extrasHits_, tx * layout_.width, ty * layout_.height)) extrasMenu_.tap(hit->first);
    if (pressed(input::Action::MenuUp)) extrasMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) extrasMenu_.move(1);
    if (pressed(input::Action::MenuSelect)) extrasMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit) || pressed(input::Action::Extras)) extrasMenu_.back();
    // A station's buttons: left / right choose, fire or start picks.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) extrasMenu_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) extrasMenu_.move(1);
        if (!nav && (st[static_cast<std::size_t>(input::Action::Fire)] || st[static_cast<std::size_t>(input::Action::Start)])) extrasMenu_.select();
    }
    for (const arcade::ExtrasMenuAction& a : extrasMenu_.takeEvents()) {
        audio_.play(a.sound);
        switch (a.type) {
        case arcade::ExtrasMenuEvent::Close: extrasMenu_.close(); return;
        case arcade::ExtrasMenuEvent::Sound: break;
        case arcade::ExtrasMenuEvent::Choose:
            switch (a.row) {
            case arcade::ExtrasRow::Infinite:
            case arcade::ExtrasRow::BossRush:
                if (arcade_->chooseExtra(arcade::ArcadeMachine::ExtraGame::of(a.row == arcade::ExtrasRow::Infinite ? gameplay::ModeId::Infinite
                                                                                                                  : gameplay::ModeId::BossRush)))
                    extrasMenu_.close();
                break;
            case arcade::ExtrasRow::Finale:
                if (arcade_->chooseExtra(arcade::ArcadeMachine::ExtraGame::lastSpin())) extrasMenu_.close();
                break;
            case arcade::ExtrasRow::CustomMatch:
                extrasMenu_.close();
                openPresets();
                return;
            case arcade::ExtrasRow::Championship:
                extrasMenu_.close();
                openChampionship();
                return;
            case arcade::ExtrasRow::Packs:
                extrasMenu_.close();
                openPackBrowser();
                return;
            case arcade::ExtrasRow::Backup:
                extrasMenu_.close();
                openBackup();
                return;
            case arcade::ExtrasRow::Records:
            case arcade::ExtrasRow::Statistics:
            case arcade::ExtrasRow::Archives:
            case arcade::ExtrasRow::Story:
                extrasMenu_.close();
                openPages(a.row == arcade::ExtrasRow::Records      ? arcade::PagesKind::Records
                          : a.row == arcade::ExtrasRow::Statistics ? arcade::PagesKind::Statistics
                          : a.row == arcade::ExtrasRow::Archives   ? arcade::PagesKind::Archives
                                                                   : arcade::PagesKind::Story);
                return;
            case arcade::ExtrasRow::Watch:
                extrasMenu_.close();
                openWatch();
                return;
            case arcade::ExtrasRow::Turf:
                extrasMenu_.close();
                openTurf();
                return;
            case arcade::ExtrasRow::BigSpindle:
                extrasMenu_.close();
                openTurf(true);
                return;
            case arcade::ExtrasRow::Credits:
                extrasMenu_.close();
                openCredits(true);
                return;
            default: log::warn("extras: '{}' is not offered yet", arcade::extrasRowName(a.row)); break;
            }
            if (!extrasMenu_.isOpen()) return;
            break;
        }
    }
}

// ---- turf: a join page, then one match; nothing is recorded.
void App::openTurf(bool coop) {
    turfOpen_ = true;
    coop_ = coop;
    big_.reset();
    turfJoined_ = 0;
    turf_.reset();
}

void App::closeTurf() {
    turfOpen_ = false;
    turf_.reset();
    big_.reset();
    audio_.play(audio::SoundId::MenuBack);
    extrasMenu_.open(extrasEntries(), coop_ ? arcade::ExtrasRow::BigSpindle : arcade::ExtrasRow::Turf);
}

void App::updateTurf(const input::TickInput& in) {
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) {
        closeTurf();
        return;
    }
    unsigned fire = 0;
    bool start = false;
    for (std::size_t s = 0; s < in.stationPressed.size(); ++s) {
        if (in.stationPressed[s][static_cast<std::size_t>(input::Action::Fire)]) fire |= 1u << s;
        if (in.stationPressed[s][static_cast<std::size_t>(input::Action::Start)]) start = true;
    }
    // Phones: a tap fires for its column; the top left corner leaves.
    for (const auto& [tx, ty] : in.taps) {
        if (tx < 0.12f && ty < 0.15f) {
            closeTurf();
            return;
        }
        fire |= 1u << std::clamp(static_cast<int>(tx * 4.0f), 0, 3);
    }

    if (coop_) {
        updateBigSpindle(fire, start);
        return;
    }

    if (turf_ && turf_->over()) {
        if (fire || start) turf_.reset(), audio_.play(audio::SoundId::MenuSelect);
        return;
    }
    if (!turf_) {
        if (start || (fire & turfJoined_)) {
            turf_.emplace(turfJoined_ | fire, ticks_ * 2 + 1);
            audio_.play(audio::SoundId::RoundStart);
        } else if (fire) {
            turfJoined_ |= fire;
            audio_.play(audio::SoundId::Join);
        }
        return;
    }
    turf_->tick(fire);
    for (const gameplay::turf::Claim& c : turf_->claims())
        if (c.tick == turf_->now()) audio_.play(audio::SoundId::Needle1);
    for (int s = 0; s < gameplay::turf::kStations; ++s)
        if (turf_->station(s).crashed && turf_->station(s).crashedAt == turf_->now()) audio_.play(audio::SoundId::Fail);
    if (turf_->over()) audio_.play(audio::SoundId::Winner);
}

void App::updateBigSpindle(unsigned fire, bool start) {
    if (big_ && big_->over()) {
        if (fire || start) big_.reset(), audio_.play(audio::SoundId::MenuSelect);
        return;
    }
    if (!big_) {
        if (start || (fire & turfJoined_)) {
            big_.emplace(turfJoined_ | fire, ticks_ * 2 + 1);
            audio_.play(audio::SoundId::RoundStart);
        } else if (fire) {
            turfJoined_ |= fire;
            audio_.play(audio::SoundId::Join);
        }
        return;
    }
    const std::size_t before = big_->needles().size();
    const int lives = big_->lives();
    const int phase = big_->phase();
    big_->tick(fire);
    if (big_->needles().size() > before) audio_.play(audio::SoundId::Needle1);
    if (big_->lives() < lives) audio_.play(audio::SoundId::Fail);
    if (big_->phase() > phase) audio_.play(audio::SoundId::RoundStart);
    if (big_->result() == gameplay::big::Result::Won) audio_.play(audio::SoundId::Winner);
}

// ---- the end credits: credits.txt and this cabinet's numbers, rolled over the farewell song.
void App::openCredits(bool fromExtras) {
    const auto text = assets::embeddedText("credits.txt");
    if (!text) {
        log::error("credits: credits.txt is not embedded");
        creditsDue_.reset();
        return;
    }
    const arcade::Progress& progress = arcade_->progress();
    endCredits_.open(arcade::rollLines(*text, arcade::storyPage(arcade::spindleStory(progress, arcade_->records())).lines), fromExtras);
    log::info("credits: rolling{}", creditsDue_ ? " (the last spin is cleared)" : "");
}

void App::updateEndCredits(const input::TickInput& in, double dt) {
    endCredits_.update(dt);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    bool press = pressed(input::Action::MenuSelect) || !in.taps.empty();
    for (const auto& st : in.stationPressed)
        if (st[static_cast<std::size_t>(input::Action::Fire)] || st[static_cast<std::size_t>(input::Action::Start)]) press = true;
    if (press) endCredits_.press();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit) || pressed(input::Action::Credits)) endCredits_.back();
    for (const arcade::EndCreditsAction& a : endCredits_.takeEvents()) {
        switch (a.type) {
        case arcade::EndCreditsEvent::Sound: audio_.play(a.sound); break;
        case arcade::EndCreditsEvent::Watched: // goodbye, spindle (its pop-up shows on the attract screen)
            arcade_->creditsWatched(creditsDue_.value_or(0));
            log::info("credits: watched to the end ({} times now)", arcade_->progress().stats().creditsWatched);
            break;
        case arcade::EndCreditsEvent::Close: {
            audio_.play(a.sound);
            const bool back = endCredits_.fromExtras();
            endCredits_.close();
            creditsDue_.reset();
            if (back) extrasMenu_.open(extrasEntries(), arcade::ExtrasRow::Credits);
            return;
        }
        }
    }
}

// ---- custom match: the presets, edited over the extras screen; Play starts a friendly in free play.
void App::openPresets() {
    presetsMenu_.open(presets_, settings_.arcade.freePlay);
}

void App::updatePresetsMenu(const input::TickInput& in, double dt) {
    presetsMenu_.update(dt);
    presetsMenu_.setCanPlay(settings_.arcade.freePlay);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(presetsHits_, tx * layout_.width, ty * layout_.height)) presetsMenu_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) presetsMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) presetsMenu_.move(1);
    if (pressed(input::Action::MenuLeft)) presetsMenu_.adjust(-1);
    if (pressed(input::Action::MenuRight)) presetsMenu_.adjust(1);
    if (pressed(input::Action::MenuSelect)) presetsMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) presetsMenu_.back();
    // A station's buttons: left / right choose, fire picks, start goes back.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) presetsMenu_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) presetsMenu_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) presetsMenu_.select();
    }
    for (const arcade::PresetsMenuAction& a : presetsMenu_.takeEvents()) {
        audio_.play(a.sound);
        switch (a.type) {
        case arcade::PresetsMenuEvent::Sound: break;
        case arcade::PresetsMenuEvent::Save:
            presets_ = presetsMenu_.presets();
            savePresets();
            online_->setPresets(presets_.all());
            break;
        case arcade::PresetsMenuEvent::Copy: {
            if (a.index >= presetsMenu_.presets().size()) break;
            const auto code = arcade::presetShareCode(presetsMenu_.presets().at(a.index));
            if (!code) break;
            const bool shared = platform::kMobile && platform::shareText(*code);
            const bool copied = SDL_SetClipboardText(code->c_str());
            if (!copied) log::warn("presets: cannot copy the code: {}", SDL_GetError());
            presetsMenu_.setMessage(shared ? std::string("code shared") : copied ? std::string("code copied - paste it on another cabinet") : std::string("cannot copy the code"));
            log::info("presets: '{}' as a code: {}", presetsMenu_.presets().at(a.index).name, *code);
            break;
        }
        case arcade::PresetsMenuEvent::Paste: {
            std::string text;
            if (char* clip = SDL_GetClipboardText()) {
                text = clip;
                SDL_free(clip);
            }
            presetsMenu_.paste(text);
            break;
        }
        case arcade::PresetsMenuEvent::Play: {
            if (a.index >= presetsMenu_.presets().size()) break;
            if (arcade_->chooseExtra(arcade::ArcadeMachine::ExtraGame::custom(presetsMenu_.presets().at(a.index)))) {
                presetsMenu_.close();
                return;
            }
            presetsMenu_.setMessage("a custom match needs free play, on the attract screen");
            break;
        }
        case arcade::PresetsMenuEvent::Close:
            presetsMenu_.close();
            extrasMenu_.open(extrasEntries(), arcade::ExtrasRow::CustomMatch);
            return;
        }
    }
}

// ---- the world championship: set up, drawn and played heat by heat from its own screen (free play).
void App::openChampionship(std::string message) {
    championshipMenu_.open(arcade_->championship(), presets_, settings_.arcade.freePlay);
    if (!message.empty()) championshipMenu_.show(arcade_->championship(), std::move(message));
}

void App::updateChampionshipMenu(const input::TickInput& in, double dt) {
    championshipMenu_.update(dt);
    championshipMenu_.setCanPlay(settings_.arcade.freePlay);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(championshipHits_, tx * layout_.width, ty * layout_.height)) championshipMenu_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) championshipMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) championshipMenu_.move(1);
    if (pressed(input::Action::MenuLeft)) championshipMenu_.adjust(-1);
    if (pressed(input::Action::MenuRight)) championshipMenu_.adjust(1);
    if (pressed(input::Action::MenuSelect)) championshipMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) championshipMenu_.back();
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) championshipMenu_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) championshipMenu_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) championshipMenu_.select();
    }
    for (const arcade::ChampionshipMenuAction& a : championshipMenu_.takeEvents()) {
        audio_.play(a.sound);
        switch (a.type) {
        case arcade::ChampionshipMenuEvent::Sound: break;
        case arcade::ChampionshipMenuEvent::Start:
            if (arcade_->startChampionship(championshipMenu_.entrants(), championshipMenu_.heatMode(), championshipMenu_.preset()))
                championshipMenu_.show(arcade_->championship(), "the heats are drawn - pass the cabinet");
            else
                championshipMenu_.show(arcade_->championship(), "the heats cannot be drawn now (free play, on the attract screen)");
            break;
        case arcade::ChampionshipMenuEvent::Play:
            if (arcade_->playChampionshipHeat()) {
                championshipMenu_.close();
                return;
            }
            championshipMenu_.show(arcade_->championship(), "the heat cannot start now (free play, on the attract screen)");
            break;
        case arcade::ChampionshipMenuEvent::Abandon:
            arcade_->abandonChampionship();
            championshipMenu_.show(arcade_->championship());
            break;
        case arcade::ChampionshipMenuEvent::Close:
            championshipMenu_.close();
            extrasMenu_.open(extrasEntries(), arcade::ExtrasRow::Championship);
            return;
        }
    }
}

// ---- records, statistics, the archives and your spindle story: pages of what the cabinet remembers.
void App::openPages(arcade::PagesKind kind) {
    using arcade::PagesKind;
    const arcade::Progress& progress = arcade_->progress();
    const arcade::Records& records = arcade_->records();
    switch (kind) {
    case PagesKind::Records: {
        // Opens on the mode played last.
        int page = 0;
        for (std::size_t i = 0; i < gameplay::kEveryMode.size(); ++i)
            if (gameplay::kEveryMode[i] == arcade_->currentMode()) page = static_cast<int>(i);
        pagesMenu_.open(kind, {{"records", arcade::recordsPages(records)}}, {}, 0, page);
        break;
    }
    case PagesKind::Statistics: pagesMenu_.open(kind, {{"statistics", arcade::statisticsBoard(progress)}}); break;
    case PagesKind::Archives: pagesMenu_.open(kind, arcade::archiveSections(arcade_->archives(), progress, records)); break;
    case PagesKind::Story:
        pagesMenu_.open(kind, {{"story", {arcade::storyPage(arcade::spindleStory(progress, records))}}},
                        platform::kMobile && platform::shareAvailable() ? "share the picture" : "save the picture");
        break;
    }
}

void App::updatePagesMenu(const input::TickInput& in, double dt) {
    pagesMenu_.update(dt);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(pagesHits_, tx * layout_.width, ty * layout_.height)) pagesMenu_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) pagesMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) pagesMenu_.move(1);
    if (pressed(input::Action::MenuLeft)) pagesMenu_.adjust(-1);
    if (pressed(input::Action::MenuRight)) pagesMenu_.adjust(1);
    if (pressed(input::Action::MenuSelect)) pagesMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) pagesMenu_.back();
    // A station's buttons: left / right turn the page, fire picks.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) pagesMenu_.adjust(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) pagesMenu_.adjust(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) pagesMenu_.select();
    }
    for (const arcade::PagesMenuAction& a : pagesMenu_.takeEvents()) {
        audio_.play(a.sound);
        switch (a.type) {
        case arcade::PagesMenuEvent::Sound: break;
        case arcade::PagesMenuEvent::Action: pagesMenu_.setMessage(saveStory()); break;
        case arcade::PagesMenuEvent::Close: {
            const arcade::ExtrasRow row = pagesMenu_.kind() == arcade::PagesKind::Records      ? arcade::ExtrasRow::Records
                                          : pagesMenu_.kind() == arcade::PagesKind::Statistics ? arcade::ExtrasRow::Statistics
                                          : pagesMenu_.kind() == arcade::PagesKind::Archives   ? arcade::ExtrasRow::Archives
                                                                                               : arcade::ExtrasRow::Story;
            pagesMenu_.close();
            extrasMenu_.open(extrasEntries(), row);
            return;
        }
        }
    }
}

// ---- watch: a CPU exhibition or a record game, set up over the extras screen and watched in the
// spectator view; the page comes back when the match ends.
void App::openWatch(std::string message) {
    std::vector<arcade::WatchRecord> records;
    for (gameplay::ModeId mode : gameplay::kEveryMode)
        if (const auto& r = arcade_->replay(mode)) records.push_back({r->mode, r->name, r->score});
    watchMenu_.open(std::move(records));
    if (!message.empty()) watchMenu_.setMessage(std::move(message));
}

void App::updateWatchMenu(const input::TickInput& in, double dt) {
    watchMenu_.update(dt);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(watchHits_, tx * layout_.width, ty * layout_.height)) watchMenu_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) watchMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) watchMenu_.move(1);
    if (pressed(input::Action::MenuLeft)) watchMenu_.adjust(-1);
    if (pressed(input::Action::MenuRight)) watchMenu_.adjust(1);
    if (pressed(input::Action::MenuSelect)) watchMenu_.select();
    if (pressed(input::Action::MenuBack) || pressed(input::Action::Exit)) watchMenu_.back();
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) watchMenu_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) watchMenu_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) watchMenu_.select();
    }
    for (const arcade::WatchMenuAction& a : watchMenu_.takeEvents()) {
        audio_.play(a.sound);
        switch (a.type) {
        case arcade::WatchMenuEvent::Sound: break;
        case arcade::WatchMenuEvent::Start: {
            bool started = false;
            if (watchMenu_.kind() == arcade::WatchKind::Exhibition) {
                started = arcade_->startExhibition(watchMenu_.mode(), watchMenu_.skills());
            } else if (const auto r = watchMenu_.record()) {
                started = arcade_->watchRecord(r->mode);
            }
            if (started) {
                log::info("watch: {} {}", watchMenu_.kind() == arcade::WatchKind::Exhibition ? "an exhibition of" : "the record game of",
                          gameplay::modeKey(watchMenu_.kind() == arcade::WatchKind::Exhibition ? watchMenu_.mode() : watchMenu_.record()->mode));
                watchMenu_.close();
                spectator_.reset();
                return;
            }
            watchMenu_.setMessage(watchMenu_.kind() == arcade::WatchKind::Record && !watchMenu_.record() ? "no record games yet - play one first"
                                                                                                           : "watching starts from the attract screen");
            break;
        }
        case arcade::WatchMenuEvent::Close:
            watchMenu_.close();
            extrasMenu_.open(extrasEntries(), arcade::ExtrasRow::Watch);
            return;
        }
    }
}

std::string App::saveStory() {
    if (!renderer_) return "cannot draw the picture here";
    const std::string date = arcade_->highScores().today();
    const std::string name = date.empty() ? std::string("spindle-story.png") : std::format("spindle-story-{}.png", date);
    // Phones share the picture from a folder of their own; desktops keep it with the screenshots.
    const bool share = platform::kMobile && platform::shareAvailable();
    const std::filesystem::path file = share ? paths_.writable / "share" / name : paths_.screenshots() / name;
    storyCapture_ = true;
    const bool saved = saveScreenshot(file);
    storyCapture_ = false;
    if (!saved) return "the picture could not be saved";
    log::info("story: the card is in {}", pathToUtf8(file));
    if (share) return platform::shareImage(pathToUtf8(file)) ? std::string("picture shared") : std::string("the share sheet could not open");
    return std::format("saved to screenshots/{}", name);
}

bool App::spectating() const {
    if (!arcade_ || arcade_->state() != arcade::ArcadeState::Playing || !arcade_->match()) return false;
    return arcade_->watching() || (arcade_->linked() && online_ && online_->watching());
}

// Left / right (the menu keys or a station's) move the focus round the lanes; a tap on a lane focuses it.
void App::updateSpectator(const input::TickInput& in) {
    const gameplay::Match* m = arcade_->match();
    if (!m) return;
    int dir = 0;
    if (in.systemPressed[static_cast<std::size_t>(input::Action::MenuLeft)]) --dir;
    if (in.systemPressed[static_cast<std::size_t>(input::Action::MenuRight)]) ++dir;
    if (!menuKeysPressed(in))
        for (const auto& st : in.stationPressed) {
            if (st[static_cast<std::size_t>(input::Action::Left)]) --dir;
            if (st[static_cast<std::size_t>(input::Action::Right)]) ++dir;
        }
    if (dir != 0) {
        spectator_.cycle(dir, *m);
        audio_.play(audio::SoundId::MenuMove);
    }
    if (in.taps.empty()) return;
    const arcade::SpectatorLayout l = arcade::spectatorLayout(layout_, spectator_.focus(), arcade::lanesInPlay(*m));
    for (const auto& [tx, ty] : in.taps) {
        if (touchUi() && (input::inButtonCorner(tx, ty) || input::inNetInfoButton(tx, ty))) continue; // the corner's buttons
        if (const auto s = arcade::laneAt(l, tx * layout_.width, ty * layout_.height); s && *s != spectator_.focus() && spectator_.focusOn(*s, *m))
            audio_.play(audio::SoundId::MenuMove);
    }
}

// ---- the connection monitor
bool App::netInfoAvailable() const {
    if (!online_ || !online_->client()) return false;
    return online_->page() == arcade::OnlinePage::Lobby || (arcade_->linked() && arcade_->state() == arcade::ArcadeState::Playing);
}

void App::updateNetInfo(const input::TickInput& in) {
    if (!netInfoAvailable()) return;
    bool toggle = in.systemPressed[static_cast<std::size_t>(input::Action::NetInfo)];
    if (touchUi())
        for (const auto& [tx, ty] : in.taps)
            if (input::inNetInfoButton(tx, ty)) toggle = !toggle;
    if (!toggle) return;
    netInfo_ = !netInfo_;
    audio_.play(audio::SoundId::MenuMove);
}

void App::sampleMonitor(std::uint64_t nowUs) {
    const net::OnlineClient* client = online_->client();
    if (!client) {
        if (monitor_.samples() > 0) monitor_.reset();
        return;
    }
    net::MonitorSample s;
    for (int i = 0; i < net::kMaxPeers; ++i) {
        s.present[static_cast<std::size_t>(i)] = client->peerPresent(i);
        s.pingMs[static_cast<std::size_t>(i)] = client->peerPingMs(i);
    }
    s.relayPingMs = client->relayPingMs();
    const arcade::OnlineLink* link = online_->link();
    s.relayConnected = (!link || link->status().connected) && client->relayQuietUs() < net::kQuietRelayUs;
    if (const net::RollbackSession* session = client->session(); session && arcade_->linked()) {
        s.inMatch = true;
        s.rollbacks = session->stats().rollbacks;
        s.deepest = session->stats().deepest;
        s.stalls = session->stats().stalls;
    }
    s.skipped = client->skippedTicks();
    monitor_.sample(nowUs, s);
}

void App::updatePracticeMenu(const input::TickInput& in, double dt) {
    practiceMenu_.update(dt);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    bool start = false;
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(practiceHits_, tx * layout_.width, ty * layout_.height)) practiceMenu_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) practiceMenu_.move(-1);
    if (pressed(input::Action::MenuDown)) practiceMenu_.move(1);
    if (pressed(input::Action::MenuLeft)) practiceMenu_.adjust(-1);
    if (pressed(input::Action::MenuRight)) practiceMenu_.adjust(1);
    if (pressed(input::Action::MenuSelect)) practiceMenu_.select();
    if (pressed(input::Action::MenuBack)) practiceMenu_.back();
    // A station's buttons: left / right choose, fire picks, start starts.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) practiceMenu_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) practiceMenu_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) practiceMenu_.select();
        if (st[static_cast<std::size_t>(input::Action::Start)]) start = true;
    }
    for (const arcade::PracticeMenuAction& a : practiceMenu_.takeEvents()) {
        switch (a.type) {
        case arcade::PracticeMenuEvent::Start: start = true; break;
        case arcade::PracticeMenuEvent::Close:
            practiceMenu_.close();
            audio_.play(audio::SoundId::MenuSelect);
            return;
        case arcade::PracticeMenuEvent::Sound: audio_.play(a.sound); break;
        }
    }
    if (start && practiceMenu_.isOpen()) {
        audio_.play(audio::SoundId::MenuSelect);
        startPracticeFromMenu();
    }
}

// ---- online play: the room pages take the menu keys, taps and a station's buttons.
arcade::OnlineSetup App::onlineSetup() const {
    arcade::OnlineSetup s;
    s.build = arcade_->replayBuild();
    s.relaySetting = settings_.online.server;
    s.builtInRelay = std::string(kBuiltInRelay);
    s.name = settings_.online.name;
    s.share = platform::shareAvailable();
    s.touch = touchUi();
    return s;
}

void App::openOnline() {
    if (online_->open()) audio_.play(audio::SoundId::MenuSelect);
}

void App::updateOnline(const input::TickInput& in) {
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    updateNetInfo(in);
    for (const auto& [tx, ty] : in.taps) {
        if (touchUi() && netInfoAvailable() && input::inNetInfoButton(tx, ty)) continue; // the monitor's button
        const float x = tx * layout_.width;
        const float y = ty * layout_.height;
        if (const auto key = onlineHits_.keyAt(x, y))
            online_->pressKey(*key);
        else if (const auto hit = menus::hitRow(onlineHits_.rows, x, y))
            online_->tapRow(hit->first, hit->second);
    }
    const bool keypad = online_->page() == arcade::OnlinePage::Code || online_->page() == arcade::OnlinePage::Name;
    if (pressed(input::Action::MenuUp)) online_->move(-1);
    if (pressed(input::Action::MenuDown)) online_->move(1);
    if (pressed(input::Action::MenuLeft)) online_->adjust(-1);
    if (pressed(input::Action::MenuRight)) online_->adjust(1);
    if (pressed(input::Action::MenuSelect)) online_->select();
    if (pressed(input::Action::MenuBack)) online_->back();
    // A station's buttons: left / right choose (turn the wheel), fire picks, start does the same.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) keypad ? online_->adjust(-1) : online_->move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) keypad ? online_->adjust(1) : online_->move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) online_->select();
        if (st[static_cast<std::size_t>(input::Action::Start)]) online_->select();
    }
    // Coins still count on the online pages (online is free play: they wait for the next local game).
    arcade::ArcadeInput coinsOnly;
    coinsOnly.coins = in.arcade.coins;
    coinsOnly.serviceCredits = in.arcade.serviceCredits;
    arcade_->tick(coinsOnly);
}

void App::handleOnlineEvents() {
    for (const arcade::OnlineEvent& e : online_->takeEvents()) {
        switch (e.type) {
        case arcade::OnlineEventType::Sound: audio_.play(e.sound); break;
        case arcade::OnlineEventType::SaveName: {
            config::Settings s = settings_;
            s.online.name = e.text;
            commitSettings(s);
            break;
        }
        case arcade::OnlineEventType::Copy:
            if (!SDL_SetClipboardText(e.text.c_str())) log::warn("online: cannot copy the room code: {}", SDL_GetError());
            break;
        case arcade::OnlineEventType::Share:
            if (!platform::shareText(e.text) && !SDL_SetClipboardText(e.text.c_str())) log::warn("online: cannot share the room code: {}", SDL_GetError());
            break;
        case arcade::OnlineEventType::Paste:
            if (char* text = SDL_GetClipboardText()) {
                online_->paste(text);
                SDL_free(text);
            }
            break;
        }
    }
}

void App::openPauseMenu(bool live) {
    arcade::PauseContext c;
    c.live = live;
    c.canRestart = !live && arcade_->canRestart();
    c.practice = !live && arcade_->practicing();
    c.testPlay = !live && arcade_->testPlaying();
    c.touch = touchUi();
    c.phoneVibrates = phoneVibrates();
    for (std::size_t i = 0; i < render::kThemeCount; ++i) {
        const auto t = static_cast<render::ThemeId>(i);
        if (arcade_->progress().themeAvailable(t, arcade_->christmasActive())) c.themes.push_back(t);
    }
    c.eventLooks = arcade_->eventLooks(settings_.appearance);
    if (c.practice) {
        c.aimGuide = arcade_->practice().aimGuide;
        c.slowMotion = arcade_->practice().slowMotion;
    }
    pause_.open(c, settings_);
    pauseHits_.clear();
    audio_.play(audio::SoundId::PauseOpen);
}

// The menu's option rows edit a copy of the settings: it is kept when the menu closes.
void App::closePauseMenu() {
    if (!(pause_.settings() == settings_)) commitSettings(pause_.settings());
    pause_.close();
    pauseHits_.clear();
}

void App::updatePauseMenu(const input::TickInput& in, double dt) {
    pause_.update(dt);
    const auto pressed = [&in](input::Action a) { return in.systemPressed[static_cast<std::size_t>(a)]; };
    bool resume = pressed(input::Action::Pause);
    for (const auto& [tx, ty] : in.taps)
        if (auto hit = menus::hitRow(pauseHits_, tx * layout_.width, ty * layout_.height)) pause_.tap(hit->first, hit->second);
    if (pressed(input::Action::MenuUp)) pause_.move(-1);
    if (pressed(input::Action::MenuDown)) pause_.move(1);
    if (pressed(input::Action::MenuLeft)) pause_.adjust(-1);
    if (pressed(input::Action::MenuRight)) pause_.adjust(1);
    if (pressed(input::Action::MenuSelect)) pause_.select();
    if (pressed(input::Action::MenuBack)) pause_.back();
    // A station's buttons: left / right choose, fire picks, start resumes.
    const bool nav = menuKeysPressed(in);
    for (const auto& st : in.stationPressed) {
        if (!nav && st[static_cast<std::size_t>(input::Action::Left)]) pause_.move(-1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Right)]) pause_.move(1);
        if (!nav && st[static_cast<std::size_t>(input::Action::Fire)]) pause_.select();
        if (st[static_cast<std::size_t>(input::Action::Start)]) resume = true;
    }
    // Test play: exit still stops it outright, back to the editor.
    if (arcade_->testPlaying() && pressed(input::Action::Exit)) {
        closePauseMenu();
        arcade_->abortTestPlay();
        return;
    }
    // Coins still count while the game is paused; the stations' presses belong to the menu.
    arcade::ArcadeInput coinsOnly;
    coinsOnly.coins = in.arcade.coins;
    coinsOnly.serviceCredits = in.arcade.serviceCredits;
    arcade_->tick(coinsOnly);

    for (const arcade::PauseEvent& e : pause_.takeEvents()) {
        switch (e.type) {
        case arcade::PauseEventType::Resume: resume = true; break;
        case arcade::PauseEventType::Restart:
            audio_.play(e.sound);
            closePauseMenu();
            arcade_->restartMatch();
            return;
        case arcade::PauseEventType::Quit: {
            const bool live = pause_.context().live;
            audio_.play(e.sound);
            closePauseMenu();
            if (live)
                online_->leaveRoom(); // leaving the room: the others play on
            else
                arcade_->quitMatch();
            return;
        }
        case arcade::PauseEventType::PreviousRound:
        case arcade::PauseEventType::NextRound:
            audio_.play(e.sound);
            closePauseMenu();
            arcade_->practiceStep(e.type == arcade::PauseEventType::NextRound ? 1 : -1);
            arcade_->resume(); // the new round starts from its ready pause, no count needed
            return;
        case arcade::PauseEventType::PracticeOptions:
            arcade_->setPracticeOptions(pause_.aimGuide(), pause_.slowMotion());
            audio_.play(e.sound);
            break;
        case arcade::PauseEventType::PreviewVolumes:
            previewVolumes(pause_.settings().audio);
            audio_.play(e.sound);
            break;
        case arcade::PauseEventType::PreviewFeedback:
            previewFeedback(pause_.settings().feedback);
            audio_.play(e.sound);
            break;
        case arcade::PauseEventType::PreviewTheme: // drawFrame draws in the menu's theme while it is open
        case arcade::PauseEventType::Sound: audio_.play(e.sound); break;
        }
    }
    if (resume && pause_.isOpen()) {
        const bool live = pause_.context().live;
        closePauseMenu();
        if (!live) arcade_->resume(); // an online match never stopped
        audio_.play(audio::SoundId::PauseClose);
    }
}

std::vector<std::string> App::packFiles() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(paths_.packs(), ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".pack") continue;
        const std::string stem = pathToUtf8(entry.path().stem());
        if (gameplay::packFileName(stem) == stem && stem != "starter") out.push_back(stem);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<gameplay::LevelPack> App::loadPack(std::string_view file) {
    if (file == "starter") return gameplay::starterPack();
    const auto path = paths_.pack(gameplay::packFileName(file));
    const auto text = config::readFile(path);
    if (!text) {
        log::warn("packs: cannot read {}", pathToUtf8(path));
        return std::nullopt;
    }
    std::string err;
    auto pack = gameplay::parseLevelPack(*text, gameplay::defaultLimits(), &err);
    if (!pack) log::warn("packs: {} is not a valid pack ({})", pathToUtf8(path), err);
    return pack;
}

bool App::savePack(const gameplay::LevelPack& pack, std::string* error) {
    const std::string name = gameplay::packFileName(pack.name);
    if (arcade::builtInPackFile(name)) {
        if (error) *error = std::format("the name {} belongs to a built-in pack", name);
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(paths_.packs(), ec);
    std::string err;
    if (!config::writeFileAtomic(paths_.pack(name), gameplay::serializeLevelPack(pack), &err)) {
        log::error("packs: save failed: {}", err);
        if (error) *error = err;
        return false;
    }
    log::info("packs: saved {} ({} levels)", pathToUtf8(paths_.pack(name)), pack.levels.size());
    return true;
}

void App::useGauntletPack(std::string_view file) {
    config::Settings s = settings_;
    s.modes.gauntletPack = std::string(file);
    commitSettings(s); // saves settings.ini and loads the pack for the gauntlet
}

// The gauntlet plays the operator's pack (settings [Modes] gauntlet_pack) or, failing that, the built-in one.
void App::loadGauntletPack() {
    const std::string name = gameplay::packFileName(settings_.modes.gauntletPack);
    std::optional<gameplay::LevelPack> pack;
    if (name != "starter") {
        const auto path = paths_.pack(name);
        if (auto text = config::readFile(path)) {
            std::string err;
            pack = gameplay::parseLevelPack(*text, gameplay::defaultLimits(), &err);
            if (!pack) log::warn("packs: {} is not a valid pack ({}); the gauntlet plays the starter pack", pathToUtf8(path), err);
        } else {
            log::warn("packs: {} not found; the gauntlet plays the starter pack", pathToUtf8(path));
        }
    }
    if (!pack) pack = gameplay::starterPack();
    if (pack) arcade_->setGauntletPack(std::move(*pack));
}

void App::saveProgress() {
    progressDirty_ = false;
    std::string err;
    if (!config::writeFileAtomic(paths_.progress(), arcade_->progress().serialize(), &err)) log::error("progress: save failed: {}", err);
}

void App::saveReplay(gameplay::ModeId mode) {
    const auto path = paths_.replay(gameplay::modeKey(mode));
    std::error_code ec;
    if (const auto& r = arcade_->replay(mode)) {
        std::filesystem::create_directories(path.parent_path(), ec);
        std::string err;
        if (!config::writeFileAtomic(path, r->serialize(), &err)) log::error("replays: save failed: {}", err);
    } else {
        std::filesystem::remove(path, ec);
    }
}

void App::saveReplays() {
    for (gameplay::ModeId m : gameplay::kEveryMode) saveReplay(m);
}

void App::saveRecords() {
    if (!arcade_) return;
    std::string err;
    if (!config::writeFileAtomic(paths_.records(), arcade_->records().serialize(), &err)) log::error("records: save failed: {}", err);
}

void App::savePresets() {
    std::string err;
    if (!config::writeFileAtomic(paths_.presets(), presets_.serialize(), &err)) log::error("presets: save failed: {}", err);
}

void App::saveChampionship() {
    if (!arcade_) return;
    std::string err;
    if (!arcade_->championship().started()) {
        std::error_code ec;
        std::filesystem::remove(paths_.championship(), ec); // none in progress: no file
        return;
    }
    if (!config::writeFileAtomic(paths_.championship(), arcade_->championship().serialize(), &err)) log::error("championship: save failed: {}", err);
}

void App::saveHighScores() {
    if (!arcade_) return;
    std::string err;
    if (!config::writeFileAtomic(paths_.highscores(), arcade_->highScores().serialize(), &err)) log::error("high scores: save failed: {}", err);
}

void App::saveBookkeeping() {
    if (!arcade_) return;
    std::string err;
    if (!config::writeFileAtomic(paths_.bookkeeping(), arcade_->bookkeeping().serialize(), &err))
        log::error("bookkeeping: save failed: {}", err);
}

bool App::controllerInDatabase(std::string_view guid) const {
    if (!controllerDbGuids_) {
        const bool loaded = controllerDb_.state == assets::ControllerDbState::Present || controllerDb_.state == assets::ControllerDbState::Downloaded;
        const auto text = loaded ? config::readFile(paths_.controllerDb()) : std::nullopt;
        controllerDbGuids_ = menus::parseControllerDbGuids(text.value_or(std::string()), SDL_GetPlatform());
    }
    return controllerDbGuids_->contains(menus::normalizeGuid(guid));
}

menus::AudioStats App::audioStats() const {
    menus::AudioStats a;
    a.open = audio_.available();
    a.device = audio_.deviceName();
    audio_.deviceFormat(a.deviceRate, a.deviceFrames);
    a.mixRate = audio::AudioSystem::kSampleRate;
    a.voices = audio::AudioSystem::kVoices;
    a.busyVoices = audio_.busyVoices();
    a.lastCallbackFrames = audio_.lastCallbackFrames();
    return a;
}

menus::StorageReport App::storageReport() const {
    const auto& p = paths_;
    return menus::scanStorage(p.writable,
                              {{"settings.ini", p.settings()},
                               {"progress.ini", p.progress()},
                               {"highscores.ini", p.highscores()},
                               {"bookkeeping.ini", p.bookkeeping()},
                               {"records.ini", p.records()},
                               {"presets.ini", p.presets()},
                               {"championship.ini", p.championship()},
                               {"gamecontrollerdb.txt", p.controllerDb()},
                               {"log", p.logFile()}},
                              {{"packs", {p.packs(), ".pack"}},
                               {"replays", {p.replay("x").parent_path(), ".txt"}},
                               {"screenshots", {p.screenshots(), ".bmp"}}});
}

std::vector<arcade::ReplayCheckFile> App::replayCheckFiles() const {
    std::vector<arcade::ReplayCheckFile> files;
    for (gameplay::ModeId m : gameplay::kEveryMode)
        if (auto text = config::readFile(paths_.replay(gameplay::modeKey(m)))) files.push_back({std::string(gameplay::modeName(m)), std::move(*text)});
    return files;
}

std::string App::controllerDbSummary() const {
    switch (controllerDb_.state) {
    case assets::ControllerDbState::Present:
    case assets::ControllerDbState::Downloaded: return std::format("{} mappings", controllerDb_.mappingsLoaded);
    case assets::ControllerDbState::Missing: return "built-in mappings only";
    case assets::ControllerDbState::Rejected: return "rejected (not the pinned file)";
    }
    return "-";
}

} // namespace spindle
