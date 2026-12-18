// 1.3's service menu pages (docs/SERVICE_MENU.md): the cabinet and its effects, and the controller,
// audio, network, storage and replay diagnostics. The models behind them are SDL-free (arcade/Cabinet,
// arcade/CabinetEffects, arcade/ReplayIntegrity, menus/Diagnostics, net/RelayProbe); this file only
// lays them out as rows.

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>

#include <SDL3/SDL.h>

#include "arcade/Cabinet.hpp"
#include "arcade/CabinetEffects.hpp"
#include "engine/Branding.hpp"
#include "menus/ServiceMenu.hpp"

namespace spindle::menus {
namespace {

// A row that only shows something (not selectable).
MenuItem infoItem(std::string label, std::function<std::string()> value, bool separator = false) {
    MenuItem m;
    m.label = std::move(label);
    m.value = std::move(value);
    m.enabled = false;
    m.separatorBefore = separator;
    return m;
}

template <class E, std::size_t N>
void cycleIn(E& value, const std::array<E, N>& options, int dir) {
    const auto it = std::find(options.begin(), options.end(), value);
    const int n = static_cast<int>(N);
    int i = it == options.end() ? 0 : static_cast<int>(it - options.begin());
    i = ((i + dir) % n + n) % n;
    value = options[static_cast<std::size_t>(i)];
}

constexpr std::array kLogos{config::LogoStyle::Needles, config::LogoStyle::Plain, config::LogoStyle::Wave};
constexpr std::array kClocks{config::ClockStyle::Off, config::ClockStyle::H24, config::ClockStyle::H12};
constexpr std::array kPrompts{config::PromptStyle::Blink, config::PromptStyle::Fast, config::PromptStyle::Pulse, config::PromptStyle::Steady};
constexpr std::array kEffectKinds{arcade::EffectKind::Score, arcade::EffectKind::Victory, arcade::EffectKind::Elimination, arcade::EffectKind::Transition};

constexpr int kRumbleMs = 500;              // the rumble test's length
constexpr float kRumbleStrength = 0.6f;     // of full strength, both motors
constexpr std::size_t kValueChars = 46;     // long values (paths, GUIDs, errors) are shortened to this
constexpr int kSecondsStep = 1;
constexpr int kLongSecondsStep = 5;         // the demo and the record game, the idle wait
constexpr int kDimStep = 5;

std::string signedAxis(float v) { return std::format("{:+.2f}", v); }

input::InputDevice* findController(input::InputSystem& in, std::uint32_t id) {
    input::InputDevice* first = nullptr;
    for (const auto& d : in.devices().devices()) {
        if (d->kind == input::DeviceKind::Keyboard) continue;
        if (d->id == id) return d.get();
        if (!first) first = d.get();
    }
    return first;
}

BatteryState batteryOf(SDL_PowerState s) {
    switch (s) {
    case SDL_POWERSTATE_ERROR: return BatteryState::Error;
    case SDL_POWERSTATE_UNKNOWN: return BatteryState::Unknown;
    case SDL_POWERSTATE_ON_BATTERY: return BatteryState::OnBattery;
    case SDL_POWERSTATE_NO_BATTERY: return BatteryState::Wired;
    case SDL_POWERSTATE_CHARGING: return BatteryState::Charging;
    case SDL_POWERSTATE_CHARGED: return BatteryState::Charged;
    }
    return BatteryState::Unknown;
}

} // namespace

// ------------------------------------------------------------------ cabinet

void ServiceMenu::addCabinetItems(std::vector<MenuItem>& items) {
    auto& cab = edit_.cabinet;
    items.push_back(infoItem("attract loop", [] { return std::string("select shows or hides   left / right moves"); }));
    for (const arcade::AttractRow& row : arcade::attractRows(cab.attractPages)) {
        MenuItem m;
        const arcade::AttractPage page = row.page;
        m.label = std::string(arcade::attractPageName(page));
        m.value = [this, page] {
            for (const arcade::AttractRow& r : arcade::attractRows(edit_.cabinet.attractPages))
                if (r.page == page) return r.shown ? std::format("{}  shown", r.position) : std::string("hidden");
            return std::string("hidden");
        };
        const std::string label = m.label;
        m.activate = [this, page, label] {
            edit_.cabinet.attractPages = arcade::toggleAttractPage(edit_.cabinet.attractPages, page);
            reselect_ = label;
            rebuildPending_ = true;
        };
        m.adjust = [this, page, label](int dir) {
            edit_.cabinet.attractPages = arcade::moveAttractPage(edit_.cabinet.attractPages, page, dir);
            reselect_ = label;
            rebuildPending_ = true;
        };
        items.push_back(std::move(m));
    }
    bool first = true;
    for (std::size_t i = 0; i < arcade::kAttractPageCount; ++i) {
        const auto page = static_cast<arcade::AttractPage>(i);
        const arcade::SecondsRange range = arcade::attractSecondsRange(page);
        const bool longPage = page == arcade::AttractPage::Demo || page == arcade::AttractPage::Replay;
        MenuItem m = intItem(std::format("{} seconds", arcade::attractPageName(page)), arcade::attractSecondsRef(cab, page), range.lo, range.hi,
                             longPage ? kLongSecondsStep : kSecondsStep, " s");
        m.separatorBefore = first;
        first = false;
        items.push_back(std::move(m));
    }
    MenuItem mode;
    mode.label = "demo mode";
    mode.separatorBefore = true;
    mode.value = [this] { return edit_.cabinet.demoMode; };
    mode.adjust = [this](int dir) {
        std::vector<std::string> keys{"any"};
        for (gameplay::ModeId m : gameplay::kVoteModes) keys.emplace_back(gameplay::modeKey(m));
        const auto it = std::find(keys.begin(), keys.end(), edit_.cabinet.demoMode);
        const int n = static_cast<int>(keys.size());
        int i = it == keys.end() ? 0 : static_cast<int>(it - keys.begin());
        i = ((i + dir) % n + n) % n;
        edit_.cabinet.demoMode = keys[static_cast<std::size_t>(i)];
    };
    items.push_back(std::move(mode));
    items.push_back(intItem("demo cpus", cab.demoCpus, config::kDemoCpusMin, config::kDemoCpusMax));

    MenuItem logo;
    logo.label = "logo";
    logo.separatorBefore = true;
    logo.value = [this] { return std::string(config::logoStyleKey(edit_.cabinet.logo)); };
    logo.adjust = [this](int dir) { cycleIn(edit_.cabinet.logo, kLogos, dir); };
    items.push_back(std::move(logo));
    // The tagline steps through the built-in line, none, and the operator's own text when settings.ini has one.
    MenuItem tag;
    tag.label = "tagline";
    tag.value = [this] {
        const std::string& t = edit_.cabinet.tagline;
        if (t.empty()) return std::string("built in");
        if (t == "-") return std::string("none");
        return shortenMiddle(std::format("\"{}\"", t), kValueChars);
    };
    tag.adjust = [this](int dir) {
        std::vector<std::string> options{"", "-"};
        const std::string& own = host_.currentSettings().cabinet.tagline;
        if (!own.empty() && own != "-") options.push_back(own);
        const auto it = std::find(options.begin(), options.end(), edit_.cabinet.tagline);
        const int n = static_cast<int>(options.size());
        int i = it == options.end() ? 0 : static_cast<int>(it - options.begin());
        i = ((i + dir) % n + n) % n;
        edit_.cabinet.tagline = options[static_cast<std::size_t>(i)];
    };
    items.push_back(std::move(tag));
    MenuItem clock;
    clock.label = "clock";
    clock.value = [this] { return std::string(config::clockStyleKey(edit_.cabinet.clock)); };
    clock.adjust = [this](int dir) { cycleIn(edit_.cabinet.clock, kClocks, dir); };
    items.push_back(std::move(clock));
    MenuItem prompt;
    prompt.label = "start prompt";
    prompt.value = [this] { return std::string(config::promptStyleKey(edit_.cabinet.prompt)); };
    prompt.adjust = [this](int dir) { cycleIn(edit_.cabinet.prompt, kPrompts, dir); };
    items.push_back(std::move(prompt));

    MenuItem idle = intItem("idle seconds", cab.idleSeconds, config::kIdleSecondsMin, config::kIdleSecondsMax, kLongSecondsStep, " s");
    idle.separatorBefore = true;
    items.push_back(std::move(idle));
    MenuItem dim = intItem("dim after", cab.dimMinutes, 0, config::kDimMinutesMax, kDimStep, " min");
    dim.value = [this] { return edit_.cabinet.dimMinutes == 0 ? std::string("never") : std::format("{} min", edit_.cabinet.dimMinutes); };
    items.push_back(std::move(dim));
    items.push_back(boolItem("attract sound", edit_.audio.attractSound));

    MenuItem reset = actionItem("cabinet defaults", [this] {
        if (confirm("cabinet defaults")) {
            edit_.cabinet = host_.defaultSettings().cabinet;
            notice_ = "cabinet defaults loaded - save & exit to keep them";
            noticeTime_ = 3.0;
            reselect_ = "cabinet defaults";
            rebuildPending_ = true;
        }
    });
    reset.value = [this] { return std::string(pendingConfirm_ == "cabinet defaults" ? "press again to confirm" : ""); };
    reset.separatorBefore = true;
    items.push_back(std::move(reset));
}

// ------------------------------------------------------------------ effects

void ServiceMenu::addEffectsItems(std::vector<MenuItem>& items) {
    items.push_back(infoItem("medals", [this] {
        const arcade::MedalCounts m = arcade::medalCounts(host_.arcadeMachine().progress());
        const auto at = [&m](arcade::Tier t) { return m.atLeast[static_cast<std::size_t>(t)]; };
        return std::format("bronze {}  silver {}  gold {}  platinum {}", at(arcade::Tier::Bronze), at(arcade::Tier::Silver), at(arcade::Tier::Gold),
                           at(arcade::Tier::Platinum));
    }));
    if (edit_.accessibility.reduceFlashes)
        items.push_back(infoItem("reduce flashes is on", [] { return std::string("only calm looks are drawn"); }));
    bool first = true;
    for (arcade::EffectKind kind : kEffectKinds) {
        MenuItem m;
        m.label = std::string(arcade::effectKindName(kind));
        m.separatorBefore = first;
        first = false;
        m.value = [this, kind] {
            const int option = arcade::effectOption(edit_.effects, kind);
            std::string v = arcade::effectOptionName(kind, option);
            if (!arcade::effectUnlocked(kind, option, arcade::medalCounts(host_.arcadeMachine().progress())))
                v += std::format(" - locked: {}", arcade::effectRequirement(kind, option));
            else if (edit_.accessibility.reduceFlashes && !arcade::effectCalm(kind, option))
                v += " - off: reduce flashes";
            return v;
        };
        m.adjust = [this, kind](int dir) {
            const int n = arcade::kEffectOptionCount;
            const int option = ((arcade::effectOption(edit_.effects, kind) + dir) % n + n) % n;
            arcade::setEffectOption(edit_.effects, kind, option);
        };
        items.push_back(std::move(m));
    }
    // What each look needs, all in one place.
    bool head = true;
    for (arcade::EffectKind kind : kEffectKinds) {
        for (int option = 1; option < arcade::kEffectOptionCount; ++option) {
            items.push_back(infoItem(std::format("{}: {}", arcade::effectKindName(kind), arcade::effectOptionName(kind, option)),
                                     [this, kind, option] {
                                         const bool open = arcade::effectUnlocked(kind, option, arcade::medalCounts(host_.arcadeMachine().progress()));
                                         return open ? std::string("unlocked") : std::format("locked - {}", arcade::effectRequirement(kind, option));
                                     },
                                     head));
            head = false;
        }
    }
}

// ------------------------------------------------------------------ controllers

void ServiceMenu::addControllerItems(std::vector<MenuItem>& items) {
    MenuItem pick;
    pick.label = "controller";
    pick.value = [this] {
        auto& sys = host_.inputSystem();
        int n = 0, at = 0;
        const input::InputDevice* shown = findController(sys, diagDevice_);
        for (const auto& d : sys.devices().devices()) {
            if (d->kind == input::DeviceKind::Keyboard) continue;
            ++n;
            if (d.get() == shown) at = n;
        }
        if (!shown) return std::string("none connected");
        return shortenMiddle(std::format("{} of {}  {}", at, n, shown->name), kValueChars);
    };
    pick.adjust = [this](int dir) {
        std::vector<std::uint32_t> ids;
        for (const auto& d : host_.inputSystem().devices().devices())
            if (d->kind != input::DeviceKind::Keyboard) ids.push_back(d->id);
        if (ids.empty()) return;
        const input::InputDevice* shown = findController(host_.inputSystem(), diagDevice_);
        const auto it = std::find(ids.begin(), ids.end(), shown ? shown->id : ids.front());
        const int n = static_cast<int>(ids.size());
        int i = it == ids.end() ? 0 : static_cast<int>(it - ids.begin());
        diagDevice_ = ids[static_cast<std::size_t>(((i + dir) % n + n) % n)];
    };
    items.push_back(std::move(pick));
    const auto device = [this]() { return findController(host_.inputSystem(), diagDevice_); };
    items.push_back(infoItem("guid", [device] {
        const auto* d = device();
        return d ? d->guid : std::string("-");
    }));
    items.push_back(infoItem("type  /  serial", [device] {
        const auto* d = device();
        return d ? std::format("{}  /  {}", d->typeLabel, d->serial.empty() ? std::string("-") : shortenMiddle(d->serial, 20)) : std::string("-");
    }));
    items.push_back(infoItem("station", [device] {
        const auto* d = device();
        return !d ? std::string("-") : d->station >= 0 ? std::format("P{}", d->station + 1) : std::string("not assigned");
    }));
    items.push_back(infoItem("mapping", [this, device] {
        const auto* d = device();
        if (!d) return std::string("-");
        return std::string(mappingSourceName(mappingSource(d->gamepad != nullptr, host_.controllerInDatabase(d->guid))));
    }));
    items.push_back(infoItem("battery", [device] {
        const auto* d = device();
        if (!d) return std::string("-");
        int percent = -1;
        const SDL_PowerState s = d->gamepad ? SDL_GetGamepadPowerInfo(d->gamepad.get(), &percent)
                                 : d->joystick ? SDL_GetJoystickPowerInfo(d->joystick.get(), &percent)
                                               : SDL_POWERSTATE_UNKNOWN;
        return formatBattery(batteryOf(s), percent);
    }));
    items.push_back(infoItem("buttons held", [device] {
        const auto* d = device();
        if (!d) return std::string("-");
        std::string out;
        if (d->gamepad) {
            for (std::size_t b = 0; b < d->buttons.size(); ++b)
                if (d->buttons[b])
                    if (const char* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(b))) out += (out.empty() ? "" : " ") + std::string(name);
        } else {
            for (std::size_t b = 0; b < d->rawButtons.size(); ++b)
                if (d->rawButtons[b]) out += std::format("{}b{}", out.empty() ? "" : " ", b);
            if (d->hat != 0) out += std::format("{}hat {}", out.empty() ? "" : " ", d->hat);
        }
        return out.empty() ? std::string("none") : shortenMiddle(out, kValueChars);
    }, true));
    items.push_back(infoItem("left stick", [device] {
        const auto* d = device();
        if (!d) return std::string("-");
        if (!d->gamepad) {
            std::string out;
            for (std::size_t a = 0; a < std::min<std::size_t>(d->rawAxes.size(), 4); ++a) out += std::format("{}{}", out.empty() ? "" : "  ", signedAxis(d->rawAxes[a]));
            return out.empty() ? std::string("no axes") : "axes " + out;
        }
        return std::format("x {}  y {}", signedAxis(d->axes[SDL_GAMEPAD_AXIS_LEFTX]), signedAxis(d->axes[SDL_GAMEPAD_AXIS_LEFTY]));
    }));
    items.push_back(infoItem("right stick", [device] {
        const auto* d = device();
        if (!d || !d->gamepad) return std::string("-");
        return std::format("x {}  y {}", signedAxis(d->axes[SDL_GAMEPAD_AXIS_RIGHTX]), signedAxis(d->axes[SDL_GAMEPAD_AXIS_RIGHTY]));
    }));
    items.push_back(infoItem("triggers", [device] {
        const auto* d = device();
        if (!d || !d->gamepad) return std::string("-");
        return std::format("left {:.2f}  right {:.2f}", d->axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER], d->axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER]);
    }));
    MenuItem rumble = actionItem("rumble test", [this, device] {
        auto* d = device();
        const auto strength = static_cast<Uint16>(kRumbleStrength * 65535.0f);
        const bool ok = d && (d->gamepad ? SDL_RumbleGamepad(d->gamepad.get(), strength, strength, kRumbleMs)
                                         : d->joystick && SDL_RumbleJoystick(d->joystick.get(), strength, strength, kRumbleMs));
        notice_ = !d ? "no controller to rumble" : ok ? std::format("rumbling for {} ms", kRumbleMs) : "this controller cannot rumble";
        noticeTime_ = 2.0;
    }, [] { return std::format("{} ms", kRumbleMs); });
    rumble.separatorBefore = true;
    items.push_back(std::move(rumble));
}

// ------------------------------------------------------------------ audio

void ServiceMenu::addAudioItems(std::vector<MenuItem>& items) {
    items.push_back(infoItem("audio", [this] { return std::string(host_.audioStats().open ? "playing" : "no device - running silent"); }));
    items.push_back(infoItem("device", [this] {
        const AudioStats a = host_.audioStats();
        return a.open ? shortenMiddle(a.device, kValueChars) : std::string("-");
    }));
    items.push_back(infoItem("device format", [this] {
        const AudioStats a = host_.audioStats();
        return formatAudioFormat(a.deviceRate, a.deviceFrames);
    }));
    items.push_back(infoItem("mixer", [this] {
        const AudioStats a = host_.audioStats();
        return std::format("{} Hz mono, {} voices", a.mixRate, a.voices);
    }));
    items.push_back(infoItem("voices busy", [this] {
        const AudioStats a = host_.audioStats();
        return std::format("{} of {}", a.busyVoices, a.voices);
    }, true));
    items.push_back(infoItem("last buffer", [this] {
        const AudioStats a = host_.audioStats();
        if (a.lastCallbackFrames <= 0 || a.mixRate <= 0) return std::string("-");
        return std::format("{} frames ({:.1f} ms)", a.lastCallbackFrames, 1000.0 * a.lastCallbackFrames / a.mixRate);
    }));
    MenuItem tone = actionItem("test tone", [this] { host_.playAudioTest(false); },
                               [] { return std::format("{:.0f} Hz for {:.0f} s", kTestToneHz, kTestToneSeconds); });
    tone.separatorBefore = true;
    items.push_back(std::move(tone));
    items.push_back(actionItem("sweep", [this] { host_.playAudioTest(true); },
                               [] { return std::format("{:.0f} Hz to {:.0f} kHz over {:.0f} s", kSweepFromHz, kSweepToHz / 1000.0, kSweepSeconds); }));
}

// ------------------------------------------------------------------ network

std::optional<net::RelayTarget> ServiceMenu::relayInUse() const { return net::relayTarget(edit_.online.server, kBuiltInRelay); }

void ServiceMenu::addNetworkItems(std::vector<MenuItem>& items) {
    if (!netProbe_) netProbe_ = std::make_unique<net::RelayProbe>();
    items.push_back(infoItem("relay", [this] {
        const auto target = relayInUse();
        if (!target) return std::string("none set");
        return shortenMiddle(std::format("{}{}", net::describeRelay(*target), edit_.online.server.empty() ? "  (built in)" : ""), kValueChars);
    }));
    MenuItem run = actionItem("run check", [this] {
        const auto target = relayInUse();
        if (!target) {
            notice_ = "no relay to check: set [Online] server";
            noticeTime_ = 3.0;
            return;
        }
        netProbe_->start(*target, std::format("{}/{}", kTitle, kVersion));
    }, [this] { return std::string(netProbe_->running() ? "checking..." : "on request, off the frame"); });
    run.separatorBefore = true;
    items.push_back(std::move(run));
    items.push_back(infoItem("status", [this] {
        const net::RelayCheck c = netProbe_->check();
        switch (c.state) {
        case net::RelayCheck::State::Idle: return std::string("idle - nothing checked yet");
        case net::RelayCheck::State::Running: return std::string("checking...");
        case net::RelayCheck::State::Done: return std::string(c.ok ? "the relay answered" : "failed");
        }
        return std::string("idle");
    }));
    items.push_back(infoItem("dns lookup", [this] { return formatMs(netProbe_->check().dnsMs); }));
    items.push_back(infoItem(relayInUse() && relayInUse()->ws ? (relayInUse()->ws->tls ? "wss handshake" : "ws handshake") : "udp ping", [this] {
        const net::RelayCheck c = netProbe_->check();
        if (c.state != net::RelayCheck::State::Done) return std::string("-");
        if (c.webSocket) return c.handshakeMs ? std::format("{}  (HTTP {})", formatMs(c.handshakeMs), c.httpStatus) : std::string("-");
        return std::format("{}  ({} of {} answered)", formatMs(c.pingMs), c.pingReplies, net::kRelayPings);
    }));
    items.push_back(infoItem("last error", [this] {
        const std::string e = netProbe_->check().lastError;
        return e.empty() ? std::string("none") : shortenMiddle(e, kValueChars);
    }));
}

// ------------------------------------------------------------------ storage

void ServiceMenu::addStorageItems(std::vector<MenuItem>& items) {
    const StorageReport r = host_.storageReport();
    items.push_back(infoItem("save folder", [folder = r.folder] { return folder.empty() ? std::string("-") : shortenMiddle(folder, kValueChars); }));
    items.push_back(infoItem("free space", [free = r.freeBytes] { return free ? formatBytes(*free) : std::string("unknown"); }));
    bool first = true;
    for (const StorageEntry& e : r.files) {
        items.push_back(infoItem(e.name, [bytes = e.bytes] { return bytes ? formatBytes(*bytes) : std::string("not saved yet"); }, first));
        first = false;
    }
    first = true;
    for (const StorageFolder& f : r.folders) {
        items.push_back(infoItem(f.name, [f] { return std::format("{} file{}, {}", f.files, f.files == 1 ? "" : "s", formatBytes(f.bytes)); }, first));
        first = false;
    }
    MenuItem refresh = actionItem("refresh", [this] {
        reselect_ = "refresh";
        rebuildPending_ = true;
    });
    refresh.separatorBefore = true;
    items.push_back(std::move(refresh));
}

// ------------------------------------------------------------------ replay check

void ServiceMenu::addReplayCheckItems(std::vector<MenuItem>& items) {
    MenuItem run = actionItem("run check", [this] {
        replayCheck_.start(host_.replayCheckFiles(), host_.arcadeMachine().replayBuild(),
                           [this](gameplay::ModeId m) -> gameplay::LevelProvider& { return host_.arcadeMachine().replayLevels(m); });
        reselect_ = "run check";
        rebuildPending_ = true; // a row per replay
    }, [this] { return replayCheck_.summary(); });
    items.push_back(std::move(run));
    items.push_back(infoItem("this build", [this] { return shortenMiddle(host_.arcadeMachine().replayBuild(), kValueChars); }));
    items.push_back(infoItem("now", [this] {
        if (!replayCheck_.running()) return std::string(replayCheck_.started() ? "done" : "-");
        return std::format("{:.0f}% of this replay", 100.0 * replayCheck_.currentProgress());
    }));
    for (std::size_t i = 0; i < replayCheck_.rows().size(); ++i) {
        MenuItem m = infoItem(replayCheck_.rows()[i].label, [this, i] {
            const arcade::ReplayCheckRow& row = replayCheck_.rows()[i];
            const std::string verdict(arcade::replayVerdictName(row.verdict));
            return row.detail.empty() ? verdict : shortenMiddle(std::format("{} - {}", verdict, row.detail), kValueChars);
        }, i == 0);
        items.push_back(std::move(m));
    }
}

} // namespace spindle::menus
