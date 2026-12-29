#include "engine/SelfTest.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <memory>

#include "arcade/Cabinet.hpp"
#include "arcade/DeterminismGate.hpp"
#include "arcade/OnlineLinks.hpp"
#include "collision/Collision.hpp"
#include "config/AtomicFile.hpp"
#include "engine/App.hpp"
#include "engine/AppIcon.hpp"
#include "engine/Branding.hpp"
#include "engine/Log.hpp"
#include "engine/Platform.hpp"
#include "gameplay/Geometry.hpp"
#include "menus/Screens.hpp"
#include "render/AppIcon.hpp"
#include "render/Theme.hpp"

namespace spindle {
namespace {

using arcade::ArcadeState;
using arcade::AttractPage;
namespace geom = gameplay::geom;

constexpr double kDt = geom::kTickSeconds;

} // namespace

config::Settings SelfTest::adjustSettings(config::Settings s) {
    s.gameplay.seed = 4242;
    s.gameplay.readyDelay = 0.75;
    s.arcade.freePlay = false; // the script inserts coins (phones default to free play)
    // A shorter fire meter so the scripted match is sure to set someone on fire.
    s.gameplay.fireMeter = true;
    s.gameplay.fireCombo = 4;
    s.gameplay.fireChainWindow = 2.0;
    s.arcade.voteSeconds = 10;
    s.modes = config::Settings::defaults().modes; // every mode on: the script votes battle where it needs it
    s.bots.difficulty = config::Difficulty::Easy;  // the singleplayer bots finish their match sooner
    s.arcade.gameOverTime = 3;
    s.display.fullscreen = config::FullscreenMode::Windowed;
    s.display.resolution = config::Resolution{false, 1280, 720};
    s.display.vsync = false;
    // Christmas is pinned off whatever the date: only the Christmas steps switch it on (test hook), and
    // the looks count as picked, so an unpicked cabinet does not dress up for the event.
    s.events.christmas = config::EventSwitch::Off;
    s.appearance.picked = true;
    return s;
}

SelfTest::SelfTest(App& app, std::filesystem::path outDir) : app_(app), out_(std::move(outDir)) {
    std::error_code ec;
    std::filesystem::create_directories(out_, ec);
    ctl_[0].kind = CtlKind::Keyboard;
    ctl_[0].fireKey = SDL_SCANCODE_LCTRL;
    ctl_[0].startKey = SDL_SCANCODE_1;
    build();
    log::info("selftest: {} steps, writing to {}", steps_.size(), pathToUtf8(out_));
}

SelfTest::~SelfTest() {
    for (int s = 0; s < 4; ++s) detach(s);
}

void SelfTest::add(std::string name, std::function<bool()> run, double timeout) {
    steps_.push_back({std::move(name), std::move(run), timeout});
}

void SelfTest::check(bool condition, const std::string& what) {
    if (condition) return;
    failures_ += (failures_.empty() ? "" : "; ") + what;
}

void SelfTest::screenshot(const std::string& name) {
    const auto file = out_ / (name + ".bmp");
    if (app_.saveScreenshot(file))
        shots_.push_back(name + ".bmp");
    else
        check(false, "screenshot " + name + " failed");
}

// ------------------------------------------------------------------ input helpers

void SelfTest::tapKey(SDL_Scancode sc) {
    const auto send = [sc](bool down) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = sc;
        e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
        e.key.down = down;
        e.key.which = 0;
        SDL_PushEvent(&e);
    };
    send(true);
    releases_.push_back({1, [send] { send(false); }});
}

void SelfTest::fingerEvent(Uint32 type, SDL_FingerID id, float x, float y) {
    SDL_Event e{};
    e.type = type;
    e.tfinger.touchID = 1;
    e.tfinger.fingerID = id;
    e.tfinger.x = x;
    e.tfinger.y = y;
    e.tfinger.pressure = 1.0f;
    e.tfinger.windowID = SDL_GetWindowID(app_.display().window());
    SDL_PushEvent(&e);
}

void SelfTest::tapScreen(float x, float y) {
    const SDL_FingerID id = nextFinger_++;
    fingerEvent(SDL_EVENT_FINGER_DOWN, id, x, y);
    releases_.push_back({1, [this, id, x, y] { fingerEvent(SDL_EVENT_FINGER_UP, id, x, y); }});
}

void SelfTest::setButton(Controller& c, int button, bool down) {
    if (c.joystick) SDL_SetJoystickVirtualButton(c.joystick, button, down);
}

void SelfTest::pressFire(int station) {
    Controller& c = ctl_[static_cast<std::size_t>(station)];
    c.lastPressTick = tick_;
    if (c.kind == CtlKind::Keyboard) {
        tapKey(c.fireKey);
    } else if (c.joystick) {
        setButton(c, c.fireButton, true);
        Controller* pc = &c;
        releases_.push_back({1, [this, pc] { setButton(*pc, pc->fireButton, false); }});
    }
}

void SelfTest::pressStart(int station) {
    Controller& c = ctl_[static_cast<std::size_t>(station)];
    if (c.kind == CtlKind::Keyboard) {
        tapKey(c.startKey);
    } else if (c.joystick) {
        setButton(c, c.startButton, true);
        Controller* pc = &c;
        releases_.push_back({1, [this, pc] { setButton(*pc, pc->startButton, false); }});
    }
}

void SelfTest::pressButton(int station, int button) {
    Controller& c = ctl_[static_cast<std::size_t>(station)];
    if (!c.joystick) return;
    setButton(c, button, true);
    Controller* pc = &c;
    releases_.push_back({1, [this, pc, button] { setButton(*pc, button, false); }});
}

bool SelfTest::attachPad(int station, Uint16 vendor, Uint16 product, const char* name) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1u;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    desc.name = name;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    if (id == 0) {
        check(false, std::format("attach {} failed: {}", name, SDL_GetError()));
        return false;
    }
    Controller& c = ctl_[static_cast<std::size_t>(station)];
    c.kind = CtlKind::Pad;
    c.id = id;
    c.joystick = SDL_OpenJoystick(id);
    c.fireButton = SDL_GAMEPAD_BUTTON_SOUTH;
    c.startButton = SDL_GAMEPAD_BUTTON_START;
    return c.joystick != nullptr;
}

bool SelfTest::attachStick(int station) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_ARCADE_STICK;
    desc.vendor_id = 0x1209; // pid.codes open-source vendor id
    desc.product_id = 0x5A57;
    desc.naxes = 2;
    desc.nbuttons = 8;
    desc.nhats = 1;
    desc.name = "selftest arcade stick";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    if (id == 0) {
        check(false, std::format("attach arcade stick failed: {}", SDL_GetError()));
        return false;
    }
    Controller& c = ctl_[static_cast<std::size_t>(station)];
    c.kind = CtlKind::Stick;
    c.id = id;
    c.joystick = SDL_OpenJoystick(id);
    c.fireButton = 0;
    c.startButton = 5;
    return c.joystick != nullptr;
}

void SelfTest::detach(int station) {
    Controller& c = ctl_[static_cast<std::size_t>(station)];
    if (c.kind != CtlKind::Pad && c.kind != CtlKind::Stick) return;
    if (c.joystick) SDL_CloseJoystick(c.joystick);
    SDL_DetachVirtualJoystick(c.id);
    c.joystick = nullptr;
    c.id = 0;
    c.kind = CtlKind::None;
}

bool SelfTest::oracleWantsFire(int s) const {
    const gameplay::Match* m = app_.arcadeMachine().match();
    if (!m || m->phase() != gameplay::MatchPhase::Playing || !m->stationInRound(s)) return false;
    const gameplay::Playfield& f = m->field(s);
    if (!f.canFireAt(m->tickCount() + 1) || f.inFlight() > 0) return false;
    // On fire every needle burns through, so a careful player fires at once.
    if (f.onFire(m->tickCount() + 1)) return true;
    const auto& cfg = f.config();
    const double flight = (cfg.launchDistance - cfg.needleLength) / f.needleSpeed(); // swift flies faster
    const auto& r = m->rotor().state();
    const double look = flight + kDt;
    const double land = collision::wrapAngle(geom::kAttachAngle - (r.angle + r.speed * look + 0.5 * r.accel * look * look));
    double clearance = geom::kPi;
    for (double a : f.attachedAngles()) clearance = std::min(clearance, collision::angularDistance(land, a));
    // A careful player goes for a powerup ring passing the launcher when the landing is safe.
    for (const auto& ring : f.pickups())
        if (!ring.claimed && collision::angularDistance(land, ring.pickup.angle) < f.claimAngle() * 0.5 &&
            clearance >= 1.3 * f.minSeparation())
            return true;
    return clearance >= 2.5 * f.minSeparation();
}

void SelfTest::drive(const std::array<Policy, 4>& policy) {
    const gameplay::Match* m = app_.arcadeMachine().match();
    if (!m || m->phase() != gameplay::MatchPhase::Playing || m->paused()) return;
    for (int s = 0; s < 4; ++s) {
        const Controller& c = ctl_[static_cast<std::size_t>(s)];
        if (c.kind == CtlKind::None || tick_ - c.lastPressTick < 2) continue;
        bool fire = false;
        switch (policy[static_cast<std::size_t>(s)]) {
        case Policy::Idle: break;
        case Policy::Oracle: fire = oracleWantsFire(s); break;
        case Policy::Spam: fire = m->stationInRound(s) && m->field(s).canFireAt(m->tickCount() + 1); break;
        }
        if (fire) pressFire(s);
    }
}

// ------------------------------------------------------------------ the scenario

void SelfTest::build() {
    using P = Policy;
    auto A = [this]() -> arcade::ArcadeMachine& { return app_.arcadeMachine(); };
    auto M = [this]() { return app_.arcadeMachine().match(); };
    auto once = [](std::function<void()> fn) {
        return [fn] {
            fn();
            return true;
        };
    };
    auto shot = [this, once](const std::string& name) { add("screenshot " + name, once([this, name] { screenshot(name); })); };
    auto taps = [this](SDL_Scancode sc, int count) {
        auto n = std::make_shared<int>(0);
        return [this, sc, count, n] {
            if (*n >= count) return true;
            if (tick_ % 4 == 0) {
                tapKey(sc);
                ++*n;
            }
            return false;
        };
    };
    auto serviceSelect = [this](std::string label) {
        auto pressed = std::make_shared<int>(0);
        return [this, label, pressed] {
            auto& sm = app_.serviceMenu();
            if (*pressed > 0) return ++*pressed > 3;
            if (tick_ % 3 != 0) return false;
            if (sm.selectedLabel() == label) {
                tapKey(SDL_SCANCODE_RETURN);
                *pressed = 1;
            } else {
                tapKey(SDL_SCANCODE_DOWN);
            }
            return false;
        };
    };
    auto waitFor = [this](std::string name, std::function<bool()> pred, double timeout = 30.0) { add(std::move(name), std::move(pred), timeout); };
    auto settle = [](double seconds) {
        auto t = std::make_shared<double>(0.0);
        return [t, seconds] {
            *t += kDt;
            return *t >= seconds;
        };
    };
    auto joinTwoKeyboardPlayers = [this, taps, waitFor, A](const std::string& tag) {
        add(tag + ": P2 uses the keyboard", [this] {
            ctl_[1] = Controller{};
            ctl_[1].kind = CtlKind::Keyboard;
            ctl_[1].fireKey = SDL_SCANCODE_A;
            ctl_[1].startKey = SDL_SCANCODE_2;
            return true;
        });
        add(tag + ": insert 2 coins", taps(SDL_SCANCODE_5, 2));
        waitFor(tag + ": 2 credits", [A] { return A().credits().credits() == 2; });
        add(tag + ": P1 start", [this] { tapKey(SDL_SCANCODE_1); return true; });
        waitFor(tag + ": P1 joined", [A] { return A().state() == ArcadeState::Vote && A().joined()[0]; });
        add(tag + ": P2 start", [this] { tapKey(SDL_SCANCODE_2); return true; });
        waitFor(tag + ": P2 joined", [A] { return A().joined()[1]; });
        add(tag + ": P1 and P2 vote battle (fire)", taps(SDL_SCANCODE_LCTRL, 1));
        add(tag + ": P2 votes too", taps(SDL_SCANCODE_A, 1));
        waitFor(tag + ": multiplayer, 2 humans, 0 bots", [A] {
            return A().state() == ArcadeState::Playing && A().lineup().mode == players::GameMode::Multiplayer && A().lineup().humans == 2 &&
                   A().lineup().bots == 0;
        });
    };

    // --- the determinism gate: phones never run spindle_tests, so the game checks its own simulation.
    add("determinism gate: the recorded matches play to the golden fingerprints", [this] {
        const arcade::GateResult r = arcade::runDeterminismGate();
        std::string problems;
        for (const std::string& p : r.problems) problems += (problems.empty() ? "" : "; ") + p;
        check(r.ok, "determinism gate: " + problems);
        log::info("selftest: determinism gate {} ({} cases, {} fingerprints)", r.ok ? "passed" : "FAILED", r.cases, r.checkpoints);
        return true;
    });

    // --- attract mode
    waitFor("attract: title page", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Title; }, 5);
    add("let the screen open (01_attract_title)", settle(1.6)); // the iris and any intro animation
    shot("01_attract_title");
    // A fresh install has not seen this version's card yet: it comes once, after the title.
    waitFor("attract: what's new page (once per version)", [A] { return A().attractPage() == AttractPage::WhatsNew; }, 12);
    add("let the lines pop in (25_whats_new)", settle(3.0));
    shot("25_whats_new");
    add("attract: the card is remembered as seen", [this, A] {
        check(A().bookkeeping().seenVersion == kVersion, std::format("seen version '{}'", A().bookkeeping().seenVersion));
        check(!A().whatsNewPending(), "what's new still pending");
        return true;
    });
    waitFor("attract: how-to page", [A] { return A().attractPage() == AttractPage::HowTo; }, 12);
    add("let the screen open (02_attract_howto)", settle(0.8)); // the iris and any intro animation
    shot("02_attract_howto");
    waitFor("attract: bot demo playing", [A, M] {
        return A().attractPage() == AttractPage::Demo && M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 0.8;
    }, 20);
    add("attract: demo bots place needles", [this, M] {
        int placed = 0;
        for (int s = 0; s < 4; ++s) placed += M()->field(s).placed();
        check(placed > 0, "demo bots placed no needles");
        check(app_.arcadeMachine().lineup().bots == 4, "demo is not four bots");
        return true;
    });
    shot("03_attract_demo");

    // --- coins and four-station join through four different device types
    add("coin: insert 4 coins with the coin key", taps(SDL_SCANCODE_5, 4));
    waitFor("coin: insert-coin screen shows 4 credits", [A] { return A().state() == ArcadeState::InsertCoin && A().credits().credits() == 4; });
    add("let the screen open (04_insert_coin)", settle(0.5)); // the iris and any intro animation
    shot("04_insert_coin");
    add("controllers: attach xbox pad, playstation pad, arcade stick", once([this] {
        attachPad(1, 0x045e, 0x0b13, "selftest xbox pad");
        attachPad(2, 0x054c, 0x0ce6, "selftest playstation pad");
        attachStick(3);
    }));
    waitFor("controllers: three controllers registered", [this] {
        // The three the test attached (a phone may list more devices of its own).
        auto& reg = app_.inputSystem().devices();
        return reg.find(input::DeviceKind::Gamepad, ctl_[1].id) && reg.find(input::DeviceKind::Gamepad, ctl_[2].id) &&
               reg.find(input::DeviceKind::Joystick, ctl_[3].id);
    });
    add("controllers: device types recognised", [this] {
        auto& reg = app_.inputSystem().devices();
        const input::InputDevice* xbox = reg.find(input::DeviceKind::Gamepad, ctl_[1].id);
        const input::InputDevice* ps = reg.find(input::DeviceKind::Gamepad, ctl_[2].id);
        const input::InputDevice* stick = reg.find(input::DeviceKind::Joystick, ctl_[3].id);
        check(xbox && xbox->typeLabel == "xbox", std::format("xbox pad type '{}'", xbox ? xbox->typeLabel : "missing"));
        check(ps && ps->typeLabel == "playstation", std::format("playstation pad type '{}'", ps ? ps->typeLabel : "missing"));
        check(stick != nullptr, "arcade stick not registered as an unmapped joystick");
        return true;
    });
    add("join: P1 presses start on the keyboard", [this] { tapKey(SDL_SCANCODE_1); return true; });
    waitFor("join: P1 joined", [A] { return A().state() == ArcadeState::Vote && A().joined()[0]; });
    add("join: start on the xbox pad", [this] { pressStart(1); return true; });
    waitFor("join: xbox pad claimed station 2", [this, A] {
        const auto* d = app_.inputSystem().devices().controllerForStation(1);
        return A().joined()[1] && d && d->id == ctl_[1].id;
    });
    add("join: start on the playstation pad", [this] { pressStart(2); return true; });
    waitFor("join: playstation pad claimed station 3", [this, A] {
        const auto* d = app_.inputSystem().devices().controllerForStation(2);
        return A().joined()[2] && d && d->id == ctl_[2].id;
    });
    add("join: any button on the arcade stick", [this] { pressStart(3); return true; });
    waitFor("join: the arcade stick claimed station 4", [A] { return A().joined()[3]; });
    // The vote: P3 looks at marathon first, then everyone votes battle.
    add("vote: P3 moves right with the d-pad", [this] { pressButton(2, SDL_GAMEPAD_BUTTON_DPAD_RIGHT); return true; });
    add("vote: P1 votes battle (left ctrl)", taps(SDL_SCANCODE_LCTRL, 1));
    add("vote: P2 votes battle (pad)", [this] { pressFire(1); return true; });
    add("vote: let it draw", settle(0.3));
    add("vote: P3's cursor is on marathon, two votes for battle", [this, A] {
        check(A().vote().cursor(2) == 1, std::format("P3 cursor {}", A().vote().cursor(2)));
        check(A().vote().votesFor(0) == 2, std::format("battle votes {}", A().vote().votesFor(0)));
        return true;
    });
    shot("05_vote");
    add("vote: P3 moves back left", [this] { pressButton(2, SDL_GAMEPAD_BUTTON_DPAD_LEFT); return true; });
    add("vote: P3 votes battle", [this] { pressFire(2); return true; });
    add("vote: P4 votes battle (stick)", [this] { pressFire(3); return true; });
    waitFor("vote: battle wins outright - its card shows", [A] {
        return A().state() == ArcadeState::Vote && A().votePhase() == arcade::VotePhase::Intro && A().chosenMode() == gameplay::ModeId::Battle;
    }, 15);
    add("vote: let the card grow", settle(0.6));
    shot("23_mode_intro");
    waitFor("match: four humans, multiplayer, started at once", [A] {
        return A().state() == ArcadeState::Playing && A().lineup().humans == 4 && A().lineup().mode == players::GameMode::Multiplayer &&
               A().lineup().bots == 0;
    });

    // --- the four-station match
    waitFor("round 1: the round end screen types the scores in", [this, M] {
        if (!M()) return false;
        drive({P::Spam, P::Oracle, P::Oracle, P::Oracle});
        return M()->phase() == gameplay::MatchPhase::Tally && M()->phaseTime() >= M()->tallyTiming().breakdownStart() + 0.9;
    }, 120);
    add("round 1: every player is tallied, the careful ones scored", [this, M] {
        for (int s = 0; s < 4; ++s) check(M()->tallied(s), std::format("P{} not on the round end screen", s + 1));
        for (int s = 1; s < 4; ++s) check(M()->participant(s)->score > 0, std::format("P{} scored nothing", s + 1));
        check(M()->participant(1)->roundBonus > 0, "no clear bonus for P2");
        // The pads on P2/P3 (and a phone's touch player) were asked to rumble for their needles.
        check(app_.haptics_.requests() > 0, "no haptic moment reached a pad or the phone");
        log::info("selftest: {} haptic moments so far", app_.haptics_.requests());
        return true;
    });
    shot("18_round_end");
    waitFor("round 1: P1 misses, P2-P4 play carefully", [this, M] {
        if (!M()) return false;
        drive({P::Spam, P::Oracle, P::Oracle, P::Oracle});
        return M()->round() == 2 && M()->phase() == gameplay::MatchPhase::Ready;
    }, 120);
    add("round 1: only P1 lost a try (stations are independent)", [this, M] {
        check(M()->participant(0)->tries == 2, std::format("P1 tries {}", M()->participant(0)->tries));
        for (int s = 1; s < 4; ++s) check(M()->participant(s)->tries == 3, std::format("P{} tries {}", s + 1, M()->participant(s)->tries));
        for (int s = 1; s < 4; ++s) check(M()->participant(s)->roundsCleared == 1, std::format("P{} did not clear round 1", s + 1));
        (void)this;
        return true;
    });
    // Fire caught in round 1 carries on into round 2 (the round-end safe), so this round can be quick.
    waitFor("round 2: play a moment", [this, M] {
        if (!M()) return false;
        drive({P::Spam, P::Oracle, P::Oracle, P::Oracle});
        return M()->round() >= 2 && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 0.25;
    }, 30);
    shot("06_match");
    add("style: every playing lane has a score, a rank and a score log", [this, M] {
        for (int s = 1; s < 4; ++s) {
            const auto& p = M()->participant(s);
            check(p && p->recentLog(0) != nullptr, std::format("P{} has an empty score log", s + 1));
            check(p && M()->liveScore(s) > 0, std::format("P{} live score is 0", s + 1));
        }
        return true;
    });
    shot("28_style_hud");
    add("spindle: P3 reaches the SPINDLE rank (test hook)", once([this] {
        layersBefore_ = app_.renderer_->layersDrawn();
        app_.arcade_->matchForTest()->forceSpindleForTest(2);
    }));
    add("spindle: let the pixels settle", settle(0.6));
    add("spindle: P3's lane is drawn through a layer (or flat where targets are missing)", [this, M] {
        check(M()->participant(2)->style.spindle(), "P3 is not in SPINDLE");
        check(M()->field(2).untouchable() || M()->field(2).status() != gameplay::FieldStatus::Playing, "P3 is not untouchable");
        check(app_.renderer_->layersDrawn() > layersBefore_ || !app_.renderer_->layersSupported(), "no layer was drawn");
        log::info("selftest: layers {} (render targets {})", app_.renderer_->layersDrawn() - layersBefore_,
                  app_.renderer_->layersSupported() ? "yes" : "no");
        return true;
    });
    shot("29_spindle_lane");
    add("disconnect: unplug the xbox pad mid-round", once([this] { detach(1); }));
    waitFor("disconnect: match pauses for station 2", [A] { return A().pausedForDisconnect() && A().stationWaitingForReconnect(1); });
    shot("07_disconnected");
    add("disconnect: remember the frozen tick", once([this, M] { frozenTick_ = M()->tickCount(); }));
    add("disconnect: one second passes", settle(1.0));
    add("disconnect: nothing moved while paused", [this, M] {
        check(M()->tickCount() == frozenTick_, "match advanced while paused");
        return true;
    });
    add("reconnect: plug an xbox pad back in", once([this] { attachPad(1, 0x045e, 0x0b13, "selftest xbox pad"); }));
    waitFor("reconnect: it re-attaches to station 2 and play resumes", [this, A] {
        const auto* d = app_.inputSystem().devices().controllerForStation(1);
        return !A().pausedForDisconnect() && d && d->id == ctl_[1].id;
    });
    const auto driveMatch = [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return;
        const int r = m->round();
        drive({P::Spam, r >= 2 ? P::Spam : P::Oracle, r >= 3 ? P::Spam : P::Oracle, P::Oracle});
    };
    waitFor("crown: it flies to the round's outright winner", [A, M, driveMatch] {
        driveMatch();
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return true;
        const auto& t = m->tallyTiming();
        return m->phase() == gameplay::MatchPhase::Tally && m->crownHolder() >= 0 && m->crownHolder() != m->crownBefore() &&
               m->phaseTime() >= t.crownStart() + t.crown * 0.88;
    }, 240);
    add("crown: someone holds it", [this, M] {
        check(M() && M()->crownHolder() >= 0, "nobody took the crown");
        (void)this;
        return true;
    });
    shot("19_crown");
    waitFor("round 4: powerup rings on the circles", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return true;
        const int r = m->round();
        drive({P::Spam, r >= 2 ? P::Spam : P::Oracle, r >= 3 ? P::Spam : P::Oracle, P::Oracle});
        if (r != 4 || m->phase() != gameplay::MatchPhase::Playing || m->roundTime() < 0.6) return false;
        for (int s = 0; s < 4; ++s)
            if (m->stationInRound(s) && !m->field(s).pickups().empty()) return true;
        return false;
    }, 120);
    shot("15_powerup_rings");
    // P1 is out by now with a score: they shoot their initials in their own column (W / D pick a letter,
    // left ctrl shoots it) while the others play on.
    waitFor("initials: P1's entry starts in its column", [A, driveMatch] {
        driveMatch();
        return A().entering(0) || A().state() != ArcadeState::Playing;
    }, 240);
    const auto typeKeys = [this, driveMatch](std::vector<SDL_Scancode> keys) {
        auto i = std::make_shared<std::size_t>(0);
        auto wait = std::make_shared<int>(0);
        return [this, driveMatch, keys, i, wait] {
            driveMatch();
            if (*i < keys.size()) {
                if (tick_ % 5 == 0) tapKey(keys[(*i)++]);
                return false;
            }
            return ++*wait > 6;
        };
    };
    add("initials: shoot A, then C", typeKeys({SDL_SCANCODE_LCTRL, SDL_SCANCODE_D, SDL_SCANCODE_D, SDL_SCANCODE_LCTRL}));
    add("initials: P1 has typed AC", [this, A] {
        check(A().entering(0) && A().entry(0)->typed() == "AC", std::format("typed '{}'", A().entry(0) ? A().entry(0)->typed() : "-"));
        return true;
    });
    shot("20_initials_in_column");
    add("initials: shoot E, then turn back to end and shoot it",
        typeKeys({SDL_SCANCODE_D, SDL_SCANCODE_D, SDL_SCANCODE_LCTRL, SDL_SCANCODE_W, SDL_SCANCODE_W, SDL_SCANCODE_W, SDL_SCANCODE_W,
                  SDL_SCANCODE_W, SDL_SCANCODE_LCTRL}));
    add("initials: ACE is in the table", [this, A] {
        const auto& rows = A().highScores().tables(A().scoreTable()).allTime.rows();
        const bool found = std::any_of(rows.begin(), rows.end(), [](const arcade::ScoreEntry& e) { return e.name == "ACE"; });
        check(found, "ACE not saved");
        check(!A().entering(0), "P1 still entering");
        return true;
    });
    waitFor("fire: a careful player chains needles until the circle catches fire", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return true;
        const int r = m->round();
        drive({P::Spam, r >= 2 ? P::Spam : P::Oracle, r >= 3 ? P::Spam : P::Oracle, P::Oracle});
        for (int s = 0; s < 4; ++s)
            if (m->stationInRound(s) && m->field(s).onFire(m->tickCount()) &&
                m->tickCount() - m->field(s).fireStartTick() >= static_cast<std::uint64_t>(geom::kTickRate / 4))
                return true;
        return false;
    }, 240);
    add("fire: the burning station shows it", [this, A, M] {
        const gameplay::Match* m = M();
        check(A().state() == ArcadeState::Playing && m, "match ended before anyone caught fire");
        if (m) {
            int burning = 0, ignitions = 0;
            for (int s = 0; s < 4; ++s) {
                if (m->field(s).onFire(m->tickCount())) ++burning;
                if (m->participant(s)) ignitions += m->participant(s)->ignitions;
            }
            check(burning >= 1, "no station on fire");
            check(ignitions >= 1, "no ignition counted");
        }
        (void)this;
        return true;
    });
    shot("16_on_fire");
    waitFor("match: P1, P2, P3 run out of tries in turn; P4 plays on", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return A().state() == ArcadeState::GameOver;
        const int r = m->round();
        drive({P::Spam, r >= 2 ? P::Spam : P::Oracle, r >= 3 ? P::Spam : P::Oracle, P::Oracle});
        return false;
    }, 900);
    add("match: P4 wins as the last survivor (T1)", [this, A, M] {
        const auto& res = A().lastResult();
        check(res && res->winner == 3, std::format("winner {}", res ? res->winner : -9));
        check(M() && M()->lastDecision().rule == gameplay::RuleCase::T1, "match not decided by T1");
        if (M()) {
            // Powerups can buy a player a round (mend), so only the order of the eliminations is fixed.
            const int e1 = M()->participant(0)->eliminatedRound, e2 = M()->participant(1)->eliminatedRound,
                      e3 = M()->participant(2)->eliminatedRound;
            check(e1 >= 3 && e2 >= 4 && e3 >= 5, std::format("eliminated in rounds {}, {}, {}", e1, e2, e3));
            check(M()->participant(3)->powerupsClaimed >= 1, "P4 never took a powerup ring");
        }
        (void)this;
        return true;
    });
    add("let the screen open (08_game_over)", settle(0.6)); // the iris and any intro animation
    shot("08_game_over");
    waitFor("game over: back to attract with no credits", [A] { return A().state() == ArcadeState::Attract; }, 10);
    // The four-station match made the battle record (P4's win), so the attract loop replays that match
    // before the battle table.
    waitFor("attract: the record game is replayed", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Replay; }, 120);
    add("attract: the replay is the battle record's match", [this, A] {
        const arcade::Replay* r = A().showingReplay();
        const auto& rows = A().highScores().tables("battle").allTime.rows();
        check(r && !rows.empty() && r->name == rows.front().name && r->score == rows.front().score && r->mode == gameplay::ModeId::Battle,
              std::format("replay '{}' {}", r ? r->name : "-", r ? r->score : 0));
        std::error_code ec;
        check(std::filesystem::exists(app_.paths().replay("battle"), ec), "replays/battle.txt not written");
        return true;
    });
    waitFor("attract: the replay plays for a while", [A, M] {
        return A().attractPage() == AttractPage::Replay && M() && M()->round() >= 2 && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 1.5;
    }, 60);
    shot("27_replay");
    waitFor("attract: the high score page comes round", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::HighScores; },
            120);
    add("attract: let the table draw", settle(0.5));
    shot("21_high_scores");
    waitFor("attract: this machine's stats come next", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Stats; },
            15);
    add("attract: the four-station match counted, first pin earned", [this, A] {
        const auto& p = A().progress();
        check(p.stats().matches >= 1, std::format("matches {}", p.stats().matches));
        check(p.stats().needles > 0, "no needles counted");
        check(p.earned(arcade::Achievement::FirstPin), "first pin not earned");
        check(p.earned(arcade::Achievement::OnTheBoard), "on the board not earned (ACE was saved)");
        std::error_code ec;
        check(std::filesystem::exists(app_.paths().progress(), ec), "progress.ini not written");
        return true;
    });
    add("attract: let the stats draw", settle(0.5));
    shot("26_stats");
    add("controllers: unplug all", once([this] {
        for (int s = 1; s < 4; ++s) detach(s);
    }));

    // --- singleplayer with three bots
    add("singleplayer: insert a coin", taps(SDL_SCANCODE_5, 1));
    waitFor("singleplayer: 1 credit", [A] { return A().credits().credits() == 1; });
    add("singleplayer: P1 start", [this] { tapKey(SDL_SCANCODE_1); return true; });
    add("singleplayer: P1 votes battle (start again)", taps(SDL_SCANCODE_1, 1));
    waitFor("singleplayer: 1 human + 3 bots after the join window", [A] {
        const auto& l = A().lineup();
        return A().state() == ArcadeState::Playing && l.mode == players::GameMode::Singleplayer && l.humans == 1 && l.bots == 3 &&
               l.seats[0] == players::SeatKind::Human;
    }, 20);
    waitFor("singleplayer: P1 misses out, the bots play it out", [this, A] {
        drive({P::Spam, P::Idle, P::Idle, P::Idle});
        return A().state() == ArcadeState::GameOver;
    }, 1500);
    add("singleplayer: a bot won", [this, A] {
        const auto& res = A().lastResult();
        check(res && res->winner > 0 && res->lineup.seats[static_cast<std::size_t>(res->winner)] == players::SeatKind::Bot, "no bot winner");
        (void)this;
        return true;
    });
    waitFor("singleplayer: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 10);

    // --- service menu: visit the test pages, change settings, save
    add("service: open with the service key", [this] { tapKey(SDL_SCANCODE_F2); return true; });
    waitFor("service: main page open", [this] { return app_.serviceMenu().isOpen() && app_.serviceMenu().pageTitle() == "service menu"; });
    shot("09_service_menu");
    add("service: select input test", serviceSelect("input test"));
    waitFor("service: input test page", [this] { return app_.serviceMenu().pageTitle() == "input test"; });
    add("service: hold P1 fire", once([] {
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.scancode = SDL_SCANCODE_LCTRL;
        e.key.down = true;
        SDL_PushEvent(&e);
    }));
    add("service: let it register", settle(0.1));
    add("service: input test shows P1 fire held", [this] {
        check(app_.inputSystem().stationHeld(0, input::Action::Fire), "P1 fire not shown as held");
        return true;
    });
    shot("10_input_test");
    add("service: release fire, leave with service key", once([this] {
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_UP;
        e.key.scancode = SDL_SCANCODE_LCTRL;
        e.key.down = false;
        SDL_PushEvent(&e);
        tapKey(SDL_SCANCODE_F2);
    }));
    waitFor("service: back on main", [this] { return app_.serviceMenu().pageTitle() == "service menu"; });
    add("service: select display test", serviceSelect("display test"));
    waitFor("service: display test page", [this] { return app_.serviceMenu().pageTitle() == "display test"; });
    add("service: let it draw", settle(0.2));
    shot("11_display_test");
    add("service: back", [this] { tapKey(SDL_SCANCODE_BACKSPACE); return true; });
    waitFor("service: main again", [this] { return app_.serviceMenu().pageTitle() == "service menu"; });
    add("service: select bot settings", serviceSelect("bot settings"));
    waitFor("service: bot settings page", [this] { return app_.serviceMenu().pageTitle() == "bot settings"; });
    add("service: bots with one player -> 0", taps(SDL_SCANCODE_LEFT, 3));
    add("service: back to main", [this] { tapKey(SDL_SCANCODE_BACKSPACE); return true; });
    waitFor("service: main page", [this] { return app_.serviceMenu().pageTitle() == "service menu"; });
    add("service: select game settings", serviceSelect("game settings"));
    waitFor("service: game settings page", [this] { return app_.serviceMenu().pageTitle() == "game settings"; });
    add("service: tries -> 1", taps(SDL_SCANCODE_LEFT, 2));
    shot("12_service_game_settings");
    add("service: back", [this] { tapKey(SDL_SCANCODE_BACKSPACE); return true; });
    waitFor("service: main", [this] { return app_.serviceMenu().pageTitle() == "service menu"; });
    add("service: save & exit", serviceSelect("save & exit"));
    waitFor("service: closed", [this] { return !app_.serviceMenu().isOpen(); });
    add("service: settings.ini was written", [this] {
        const auto text = config::readFile(app_.paths().settings()).value_or("");
        check(text.find("singleplayer_bots = 0") != std::string::npos, "settings.ini lacks singleplayer_bots = 0");
        check(text.find("tries = 1") != std::string::npos, "settings.ini lacks tries = 1");
        check(text.find("; spindle") == 0, "settings.ini lost its header comment");
        check(app_.currentSettings().bots.singleplayerBots == 0 && app_.currentSettings().gameplay.tries == 1, "settings not applied");
        return true;
    });

    // --- singleplayer with zero bots (T10)
    add("solo: insert a coin", taps(SDL_SCANCODE_5, 1));
    add("solo: P1 start", [this] { tapKey(SDL_SCANCODE_1); return true; });
    add("solo: P1 votes battle (start again)", taps(SDL_SCANCODE_1, 1));
    waitFor("solo: 1 human, 0 bots, singleplayer", [A] {
        const auto& l = A().lineup();
        return A().state() == ArcadeState::Playing && l.mode == players::GameMode::Singleplayer && l.humans == 1 && l.bots == 0;
    }, 20);
    waitFor("solo: clear round 1, then miss", [this, A, M] {
        if (A().state() != ArcadeState::Playing || !M()) return A().state() == ArcadeState::GameOver;
        drive({M()->round() == 1 ? P::Oracle : P::Spam, P::Idle, P::Idle, P::Idle});
        return false;
    }, 120);
    // Fire caught in round 1 can carry into round 2 (the round-end safe) and burn through it, so the
    // mashing may clear one more round before the miss.
    add("solo: ends with no winner after the cleared rounds (T10)", [this, A, M] {
        const auto& res = A().lastResult();
        check(res && res->winner == -1, "solo match declared a winner");
        check(res && res->roundsCleared[0] >= 1 && res->roundsCleared[0] <= 2, std::format("rounds cleared {}", res ? res->roundsCleared[0] : -1));
        check(M() && M()->lastDecision().rule == gameplay::RuleCase::T10, "solo not decided by T10");
        (void)this;
        return true;
    });
    add("let the screen open (13_solo_game_over)", settle(0.6)); // the iris and any intro animation
    shot("13_solo_game_over");
    waitFor("solo: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 10);

    // --- two humans, no bots: T2 (the later failure wins)
    joinTwoKeyboardPlayers("T2");
    waitFor("T2: P1 starts missing early, P2 later", [this, A, M] {
        if (A().state() != ArcadeState::Playing || !M()) return A().state() == ArcadeState::GameOver;
        const double t = M()->roundTime();
        drive({t > 0.3 ? P::Spam : P::Idle, t > 0.9 ? P::Spam : P::Idle, P::Idle, P::Idle});
        return false;
    }, 120);
    add("T2: P2 wins by failing last", [this, A, M] {
        const auto& res = A().lastResult();
        check(M() && M()->field(1).placed() > 0, "P2 never fired");
        check(res && res->winner == 1, std::format("T2 winner {}", res ? res->winner : -9));
        check(M() && M()->lastDecision().rule == gameplay::RuleCase::T2, "not decided by T2");
        (void)this;
        return true;
    });
    waitFor("T2: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 10);

    // --- identical play: T4 sudden death, then T5
    joinTwoKeyboardPlayers("T4");
    waitFor("T4: both miss on the same tick with the same needles", [this, M] {
        if (!M()) {
            check(false, "match ended before sudden death");
            return true;
        }
        drive({P::Spam, P::Spam, P::Idle, P::Idle});
        return (M()->suddenDeath() && M()->phase() == gameplay::MatchPhase::Ready) || M()->over();
    }, 120);
    add("T4: sudden death between P1 and P2", [this, M] {
        if (!M()) return true;
        check(M()->suddenDeath(), "no sudden death");
        check(M()->lastDecision().rule == gameplay::RuleCase::T4, std::format("rule {}", gameplay::ruleCaseName(M()->lastDecision().rule)));
        check(M()->stationInRound(0) && M()->stationInRound(1), "sudden death players wrong");
        return true;
    });
    shot("14_sudden_death");
    waitFor("T5: P1 clears the sudden-death round, P2 misses", [this, A] {
        if (A().state() != ArcadeState::Playing) return A().state() == ArcadeState::GameOver;
        drive({P::Oracle, P::Spam, P::Idle, P::Idle});
        return false;
    }, 120);
    add("T5: P1 wins the sudden death", [this, A, M] {
        const auto& res = A().lastResult();
        check(res && res->winner == 0, std::format("T5 winner {}", res ? res->winner : -9));
        check(M() && M()->lastDecision().rule == gameplay::RuleCase::T5, "not decided by T5");
        (void)this;
        return true;
    });
    waitFor("T5: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 10);

    // --- touch (phones and tablets; works on any touch screen)
    const auto norm = [this](float px, float py) {
        const auto& l = app_.layout();
        return std::pair<float, float>{px / l.width, py / l.height};
    };
    const auto columnPoint = [this](int station) {
        const auto& l = app_.layout();
        const auto& c = l.columns[static_cast<std::size_t>(station)];
        return std::pair<float, float>{(c.x + c.w * 0.5f) / l.width, (c.y + c.h * 0.6f) / l.height};
    };
    add("touch: hold a finger on the hidden top-left corner", once([this] { fingerEvent(SDL_EVENT_FINGER_DOWN, 900, 0.02f, 0.03f); }));
    waitFor("touch: after 3 seconds the service menu opens with touch controls", [this] {
        return app_.serviceMenu().isOpen() && app_.serviceMenu().touchMode() && app_.serviceMenu().backButton().w > 0.0f;
    }, 900);
    add("touch: lift the finger", once([this] { fingerEvent(SDL_EVENT_FINGER_UP, 900, 0.02f, 0.03f); }));
    // Wait for a frame of the new page (a slow emulator can run many ticks before it draws one).
    waitFor("touch: the menu has drawn its rows", [this] { return app_.serviceMenu().rowPoint(1).has_value(); }, 5);
    add("touch: tap the second row", once([this, norm] {
        if (auto pt = app_.serviceMenu().rowPoint(1)) {
            const auto [x, y] = norm(pt->x, pt->y);
            tapScreen(x, y);
        } else {
            check(false, "second row not on screen");
        }
    }));
    waitFor("touch: the second row is selected", [this] { return app_.serviceMenu().selectedIndex() == 1; }, 5);
    add("touch: tap back", once([this, norm] {
        const auto& b = app_.serviceMenu().backButton();
        const auto [x, y] = norm(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
        tapScreen(x, y);
    }));
    waitFor("touch: back moves to save & exit", [this] { return app_.serviceMenu().selectedLabel() == "save & exit"; }, 5);
    waitFor("touch: the menu has drawn again", [this] { return app_.serviceMenu().rowPoint(app_.serviceMenu().selectedIndex()).has_value(); }, 5);
    add("touch: tap save & exit", once([this, norm] {
        if (auto pt = app_.serviceMenu().rowPoint(app_.serviceMenu().selectedIndex())) {
            const auto [x, y] = norm(pt->x, pt->y);
            tapScreen(x, y);
        } else {
            check(false, "save & exit not on screen");
        }
    }));
    waitFor("touch: the menu closes", [this] { return !app_.serviceMenu().isOpen(); }, 5);
    add("touch: start from empty high score tables", once([this] { app_.arcadeMachine().highScores().clearAll(); }));
    add("touch: insert a coin", taps(SDL_SCANCODE_5, 1));
    waitFor("touch: 1 credit", [A] { return A().credits().credits() == 1; });
    add("touch: tap station 2's column", once([this, columnPoint] {
        const auto [x, y] = columnPoint(1);
        tapScreen(x, y);
    }));
    waitFor("touch: station 2 joined", [A] { return A().state() == ArcadeState::Vote && A().joined()[1]; }, 5);
    add("touch: tap the middle of the column to vote battle", once([this, columnPoint] {
        const auto [x, y] = columnPoint(1);
        tapScreen(x, y);
    }));
    waitFor("touch: one human playing at station 2", [A] {
        return A().state() == ArcadeState::Playing && A().lineup().humans == 1 && A().lineup().seats[1] == players::SeatKind::Human &&
               A().currentMode() == gameplay::ModeId::Battle;
    }, 15);
    waitFor("touch: the round starts", [M] { return M() && M()->phase() == gameplay::MatchPhase::Playing; }, 10);
    add("touch: remember station 2's needles", once([this, M] { touchNeedles_ = M()->field(1).needlesLeft(); }));
    add("touch: a tap on the far side of the screen fires station 2's needle", once([this] { tapScreen(0.9f, 0.5f); }));
    waitFor("touch: station 2 launched a needle", [this, M] { return M() && M()->field(1).needlesLeft() < touchNeedles_; }, 5);
    shot("17_touch_play");
    waitFor("touch: keep tapping until the match is over", [this, A] {
        if (A().state() == ArcadeState::Playing && tick_ % 3 == 0) tapScreen(0.5f, 0.5f);
        return A().state() == ArcadeState::GameOver || A().state() == ArcadeState::Initials;
    }, 120);
    add("touch: a high score - the screen splits into left / shoot / right", [this, A] {
        check(A().state() == ArcadeState::Initials && A().entering(1), "station 2 is not shooting initials");
        return true;
    });
    const auto tapSeq = [this](std::vector<float> xs) {
        auto i = std::make_shared<std::size_t>(0);
        return [this, xs, i] {
            if (*i >= xs.size()) return true;
            if (tick_ % 6 == 0) tapScreen(xs[(*i)++], 0.55f);
            return false;
        };
    };
    add("touch: shoot A, tap right, shoot B", tapSeq({0.5f, 0.9f, 0.5f}));
    add("touch: let it draw", settle(0.3));
    add("touch: station 2 typed AB", [this, A] {
        check(A().entry(1) && A().entry(1)->typed() == "AB", std::format("typed '{}'", A().entry(1) ? A().entry(1)->typed() : "-"));
        return true;
    });
    shot("22_touch_initials");
    add("touch: tap left twice to end, shoot it", tapSeq({0.1f, 0.1f, 0.5f}));
    waitFor("touch: saved, then the results", [A] { return A().state() == ArcadeState::GameOver; }, 10);
    waitFor("touch: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 10);

    // --- a tied vote spins the wheel
    add("wheel: P2 uses the keyboard", [this] {
        ctl_[1] = Controller{};
        ctl_[1].kind = CtlKind::Keyboard;
        ctl_[1].fireKey = SDL_SCANCODE_A;
        ctl_[1].startKey = SDL_SCANCODE_2;
        return true;
    });
    add("wheel: insert 2 coins", taps(SDL_SCANCODE_5, 2));
    waitFor("wheel: 2 credits", [A] { return A().credits().credits() == 2; });
    add("wheel: P1 and P2 join", taps(SDL_SCANCODE_1, 1));
    add("wheel: P2 joins", taps(SDL_SCANCODE_2, 1));
    waitFor("wheel: both in", [A] { return A().state() == ArcadeState::Vote && A().joined()[0] && A().joined()[1]; }, 5);
    add("wheel: P1 votes battle, P2 turns right (K) to marathon and votes", taps(SDL_SCANCODE_LCTRL, 1));
    add("wheel: P2 right", taps(SDL_SCANCODE_K, 1));
    add("wheel: P2 votes", taps(SDL_SCANCODE_A, 1));
    waitFor("wheel: one vote each - the wheel spins", [A] { return A().votePhase() == arcade::VotePhase::Spin && A().votePhaseTime() > 1.4; }, 15);
    add("wheel: two slices, battle and marathon", [this, A] {
        check(A().wheel().size() == 2, std::format("{} slices", A().wheel().size()));
        return true;
    });
    shot("24_wheel");
    waitFor("wheel: it stops on one of them and its card shows", [A] {
        return A().votePhase() == arcade::VotePhase::Intro &&
               (A().chosenMode() == gameplay::ModeId::Battle || A().chosenMode() == gameplay::ModeId::Marathon);
    }, 10);
    waitFor("wheel: that mode is played", [A] {
        return A().state() == ArcadeState::Playing && (A().currentMode() == gameplay::ModeId::Battle || A().currentMode() == gameplay::ModeId::Marathon);
    }, 10);
    waitFor("wheel: both crash out quickly", [this, A] {
        if (A().state() == ArcadeState::Playing) drive({P::Spam, P::Spam, P::Idle, P::Idle});
        return A().state() == ArcadeState::GameOver || A().state() == ArcadeState::Attract;
    }, 240);
    waitFor("wheel: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 30);

    // --- 1.2: twelve cards, a boss round and the new rings (a solo battle that starts at round 10)
    add("boss: matches start at round 10", once([A] {
        config::Settings s = A().settings();
        s.gameplay.startRound = 10;
        A().applySettings(s);
    }));
    add("boss: insert a coin", taps(SDL_SCANCODE_5, 1));
    waitFor("boss: 1 credit", [A] { return A().credits().credits() == 1; });
    add("boss: P1 start", [this] { tapKey(SDL_SCANCODE_1); return true; });
    waitFor("boss: the vote screen", [A] { return A().state() == ArcadeState::Vote && A().joined()[0]; }, 5);
    add("boss: let the cards draw", settle(0.4));
    add("boss: twelve cards to vote for", [this, A] {
        check(A().vote().modes().size() == gameplay::kVoteModeCount, std::format("{} cards", A().vote().modes().size()));
        return true;
    });
    shot("32_vote_12");
    add("boss: P1 votes battle (start again)", taps(SDL_SCANCODE_1, 1));
    waitFor("boss: round 10 gets ready - a boss round", [M] { return M() && M()->round() == 10 && M()->phase() == gameplay::MatchPhase::Ready && M()->phaseTime() > 0.3; }, 30);
    add("boss: it is a boss round", [this, M] {
        check(M()->bossRound(), "round 10 of battle is not a boss round");
        check(M()->field(0).pickups().empty(), "a boss round has rings");
        return true;
    });
    shot("30_boss_round");
    waitFor("boss: play starts", [M] { return M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 0.2; }, 10);
    add("rings: a magnet and a twin on P1's circle, both armed (test hook)", once([A] {
        if (auto* m = A().matchForTest()) m->newRingsForTest(0);
    }));
    add("rings: let them draw", settle(0.3));
    add("rings: P1 has both rings on the circle and armed", [this, M] {
        const auto& f = M()->field(0);
        int magnets = 0, twins = 0;
        for (const auto& r : f.pickups()) {
            magnets += r.pickup.kind == gameplay::PowerupKind::Magnet ? 1 : 0;
            twins += r.pickup.kind == gameplay::PowerupKind::Twin ? 1 : 0;
        }
        check(magnets == 1 && twins == 1, std::format("{} magnet(s), {} twin(s)", magnets, twins));
        check(f.magnetArmed() && f.twinArmed(), "the rings are not armed");
        return true;
    });
    shot("31_new_rings");
    add("boss: back to the usual first round", once([A] {
        config::Settings s = A().settings();
        s.gameplay.startRound = 1;
        A().applySettings(s);
    }));
    waitFor("boss: P1 crashes out", [this, A] {
        if (A().state() == ArcadeState::Playing) drive({P::Spam, P::Idle, P::Idle, P::Idle});
        return A().state() == ArcadeState::GameOver || A().state() == ArcadeState::Attract || A().state() == ArcadeState::Initials;
    }, 120);
    waitFor("boss: back to attract", [A] { return A().state() == ArcadeState::Attract; }, 120);

    // --- 1.2: the level editor - make a level, test play it, save the pack, hand it to the gauntlet
    using Row = menus::LevelEditorScreen::Row;
    auto E = [this]() -> menus::LevelEditorScreen& { return app_.levelEditor(); };
    add("editor: open it (as the service menu's row does)", once([this] { app_.openLevelEditor(); }));
    add("editor: open on a fresh one-level pack", [this, E] {
        check(E().isOpen(), "the editor did not open");
        check(E().editor().levelCount() == 1 && E().editor().level().prepins.empty(), "the editor did not start empty");
        return true;
    });
    add("editor: place a pin (fire)", taps(SDL_SCANCODE_LCTRL, 1));
    add("editor: turn right (D, 20 presses)", taps(SDL_SCANCODE_D, 20));
    add("editor: place a pin", taps(SDL_SCANCODE_LCTRL, 1));
    add("editor: turn right again (D, 40 presses)", taps(SDL_SCANCODE_D, 40));
    add("editor: place a third pin", taps(SDL_SCANCODE_LCTRL, 1));
    add("editor: three pins, spread out, and the level is playable", [this, E] {
        const auto& l = E().editor().level();
        check(l.prepins.size() == 3, std::format("{} pins", l.prepins.size()));
        check(!E().editor().problem().has_value(), E().editor().problem().value_or(""));
        return true;
    });
    add("editor: the ring tool (tool row, menu right)", once([E] { E().selectRow(Row::Tool); }));
    add("editor: menu right", taps(SDL_SCANCODE_RIGHT, 1));
    add("editor: aim between the pins and place a gold ring", once([E] {
        E().editor().setCursor(250.0 * gameplay::geom::kPi / 180.0);
        E().editor().stepRingKind(7); // shield -> gold
    }));
    add("editor: fire places it", taps(SDL_SCANCODE_LCTRL, 1));
    add("editor: needles row, two more", once([E] { E().selectRow(Row::Needles); }));
    add("editor: menu right twice", taps(SDL_SCANCODE_RIGHT, 2));
    add("editor: a ring and eight needles", [this, E] {
        const auto& l = E().editor().level();
        check(l.pickups.size() == 1 && l.pickups[0].kind == gameplay::PowerupKind::Gold, std::format("{} ring(s)", l.pickups.size()));
        check(l.launchCount == 8, std::format("{} needles", l.launchCount));
        return true;
    });
    add("editor: let it draw", settle(0.3));
    shot("33_editor");
    add("editor: test play (row, select)", once([E] { E().selectRow(Row::TestPlay); }));
    add("editor: select", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("editor: the level plays, P1 alone", [E, A] { return E().testPlaying() && A().state() == ArcadeState::Playing && A().lineup().humans == 1; }, 5);
    waitFor("editor: a second of play", [this, M] {
        if (M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 1.0;
    }, 20);
    shot("34_editor_test_play");
    waitFor("editor: P1 clears it and comes back to the editor", [this, A, E] {
        if (A().state() == ArcadeState::Playing && A().match() && A().match()->phase() == gameplay::MatchPhase::Playing)
            drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return !E().testPlaying();
    }, 90);
    add("editor: it says the level was cleared, and nothing was counted", [this, A, E] {
        check(E().isOpen() && E().message().find("cleared") != std::string::npos, "message: " + E().message());
        check(A().state() == ArcadeState::Attract, "not back on attract behind the editor");
        return true;
    });
    add("editor: save (row, select)", once([E] { E().selectRow(Row::Save); }));
    add("editor: select", taps(SDL_SCANCODE_RETURN, 1));
    add("editor: packs/my-pack.pack was written and loads back", [this, E] {
        const auto text = config::readFile(app_.paths().pack("my-pack"));
        check(text.has_value(), "no packs/my-pack.pack");
        std::string err;
        const auto pack = text ? gameplay::parseLevelPack(*text, gameplay::defaultLimits(), &err) : std::nullopt;
        check(pack && pack->levels.size() == 1 && pack->levels[0].prepins.size() == 3, "the saved pack does not load back: " + err);
        check(!E().editor().dirty(), "still marked unsaved");
        return true;
    });
    add("editor: play it in the gauntlet (row, select)", once([E] { E().selectRow(Row::UseInGauntlet); }));
    add("editor: select", taps(SDL_SCANCODE_RETURN, 1));
    add("editor: the gauntlet now plays my pack", [this, A] {
        check(A().gauntletPack().name == "my pack", "gauntlet pack: " + A().gauntletPack().name);
        check(app_.currentSettings().modes.gauntletPack == "my-pack", "settings: " + app_.currentSettings().modes.gauntletPack);
        return true;
    });
    add("editor: exit (row, select)", once([E] { E().selectRow(Row::Exit); }));
    add("editor: select", taps(SDL_SCANCODE_RETURN, 1));
    add("editor: closed", [this, E] {
        check(!E().isOpen(), "the editor is still open");
        return true;
    });

    // --- 1.2.1: colour themes, needle skins and the achievement pop-up
    // Each theme is shown with a needle skin, so every skin appears on a circle somewhere. Platinum (every
    // medal platinum) and curtain call (goodbye, spindle: the credits watched to the end) are shown at the
    // very end of the run, where earning everything upsets nothing.
    struct ThemeLook {
        render::ThemeId theme;
        render::NeedleSkin skin;
    };
    using render::NeedleSkin;
    using render::ThemeId;
    static constexpr std::array<ThemeLook, render::kThemeCount - 2> kLooks{{
        {ThemeId::Classic, NeedleSkin::Classic},
        {ThemeId::Midnight, NeedleSkin::Neon},
        {ThemeId::Paper, NeedleSkin::Classic},
        {ThemeId::Sunset, NeedleSkin::Gold},
        {ThemeId::Phosphor, NeedleSkin::Neon},
        {ThemeId::Festive, NeedleSkin::CandyCane},
        {ThemeId::Spindle, NeedleSkin::Gold},
    }};
    const auto wear = [A](ThemeLook look) {
        return [A, look] {
            config::Settings s = A().settings();
            s.appearance.theme = look.theme;
            s.appearance.needleSkin = look.skin;
            A().applySettings(s);
            return true;
        };
    };
    const auto everyTheme = [this, wear, shot](const std::string& suffix) {
        for (const ThemeLook& look : kLooks) {
            const std::string key(render::themeKey(look.theme));
            add(std::format("themes: {} with {} needles", key, render::needleSkinKey(look.skin)), [this, wear, look] {
                wear(look)();
                check(app_.arcadeMachine().theme() == look.theme && app_.arcadeMachine().needleSkin() == look.skin,
                      std::format("drawing {} / {}", render::themeKey(app_.arcadeMachine().theme()), render::needleSkinKey(app_.arcadeMachine().needleSkin())));
                return true;
            });
            shot(std::format("37_themes_{}_{}", key, suffix));
        }
    };
    const auto resize = [this, once, waitFor](int w, int h) {
        add(std::format("themes: the window becomes {} x {}", w, h), once([this, w, h] { SDL_SetWindowSize(app_.display().window(), w, h); }));
        waitFor(std::format("themes: the layout is {} x {}", w, h), [this, w, h] {
            app_.updateLayout(); // the offscreen driver may not send a resize event
            return static_cast<int>(app_.layout().width) == w && static_cast<int>(app_.layout().height) == h;
        }, 5);
    };
    add("themes: a locked theme or skin draws as classic", once([this, A, wear] {
        wear({ThemeId::Spindle, NeedleSkin::Gold})();
        check(A().theme() == ThemeId::Classic && A().needleSkin() == NeedleSkin::Classic, "spindle / gold drawn before they were earned");
    }));
    add("themes: purple patch and six figures earned quietly, a boss rush cleared, christmas on", once([A] {
        A().progress().earn(arcade::Achievement::PurplePatch);
        A().progress().earn(arcade::Achievement::SixFigures);
        A().progress().addBossRushClear();
        A().setChristmasActive(true);
    }));
    add("themes: every theme and needle skin is on offer", [this, A] {
        for (std::size_t i = 0; i < render::kThemeCount; ++i)
            if (static_cast<ThemeId>(i) != ThemeId::Platinum && static_cast<ThemeId>(i) != ThemeId::CurtainCall)
                check(A().progress().themeAvailable(static_cast<ThemeId>(i), true), std::format("theme {} locked", i));
        check(!A().progress().themeAvailable(ThemeId::Platinum, true), "platinum open before every medal is platinum");
        check(!A().progress().themeAvailable(ThemeId::CurtainCall, true), "curtain call open before the credits were watched");
        for (std::size_t i = 0; i < render::kNeedleSkinCount; ++i)
            check(A().progress().skinAvailable(static_cast<NeedleSkin>(i), true), std::format("skin {} locked", i));
        return true;
    });
    joinTwoKeyboardPlayers("themes");
    waitFor("themes: play until both circles carry needles", [this, M] {
        if (M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Oracle, P::Idle, P::Idle});
        return M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 0.8 && M()->field(0).attachedAngles().size() >= 3 &&
               M()->field(1).attachedAngles().size() >= 3;
    }, 30);
    everyTheme("match");
    // A phone or tablet's window is its screen and cannot be resized; there the "match" shots already
    // are the phone layout. On desktop the window plays a phone's 19.5:9.
    if constexpr (!platform::kMobile) {
        resize(1560, 720);
        everyTheme("phone");
        resize(1280, 720);
    }
    // The app icon follows the theme drawn once it has held for a moment (render/AppIcon); on phones the
    // self-test keeps the real icon still (platform::setAppIconSwitching), the choice is checked all the same.
    const auto iconIs = [this, M](std::string want) {
        return [this, M, want] {
            if (M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Oracle, P::Idle, P::Idle});
            return app_.appIcon() && *app_.appIcon() == want;
        };
    };
    const auto themeIcon = [A](bool on) {
        return [A, on] {
            config::Settings s = A().settings();
            s.appearance.themeIcon = on;
            A().applySettings(s);
            return true;
        };
    };
    add("app icon: midnight", wear(kLooks[1]));
    waitFor("app icon: the icon follows to midnight's", iconIs("midnight"), 5);
    add("app icon: icon follows theme off", themeIcon(false));
    waitFor("app icon: back to the installed icon", iconIs(""), 5);
    add("app icon: icon follows theme on again", themeIcon(true));
    waitFor("app icon: midnight's again", iconIs("midnight"), 5);
    add("app icon: every theme's window icon decodes, and nothing else is one", [this] {
        check(platform::appIconPictureLoads(""), "the installed icon");
        for (std::size_t i = 0; i < render::kThemeCount; ++i) {
            const std::string key(render::themeKey(static_cast<ThemeId>(i)));
            check(platform::appIconPictureLoads(key), key);
        }
        check(!platform::appIconPictureLoads("../flame") && !platform::appIconPictureLoads("Classic"), "a name that is no theme");
        return true;
    });
    add("anim: classic again", wear(kLooks[0]));
    add("anim: P1 earns snowed in and long distance (test hook)", once([A] {
        A().awardAchievement(0, arcade::Achievement::SnowedIn);
        A().awardAchievement(0, arcade::Achievement::LongDistance);
    }));
    const auto toastAt = [this, A, M](arcade::Achievement a, double t) {
        return [this, A, M, a, t] {
            if (M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Oracle, P::Idle, P::Idle});
            const auto& toast = A().toast(0);
            return toast && toast->achievement == a && arcade::ArcadeMachine::kToastSeconds - toast->timeLeft >= t;
        };
    };
    waitFor("anim: the medal is turning over", toastAt(arcade::Achievement::SnowedIn, 0.7), 5);
    shot("38_achievement_anim_flip");
    waitFor("anim: the shine crosses the name", toastAt(arcade::Achievement::SnowedIn, 1.75), 5);
    shot("38_achievement_anim_shine");
    waitFor("anim: the medal flies to the trophy counter", toastAt(arcade::Achievement::SnowedIn, 2.2), 5);
    shot("38_achievement_anim_flight");
    waitFor("anim: the medal has landed on the counter", toastAt(arcade::Achievement::SnowedIn, 2.5), 5);
    shot("38_achievement_anim_land");
    waitFor("anim: long distance comes next at the same station", toastAt(arcade::Achievement::LongDistance, 0.0), 5);
    add("anim: nothing left queued", [this, A] {
        check(A().toastsQueued(0) == 0, std::format("{} still queued", A().toastsQueued(0)));
        return true;
    });
    const auto reduceFlashes = [A](bool on) {
        return [A, on] {
            config::Settings s = A().settings();
            s.accessibility.reduceFlashes = on;
            A().applySettings(s);
            return true;
        };
    };
    add("anim: reduce flashes on, P1 earns unwrapped (test hook)", [A, reduceFlashes] {
        reduceFlashes(true)();
        A().awardAchievement(0, arcade::Achievement::Unwrapped);
        return true;
    });
    waitFor("anim: unwrapped fades in gently, no burst", toastAt(arcade::Achievement::Unwrapped, 0.3), 8);
    shot("38_achievement_anim_gentle");
    add("anim: reduce flashes off", reduceFlashes(false));
    add("icons: each achievement's icon at 512 x 512 (smaller on a small screen)", once([this] { exportAchievementIcons(512); }));
    add("themes: christmas over - festive and candy cane stay, earned by snowed in", [this, A] {
        A().setChristmasActive(false);
        check(A().progress().themeAvailable(ThemeId::Festive, false), "festive locked again");
        check(A().progress().skinAvailable(NeedleSkin::CandyCane, false), "candy cane locked again");
        return true;
    });
    waitFor("themes: both crash out", [this, A] {
        if (A().state() == ArcadeState::Playing) drive({P::Spam, P::Spam, P::Idle, P::Idle});
        return A().state() == ArcadeState::GameOver || A().state() == ArcadeState::Initials || A().state() == ArcadeState::Attract;
    }, 240);
    waitFor("themes: back to the title page", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Title; }, 120);
    add("themes: let the title draw", settle(1.6));
    everyTheme("attract");

    // The pickers: the service menu's video page previews a theme before it is saved.
    add("themes: classic", wear(kLooks[0]));
    add("picker: open the service menu", [this] { tapKey(SDL_SCANCODE_F2); return true; });
    waitFor("picker: main page open", [this] { return app_.serviceMenu().isOpen() && app_.serviceMenu().pageTitle() == "service menu"; });
    add("picker: select video", serviceSelect("video"));
    waitFor("picker: video page", [this] { return app_.serviceMenu().pageTitle() == "video"; });
    const auto moveTo = [this](std::string label) {
        return [this, label] {
            if (app_.serviceMenu().selectedLabel() == label) return true;
            if (tick_ % 3 == 0) tapKey(SDL_SCANCODE_DOWN);
            return false;
        };
    };
    waitFor("picker: down to the theme row", moveTo("theme"), 10);
    add("picker: right twice", taps(SDL_SCANCODE_RIGHT, 2));
    add("picker: let it draw", settle(0.2));
    add("picker: paper is previewed, classic is still what the cabinet draws", [this, A] {
        check(app_.serviceMenu().previewTheme() == ThemeId::Paper, std::format("previewing {}", render::themeKey(app_.serviceMenu().previewTheme())));
        check(A().theme() == ThemeId::Classic, "the theme changed before it was saved");
        return true;
    });
    shot("37_themes_picker");
    waitFor("picker: down to the needles row", moveTo("needles"), 10);
    add("picker: right once", taps(SDL_SCANCODE_RIGHT, 1));
    add("picker: let it draw", settle(0.2));
    shot("37_themes_picker_needles");
    waitFor("picker: down to the app icon row", moveTo("app icon"), 10);
    add("picker: the app icon follows the theme", [this] {
        check(app_.serviceMenu().selectedValue() == "follows the theme", "shows " + app_.serviceMenu().selectedValue());
        return true;
    });
    add("picker: right switches it to the default icon", taps(SDL_SCANCODE_RIGHT, 1));
    add("picker: the row says so", [this] {
        check(app_.serviceMenu().selectedValue() == "default", "shows " + app_.serviceMenu().selectedValue());
        return true;
    });
    add("picker: back to the main page", [this] { tapKey(SDL_SCANCODE_F2); return true; });
    waitFor("picker: on the main page", [this] { return app_.serviceMenu().pageTitle() == "service menu"; });
    add("picker: exit without saving", serviceSelect("exit without saving"));
    waitFor("picker: closed, the cabinet still draws classic", [this, A] { return !app_.serviceMenu().isOpen() && A().theme() == ThemeId::Classic; }, 5);

    // The same screen in a phone-shaped window (20:9), then back to the size it had. Desktop only: on a
    // phone or a simulator the window is the screen and cannot be resized.
    const auto phoneShot = [&](const std::string& name) { // [&]: nothing is used on a phone
        if constexpr (!platform::kMobile) {
            static constexpr int kPhoneW = 1200, kPhoneH = 540; // static: MSVC makes lambdas capture a local constexpr
            auto before = std::make_shared<std::pair<int, int>>(0, 0);
            // The layout is in pixels (a high-density screen doubles them): compare shapes, not sizes.
            const auto shaped = [this](int w, int h) {
                const auto& l = app_.layout();
                return l.height > 0.0f && std::abs(l.width / l.height - static_cast<float>(w) / static_cast<float>(h)) < 0.01f;
            };
            add(name + ": a phone-shaped window", once([this, before] {
                SDL_GetWindowSize(app_.display().window(), &before->first, &before->second);
                SDL_SetWindowSize(app_.display().window(), kPhoneW, kPhoneH);
            }));
            waitFor(name + ": the layout follows", [shaped] { return shaped(kPhoneW, kPhoneH); }, 3);
            add(name + ": let it draw", settle(0.2));
            shot(name);
            add(name + ": the window as it was", once([this, before] { SDL_SetWindowSize(app_.display().window(), before->first, before->second); }));
            waitFor(name + ": the layout is back", [shaped, before] { return shaped(before->first, before->second); }, 3);
        }
    };
    const auto labels = [](const menus::MenuPage& page) {
        std::string out;
        for (const auto& item : page.items()) out += (out.empty() ? "" : ", ") + item.label;
        return out;
    };

    // --- 1.2.1: the pause menu over a solo coin game
    add("pause: insert a coin", taps(SDL_SCANCODE_5, 1));
    waitFor("pause: 1 credit", [A] { return A().credits().credits() == 1; });
    add("pause: P1 start", [this] { tapKey(SDL_SCANCODE_1); return true; });
    waitFor("pause: the vote screen", [A] { return A().state() == ArcadeState::Vote && A().joined()[0]; }, 5);
    add("pause: P1 votes battle (start again)", taps(SDL_SCANCODE_1, 1));
    waitFor("pause: a second of play", [this, M] {
        if (M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 1.0;
    }, 30);
    add("pause: the pause key (P)", taps(SDL_SCANCODE_P, 1));
    waitFor("pause: the menu opens over the match", [this, A] { return app_.pauseMenu().isOpen() && A().suspended(); }, 5);
    auto pausedAt = std::make_shared<double>(0.0);
    add("pause: note the round clock", once([M, pausedAt] { *pausedAt = M() ? M()->roundTime() : 0.0; }));
    add("pause: let the card and its rows come in", settle(0.5));
    add("pause: a coin game offers no restart, and the match stands still", [this, M, pausedAt, labels] {
        const std::string rows = labels(app_.pauseMenu().menu());
        check(rows == "resume, options, how to play, quit to title", "rows: " + rows);
        check(M() && M()->roundTime() == *pausedAt, "the match moved while paused");
        return true;
    });
    shot("35_pause_menu");
    phoneShot("35_pause_menu_phone");
    add("pause: P again resumes", taps(SDL_SCANCODE_P, 1));
    waitFor("pause: the menu closes and the count starts", [this, A] { return !app_.pauseMenu().isOpen() && A().resuming(); }, 5);
    add("pause: let the count reach 2", settle(0.75));
    add("pause: counting 3-2-1, the match still waiting", [this, A, M, pausedAt] {
        check(A().resumeCount() == 2, std::format("count {}", A().resumeCount()));
        check(M() && M()->roundTime() == *pausedAt, "the match moved during the count");
        return true;
    });
    shot("35_pause_resume");
    waitFor("pause: after the count the match moves again", [A, M, pausedAt] { return !A().resuming() && M() && M()->roundTime() > *pausedAt; }, 5);
    add("pause: pause again", taps(SDL_SCANCODE_P, 1));
    waitFor("pause: the menu is open", [this] { return app_.pauseMenu().isOpen(); }, 5);
    add("pause: down to options", taps(SDL_SCANCODE_DOWN, 1));
    add("pause: open options", taps(SDL_SCANCODE_RETURN, 1));
    add("pause: the options end with the theme row", [this, labels] {
        const std::string rows = labels(app_.pauseMenu().menu());
        check(app_.pauseMenu().page() == arcade::PausePage::Options && rows.ends_with("player colours, theme, icon follows theme, back"), "rows: " + rows);
        return true;
    });
    add("pause: up three times (wrapping) to the theme row", taps(SDL_SCANCODE_UP, 3));
    add("pause: right previews midnight", taps(SDL_SCANCODE_RIGHT, 1));
    add("pause: let the card and its rows come in", settle(0.5));
    add("pause: midnight drawn while the menu is open, not saved yet", [this, A] {
        check(app_.pauseMenu().shownTheme() == render::ThemeId::Midnight, std::format("row shows {}", render::themeKey(app_.pauseMenu().shownTheme())));
        check(A().theme() == render::ThemeId::Classic, "the theme was saved before the menu closed");
        return true;
    });
    shot("35_pause_options");
    add("pause: left, back to classic", taps(SDL_SCANCODE_LEFT, 1));
    add("pause: back to the main page", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("pause: on the main page, resume selected", [this] {
        return app_.pauseMenu().page() == arcade::PausePage::Main && app_.pauseMenu().menu().selected() == 0;
    }, 3);
    add("pause: up wraps to quit to title", taps(SDL_SCANCODE_UP, 1));
    add("pause: select asks first", taps(SDL_SCANCODE_RETURN, 1));
    add("pause: a confirm page that starts on no", [this] {
        const auto& p = app_.pauseMenu();
        check(p.page() == arcade::PausePage::ConfirmQuit && p.menu().selected() == 1, "not asking, or not on no");
        return true;
    });
    add("pause: up to yes", taps(SDL_SCANCODE_UP, 1));
    add("pause: select quits", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("pause: back on attract, the game left behind", [this, A] { return A().state() == ArcadeState::Attract && !app_.pauseMenu().isOpen(); }, 5);

    // --- 1.2.1: practice mode - the setup, the aim guide, its pause rows, and nothing recorded
    struct Records {
        arcade::Bookkeeping books;
        std::string progress, scores;
    };
    auto records = std::make_shared<Records>();
    add("practice: note the records", once([A, records] {
        records->books = A().bookkeeping();
        records->progress = A().progress().serialize();
        records->scores = A().highScores().serialize();
    }));
    add("practice: open the setup (as the gear row and Shift+P do on free play)", once([this] { app_.openPractice(); }));
    add("practice: the setup opens on start, with the packs", [this] {
        const auto& pm = app_.practiceMenu();
        check(pm.isOpen(), "the practice setup did not open");
        check(pm.menu().items()[static_cast<std::size_t>(pm.menu().selected())].label == "start", "not on start");
        check(pm.packs().size() == 2 && pm.packs()[0].file == "starter" && pm.packs()[1].file == "my-pack",
              std::format("{} pack(s)", pm.packs().size()));
        return true;
    });
    add("practice: up to the round row", taps(SDL_SCANCODE_UP, 6));
    add("practice: round 3 (right twice)", taps(SDL_SCANCODE_RIGHT, 2));
    add("practice: round 3 chosen", [this] {
        check(app_.practiceMenu().setup().round == 3, std::format("round {}", app_.practiceMenu().setup().round));
        return true;
    });
    add("practice: back down to start", taps(SDL_SCANCODE_DOWN, 6));
    add("practice: start", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("practice: round 3 plays, P1 alone", [this, A, M] {
        return A().practicing() && A().state() == ArcadeState::Playing && !app_.practiceMenu().isOpen() && A().lineup().humans == 1 && M() &&
               M()->round() == 3;
    }, 5);
    waitFor("practice: a moment of play, the aim guide showing", [this, M] {
        if (M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 1.2 && M()->field(0).placed() > 0;
    }, 30);
    add("practice: the panel counts the throws", [this, A] {
        check(A().practiceRoundStats().throws > 0 && A().practiceRoundStats().attempts > 0,
              std::format("{} throws in {} attempts", A().practiceRoundStats().throws, A().practiceRoundStats().attempts));
        return true;
    });
    shot("36_practice_play");
    add("practice: pause (P)", taps(SDL_SCANCODE_P, 1));
    waitFor("practice: the pause menu is open", [this] { return app_.pauseMenu().isOpen(); }, 5);
    add("practice: let it come in", settle(0.5));
    add("practice: the practice rows", [this, labels] {
        const std::string rows = labels(app_.pauseMenu().menu());
        check(rows == "resume, restart round, previous round, next round, aim guide, slow motion, options, how to play, end practice", "rows: " + rows);
        return true;
    });
    // Taps the middle of the pause menu row with this label, where the last frame drew it.
    const auto tapPauseRow = [this](std::string label) {
        return [this, label] {
            bool found = false;
            for (const auto& h : app_.pauseHits_)
                if (app_.pauseMenu().menu().items()[static_cast<std::size_t>(h.index)].label == label) {
                    tapScreen((h.x0 + h.x1) * 0.5f / app_.layout().width, (h.y0 + h.y1) * 0.5f / app_.layout().height);
                    found = true;
                }
            check(found, "no " + label + " row on screen");
            return true;
        };
    };
    add("practice: tap the slow motion row", tapPauseRow("slow motion"));
    add("practice: let the tap land", settle(0.1));
    add("practice: slow motion is on", [this, A] {
        check(A().practice().slowMotion && app_.pauseMenu().slowMotion(), "the tap did not turn slow motion on");
        return true;
    });
    shot("36_practice_paused");
    add("practice: let the menu draw again", settle(0.1));
    add("practice: tap end practice", tapPauseRow("end practice"));
    waitFor("practice: the setup comes back with the session", [this, A] {
        return app_.practiceMenu().isOpen() && app_.practiceMenu().last().has_value() && A().state() == ArcadeState::Attract;
    }, 5);
    add("practice: it remembers the round and the toggles", [this] {
        const auto& s = app_.practiceMenu().setup();
        check(s.round >= 3 && s.slowMotion && s.aimGuide, std::format("round {}", s.round));
        return true;
    });
    add("practice: let it draw", settle(0.4));
    shot("36_practice");
    phoneShot("36_practice_phone");
    add("practice: back closes it", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("practice: closed, on attract", [this, A] { return !app_.practiceMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);
    add("practice: nothing was recorded (no game, score, progress or achievement)", [this, A, records] {
        check(A().bookkeeping() == records->books, "bookkeeping changed");
        check(A().progress().serialize() == records->progress, "progress changed");
        check(A().highScores().serialize() == records->scores, "high scores changed");
        return true;
    });

    // --- 1.2.1: Christmas (docs/RULES.md "Christmas"). Everything above ran with the event off; here the
    // test hook switches it on with eleven advent doors open, whatever today's date is.
    static constexpr int kDoorsOpen = 11;
    auto triesBefore = std::make_shared<int>(0);
    add("christmas: on (test hook), the looks never picked, eleven doors open, 3 tries", once([this, A, triesBefore] {
        config::Settings s = app_.currentSettings();
        *triesBefore = s.gameplay.tries;
        s.gameplay.tries = 3; // P2 loses one in round 1 and plays on
        s.appearance.picked = false;
        s.appearance.theme = ThemeId::Classic;
        s.appearance.needleSkin = NeedleSkin::Classic;
        app_.commitSettings(s);
        A().setChristmasActive(true);
        A().setAdventDoorsOpen(kDoorsOpen);
    }));
    add("christmas: the cabinet dresses up - festive, candy canes, festive music", [this, A] {
        check(A().theme() == ThemeId::Festive && A().needleSkin() == NeedleSkin::CandyCane,
              std::format("drawing {} / {}", render::themeKey(A().theme()), render::needleSkinKey(A().needleSkin())));
        check(A().state() != ArcadeState::Attract || A().musicCue().scene == audio::MusicScene::Festive, "the attract music is not festive");
        return true;
    });
    waitFor("christmas: the holidays card comes round", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Holidays; },
            150);
    add("christmas: let the greeting drop in", settle(1.6));
    shot("39_christmas_attract");
    phoneShot("39_christmas_attract_phone");
    joinTwoKeyboardPlayers("christmas");
    add("christmas: a christmas match, presents among the rings", [this, M] {
        const gameplay::Match* m = M();
        check(m && m->config().christmas, "the match is not a christmas one");
        check(m && std::ranges::find(m->ringKinds(), gameplay::PowerupKind::Present) != m->ringKinds().end(), "no presents among the rings");
        return true;
    });
    waitFor("christmas: round 2 under way, someone wears the crown", [this, A, M] {
        const gameplay::Match* m = A().state() == ArcadeState::Playing ? M() : nullptr; // never the attract demo's
        if (m && m->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, m->round() >= 2 ? P::Oracle : P::Spam, P::Idle, P::Idle});
        return m && m->round() >= 2 && m->phase() == gameplay::MatchPhase::Playing && m->roundTime() > 0.8 && m->crownHolder() >= 0 &&
               m->field(0).attachedAngles().size() >= 3;
    }, 180);
    add("christmas: a present on each circle (test hook)", once([A] {
        if (auto* m = A().matchForTest()) {
            m->presentForTest(0);
            m->presentForTest(1);
        }
    }));
    add("christmas: let them draw", settle(0.3));
    add("christmas: P1's circle holds a wrapped present", [this, A, M] {
        check(A().state() == ArcadeState::Playing && A().lineup().humans == 2, "not the players' match");
        int presents = 0;
        for (const auto& p : M()->field(0).pickups()) presents += p.pickup.kind == gameplay::PowerupKind::Present && !p.claimed ? 1 : 0;
        check(presents >= 1, "no present on P1's circle");
        return true;
    });
    shot("39_christmas_match");
    phoneShot("39_christmas_match_phone");
    // A two-player coin game cannot be paused (RULES "Pause"): both crash out instead.
    waitFor("christmas: both crash out", [this, A] {
        if (A().state() == ArcadeState::Playing) drive({P::Spam, P::Spam, P::Idle, P::Idle});
        return A().state() == ArcadeState::GameOver || A().state() == ArcadeState::Initials || A().state() == ArcadeState::Attract;
    }, 240);
    waitFor("christmas: back to the title page", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Title; }, 120);

    // The advent calendar: a free game like practice, so free play; ten doors played before.
    add("advent: free play", once([this] {
        config::Settings s = app_.currentSettings();
        s.arcade.freePlay = true;
        app_.commitSettings(s);
    }));
    add("advent: doors 2 to 10 played before (quietly), all but 4 and 8 cleared", once([A] {
        for (int d = 2; d < kDoorsOpen; ++d) (void)A().progress().recordDoor(d, 300 + 70 * d, d != 4 && d != 8);
    }));
    add("advent: on offer (the C key and the gear row)", [this] {
        check(app_.adventAvailable(), "the advent calendar is not available");
        return true;
    });
    add("advent: C opens the calendar", taps(SDL_SCANCODE_C, 1));
    waitFor("advent: open on door 11, the newest", [this] { return app_.adventMenu().isOpen() && app_.adventMenu().selected() == kDoorsOpen; }, 5);
    add("advent: let the doors come in", settle(0.8));
    shot("40_advent");
    phoneShot("40_advent_phone");
    // Door 1 hangs top middle, door 11 second from the left in the fourth row: up 3, right 1.
    add("advent: up three doors", taps(SDL_SCANCODE_UP, 3));
    add("advent: right one door", taps(SDL_SCANCODE_RIGHT, 1));
    add("advent: on door 1, not played yet", [this, A] {
        check(app_.adventMenu().selected() == 1, std::format("on door {}", app_.adventMenu().selected()));
        check(A().progress().door(1).best == 0 && !A().progress().door(1).cleared, "door 1 was played");
        return true;
    });
    add("advent: enter plays door 1", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("advent: door 1 plays - P1 alone, a christmas match, three tries", [this, A, M] {
        return A().adventPlaying() && A().adventDoor() == 1 && A().state() == ArcadeState::Playing && !app_.adventMenu().isOpen() && M() &&
               M()->config().christmas && A().lineup().humans == 1 && A().adventTriesLeft() == 3;
    }, 5);
    waitFor("advent: a moment of play, two needles in (door 1 has four)", [this, M] {
        if (M() && M()->phase() == gameplay::MatchPhase::Playing && M()->field(0).placed() < 2) drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return M() && M()->phase() == gameplay::MatchPhase::Playing && M()->roundTime() > 1.2 && M()->field(0).placed() >= 2;
    }, 30);
    shot("40_advent_door");
    waitFor("advent: the door is cleared, the calendar comes back on it", [this, A, M] {
        if (A().state() == ArcadeState::Playing && M() && M()->phase() == gameplay::MatchPhase::Playing) drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return app_.adventMenu().isOpen() && A().state() == ArcadeState::Attract && !A().adventPlaying();
    }, 120);
    add("advent: door 1 is kept as cleared", [this, A] {
        const auto d = A().progress().door(1);
        check(d.cleared && d.best > 0, std::format("door 1: best {}, {}", d.best, d.cleared ? "cleared" : "not cleared"));
        check(app_.adventMenu().selected() == 1, std::format("the calendar is on door {}", app_.adventMenu().selected()));
        check(A().progress().doorsCleared() == 8, std::format("{} doors cleared", A().progress().doorsCleared()));
        return true;
    });
    add("advent: let it draw", settle(0.8));
    shot("40_advent_after");
    add("advent: back closes it", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("advent: closed, on attract", [this, A] { return !app_.adventMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);
    add("christmas: over (test hook) - the looks, tries and coins as they were", once([this, A, triesBefore] {
        A().setChristmasActive(false);
        A().setAdventDoorsOpen(0);
        config::Settings s = app_.currentSettings();
        s.gameplay.tries = *triesBefore;
        s.arcade.freePlay = false;
        s.appearance.picked = true;
        app_.commitSettings(s);
    }));
    add("christmas: classic again, no calendar", [this, A] {
        check(A().theme() == ThemeId::Classic && A().needleSkin() == NeedleSkin::Classic,
              std::format("drawing {} / {}", render::themeKey(A().theme()), render::needleSkinKey(A().needleSkin())));
        check(!app_.adventAvailable(), "the calendar is still on offer");
        return true;
    });

    // --- 1.2.1: online play - the menu, your name, a wrong code, a room with a friend (a second
    // device in this process: the relay over a simulated network, 80 ms and 5 % loss), a CPU seat,
    // the vote, a linked match with emotes, and what it counts. The network runs on simulation
    // ticks, so nothing here depends on the clock or the date.
    struct OnlineRecords {
        std::string scores;
        std::string replay;
    };
    auto onlineRecords = std::make_shared<OnlineRecords>();
    auto O = [this]() -> arcade::OnlinePlay& { return app_.onlinePlay(); };
    auto loopback = [O]() { return dynamic_cast<arcade::LoopbackLink*>(O().link()); };
    // Selects the row with this label with the menu keys, then presses `key` on it.
    const auto onlineRow = [this, O](std::string label, SDL_Scancode key) {
        auto pressed = std::make_shared<int>(0);
        return [this, O, label, key, pressed] {
            if (*pressed > 0) return ++*pressed > 3;
            if (tick_ % 3 != 0) return false;
            const auto& page = O().menu();
            int target = -1;
            for (std::size_t i = 0; i < page.items().size(); ++i)
                if (page.items()[i].label == label) target = static_cast<int>(i);
            check(target >= 0, "no " + label + " row");
            if (target < 0) return true;
            if (page.selected() == target) {
                tapKey(key);
                *pressed = 1;
            } else {
                tapKey(target > page.selected() ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP);
            }
            return false;
        };
    };
    const auto typeOnline = [this](std::vector<SDL_Scancode> keys) {
        auto n = std::make_shared<std::size_t>(0);
        return [this, keys, n] {
            if (*n >= keys.size()) return true;
            if (tick_ % 4 == 0) tapKey(keys[(*n)++]);
            return false;
        };
    };
    add("online: note the records", once([A, onlineRecords] {
        onlineRecords->scores = A().highScores().serialize();
        const auto& r = A().replay(gameplay::ModeId::Battle);
        onlineRecords->replay = r ? r->serialize() : std::string();
    }));
    add("online: a relay in this process, and a friend who joins the room", once([this, O] {
        O().setLinkFactory([this](const arcade::OnlineSetup& setup, std::string&) -> std::unique_ptr<arcade::OnlineLink> {
            arcade::LoopbackLink::Options o;
            o.conditions = {80.0, 10.0, 0.05};
            o.role = arcade::LoopbackLink::FriendRole::Join;
            o.build = setup.build;
            o.seed = 4242;
            o.hostConfig = app_.arcadeMachine().configFor(gameplay::ModeId::Battle);
            return std::make_unique<arcade::LoopbackLink>(o, app_.onlinePlay().levels());
        });
    }));
    add("online: O on attract", taps(SDL_SCANCODE_O, 1));
    waitFor("online: the online menu opens, with the lobby music", [A, O] {
        return O().page() == arcade::OnlinePage::Menu && A().state() == ArcadeState::OnlineMenu && A().musicCue().scene == audio::MusicScene::Lobby;
    }, 5);
    add("online: its rows", [this, O, labels] {
        check(labels(O().menu()) == "host a room, join a room, watch a room, your name, back", "rows: " + labels(O().menu()));
        check(!O().setupProblem().has_value(), "the loopback relay is not set up");
        return true;
    });
    add("online: let it draw", settle(0.4));
    shot("41_online_menu");
    phoneShot("41_online_menu_phone");

    add("online: your name", onlineRow("your name", SDL_SCANCODE_RETURN));
    waitFor("online: the name page", [O] { return O().page() == arcade::OnlinePage::Name; }, 5);
    add("online: type SPIN", typeOnline({SDL_SCANCODE_S, SDL_SCANCODE_P, SDL_SCANCODE_I, SDL_SCANCODE_N}));
    waitFor("online: SPIN typed", [O] { return O().entry() == "SPIN"; }, 5);
    add("online: left wraps to done", taps(SDL_SCANCODE_LEFT, 1));
    add("online: done", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("online: the name is kept in the settings", [this, O] {
        return O().page() == arcade::OnlinePage::Menu && app_.settings_.online.name == "SPIN" && O().setup().name == "SPIN";
    }, 5);

    add("online: join a room", onlineRow("join a room", SDL_SCANCODE_RETURN));
    waitFor("online: the code page", [O] { return O().page() == arcade::OnlinePage::Code; }, 5);
    add("online: type a code no room has", typeOnline({SDL_SCANCODE_B, SDL_SCANCODE_C, SDL_SCANCODE_D, SDL_SCANCODE_F, SDL_SCANCODE_G, SDL_SCANCODE_H}));
    waitFor("online: six letters, the cursor on join", [O] {
        return O().entry() == "BCDFGH" && O().keys()[static_cast<std::size_t>(O().keyCursor())].action == arcade::KeyAction::Done;
    }, 5);
    add("online: join", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("online: the relay says there is no such room", [O] {
        return O().page() == arcade::OnlinePage::Code && O().banner() && O().banner()->text == "no room with that code";
    }, 15);
    add("online: let it draw", settle(0.3));
    shot("42_code_entry");
    phoneShot("42_code_entry_phone");
    add("online: back erases, then leaves the code page", taps(SDL_SCANCODE_BACKSPACE, 7));
    waitFor("online: the online menu again", [O] { return O().page() == arcade::OnlinePage::Menu; }, 5);

    add("online: host a room", onlineRow("host a room", SDL_SCANCODE_RETURN));
    waitFor("online: the room is open", [A, O] {
        return O().page() == arcade::OnlinePage::Lobby && A().state() == ArcadeState::OnlineLobby && O().hosting() && O().roomCode().size() == net::kCodeLength;
    }, 15);
    waitFor("online: the friend joins with the code", [O] { return O().client() && O().client()->roster().humans() == 2 && O().seatName(1) == "FRIEND"; }, 15);
    add("online: a CPU in seat 3 (right on its row)", onlineRow("P3", SDL_SCANCODE_RIGHT));
    waitFor("online: seat 3 is a CPU", [O] { return O().client()->roster().seats[2].kind == net::SeatKind::Cpu; }, 5);
    add("online: vote", onlineRow("vote", SDL_SCANCODE_RETURN));
    waitFor("online: everyone is ready", [O] { return O().client()->roster().seats[0].ready && O().client()->roster().allReady(); }, 10);
    waitFor("online: a ping to the friend (the lobby pings once a second)", [O] { return O().pingMs(1).has_value(); }, 5);
    add("online: the lobby shows the room", [this, O] {
        check(O().seatName(0) == "SPIN", "seat 1 is " + std::string(O().seatName(0)));
        return true;
    });
    add("online: let it draw", settle(0.4));
    shot("43_online_lobby");
    phoneShot("43_online_lobby_phone");

    add("online: start", onlineRow("start", SDL_SCANCODE_RETURN));
    waitFor("online: the linked match runs", [A, O] {
        return O().page() == arcade::OnlinePage::Match && A().state() == ArcadeState::Playing && A().linked() && A().lineup().humans == 1 &&
               A().lineup().seats[0] == players::SeatKind::Human && A().lineup().seats[1] == players::SeatKind::Remote &&
               A().lineup().seats[2] == players::SeatKind::Bot;
    }, 10);
    add("online: it never pauses (P opens the live menu)", taps(SDL_SCANCODE_P, 1));
    waitFor("online: the live menu is open", [this] { return app_.pauseMenu().isOpen() && app_.pauseMenu().context().live; }, 5);
    add("online: the match runs on under it", [this, M] {
        frozenTick_ = M()->tickCount();
        return true;
    });
    add("online: a moment", settle(0.5));
    add("online: still running", [this, M] {
        check(M()->tickCount() > frozenTick_, "the online match stopped for the menu");
        return true;
    });
    add("online: resume closes the menu", taps(SDL_SCANCODE_P, 1));
    waitFor("online: the menu is closed", [this] { return !app_.pauseMenu().isOpen(); }, 5);
    auto played = std::make_shared<bool>(false);
    waitFor("online: round 1 plays, then ends (between rounds)", [this, M, O, played] {
        drive({P::Spam, P::Idle, P::Idle, P::Idle});
        if (M() && M()->phase() == gameplay::MatchPhase::Playing) *played = true;
        return *played && O().emotesBetweenRounds();
    }, 120);
    add("online: right picks \"nice!\"", taps(SDL_SCANCODE_RIGHT, 1));
    add("online: O says it", taps(SDL_SCANCODE_O, 1));
    waitFor("online: it pops over this lane", [O] {
        for (const auto& p : O().emotePops())
            if (p.station == 0 && p.emote == net::Emote::Wow) return true;
        return false;
    }, 3);
    add("online: let it draw", settle(0.2));
    shot("44_online_match");
    phoneShot("44_online_match_phone");
    waitFor("online: play it out", [this, O] {
        drive({P::Spam, P::Idle, P::Idle, P::Idle});
        return O().page() == arcade::OnlinePage::Results;
    }, 400);
    waitFor("online: the friend's match is over too", [loopback] { return loopback() && loopback()->friendOver(); }, 20);
    add("online: both devices ended on the same state, and it counted", [this, A, M, O, loopback, onlineRecords] {
        const auto mine = O().lastMatchHash();
        const auto theirs = loopback()->friendHash();
        check(mine.has_value() && theirs.has_value() && *mine == *theirs,
              std::format("hashes {:x} and {:x}", mine.value_or(0), theirs.value_or(0)));
        check(M() && M()->phase() == gameplay::MatchPhase::Over, "the match is not over");
        check(A().state() == ArcadeState::GameOver && A().linked(), "not on the online results");
        check(O().matchCounted(), "the match did not count");
        check(A().progress().earned(arcade::Achievement::LongDistance), "long distance not earned");
        check(A().highScores().serialize() == onlineRecords->scores, "an online match changed the high scores");
        const auto& r = A().replay(gameplay::ModeId::Battle);
        check((r ? r->serialize() : std::string()) == onlineRecords->replay, "an online match changed the battle replay");
        return true;
    });
    add("online: let the results draw", settle(0.5));
    shot("44_online_results");
    add("online: leave the room", onlineRow("leave room", SDL_SCANCODE_RETURN));
    waitFor("online: back on the online menu, the room gone", [A, O] {
        return O().page() == arcade::OnlinePage::Menu && A().state() == ArcadeState::OnlineMenu && !A().linked() && O().client() == nullptr;
    }, 5);
    add("online: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("online: attract again", [A, O] { return !O().isOpen() && A().state() == ArcadeState::Attract; }, 5);

    // ---- the extras (docs/RULES.md "Extras"): X opens them; the infinite arcade to its first boss and
    // out, the rematch over its results, the ghost of that game beside the rematch, then boss rush.
    add("extras: free play, P1 alone, the ghost on", once([this] {
        config::Settings s = app_.currentSettings();
        s.arcade.freePlay = true;
        s.arcade.ghost = true;
        s.bots.singleplayerBots = 0;
        app_.commitSettings(s);
    }));
    add("extras: X opens them", taps(SDL_SCANCODE_X, 1));
    waitFor("extras: open on the infinite arcade", [this] {
        const auto* at = app_.extrasMenu().current();
        return app_.extrasMenu().isOpen() && at && at->row == arcade::ExtrasRow::Infinite;
    }, 5);
    add("extras: let the rows come in", settle(0.8));
    shot("45_extras");
    phoneShot("45_extras_phone");
    add("extras: enter picks the infinite arcade", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("extras: insert coin shows the infinite arcade", [this, A] {
        return !app_.extrasMenu().isOpen() && A().state() == ArcadeState::InsertCoin && A().extraGame() &&
               A().extraGame()->mode == gameplay::ModeId::Infinite;
    }, 5);
    add("extras: let it draw", settle(0.5));
    shot("45_extras_card");
    add("infinite: P1 starts", taps(SDL_SCANCODE_1, 1));
    waitFor("infinite: one card on the vote", [A] { return A().state() == ArcadeState::Vote && A().vote().modes().size() == 1; }, 5);
    add("infinite: P1 starts it", taps(SDL_SCANCODE_1, 1));
    waitFor("infinite: P1 alone, no ghost yet (no record)", [A, M] {
        return A().state() == ArcadeState::Playing && M() && A().currentMode() == gameplay::ModeId::Infinite && A().lineup().humans == 1 && !A().ghost();
    }, 20);
    waitFor("infinite: a careful player reaches the first boss (round 5)", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return false;
        drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return m->round() == gameplay::kInfiniteBossEvery && m->bossRound() && m->phase() == gameplay::MatchPhase::Playing && m->roundTime() > 1.0 &&
               m->field(0).placed() >= 2;
    }, 400);
    shot("46_infinite_boss");
    waitFor("infinite: then careless until the last try is gone", [this, A, M] {
        if (A().state() == ArcadeState::Playing && M()) drive({P::Spam, P::Idle, P::Idle, P::Idle});
        return A().state() == ArcadeState::Initials || A().state() == ArcadeState::GameOver;
    }, 300);
    add("infinite: P1 shoots the default name", [this, A] {
        if (A().state() != ArcadeState::Initials) return true;
        if (tick_ % 20 == 0) tapKey(SDL_SCANCODE_1);
        return false;
    }, 30);
    waitFor("infinite: the results offer a rematch, and the game is the record", [A] {
        return A().state() == ArcadeState::GameOver && A().rematchOpen() && A().replay(gameplay::ModeId::Infinite).has_value();
    }, 10);
    add("infinite: let the rematch prompt count a little", settle(1.5));
    shot("47_rematch");
    add("rematch: P1 presses start", taps(SDL_SCANCODE_1, 1));
    waitFor("rematch: straight back in, racing the record's ghost", [A, M] {
        return A().state() == ArcadeState::Playing && M() && A().currentMode() == gameplay::ModeId::Infinite && A().ghost() != nullptr &&
               A().ghostColumn() >= 0;
    }, 10);
    waitFor("ghost: a few needles in on both sides", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return false;
        drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        const gameplay::Match* g = A().ghost();
        return m->phase() == gameplay::MatchPhase::Playing && m->field(0).placed() >= 2 && g && g->tickCount() == m->tickCount();
    }, 60);
    shot("48_ghost");
    add("ghost: leave the game", once([A] { A().quitMatch(); }));
    waitFor("ghost: attract, the ghost gone", [A] { return A().state() == ArcadeState::Attract && !A().ghost(); }, 5);
    add("extras: X again", taps(SDL_SCANCODE_X, 1));
    waitFor("extras: open", [this] { return app_.extrasMenu().isOpen(); }, 5);
    add("extras: down to boss rush, the infinite arcade's best beside it", [this] {
        check(app_.extrasMenu().entries().front().note.starts_with("best "), "the infinite arcade shows no best");
        return true;
    });
    add("extras: down one", taps(SDL_SCANCODE_DOWN, 1));
    add("extras: enter picks boss rush", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("boss rush: insert coin", [A] { return A().state() == ArcadeState::InsertCoin && A().extraGame() && A().extraGame()->mode == gameplay::ModeId::BossRush; }, 5);
    add("boss rush: P1 starts", taps(SDL_SCANCODE_1, 1));
    waitFor("boss rush: the vote", [A] { return A().state() == ArcadeState::Vote; }, 5);
    add("boss rush: P1 starts it", taps(SDL_SCANCODE_1, 1));
    waitFor("boss rush: the first boss, a few needles in", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return false;
        drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return A().currentMode() == gameplay::ModeId::BossRush && m->bossRound() && m->phase() == gameplay::MatchPhase::Playing && m->field(0).placed() >= 3;
    }, 60);
    shot("49_bossrush");
    add("boss rush: leave the game", once([A] { A().quitMatch(); }));
    waitFor("boss rush: attract", [A] { return A().state() == ArcadeState::Attract; }, 5);

    // ---- custom match (docs/RULES.md "Custom matches"): a new preset, a few rules changed with the
    // keys, then played as a friendly from its own page.
    add("custom: X opens the extras", taps(SDL_SCANCODE_X, 1));
    waitFor("custom: open", [this] { return app_.extrasMenu().isOpen(); }, 5);
    add("custom: down to custom match", taps(SDL_SCANCODE_DOWN, 4));
    waitFor("custom: the cursor is on custom match", [this] {
        const auto* at = app_.extrasMenu().current();
        return at && at->row == arcade::ExtrasRow::CustomMatch;
    }, 5);
    add("custom: enter opens the presets", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("custom: the preset list", [this] {
        return app_.presetsMenu().isOpen() && !app_.extrasMenu().isOpen() && app_.presetsMenu().page() == arcade::PresetsPage::List;
    }, 5);
    add("custom: let it draw", settle(0.6));
    shot("50_custom_list");
    add("custom: new preset", once([this] {
        const auto& rows = app_.presetsMenu().menu().items();
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].label == "new preset") app_.presetsMenu().tap(static_cast<int>(i), arcade::RowTap::Label);
    }));
    waitFor("custom: the new preset opens on its mode, and is saved", [this] {
        return app_.presetsMenu().page() == arcade::PresetsPage::Edit && app_.presets().size() == app_.presetsMenu().presets().size() &&
               !app_.presets().empty();
    }, 5);
    add("custom: right: the next mode", taps(SDL_SCANCODE_RIGHT, 1));
    add("custom: down to tries", taps(SDL_SCANCODE_DOWN, 1));
    add("custom: left: one try fewer", taps(SDL_SCANCODE_LEFT, 1));
    add("custom: down to the start round", taps(SDL_SCANCODE_DOWN, 2));
    add("custom: right three times: round 4", taps(SDL_SCANCODE_RIGHT, 3));
    add("custom: the rules took", [this] {
        const auto i = app_.presetsMenu().editing();
        check(i.has_value(), "no preset on the edit page");
        if (!i) return true;
        const arcade::MatchPreset& p = app_.presetsMenu().presets().at(*i);
        check(p.mode == gameplay::ModeId::Marathon, std::format("mode {}", gameplay::modeKey(p.mode)));
        check(p.name == "marathon", std::format("name '{}' did not follow the mode", p.name));
        check(p.tries == 2, std::format("tries {}", p.tries));
        check(p.startRound == 4, std::format("start round {}", p.startRound));
        return true;
    });
    add("custom: let it draw", settle(0.4));
    shot("50_custom_preset");
    phoneShot("50_custom_preset_phone");
    add("custom: up to play", taps(SDL_SCANCODE_UP, 4));
    add("custom: enter plays it", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("custom: insert coin for a friendly, the edits on disk", [this, A] {
        return !app_.presetsMenu().isOpen() && A().state() == ArcadeState::InsertCoin && A().friendly() && !app_.presets().empty() &&
               app_.presets().at(app_.presets().size() - 1).startRound == 4;
    }, 5);
    add("custom: P1 starts", taps(SDL_SCANCODE_1, 1));
    waitFor("custom: one card on the vote", [A] { return A().state() == ArcadeState::Vote && A().vote().modes().size() == 1; }, 5);
    add("custom: P1 starts it", taps(SDL_SCANCODE_1, 1));
    waitFor("custom: a marathon from round 4 with two tries, no ghost", [A, M] {
        return A().state() == ArcadeState::Playing && M() && A().currentMode() == gameplay::ModeId::Marathon && M()->config().startRound == 4 &&
               M()->config().tries == 2 && !A().ghost();
    }, 20);
    waitFor("custom: a few needles in", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return false;
        drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        return m->phase() == gameplay::MatchPhase::Playing && m->field(0).placed() >= 3;
    }, 60);
    shot("51_custom_match");
    add("custom: leave the game", once([A] { A().quitMatch(); }));
    waitFor("custom: attract, the custom match dropped", [A] { return A().state() == ArcadeState::Attract && !A().friendly(); }, 5);

    // ---- the world championship (docs/RULES.md "World championship"): five entrants set up with the
    // keys, the heats drawn, the bracket, a heat played a little and left, then the champion's page.
    add("championship: X opens the extras", taps(SDL_SCANCODE_X, 1));
    waitFor("championship: open", [this] { return app_.extrasMenu().isOpen(); }, 5);
    add("championship: down to the championship", taps(SDL_SCANCODE_DOWN, 3));
    waitFor("championship: the cursor is on it", [this] {
        const auto* at = app_.extrasMenu().current();
        return at && at->row == arcade::ExtrasRow::Championship;
    }, 5);
    add("championship: enter opens the setup", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: the setup, you and seven CPUs", [this] {
        const auto& m = app_.championshipMenu();
        return m.isOpen() && m.page() == arcade::ChampionshipPage::Setup && m.entrants().size() == 8;
    }, 5);
    add("championship: left three times: five entrants", taps(SDL_SCANCODE_LEFT, 3));
    add("championship: let it draw", settle(0.5));
    shot("52_championship_setup");
    add("championship: down to who plays", taps(SDL_SCANCODE_DOWN, 3));
    add("championship: enter: who plays", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: five entrants in two columns", [this] {
        const auto& m = app_.championshipMenu();
        return m.page() == arcade::ChampionshipPage::Entrants && m.entrants().size() == 5 && m.entrants()[0].human;
    }, 5);
    add("championship: down: the second entrant", taps(SDL_SCANCODE_DOWN, 1));
    add("championship: right twice: an expert CPU", taps(SDL_SCANCODE_RIGHT, 2));
    add("championship: let it draw", settle(0.5));
    shot("52_championship_who");
    add("championship: up and enter: P1's initials", taps(SDL_SCANCODE_UP, 1));
    add("championship: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: the initials page", [this] { return app_.championshipMenu().page() == arcade::ChampionshipPage::Name; }, 5);
    add("championship: P becomes A (left 15 times)", taps(SDL_SCANCODE_LEFT, 15));
    add("championship: enter: the second letter", taps(SDL_SCANCODE_RETURN, 1));
    add("championship: down to done", taps(SDL_SCANCODE_DOWN, 2));
    add("championship: let it draw", settle(0.4));
    shot("52_championship_name");
    add("championship: enter: done", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: P1 is now A1", [this] {
        const auto& m = app_.championshipMenu();
        return m.page() == arcade::ChampionshipPage::Entrants && m.entrants()[0].name == "A1";
    }, 5);
    add("championship: back to the setup", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("championship: the setup again", [this] { return app_.championshipMenu().page() == arcade::ChampionshipPage::Setup; }, 5);
    add("championship: down: draw the heats", taps(SDL_SCANCODE_DOWN, 1));
    add("championship: enter: draw", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: drawn, saved, the first heat up", [this, A] {
        return A().championship().active() && app_.championshipMenu().page() == arcade::ChampionshipPage::Next &&
               std::filesystem::exists(app_.paths_.championship());
    }, 5);
    add("championship: let it draw", settle(0.6));
    shot("53_championship_next");
    phoneShot("53_championship_next_phone");
    add("championship: down: the bracket", taps(SDL_SCANCODE_DOWN, 1));
    add("championship: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: the bracket", [this] { return app_.championshipMenu().page() == arcade::ChampionshipPage::Bracket; }, 5);
    add("championship: let it draw", settle(0.5));
    shot("54_championship_bracket");
    add("championship: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    add("championship: up: play the heat", taps(SDL_SCANCODE_UP, 1));
    add("championship: enter: play", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("championship: the first heat is on", [this, A, M] {
        return !app_.championshipMenu().isOpen() && A().state() == ArcadeState::Playing && A().championshipPlaying() && M() &&
               !A().heatName(0).empty();
    }, 10);
    waitFor("championship: a few needles in", [this, A, M] {
        const gameplay::Match* m = M();
        if (A().state() != ArcadeState::Playing || !m) return false;
        drive({P::Oracle, P::Oracle, P::Oracle, P::Oracle});
        return m->phase() == gameplay::MatchPhase::Playing && m->field(0).placed() >= 3;
    }, 60);
    shot("55_championship_heat");
    add("championship: leave the heat", once([A] { A().quitMatch(); }));
    waitFor("championship: back on the next heat, to be played again", [this, A] {
        const auto& m = app_.championshipMenu();
        return A().state() == ArcadeState::Attract && m.isOpen() && m.page() == arcade::ChampionshipPage::Next &&
               m.message().find("played again") != std::string::npos && A().championship().heatIndex() == 0;
    }, 10);
    add("championship: every heat decided at once (test hook), the champion's page", once([this, A] {
        arcade::Championship c = A().championship();
        for (int guard = 0; guard < 16 && c.active(); ++guard) {
            arcade::HeatResult r;
            const arcade::Heat* h = c.currentHeat();
            for (std::size_t i = 0; h && i < h->entrants.size(); ++i) {
                r.stations[i].score = 1000 * static_cast<std::int64_t>(h->entrants.size() - i) + 37 * static_cast<std::int64_t>(guard);
                r.stations[i].needles = 9 + static_cast<int>(i) + guard;
                r.stations[i].knockedOut = i > 0;
            }
            r.winnerStation = 0;
            c.recordHeat(r);
        }
        A().setChampionship(c);
        app_.saveChampionship();
        app_.openChampionship("the final is over");
    }));
    waitFor("championship: the champion", [this, A] {
        return A().championship().finished() && app_.championshipMenu().page() == arcade::ChampionshipPage::Winner;
    }, 5);
    add("championship: let the confetti fall", settle(1.2));
    shot("56_championship_winner");
    phoneShot("56_championship_winner_phone");
    add("championship: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("championship: the extras again", [this] { return !app_.championshipMenu().isOpen() && app_.extrasMenu().isOpen(); }, 5);
    add("championship: back to the title", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("championship: attract", [this, A] { return !app_.extrasMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);

    // ---- level packs and backups (docs/RULES.md "Level packs and share codes", "Backups"): a broken
    // pack beside the editor's, the browser sorted, a level copied as a code and pasted back as a pack,
    // the broken pack's page; then a backup exported and dropped into imports/, a setting changed and
    // the pasted pack deleted (pressed twice), and the backup merged back, which undoes both. Every
    // file stays in this run's own folder.
    static constexpr std::string_view kBrokenPack = "name = half done\nauthor = selftest\n[level]\nneedles = 6\nspin = 60/0/2\n[level]\nneedles = lots\n";
    static constexpr std::string_view kPastedPack = "the-last-spin"; // the finale's name, as a file
    const auto extrasTo = [this](arcade::ExtrasRow row) {
        return [this, row] {
            const auto* at = app_.extrasMenu().current();
            if (at && at->row == row) return true;
            if (tick_ % 4 == 0) tapKey(SDL_SCANCODE_DOWN);
            return false;
        };
    };
    const auto packsTo = [this](std::string_view file) {
        return [this, file] {
            const arcade::PackEntry* e = app_.packBrowser().shown();
            if (e && e->file == file) return true;
            if (tick_ % 4 == 0) tapKey(SDL_SCANCODE_DOWN);
            return false;
        };
    };
    const auto rowTo = [this](std::string label) {
        return [this, label] {
            const menus::MenuPage& page = app_.packBrowser().menu();
            const auto& rows = page.items();
            const auto at = static_cast<std::size_t>(page.selected());
            if (at < rows.size() && rows[at].label == label) return true;
            if (tick_ % 4 == 0) tapKey(SDL_SCANCODE_DOWN);
            return false;
        };
    };
    const auto findPack = [this](std::string_view file) -> const arcade::PackEntry* {
        for (const arcade::PackEntry& e : app_.packBrowser().entries())
            if (e.file == file) return &e;
        return nullptr;
    };
    const auto exported = std::make_shared<std::string>(); // the backup's file name
    const auto uiVolume = std::make_shared<int>(0);         // the setting the merge puts back
    add("packs: a broken pack beside the editor's", once([this] {
        std::error_code ec;
        std::filesystem::create_directories(app_.paths_.packs(), ec);
        std::string err;
        check(config::writeFileAtomic(app_.paths_.pack("half-done"), kBrokenPack, &err), "cannot write packs/half-done.pack: " + err);
    }));
    add("packs: X opens the extras", taps(SDL_SCANCODE_X, 1));
    waitFor("packs: open", [this] { return app_.extrasMenu().isOpen(); }, 5);
    waitFor("packs: down to the level packs", extrasTo(arcade::ExtrasRow::Packs), 5);
    add("packs: enter opens the browser", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: the list, built in packs and files alike", [this, A, findPack] {
        const auto& b = app_.packBrowser();
        if (!b.isOpen() || b.page() != arcade::PackBrowserPage::List || app_.extrasMenu().isOpen()) return false;
        for (std::string_view file : {"starter", "finale", "my-pack", "half-done"}) check(findPack(file) != nullptr, std::format("no {} in the browser", file));
        check((findPack("advent") != nullptr) == A().christmasActive(), "the advent pack shows outside the event, or hides during it");
        if (const arcade::PackEntry* e = findPack("half-done"))
            check(e->broken() && e->error.starts_with("line 7"), std::format("half-done: '{}'", e->error));
        if (const arcade::PackEntry* e = findPack("finale")) check(e->builtIn() && e->levels() == 10 && e->difficulty > 0.0, "the finale entry");
        return true;
    }, 5);
    add("packs: up to sort by", taps(SDL_SCANCODE_UP, 2));
    add("packs: right twice: by difficulty", taps(SDL_SCANCODE_RIGHT, 2));
    waitFor("packs: gentlest first, the broken pack last", [this] {
        const auto& b = app_.packBrowser();
        if (b.sort() != arcade::PackSort::Difficulty) return false;
        const auto& order = b.order();
        check(!order.empty() && b.entries()[order.back()].broken(), "the broken pack is not last");
        for (std::size_t i = 1; i < order.size(); ++i) {
            const arcade::PackEntry& before = b.entries()[order[i - 1]];
            const arcade::PackEntry& now = b.entries()[order[i]];
            if (!now.broken()) check(before.difficulty <= now.difficulty, std::format("'{}' before '{}'", before.title(), now.title()));
        }
        return true;
    }, 5);
    waitFor("packs: down to the last spin", packsTo("finale"), 5);
    add("packs: let the preview draw", settle(0.6));
    shot("61_packs");
    phoneShot("61_packs_phone");
    add("packs: enter opens the last spin", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: the pack page", [this] { return app_.packBrowser().page() == arcade::PackBrowserPage::Pack; }, 5);
    add("packs: up to the level", taps(SDL_SCANCODE_UP, 1));
    add("packs: right twice: level 3", taps(SDL_SCANCODE_RIGHT, 2));
    waitFor("packs: level 3 of 10", [this] { return app_.packBrowser().level() == 2; }, 5);
    waitFor("packs: down to copy the code", rowTo("copy this level's code"), 5);
    add("packs: enter copies it", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: an SPL1 code on the clipboard", [this] {
        if (app_.packBrowser().message().empty()) return false;
        check(app_.packBrowser().message() == "code copied - paste it on another device", "message: " + app_.packBrowser().message());
        check(app_.clipboardText().starts_with("SPL1-"), "the clipboard holds no level code");
        return true;
    }, 5);
    add("packs: back to the list", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("packs: the list, on the last spin", [this] {
        const auto& b = app_.packBrowser();
        return b.page() == arcade::PackBrowserPage::List && b.shown() && b.shown()->file == "finale";
    }, 5);
    waitFor("packs: down to import a level code", rowTo("import a level code"), 5);
    add("packs: enter pastes the code", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: a pack of one level, saved and marked imported", [this, findPack] {
        const auto& b = app_.packBrowser();
        if (!findPack(kPastedPack)) return false;
        const arcade::PackEntry& e = *findPack(kPastedPack);
        check(e.origin == arcade::PackOrigin::Imported && e.levels() == 1 && !e.broken(), "the pasted pack");
        check(b.shown() && b.shown()->file == kPastedPack, "the cursor is not on the pasted pack");
        check(b.message().starts_with("imported '"), "message: " + b.message());
        check(std::filesystem::exists(app_.paths_.pack(std::string(kPastedPack))), "no packs/the-last-spin.pack");
        const auto imported = app_.importedPacks();
        check(std::find(imported.begin(), imported.end(), kPastedPack) != imported.end(), "packs/imported.txt does not list it");
        return true;
    }, 5);
    waitFor("packs: down to the broken pack", packsTo("half-done"), 5);
    add("packs: enter opens it", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: the broken pack's page, only delete and back", [this] {
        const auto& b = app_.packBrowser();
        if (b.page() != arcade::PackBrowserPage::Pack) return false;
        check(b.shown() && b.shown()->broken(), "not the broken pack");
        int enabled = 0;
        for (const auto& row : b.menu().items()) enabled += row.enabled ? 1 : 0;
        check(enabled == 2, std::format("{} rows enabled", enabled));
        return true;
    }, 5);
    add("packs: let it draw", settle(0.5));
    shot("62_pack_broken");
    phoneShot("62_pack_broken_phone");
    add("packs: back to the list", taps(SDL_SCANCODE_BACKSPACE, 1));
    add("packs: back to the extras", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("packs: the extras, on the level packs", [this] {
        const auto* at = app_.extrasMenu().current();
        return !app_.packBrowser().isOpen() && app_.extrasMenu().isOpen() && at && at->row == arcade::ExtrasRow::Packs;
    }, 5);

    // Turf: join with P1, start, let it fill up, leave back to the extras.
    waitFor("turf: up to the row", extrasTo(arcade::ExtrasRow::Turf), 10);
    add("turf: enter opens it", taps(SDL_SCANCODE_RETURN, 1));
    add("turf: let the join page draw", settle(0.3));
    shot("73_turf_join");
    add("turf: P1 joins", taps(SDL_SCANCODE_LCTRL, 1));
    add("turf: a beat", settle(0.3));
    add("turf: P1 fires again, the match starts", taps(SDL_SCANCODE_LCTRL, 1));
    waitFor("turf: the match is running", [this] { return app_.turfPlaying(); }, 3);
    add("turf: the countdown and some claims", settle(12.0));
    add("turf: P1 fires", taps(SDL_SCANCODE_LCTRL, 1));
    add("turf: let it land", settle(0.4));
    phoneShot("74_turf_match_phone");
    add("turf: let it draw", settle(0.2));
    shot("74_turf_match");
    add("turf: tap the back button", once([this] { tapScreen(0.075f, 0.08f); }));
    waitFor("turf: the extras, on turf", [this] {
        const auto* at = app_.extrasMenu().current();
        return app_.extrasMenu().isOpen() && at && at->row == arcade::ExtrasRow::Turf;
    }, 5);

    // One Big Spindle: join, start, let the CPUs work, tap back.
    waitFor("big spindle: down to the row", extrasTo(arcade::ExtrasRow::BigSpindle), 10);
    add("big spindle: enter opens it", taps(SDL_SCANCODE_RETURN, 1));
    add("big spindle: P1 joins", taps(SDL_SCANCODE_LCTRL, 1));
    add("big spindle: a beat", settle(0.3));
    add("big spindle: P1 starts it", taps(SDL_SCANCODE_LCTRL, 1));
    waitFor("big spindle: the match is running", [this] { return app_.turfPlaying(); }, 3);
    add("big spindle: the CPUs throw", settle(10.0));
    shot("75_big_spindle");
    add("big spindle: tap the back button", once([this] { tapScreen(0.075f, 0.08f); }));
    waitFor("big spindle: the extras, on the row", [this] {
        const auto* at = app_.extrasMenu().current();
        return app_.extrasMenu().isOpen() && at && at->row == arcade::ExtrasRow::BigSpindle;
    }, 5);

    waitFor("backup: down to the backup", extrasTo(arcade::ExtrasRow::Backup), 5);
    add("backup: enter opens it", taps(SDL_SCANCODE_RETURN, 1));
    // Phones share the backup instead of writing exports/, and import it by pasting. The self-test keeps
    // the share sheet shut, so their backup goes through the clipboard both ways.
    const auto changeASetting = [this, uiVolume] {
        config::Settings s = app_.currentSettings();
        *uiVolume = s.audio.uiVolume;
        s.audio.uiVolume = s.audio.uiVolume == 40 ? 50 : 40;
        app_.commitSettings(s);
    };
    if constexpr (platform::kMobile) {
        waitFor("backup: share and paste", [this] {
            const auto& m = app_.backupMenu();
            if (!m.isOpen() || m.page() != arcade::BackupPage::Main) return false;
            check(m.phone(), "the computer's rows on a phone");
            return true;
        }, 5);
        add("backup: enter shares it", taps(SDL_SCANCODE_RETURN, 1));
        waitFor("backup: on the clipboard (the share sheet is shut for the self-test)", [this] {
            const std::string& said = app_.backupMenu().message();
            if (said.empty()) return false;
            check(said == "backup copied to the clipboard", "message: " + said);
            check(app_.clipboardText().starts_with("; spindle backup"), "the clipboard holds no backup");
            return true;
        }, 5);
        add("backup: a sound setting changed", once(changeASetting));
    } else {
        waitFor("backup: export and import, the folders made", [this] {
            const auto& m = app_.backupMenu();
            if (!m.isOpen() || m.page() != arcade::BackupPage::Main) return false;
            check(std::filesystem::is_directory(app_.paths_.exports()) && std::filesystem::is_directory(app_.paths_.imports()), "no exports/ or imports/");
            check(m.imports().empty(), "imports/ is not empty");
            return true;
        }, 5);
        add("backup: enter exports", taps(SDL_SCANCODE_RETURN, 1));
        waitFor("backup: exports/spindle-backup-<date>.txt written", [this, exported] {
            const std::string& said = app_.backupMenu().message();
            if (said.empty()) return false;
            check(said.starts_with("saved exports/spindle-backup-"), "message: " + said);
            std::error_code ec;
            for (const auto& entry : std::filesystem::directory_iterator(app_.paths_.exports(), ec)) *exported = pathToUtf8(entry.path().filename());
            check(exported->starts_with("spindle-backup-") && exported->ends_with(".txt"), "exports/ holds '" + *exported + "'");
            return true;
        }, 5);
        add("backup: the file dropped into imports/, a sound setting changed", once([this, exported, changeASetting] {
            std::error_code ec;
            std::filesystem::copy_file(app_.paths_.exports() / *exported, app_.paths_.imports() / *exported, ec);
            check(!ec, "cannot copy the backup into imports/");
            changeASetting();
        }));
        waitFor("backup: the menu sees it", [this] { return app_.backupMenu().imports().size() == 1; }, 5);
    }
    add("backup: back to the extras", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("backup: the extras", [this] { return !app_.backupMenu().isOpen() && app_.extrasMenu().isOpen(); }, 5);
    add("packs: up to the level packs", taps(SDL_SCANCODE_UP, 1));
    waitFor("packs: on the level packs", [this] {
        const auto* at = app_.extrasMenu().current();
        return at && at->row == arcade::ExtrasRow::Packs;
    }, 5);
    add("packs: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: the browser again", [this] { return app_.packBrowser().isOpen() && app_.packBrowser().page() == arcade::PackBrowserPage::List; }, 5);
    waitFor("packs: down to the pasted pack", packsTo(kPastedPack), 5);
    add("packs: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: its page", [this] { return app_.packBrowser().page() == arcade::PackBrowserPage::Pack; }, 5);
    waitFor("packs: down to delete", rowTo("delete"), 5);
    add("packs: enter once", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: it asks again, the file still there", [this] {
        const auto& m = app_.packBrowser().menu();
        const auto at = static_cast<std::size_t>(m.selected());
        if (at >= m.items().size() || m.items()[at].label != "delete - press again") return false;
        check(std::filesystem::exists(app_.paths_.pack(std::string(kPastedPack))), "deleted on the first press");
        return true;
    }, 5);
    add("packs: enter again", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("packs: deleted, off the imported list", [this, findPack] {
        const auto& b = app_.packBrowser();
        if (b.page() != arcade::PackBrowserPage::List || findPack(kPastedPack)) return false;
        check(!std::filesystem::exists(app_.paths_.pack(std::string(kPastedPack))), "the file is still there");
        const auto imported = app_.importedPacks();
        check(std::find(imported.begin(), imported.end(), kPastedPack) == imported.end(), "packs/imported.txt still lists it");
        return true;
    }, 5);
    add("packs: back to the extras", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("backup: down to the backup again", extrasTo(arcade::ExtrasRow::Backup), 5);
    add("backup: enter", taps(SDL_SCANCODE_RETURN, 1));
    if constexpr (platform::kMobile) {
        waitFor("backup: open", [this] { return app_.backupMenu().isOpen() && app_.backupMenu().page() == arcade::BackupPage::Main; }, 5);
        add("backup: down to the paste", taps(SDL_SCANCODE_DOWN, 1));
        add("backup: enter reads the clipboard", taps(SDL_SCANCODE_RETURN, 1));
    } else {
        waitFor("backup: open, one file in imports/", [this] { return app_.backupMenu().isOpen() && app_.backupMenu().imports().size() == 1; }, 5);
        add("backup: down to import", taps(SDL_SCANCODE_DOWN, 1));
        add("backup: enter lists imports/", taps(SDL_SCANCODE_RETURN, 1));
        waitFor("backup: the file list", [this] { return app_.backupMenu().page() == arcade::BackupPage::Files; }, 5);
        add("backup: enter reads it", taps(SDL_SCANCODE_RETURN, 1));
    }
    waitFor("backup: what it would change", [this] {
        const auto& m = app_.backupMenu();
        if (m.page() != arcade::BackupPage::Confirm) return false;
        std::string all;
        for (const std::string& line : m.summary()) all += line + "\n";
        check(all.find("packs: 1 added, 1 already here, 1 broken, skipped") != std::string::npos, "summary:\n" + all);
        check(all.find("settings: 1 setting changes") != std::string::npos, "summary:\n" + all);
        check(all.find("achievements: nothing new") != std::string::npos && all.find("records: none better") != std::string::npos, "summary:\n" + all);
        const std::string_view from = platform::kMobile ? "the clipboard: made " : "imports/spindle-backup-";
        check(m.from().starts_with(from), "from: " + m.from());
        return true;
    }, 5);
    add("backup: let it draw", settle(0.5));
    shot("63_backup");
    phoneShot("63_backup_phone");
    add("backup: enter merges it", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("backup: merged - the pack back, the setting back, the old settings kept as .bak", [this, uiVolume] {
        const auto& m = app_.backupMenu();
        if (m.page() != arcade::BackupPage::Main || !m.message().starts_with("merged")) return false;
        check(std::filesystem::exists(app_.paths_.pack(std::string(kPastedPack))), "the pack did not come back");
        const auto imported = app_.importedPacks();
        check(std::find(imported.begin(), imported.end(), kPastedPack) != imported.end(), "the pack is not marked imported");
        check(app_.currentSettings().audio.uiVolume == *uiVolume, std::format("ui volume {}", app_.currentSettings().audio.uiVolume));
        auto bak = app_.paths_.settings();
        bak += ".bak";
        check(std::filesystem::exists(bak), "no settings.ini.bak");
        check(!std::filesystem::exists(app_.paths_.pack("half-done-2")), "the broken pack was merged in");
        return true;
    }, 5);
    add("backup: back to the extras", taps(SDL_SCANCODE_BACKSPACE, 1));
    add("backup: back to the title", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("backup: attract", [this, A] { return !app_.backupMenu().isOpen() && !app_.extrasMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);
    // ---- the reading pages (docs/RULES.md "Records", "Statistics", "Archives", "Your spindle story"):
    // the infinite arcade's records, the statistics board, the archives, the story card saved as a
    // picture, then the board pages and an archive card in the attract loop.
    const auto pagesOpen = [this](arcade::PagesKind kind) {
        return [this, kind] { return app_.pagesMenu().isOpen() && !app_.extrasMenu().isOpen() && app_.pagesMenu().kind() == kind; };
    };
    const auto extrasOn = [this](arcade::ExtrasRow row) {
        return [this, row] {
            const auto* at = app_.extrasMenu().current();
            return !app_.pagesMenu().isOpen() && app_.extrasMenu().isOpen() && at && at->row == row;
        };
    };
    add("records: X opens the extras", taps(SDL_SCANCODE_X, 1));
    waitFor("records: open", [this] { return app_.extrasMenu().isOpen(); }, 5);
    // The extras open on the row chosen last, which an earlier block may have left below the records:
    // step toward them from wherever the cursor is (the rows are in ExtrasRow order).
    add("records: to the records", [this] {
        const auto* at = app_.extrasMenu().current();
        if (!at) return false;
        if (at->row == arcade::ExtrasRow::Records) return true;
        if (tick_ % 4 == 0) tapKey(at->row < arcade::ExtrasRow::Records ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP);
        return false;
    }, 5);
    waitFor("records: the cursor is on them, some standing", [this, extrasOn] {
        const auto* at = app_.extrasMenu().current();
        return extrasOn(arcade::ExtrasRow::Records)() && at->note.ends_with(" standing");
    }, 5);
    add("records: enter opens them", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("records: open on a mode", pagesOpen(arcade::PagesKind::Records), 5);
    add("records: right to the infinite arcade", [this] {
        const arcade::BoardPage* p = app_.pagesMenu().current();
        if (p && p->icon == gameplay::ModeId::Infinite) return true;
        if (tick_ % 12 == 0) tapKey(SDL_SCANCODE_RIGHT);
        return false;
    }, 10);
    add("records: the infinite game left its records", [this] {
        const arcade::BoardPage* p = app_.pagesMenu().current();
        check(p && p->lines.size() == arcade::kAllRecordKinds.size(), "not four record lines");
        if (!p) return true;
        const auto set = std::ranges::count_if(p->lines, [](const arcade::BoardLine& l) { return !l.faint; });
        check(set >= 2, std::format("{} infinite records standing", set));
        check(app_.pagesMenu().pageCount() == static_cast<int>(gameplay::kEveryMode.size()), "not a page per mode");
        return true;
    });
    add("records: let it draw", settle(0.5));
    shot("57_records");
    phoneShot("57_records_phone");
    add("records: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("records: the extras again, on the records", extrasOn(arcade::ExtrasRow::Records), 5);
    add("statistics: down", taps(SDL_SCANCODE_DOWN, 1));
    add("statistics: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("statistics: the board", pagesOpen(arcade::PagesKind::Statistics), 5);
    add("statistics: every page, the games counted", [this, A] {
        const arcade::PagesMenu& m = app_.pagesMenu();
        check(m.pageCount() == arcade::kStatisticsPages, std::format("{} pages", m.pageCount()));
        const arcade::BoardPage* p = m.current();
        check(p && !p->lines.empty() && p->lines.front().value == std::to_string(A().progress().stats().matches), "games played is wrong");
        return true;
    });
    add("statistics: let it draw", settle(0.5));
    shot("58_statistics");
    phoneShot("58_statistics_phone");
    add("statistics: right twice: the modes", taps(SDL_SCANCODE_RIGHT, 2));
    waitFor("statistics: the modes page", [this] { return app_.pagesMenu().page() == 2; }, 5);
    add("statistics: let it draw", settle(0.4));
    shot("58_statistics_modes");
    add("statistics: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("statistics: the extras again", extrasOn(arcade::ExtrasRow::Statistics), 5);
    add("archives: down", taps(SDL_SCANCODE_DOWN, 1));
    add("archives: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("archives: spindle's history, from the first commit", [this, pagesOpen] {
        const arcade::BoardPage* p = app_.pagesMenu().current();
        return pagesOpen(arcade::PagesKind::Archives)() && app_.pagesMenu().sections().size() == 3 && p && p->title == "the first commit";
    }, 5);
    add("archives: let it draw", settle(0.5));
    shot("59_archives");
    phoneShot("59_archives_phone");
    add("archives: right on the section row: this cabinet", taps(SDL_SCANCODE_RIGHT, 1));
    waitFor("archives: this cabinet's firsts", [this] {
        const arcade::BoardPage* p = app_.pagesMenu().current();
        return app_.pagesMenu().section() == 1 && p && !p->lines.empty() && !p->lines.front().faint; // the first game has a date
    }, 5);
    add("archives: let it draw", settle(0.4));
    shot("59_archives_cabinet");
    add("archives: right again: the development notes, the first one open", taps(SDL_SCANCODE_RIGHT, 1));
    waitFor("archives: the first note", [this] {
        const arcade::BoardPage* p = app_.pagesMenu().current();
        return app_.pagesMenu().section() == 2 && p && !p->locked && !p->text.empty();
    }, 5);
    add("archives: let it draw", settle(0.4));
    shot("59_archives_note");
    add("archives: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("archives: the extras again", extrasOn(arcade::ExtrasRow::Archives), 5);
    add("story: down", taps(SDL_SCANCODE_DOWN, 1));
    add("story: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("story: the card", pagesOpen(arcade::PagesKind::Story), 5);
    add("story: let it draw", settle(0.6));
    shot("60_story");
    phoneShot("60_story_phone");
    if constexpr (!platform::kMobile) {
        add("story: enter saves the picture", taps(SDL_SCANCODE_RETURN, 1));
        waitFor("story: saved with the screenshots", [this] { return app_.pagesMenu().message().starts_with("saved to screenshots/"); }, 5);
        add("story: the picture is a PNG on disk", [this] {
            const std::string name = app_.pagesMenu().message().substr(std::string_view("saved to screenshots/").size());
            const std::filesystem::path file = app_.paths().screenshots() / name;
            std::error_code ec;
            check(name.starts_with("spindle-story") && name.ends_with(".png"), std::format("named '{}'", name));
            check(std::filesystem::file_size(file, ec) > 0 && !ec, std::format("{} not written", pathToUtf8(file)));
            log::info("selftest: the story picture is {}", pathToUtf8(file));
            return true;
        });
    }
    add("story: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("story: the extras again", extrasOn(arcade::ExtrasRow::Story), 5);
    add("story: back to the title", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("story: attract", [this, A] { return !app_.extrasMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);
    waitFor("attract: the statistics board follows this machine's stats", [A] {
        return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Stats && A().pageTime() > arcade::ArcadeMachine::kStatsTime + 1.0;
    }, 300);
    shot("58_statistics_attract");
    waitFor("attract: then a card from the archives", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Archive; }, 30);
    add("attract: let the card draw", settle(0.8));
    shot("59_archives_attract");
    // --- 1.3 cabinet and service pages (docs/SERVICE_MENU.md): each new page, desktop and phone. The
    // network page stays idle (no check is run: the self-test never needs the internet).
    const auto servicePage = [&](const std::string& label, const std::string& title) {
        add("service pages: select " + label, serviceSelect(label));
        waitFor("service pages: the " + title + " page", [this, title] { return app_.serviceMenu().pageTitle() == title; }, 5);
        add("service pages: let it draw", settle(0.3));
    };
    const auto serviceMain = [&] {
        add("service pages: back", taps(SDL_SCANCODE_BACKSPACE, 1));
        waitFor("service pages: the main page", [this] { return app_.serviceMenu().pageTitle() == "service menu"; }, 5);
    };
    add("service pages: open the service menu", [this] { tapKey(SDL_SCANCODE_F2); return true; });
    waitFor("service pages: the main page", [this] { return app_.serviceMenu().isOpen() && app_.serviceMenu().pageTitle() == "service menu"; }, 5);
    servicePage("cabinet", "cabinet");
    add("service pages: the attract loop's rows and the defaults", [this] {
        const auto& sm = app_.serviceMenu();
        check(sm.edited().cabinet == config::Settings::defaults().cabinet, "the cabinet settings are not the defaults");
        check(arcade::attractOrder(sm.edited().cabinet.attractPages).size() == arcade::kAttractPageCount, "the default loop lacks a page");
        return true;
    });
    shot("64_cabinet");
    phoneShot("64_cabinet_phone");
    serviceMain();
    servicePage("effects", "effects");
    shot("65_effects");
    phoneShot("65_effects_phone");
    serviceMain();
    // Earlier blocks may leave a pad in slot 1; only the one plugged in here is unplugged afterwards.
    const auto pluggedPad = std::make_shared<bool>(false);
    add("service pages: plug in an xbox pad", once([this, pluggedPad] {
        if (ctl_[1].joystick) return;
        attachPad(1, 0x045e, 0x0b13, "selftest xbox pad");
        *pluggedPad = true;
    }));
    waitFor("service pages: the pad is seen", [this] {
        for (const auto& d : app_.inputSystem().devices().devices())
            if (d->kind == input::DeviceKind::Gamepad) return true;
        return false;
    }, 5);
    // The pad's south button is menu select, so it is pressed only once the page is open (its first
    // row, the controller picker, has nothing to select).
    servicePage("controller diagnostics", "controller diagnostics");
    add("service pages: hold a button and tilt a stick on the xbox pad", once([this] {
        Controller& c = ctl_[1];
        if (!c.joystick) return;
        SDL_SetJoystickVirtualButton(c.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
        SDL_SetJoystickVirtualAxis(c.joystick, SDL_GAMEPAD_AXIS_LEFTX, 16384);
        SDL_SetJoystickVirtualAxis(c.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 24000);
    }));
    add("service pages: let the pad's state draw", settle(0.3));
    add("service pages: still on the controller page", [this] {
        check(app_.serviceMenu().pageTitle() == "controller diagnostics", "the pad's buttons left the controller page");
        return true;
    });
    shot("66_service_controller");
    phoneShot("66_service_controller_phone");
    add("service pages: let go of the pad", once([this] {
        Controller& c = ctl_[1];
        if (!c.joystick) return;
        SDL_SetJoystickVirtualButton(c.joystick, SDL_GAMEPAD_BUTTON_SOUTH, false);
        SDL_SetJoystickVirtualAxis(c.joystick, SDL_GAMEPAD_AXIS_LEFTX, 0);
        SDL_SetJoystickVirtualAxis(c.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0);
    }));
    add("service pages: unplug the pad", once([this, pluggedPad] {
        if (*pluggedPad) detach(1);
    }));
    serviceMain();
    servicePage("audio diagnostics", "audio diagnostics");
    shot("66_service_audio");
    phoneShot("66_service_audio_phone");
    serviceMain();
    servicePage("network diagnostics", "network diagnostics");
    add("service pages: the network check is idle", [this] {
        const auto& page = app_.serviceMenu();
        check(page.selectedLabel() == "run check", "the network page does not start on its run check row");
        return true;
    });
    shot("66_service_network");
    phoneShot("66_service_network_phone");
    serviceMain();
    servicePage("storage", "storage");
    shot("66_service_storage");
    phoneShot("66_service_storage_phone");
    serviceMain();
    servicePage("replay check", "replay check");
    add("service pages: run the replay check", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("service pages: every replay checked, none mismatched", [this] {
        const auto& sm = app_.serviceMenu();
        if (sm.replayCheck().running() || !sm.replayCheck().started()) return false;
        check(sm.replayCheck().count(arcade::ReplayVerdict::Mismatch) == 0, "a saved replay no longer plays back the same: " + sm.replayCheck().summary());
        return true;
    }, 60);
    add("service pages: let it draw", settle(0.3));
    shot("66_service_replays");
    phoneShot("66_service_replays_phone");
    serviceMain();
    add("service pages: leave without saving", serviceSelect("exit without saving"));
    waitFor("service pages: closed", [this] { return !app_.serviceMenu().isOpen(); }, 5);
    // ---- 1.3: the connection monitor over an online match (the loopback relay and the friend who
    // joins, from the online steps), then watching: the extras' watch page and a CPU exhibition in the
    // spectator view, its focus moved one lane on.
    add("netinfo: O on attract", taps(SDL_SCANCODE_O, 1));
    waitFor("netinfo: the online menu", [O] { return O().page() == arcade::OnlinePage::Menu; }, 5);
    add("netinfo: host a room", onlineRow("host a room", SDL_SCANCODE_RETURN));
    waitFor("netinfo: the friend joins", [O] {
        return O().page() == arcade::OnlinePage::Lobby && O().client() && O().client()->roster().humans() == 2 && O().pingMs(1).has_value();
    }, 20);
    add("netinfo: N shows the monitor in the room", taps(SDL_SCANCODE_N, 1));
    waitFor("netinfo: it is showing", [this] { return app_.netInfoShown(); }, 3);
    add("netinfo: vote", onlineRow("vote", SDL_SCANCODE_RETURN));
    waitFor("netinfo: everyone is ready", [O] { return O().client()->roster().allReady(); }, 10);
    add("netinfo: start", onlineRow("start", SDL_SCANCODE_RETURN));
    waitFor("netinfo: the match runs with the monitor over it", [this, A, O] {
        return O().page() == arcade::OnlinePage::Match && A().state() == ArcadeState::Playing && A().linked() && app_.netInfoShown();
    }, 10);
    auto netPlayed = std::make_shared<double>(0.0);
    waitFor("netinfo: a few seconds of careful play (pings, rollbacks)", [this, M, netPlayed] {
        drive({P::Oracle, P::Idle, P::Idle, P::Idle});
        const bool playing = M() && M()->phase() == gameplay::MatchPhase::Playing;
        if (playing) *netPlayed += kDt;
        return playing && *netPlayed > 2.5 && M()->roundTime() > 0.8;
    }, 60);
    shot("67_netinfo");
    phoneShot("67_netinfo_phone");
    add("netinfo: N hides it", taps(SDL_SCANCODE_N, 1));
    waitFor("netinfo: hidden", [this] { return !app_.netInfoShown(); }, 3);
    add("netinfo: leave the room", once([O] { O().leaveRoom(); }));
    waitFor("netinfo: the online menu, the room gone", [A, O] {
        return O().page() == arcade::OnlinePage::Menu && !A().linked() && O().client() == nullptr;
    }, 10);
    add("netinfo: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("netinfo: attract again", [A, O] { return !O().isOpen() && A().state() == ArcadeState::Attract; }, 5);

    add("watch: X opens the extras", taps(SDL_SCANCODE_X, 1));
    waitFor("watch: the extras are open", [this] { return app_.extrasMenu().isOpen() && app_.extrasMenu().current(); }, 5);
    // Steered to the row: the extras open on whichever row was picked last.
    waitFor("watch: to the watch row", [this] {
        const auto* at = app_.extrasMenu().current();
        if (at && at->row == arcade::ExtrasRow::Watch) return true;
        if (tick_ % 4 == 0 && at) tapKey(at->row < arcade::ExtrasRow::Watch ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP);
        return false;
    }, 10);
    add("watch: enter", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("watch: the watch page, set for a cpu exhibition", [this] {
        const auto& w = app_.watchMenu();
        return w.isOpen() && !app_.extrasMenu().isOpen() && w.kind() == arcade::WatchKind::Exhibition;
    }, 5);
    add("watch: four cpus of mixed skill, the record games listed", [this, labels] {
        const auto& w = app_.watchMenu();
        check(w.skills().size() == 4, std::format("{} cpus", w.skills().size()));
        check(labels(w.menu()).find("start watching") != std::string::npos, "rows: " + labels(w.menu()));
        return true;
    });
    add("watch: let the rows come in", settle(0.8));
    shot("68_watch_setup");
    phoneShot("68_watch_setup_phone");
    waitFor("watch: down to start watching", [this] {
        const auto& page = app_.watchMenu().menu();
        const int at = page.selected();
        if (at >= 0 && static_cast<std::size_t>(at) < page.items().size() && page.items()[static_cast<std::size_t>(at)].label == "start watching") return true;
        if (tick_ % 4 == 0) tapKey(SDL_SCANCODE_DOWN);
        return false;
    }, 10);
    add("watch: enter starts it", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("watch: the exhibition runs in the spectator view", [this, A, M] {
        return !app_.watchMenu().isOpen() && A().state() == ArcadeState::Playing && A().watching() && M() && app_.spectator().focus() >= 0 &&
               A().lineup().humans == 0;
    }, 10);
    waitFor("watch: cpu play until the feed has news, in a round under way", [this, M] {
        const gameplay::Match* m = M();
        return m && !m->over() && !app_.spectator().feed().empty() && m->phase() == gameplay::MatchPhase::Playing && m->roundTime() > 1.5;
    }, 240);
    auto focusBefore = std::make_shared<int>(-1);
    add("watch: note the lane in focus", once([this, focusBefore] { *focusBefore = app_.spectator().focus(); }));
    add("watch: right follows the next lane", taps(SDL_SCANCODE_RIGHT, 1));
    waitFor("watch: the focus moved", [this, focusBefore] { return app_.spectator().focus() >= 0 && app_.spectator().focus() != *focusBefore; }, 3);
    add("watch: let it draw", settle(0.3));
    shot("68_watch_match");
    phoneShot("68_watch_match_phone");
    add("watch: leave it", once([A] { A().quitMatch(); }));
    waitFor("watch: back on the watch page, nothing kept", [this, A] {
        return app_.watchMenu().isOpen() && !A().watching() && A().state() == ArcadeState::Attract;
    }, 10);
    add("watch: back", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("watch: the extras again, on the watch row", [this] {
        const auto* at = app_.extrasMenu().current();
        return !app_.watchMenu().isOpen() && app_.extrasMenu().isOpen() && at && at->row == arcade::ExtrasRow::Watch;
    }, 5);
    add("watch: back to the title", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("watch: attract", [this, A] { return !app_.extrasMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);

    // ---- the end credits (docs/RULES.md "The end credits"): from the extras' last row, fast forward to
    // the studio's logo, then on to the last card, which earns goodbye, spindle and leads back to the
    // extras; then the credits key on the title, left early, which does not count.
    const auto creditsBefore = std::make_shared<std::uint64_t>(0);
    const auto logoMiddle = [this] { // the logo line's middle, in rows from the top of the screen
        const arcade::EndCredits& roll = app_.endCredits();
        for (std::size_t i = 0; i < roll.lines().size(); ++i)
            if (roll.lines()[i].kind == arcade::RollLineKind::Logo)
                return static_cast<double>(arcade::kRollVisibleRows + roll.lineTop(i) + arcade::rollLineRows(arcade::RollLineKind::Logo) * 0.5f) - roll.scroll();
        return -1.0;
    };
    add("credits: X opens the extras", once([this, A, creditsBefore] {
        *creditsBefore = A().progress().stats().creditsWatched;
        tapKey(SDL_SCANCODE_X);
    }));
    waitFor("credits: the extras are open", [this] { return app_.extrasMenu().isOpen() && app_.extrasMenu().current(); }, 5);
    waitFor("credits: to the credits row", [this] {
        const auto* at = app_.extrasMenu().current();
        if (at && at->row == arcade::ExtrasRow::Credits) return true;
        if (tick_ % 4 == 0 && at) tapKey(at->row < arcade::ExtrasRow::Credits ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP);
        return false;
    }, 10);
    add("credits: enter rolls them", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("credits: rolling from the extras, the last spin's numbers woven in", [this] {
        const arcade::EndCredits& roll = app_.endCredits();
        if (!roll.isOpen() || app_.extrasMenu().isOpen()) return false;
        check(roll.fromExtras(), "not from the extras");
        const auto& lines = roll.lines();
        check(std::any_of(lines.begin(), lines.end(), [](const arcade::RollLine& l) { return l.kind == arcade::RollLineKind::Name && l.text == "Pixelated Studios"; }),
              "no studio");
        check(std::any_of(lines.begin(), lines.end(), [](const arcade::RollLine& l) { return l.kind == arcade::RollLineKind::Number && l.text == "games played"; }),
              "no numbers");
        check(app_.screenKey() == "credits", "screen " + app_.screenKey());
        return true;
    }, 5);
    add("credits: enter fast-forwards", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("credits: the logo in the middle", [this, logoMiddle] {
        const double middle = static_cast<double>(arcade::kRollVisibleRows) * 0.5;
        check(app_.endCredits().fast() || logoMiddle() <= middle, "not fast");
        return logoMiddle() <= middle;
    }, 20);
    add("credits: enter, back to its own pace", taps(SDL_SCANCODE_RETURN, 1));
    add("credits: let it draw", settle(0.3));
    add("credits: at its own pace", [this] {
        check(!app_.endCredits().fast(), "still fast");
        return true;
    });
    shot("69_credits");
    phoneShot("69_credits_phone");
    add("credits: enter fast-forwards to the end", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("credits: the last card - goodbye, spindle earned", [this, A, creditsBefore] {
        const arcade::EndCredits& roll = app_.endCredits();
        if (!roll.atEnd()) return false;
        check(roll.watched(), "not watched");
        check(A().progress().stats().creditsWatched == *creditsBefore + 1, std::format("watched {} times", A().progress().stats().creditsWatched));
        check(A().progress().earned(arcade::Achievement::Goodbye), "goodbye, spindle not earned");
        check(roll.lines().back().text == "goodbye, spindle", "last card: " + roll.lines().back().text);
        return true;
    }, 60);
    add("credits: the last card stays", settle(arcade::kRollEndHold + 0.4));
    add("credits: a press can leave now", [this] {
        check(app_.endCredits().canLeave(), "cannot leave yet");
        return true;
    });
    shot("70_credits_end");
    phoneShot("70_credits_end_phone");
    add("credits: enter leaves", taps(SDL_SCANCODE_RETURN, 1));
    waitFor("credits: the extras again, on the credits row, watched", [this] {
        const auto* at = app_.extrasMenu().current();
        if (app_.endCredits().isOpen() || !app_.extrasMenu().isOpen() || !at) return false;
        check(at->row == arcade::ExtrasRow::Credits, std::format("on {}", arcade::extrasRowName(at->row)));
        check(at->note.starts_with("watched"), "note: " + at->note);
        return true;
    }, 5);
    add("credits: back to the title", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("credits: attract", [this, A] { return !app_.extrasMenu().isOpen() && A().state() == ArcadeState::Attract; }, 5);
    add("credits: G on the title rolls them", taps(SDL_SCANCODE_G, 1));
    waitFor("credits: rolling from the title", [this] { return app_.endCredits().isOpen() && !app_.endCredits().fromExtras(); }, 5);
    add("credits: a moment of it", settle(1.0));
    add("credits: back leaves early", taps(SDL_SCANCODE_BACKSPACE, 1));
    waitFor("credits: attract, and not counted", [this, A, creditsBefore] {
        if (app_.endCredits().isOpen()) return false;
        check(!app_.extrasMenu().isOpen() && A().state() == ArcadeState::Attract, "not back on attract");
        check(A().progress().stats().creditsWatched == *creditsBefore + 1, std::format("watched {} times", A().progress().stats().creditsWatched));
        return true;
    }, 5);
    add("credits: goodbye, spindle opened the curtain call theme", [this, A] {
        check(A().progress().themeAvailable(render::ThemeId::CurtainCall, false), "curtain call still locked");
        return true;
    });

    // ---- the platinum theme (docs/RULES.md "Themes and needle skins"): every medal platinum, merged in at
    // the very end so nothing after it is changed; worn with the obsidian needles.
    add("platinum: every medal platinum (a merged-in cabinet)", once([A] {
        std::string ini = "[Achievements]\n";
        for (std::size_t i = 0; i < arcade::kAchievementCount; ++i)
            ini += std::format("{} = 1\n", arcade::achievementInfo(static_cast<arcade::Achievement>(i)).key);
        ini += "[Tiers]\n";
        for (std::size_t i = 0; i < arcade::kAchievementCount; ++i)
            ini += std::format("{} = platinum\n", arcade::achievementInfo(static_cast<arcade::Achievement>(i)).key);
        A().progress().merge(arcade::Progress::parse(config::IniDocument::parse(ini)));
        A().progress().takeTierUps(); // merged, not earned: no pop-ups
    }));
    add("platinum: open now, worn with obsidian needles", [this, A, wear] {
        check(A().progress().allPlatinum(), "not every medal is platinum");
        check(A().progress().themeAvailable(render::ThemeId::Platinum, false), "platinum still locked");
        wear({render::ThemeId::Platinum, render::NeedleSkin::Obsidian})();
        check(A().theme() == render::ThemeId::Platinum && A().needleSkin() == render::NeedleSkin::Obsidian,
              std::format("drawing {} / {}", render::themeKey(A().theme()), render::needleSkinKey(A().needleSkin())));
        return true;
    });
    add("platinum: let it draw (the title pinned whole)", settle(2.5));
    shot("71_platinum");
    phoneShot("71_platinum_phone");

    // ---- the curtain call theme (1.3's own, opened by the credits above): on the title, then over the
    // bots' demo, worn with gold needles.
    add("curtain call: worn with gold needles", [this, A, wear] {
        wear({render::ThemeId::CurtainCall, render::NeedleSkin::Gold})();
        check(A().theme() == render::ThemeId::CurtainCall && A().needleSkin() == render::NeedleSkin::Gold,
              std::format("drawing {} / {}", render::themeKey(A().theme()), render::needleSkinKey(A().needleSkin())));
        return true;
    });
    waitFor("curtain call: the title page", [A] { return A().state() == ArcadeState::Attract && A().attractPage() == AttractPage::Title; }, 120);
    add("curtain call: let it draw", settle(1.6));
    shot("72_curtain_call");
    phoneShot("72_curtain_call_phone");
    waitFor("curtain call: the bots' demo, needles on every circle", [A, M] {
        return A().attractPage() == AttractPage::Demo && M() && M()->phase() == gameplay::MatchPhase::Playing &&
               M()->field(0).attachedAngles().size() >= 3 && M()->field(3).attachedAngles().size() >= 3;
    }, 120);
    shot("72_curtain_call_demo");
    waitFor("curtain call: the app icon follows", [this] { return app_.appIcon() && *app_.appIcon() == "curtain_call"; }, 5);
    add("curtain call: classic again", wear({render::ThemeId::Classic, render::NeedleSkin::Classic}));
}

// Every achievement's icon, gold line art on black (as the stats page draws an earned one), written
// as ach_icons/<key>.bmp: artwork for stores and achievement services. A screen smaller than `size`
// (a phone emulator can be 640 x 320) gets the largest square that fits; the store artwork comes from
// a desktop run, where the full size fits.
void SelfTest::exportAchievementIcons(int requested) {
    constexpr render::Color kEarnedGold{1.0f, 0.82f, 0.3f, 1.0f};
    constexpr float kIconFill = 0.42f; // the icon's radius as a share of the image (a margin all round)
    constexpr int kSmallestIcon = 64;
    SDL_Renderer* sdl = app_.display().renderer();
    int w = 0, h = 0;
    if (!SDL_GetCurrentRenderOutputSize(sdl, &w, &h)) {
        check(false, std::format("the screen size is unknown: {}", SDL_GetError()));
        return;
    }
    const int size = std::min({requested, w, h});
    if (size < kSmallestIcon) {
        check(false, std::format("the screen ({} x {}) is too small for an icon", w, h));
        return;
    }
    if (size < requested) log::info("selftest: icons drawn at {} px, the screen is {} x {}", size, w, h);
    const auto dir = out_ / "ach_icons";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    render::Renderer2D& r = *app_.renderer_;
    r.setTheme(&render::theme(render::ThemeId::Classic));
    const float half = static_cast<float>(size) * 0.5f;
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i) {
        const auto a = static_cast<arcade::Achievement>(i);
        r.begin(render::colors::kBlack);
        menus::drawAchievementIcon(r, a, {half, half}, half * 2.0f * kIconFill, kEarnedGold);
        r.end();
        const SDL_Rect rect{0, 0, size, size};
        sdl::SurfacePtr surface(SDL_RenderReadPixels(sdl, &rect));
        SDL_RenderPresent(sdl);
        const std::string name = std::format("ach_icons/{}.bmp", arcade::achievementInfo(a).key);
        if (!surface || !SDL_SaveBMP(surface.get(), pathToUtf8(out_ / name).c_str())) {
            check(false, std::format("icon {} not written: {}", name, SDL_GetError()));
            return;
        }
        shots_.push_back(name);
    }
}

// ------------------------------------------------------------------ runner

void SelfTest::beforeTick() {
    if (done_) return;
    ++tick_;
    for (auto& [ticks, fn] : releases_) {
        if (--ticks <= 0 && fn) {
            fn();
            fn = nullptr;
        }
    }
    std::erase_if(releases_, [](const auto& r) { return !r.second; });

    if (current_ >= steps_.size()) {
        finish(true);
        return;
    }
    Step& s = steps_[current_];
    stepTime_ += kDt;
    failures_.clear();
    const bool complete = s.run();
    if (!failures_.empty()) {
        results_.push_back({s.name, false, stepTime_, failures_});
        log::error("selftest: FAIL {} ({})", s.name, failures_);
        finish(false);
        return;
    }
    if (complete) {
        results_.push_back({s.name, true, stepTime_, {}});
        log::info("selftest: ok   {} ({:.2f} s)", s.name, stepTime_);
        ++current_;
        stepTime_ = 0.0;
    } else if (stepTime_ > s.timeout) {
        const auto& a = app_.arcadeMachine();
        results_.push_back({s.name, false, stepTime_, std::format("timed out after {:.0f} s (state {})", s.timeout, arcade::arcadeStateName(a.state()))});
        log::error("selftest: FAIL {} (timeout)", s.name);
        finish(false);
    }
}

void SelfTest::finish(bool ok) {
    if (done_) return;
    done_ = true;
    std::string report = std::format("spindle self-test: {}\n\n", ok ? "PASS" : "FAIL");
    for (const Result& r : results_)
        report += std::format("{}  {:<70} {:8.2f} s  {}\n", r.ok ? "ok  " : "FAIL", r.name, r.seconds, r.detail);
    if (!ok && current_ + 1 < steps_.size()) report += std::format("\n{} step(s) not run after the failure\n", steps_.size() - current_ - 1);
    report += "\nscreenshots:\n";
    for (const auto& s : shots_) report += "  " + s + "\n";
    std::string err;
    config::writeFileAtomic(out_ / "selftest_report.txt", report, &err);
    log::info("selftest: {} ({} of {} steps passed)", ok ? "PASS" : "FAIL", ok ? results_.size() : results_.size() - 1, steps_.size());
    app_.requestQuit(ok ? 0 : 1);
}

} // namespace spindle
