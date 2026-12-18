// Online play's flow (arcade/OnlinePlay): the pure pieces, then whole rooms through the in-process
// relay over a lossy simulated network, hosting and joining, against a scripted second device.

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/OnlineLinks.hpp"
#include "arcade/OnlinePlay.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelScript.hpp"
#include "input/TouchZones.hpp"

using namespace spindle;
using arcade::ArcadeMachine;
using arcade::ArcadeState;
using arcade::LoopbackLink;
using arcade::OnlinePage;
using arcade::OnlinePlay;

namespace {

arcade::BotFactory factory() {
    return [](config::Difficulty d, std::uint64_t seed) -> std::unique_ptr<bots::BotController> {
        std::string err;
        auto brain = bots::BotBrain::create(bots::BotBrain::embeddedSource(), d, seed, &err);
        if (!brain) return nullptr;
        return std::make_unique<bots::BotController>(std::move(brain));
    };
}

config::Settings onlineSettings() {
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 2024;
    s.gameplay.tries = 1;
    s.gameplay.readyDelay = 0.5;
    s.gameplay.roundTimeLimit = 15;
    s.gameplay.roundEndScreen = config::RoundEndScreen::Off;
    s.arcade.freePlay = false; // online is free play whatever the cabinet says
    return s;
}

const std::string kBuild = "1.2.1+online+test";

net::Seat human(std::uint8_t slot, std::int8_t vote) {
    net::Seat s;
    s.kind = net::SeatKind::Human;
    s.slot = slot;
    s.name = "P";
    s.vote = vote;
    s.ready = vote >= 0;
    return s;
}

// One cabinet with online play, ticked like the app ticks it; the room's second device is the
// loopback's scripted friend.
struct Cabinet {
    gameplay::LevelScript levels;
    ArcadeMachine arcade;
    OnlinePlay online;
    LoopbackLink::Options linkOptions;
    std::vector<arcade::ArcadeEvent> arcadeEvents;
    std::function<int(std::uint64_t)> press = [](std::uint64_t t) { return t % 37 == 5 ? 1 : 0; };
    std::uint64_t ticks = 0;

    explicit Cabinet(LoopbackLink::FriendRole role, net::LinkConditions c = {80.0, 10.0, 0.05})
        : arcade(onlineSettings(), levels, factory(), {}, 7), online(arcade, levels, factory(), 99) {
        arcade.setReplayBuild(kBuild);
        arcade::OnlineSetup setup;
        setup.build = kBuild;
        setup.name = "ME";
        online.configure(setup);
        linkOptions.conditions = c;
        linkOptions.role = role;
        linkOptions.build = kBuild;
        linkOptions.seed = 5;
        linkOptions.hostConfig = arcade.configFor(gameplay::ModeId::Battle);
        online.setLinkFactory([this](const arcade::OnlineSetup&, std::string&) -> std::unique_ptr<arcade::OnlineLink> {
            return std::make_unique<LoopbackLink>(linkOptions, online.levels());
        });
    }

    LoopbackLink* link() { return dynamic_cast<LoopbackLink*>(online.link()); }

    void tick() {
        ++ticks;
        int presses = 0;
        if (online.page() == OnlinePage::Match && arcade.match()) presses = press(arcade.match()->tickCount());
        online.tick(0, presses);
        arcade.tick({});
        for (auto& e : arcade.takeEvents()) arcadeEvents.push_back(e);
        online.takeEvents();
    }
    bool runUntil(const std::function<bool()>& done, int maxTicks) {
        for (int i = 0; i < maxTicks; ++i) {
            if (done()) return true;
            tick();
        }
        return done();
    }
    bool saw(arcade::ArcadeEventType t) const {
        return std::any_of(arcadeEvents.begin(), arcadeEvents.end(), [t](const auto& e) { return e.type == t; });
    }
    // The row with this label on the current page, selected.
    bool selectRow(const std::string& label) {
        const auto& items = online.menu().items();
        for (std::size_t i = 0; i < items.size(); ++i)
            if (items[i].label == label) {
                while (online.menu().selected() != static_cast<int>(i)) online.move(1);
                return true;
            }
        return false;
    }
};

constexpr int kSecond = gameplay::geom::kTickRate;

} // namespace

TEST_CASE(online_emotes_and_messages) {
    CHECK(arcade::emoteText(net::Emote::GoodGame) == "gg");
    CHECK(arcade::emoteText(net::Emote::Wow) == "nice!");
    CHECK(arcade::emoteText(net::Emote::Oops) == "oof");
    CHECK(arcade::emoteText(net::Emote::Hello) == ":3");
    CHECK(arcade::kEmoteOrder[0] == net::Emote::GoodGame);
    for (auto r : {net::CloseReason::RelayUnreachable, net::CloseReason::NoSuchRoom, net::CloseReason::RoomFull, net::CloseReason::BadVersion,
                   net::CloseReason::BuildMismatch, net::CloseReason::HostLeft, net::CloseReason::Dropped})
        CHECK(!arcade::closeMessage(r).empty());
    CHECK(arcade::closeMessage(net::CloseReason::Left).empty());
    CHECK(arcade::closeMessage(net::CloseReason::HostLeft) == "the host left");
}

TEST_CASE(online_not_set_up_without_a_relay) {
    CHECK(arcade::relayProblem("", "") == std::string(arcade::kNotSetUpMessage));
    CHECK(!arcade::relayProblem("", "relay.example.org").has_value());
    CHECK(!arcade::relayProblem("10.0.0.2:47100", "").has_value());
    CHECK(arcade::relayProblem("[::1", "").has_value());

    // No factory installed and nothing configured: hosting shows the message and stays on the menu.
    gameplay::LevelScript levels;
    ArcadeMachine arcade(onlineSettings(), levels, factory(), {}, 1);
    OnlinePlay online(arcade, levels, factory(), 3);
    REQUIRE(online.open());
    CHECK(arcade.state() == ArcadeState::OnlineMenu);
    CHECK(online.menu().items()[0].label == "host a room");
    online.select();
    CHECK(online.page() == OnlinePage::Menu);
    REQUIRE(online.banner().has_value());
    CHECK(online.banner()->text == arcade::kNotSetUpMessage);
    online.back();
    CHECK(!online.isOpen());
    CHECK(arcade.state() == ArcadeState::Attract);
}

TEST_CASE(online_modes_and_vote) {
    using gameplay::ModeId;
    const std::vector<ModeId> all(gameplay::kVoteModes.begin(), gameplay::kVoteModes.end());
    const auto three = arcade::onlineModes(all, 3), four = arcade::onlineModes(all, 4);
    CHECK(std::find(three.begin(), three.end(), ModeId::Gauntlet) == three.end()); // the pack is one device's
    CHECK(std::find(four.begin(), four.end(), ModeId::Gauntlet) == four.end());
    CHECK(std::find(three.begin(), three.end(), ModeId::Teams) == three.end());    // teams needs four
    CHECK(std::find(four.begin(), four.end(), ModeId::Teams) != four.end());
    CHECK(arcade::onlineModes({ModeId::Gauntlet}, 2) == std::vector<ModeId>{ModeId::Battle});

    net::Roster r;
    r.seats[0] = human(0, static_cast<std::int8_t>(ModeId::Race));
    r.seats[1] = human(1, static_cast<std::int8_t>(ModeId::Race));
    r.seats[2] = human(2, static_cast<std::int8_t>(ModeId::Blitz));
    r.seats[3].kind = net::SeatKind::Cpu; // CPUs never vote
    r.seats[3].vote = static_cast<std::int8_t>(ModeId::Blitz);
    scripting::Pcg32 rng(1);
    CHECK(arcade::pickOnlineMode(r, four, rng) == ModeId::Race);

    // A tie goes to the host's generator: the same seed picks the same mode, and only tied modes win.
    r.seats[1].vote = static_cast<std::int8_t>(ModeId::Blitz);
    r.seats[2] = net::Seat{};
    std::vector<ModeId> picks;
    for (std::uint64_t seed = 1; seed <= 24; ++seed) {
        scripting::Pcg32 a(seed), b(seed);
        const ModeId pa = arcade::pickOnlineMode(r, four, a);
        CHECK(pa == arcade::pickOnlineMode(r, four, b));
        CHECK(pa == ModeId::Race || pa == ModeId::Blitz);
        picks.push_back(pa);
    }
    CHECK(std::count(picks.begin(), picks.end(), ModeId::Race) > 0);
    CHECK(std::count(picks.begin(), picks.end(), ModeId::Blitz) > 0);
    // A vote for a mode the room cannot play counts for nothing.
    net::Roster t;
    t.seats[0] = human(0, static_cast<std::int8_t>(ModeId::Teams));
    t.seats[1] = human(1, static_cast<std::int8_t>(ModeId::Crown));
    scripting::Pcg32 g(9);
    CHECK(arcade::pickOnlineMode(t, arcade::onlineModes(all, 2), g) == ModeId::Crown);
}

TEST_CASE(online_lineup_has_one_local_human) {
    net::Roster r;
    r.seats[0] = human(0, -1);
    r.seats[1].kind = net::SeatKind::Cpu;
    r.seats[2] = human(1, -1);
    const players::Lineup host = arcade::onlineLineup(r, 0), guest = arcade::onlineLineup(r, 2);
    CHECK(host.seats[0] == players::SeatKind::Human);
    CHECK(host.seats[1] == players::SeatKind::Bot);
    CHECK(host.seats[2] == players::SeatKind::Remote);
    CHECK(host.seats[3] == players::SeatKind::Empty);
    CHECK(host.humans == 1);
    CHECK(host.bots == 1);
    CHECK(guest.seats[0] == players::SeatKind::Remote);
    CHECK(guest.seats[2] == players::SeatKind::Human);
    CHECK(host.mode == players::GameMode::Multiplayer);
    // Remote players play like humans in the match.
    const auto parts = host.participants();
    REQUIRE(parts.size() == 3);
    CHECK(parts[2].kind == gameplay::ParticipantKind::Human);
}

TEST_CASE(online_keypad_and_code_entry) {
    const auto code = arcade::codeKeypad();
    CHECK(code.size() == net::kCodeAlphabet.size() + 3);
    CHECK(code.back().action == arcade::KeyAction::Done);
    CHECK(arcade::nameKeypad().size() == arcade::kNameChars.size() + 2);
    CHECK(arcade::filterCodeText("kq-xb zz9") == "KQXBZZ");
    CHECK(arcade::filterCodeText("aeiou") == "");
    CHECK(arcade::filterCodeText("bcdfghjk") == "BCDFGH");
    CHECK(arcade::cpuLevelName(0) == "easy");
    CHECK(arcade::cpuDifficulty(9) == config::Difficulty::Expert);
    CHECK(arcade::pingBars(std::nullopt) == 0);
    CHECK(arcade::pingBars(40u) == 3);
    CHECK(arcade::pingBars(400u) == 1);

    Cabinet c(LoopbackLink::FriendRole::None);
    REQUIRE(c.online.open());
    REQUIRE(c.selectRow("join a room"));
    c.online.select();
    REQUIRE(c.online.page() == OnlinePage::Code);
    c.online.typeChar('k');
    c.online.typeChar('a'); // a vowel: never in a code
    c.online.typeChar('Q');
    CHECK(c.online.entry() == "KQ");
    c.online.back(); // erases
    CHECK(c.online.entry() == "K");
    c.online.paste("  xb-cd fg h ");
    CHECK(c.online.entry() == "XBCDFG");
    CHECK(c.online.keys()[static_cast<std::size_t>(c.online.keyCursor())].action == arcade::KeyAction::Done);
    // Nobody has that room: the message, and back to the code to fix it.
    c.online.select();
    CHECK(c.online.page() == OnlinePage::Connecting);
    REQUIRE(c.runUntil([&] { return c.online.page() != OnlinePage::Connecting; }, 20 * kSecond));
    CHECK(c.online.page() == OnlinePage::Code);
    REQUIRE(c.online.banner().has_value());
    CHECK(c.online.banner()->text == "no room with that code");
    CHECK(c.arcade.state() == ArcadeState::OnlineMenu);
}

TEST_CASE(online_your_name) {
    Cabinet c(LoopbackLink::FriendRole::None);
    REQUIRE(c.online.open());
    REQUIRE(c.selectRow("your name"));
    c.online.select();
    REQUIRE(c.online.page() == OnlinePage::Name);
    CHECK(c.online.entry() == "ME");
    c.online.erase();
    c.online.erase();
    for (char ch : std::string("abc-123456789")) c.online.typeChar(ch);
    CHECK(c.online.entry() == "ABC12345"); // A-Z and 0-9, eight at most
    c.online.pressKey(static_cast<int>(c.online.keys().size()) - 1); // done
    CHECK(c.online.page() == OnlinePage::Menu);
    CHECK(c.online.setup().name == "ABC12345");
    const auto events = c.online.takeEvents();
    CHECK(std::any_of(events.begin(), events.end(), [](const auto& e) { return e.type == arcade::OnlineEventType::SaveName && e.text == "ABC12345"; }));
}

TEST_CASE(online_host_a_room_and_play) {
    Cabinet c(LoopbackLink::FriendRole::Join);
    const std::string scoresBefore = c.arcade.highScores().serialize();
    REQUIRE(c.online.open());
    c.online.select(); // host a room
    REQUIRE(c.runUntil([&] { return c.online.page() == OnlinePage::Lobby; }, 10 * kSecond));
    CHECK(c.arcade.state() == ArcadeState::OnlineLobby);
    CHECK(c.online.hosting());
    CHECK(c.online.roomCode().size() == net::kCodeLength);
    CHECK(c.online.localStation() == 0);
    // The friend joins with the code.
    REQUIRE(c.runUntil([&] { return c.online.client()->roster().humans() == 2; }, 10 * kSecond));
    CHECK(c.online.seatName(1) == "FRIEND");
    // A CPU in seat 3: the row steps open -> cpu easy.
    REQUIRE(c.selectRow("P3"));
    c.online.adjust(1);
    CHECK(c.online.client()->roster().seats[2].kind == net::SeatKind::Cpu);
    CHECK(c.online.client()->roster().seats[2].level == 0);
    // Copy hands the code to the platform.
    REQUIRE(c.selectRow("copy code"));
    c.online.select();
    const auto ev = c.online.takeEvents();
    CHECK(std::any_of(ev.begin(), ev.end(), [&](const auto& e) { return e.type == arcade::OnlineEventType::Copy && e.text == c.online.roomCode(); }));
    // Vote battle (the first mode), then start.
    REQUIRE(c.selectRow("vote"));
    c.online.select();
    REQUIRE(c.runUntil([&] { return c.online.client()->roster().seats[0].ready && c.online.client()->roster().allReady(); }, 5 * kSecond));
    REQUIRE(c.selectRow("start"));
    c.online.select();
    REQUIRE(c.online.page() == OnlinePage::Match);
    CHECK(c.online.matchMode() == gameplay::ModeId::Battle);
    CHECK(c.arcade.state() == ArcadeState::Playing);
    CHECK(c.arcade.linked());
    CHECK(c.arcade.lineup().seats[0] == players::SeatKind::Human);
    CHECK(c.arcade.lineup().seats[1] == players::SeatKind::Remote);
    CHECK(c.arcade.lineup().seats[2] == players::SeatKind::Bot);
    CHECK(c.arcade.lineup().humans == 1);
    // The match never pauses for this cabinet.
    CHECK(!c.arcade.pauseAllowed());
    CHECK(!c.arcade.requestPause());
    // The friend's "gg" pops over its lane.
    REQUIRE(c.runUntil([&] { return !c.online.emotePops().empty(); }, 10 * kSecond));
    CHECK(c.online.emotePops()[0].station == 1);
    CHECK(c.online.emotePops()[0].emote == net::Emote::GoodGame);
    // Play it out.
    const std::uint64_t matchFrom = c.ticks;
    REQUIRE(c.runUntil([&] { return c.online.page() == OnlinePage::Results; }, 400 * kSecond));
    CHECK(c.ticks - matchFrom > 3 * static_cast<std::uint64_t>(kSecond)); // ready pauses and rounds: it really played
    CHECK(c.online.matchCounted());
    CHECK(c.arcade.state() == ArcadeState::GameOver);
    REQUIRE(c.runUntil([&] { return c.link()->friendOver(); }, 20 * kSecond));
    REQUIRE(c.online.lastMatchHash().has_value());
    CHECK(c.link()->friendHash() == c.online.lastMatchHash());
    // It counted: long distance and stats, never the high score tables or a replay.
    CHECK(c.arcade.progress().earned(arcade::Achievement::LongDistance));
    CHECK(c.saw(arcade::ArcadeEventType::MatchEnded));
    CHECK(c.saw(arcade::ArcadeEventType::SaveProgress));
    CHECK(!c.saw(arcade::ArcadeEventType::SaveHighScores));
    CHECK(!c.saw(arcade::ArcadeEventType::SaveReplay));
    CHECK(c.arcade.highScores().serialize() == scoresBefore);
    CHECK(!c.arcade.replay(gameplay::ModeId::Battle).has_value());
    CHECK(c.arcade.lastResult().has_value());

    // The results wait a moment for the rematch, then everyone plays again in the same room.
    const std::string code = c.online.roomCode();
    REQUIRE(c.selectRow("rematch"));
    c.online.select();
    CHECK(c.online.page() == OnlinePage::Results); // too soon
    REQUIRE(c.runUntil([&] { return c.online.pageTime() >= OnlinePlay::kResultsMinSeconds; }, 5 * kSecond));
    REQUIRE(c.selectRow("rematch"));
    c.online.select();
    CHECK(c.online.page() == OnlinePage::Match);
    REQUIRE(c.runUntil([&] { return c.link()->friendMatches() == 2; }, 10 * kSecond));
    CHECK(c.online.roomCode() == code);
    REQUIRE(c.runUntil([&] { return c.online.page() == OnlinePage::Results; }, 400 * kSecond));
    CHECK(c.online.matchesFinished() == 2);
    REQUIRE(c.runUntil([&] { return c.link()->friendOver(); }, 20 * kSecond));
    CHECK(c.link()->friendHash() == c.online.lastMatchHash());

    // Leaving: the online menu, the room gone.
    REQUIRE(c.selectRow("leave room"));
    c.online.select();
    CHECK(c.online.page() == OnlinePage::Menu);
    CHECK(c.arcade.state() == ArcadeState::OnlineMenu);
    CHECK(!c.arcade.linked());
    CHECK(c.online.client() == nullptr);
}

TEST_CASE(online_guest_plays_a_hosts_match) {
    // The friend hosts; this cabinet joins with its code, then the host leaves.
    gameplay::LevelScript levels;
    ArcadeMachine arcade(onlineSettings(), levels, factory(), {}, 7);
    arcade.setReplayBuild(kBuild);
    OnlinePlay online(arcade, levels, factory(), 99);
    arcade::OnlineSetup setup;
    setup.build = kBuild;
    setup.name = "GUEST";
    online.configure(setup);
    LoopbackLink::Options o;
    o.conditions = {80.0, 10.0, 0.05};
    o.role = LoopbackLink::FriendRole::Host;
    o.build = kBuild;
    o.seed = 11;
    o.hostConfig = arcade.configFor(gameplay::ModeId::Battle);
    // The link (and the friend's room) is made before joining; the factory hands it over.
    auto made = std::make_unique<LoopbackLink>(o, online.levels());
    LoopbackLink* link = made.get();
    for (int i = 0; i < 10 * kSecond && link->friendCode().empty(); ++i) link->pump(0);
    const std::string code = link->friendCode();
    REQUIRE(code.size() == net::kCodeLength);
    online.setLinkFactory([&made](const arcade::OnlineSetup&, std::string&) { return std::unique_ptr<arcade::OnlineLink>(std::move(made)); });

    REQUIRE(online.open());
    online.move(1); // join a room
    online.select();
    REQUIRE(online.page() == OnlinePage::Code);
    for (char ch : code) online.typeChar(ch);
    online.select(); // the cursor waits on "join"
    REQUIRE(online.page() == OnlinePage::Connecting);
    CHECK(online.connectingText() == "joining " + code);
    const auto run = [&](const std::function<bool()>& done, int max) {
        for (int i = 0; i < max && !done(); ++i) {
            int presses = 0;
            if (online.page() == OnlinePage::Match && arcade.match()) presses = arcade.match()->tickCount() % 41 == 3 ? 1 : 0;
            online.tick(0, presses);
            arcade.tick({});
            arcade.takeEvents();
            online.takeEvents();
        }
        return done();
    };
    REQUIRE(run([&] { return online.page() == OnlinePage::Lobby; }, 10 * kSecond));
    CHECK(!online.hosting());
    CHECK(online.roomCode() == code);
    REQUIRE(run([&] { return online.localStation() == 1; }, 5 * kSecond));
    // A guest's rows: no seats, no start.
    for (const auto& item : online.menu().items()) CHECK(item.label != "start" && item.label != "P3");
    online.select(); // vote: the friend starts once everyone is ready
    REQUIRE(run([&] { return online.page() == OnlinePage::Match; }, 10 * kSecond));
    CHECK(arcade.lineup().seats[0] == players::SeatKind::Remote);
    CHECK(arcade.lineup().seats[1] == players::SeatKind::Human);
    REQUIRE(run([&] { return online.page() == OnlinePage::Results; }, 400 * kSecond));
    CHECK(online.matchCounted());
    REQUIRE(run([&] { return link->friendOver(); }, 20 * kSecond));
    CHECK(link->friendHash() == online.lastMatchHash());
    CHECK(arcade.progress().earned(arcade::Achievement::LongDistance));
    // A guest's results offer leaving only; the host leaving closes the room.
    REQUIRE(online.menu().items().size() == 1);
    CHECK(online.menu().items()[0].label == "leave room");
    link->friendClient().leave();
    REQUIRE(run([&] { return online.page() == OnlinePage::Menu; }, 20 * kSecond));
    REQUIRE(online.banner().has_value());
    CHECK(online.banner()->text == "the host left");
    CHECK(arcade.state() == ArcadeState::OnlineMenu);
    CHECK(!arcade.linked());
}

TEST_CASE(online_phone_emote_button_never_fires) {
    input::TouchContext c;
    c.screen = input::TouchScreen::Playing;
    c.humans[1] = true; // one human: the whole screen fires
    c.pause = true;
    const float bx = 1.0f - 1.5f * input::kButtonCornerWidth, by = input::kButtonCornerHeight * 0.5f;
    CHECK(input::touchHit(c, bx, by).has_value()); // no online match: the spot fires like any other
    c.emote = true;
    CHECK(input::inEmoteButton(bx, by));
    CHECK(!input::touchHit(c, bx, by).has_value());
    CHECK(input::touchHit(c, 1.0f - 0.5f * input::kButtonCornerWidth, by)->action == input::Action::Pause);
    const float choiceY = input::kButtonCornerHeight * 2.5f; // the second choice
    CHECK(input::emoteChoiceAt(bx, choiceY) == 1);
    CHECK(input::touchHit(c, bx, choiceY).has_value()); // closed: the choices are not there
    c.emoteOpen = true;
    CHECK(!input::touchHit(c, bx, choiceY).has_value());
    CHECK(!input::emoteChoiceAt(bx, input::kButtonCornerHeight * 5.5f).has_value());
    CHECK(input::touchHit(c, 0.3f, 0.6f)->action == input::Action::Fire);
}

TEST_CASE(online_phone_netinfo_button_never_fires) {
    input::TouchContext c;
    c.screen = input::TouchScreen::Playing;
    c.humans[1] = true;
    const float bx = 1.0f - 0.5f * input::kButtonCornerWidth, by = input::kButtonCornerHeight * 1.5f;
    CHECK(input::inNetInfoButton(bx, by));
    CHECK(!input::inNetInfoButton(bx, input::kButtonCornerHeight * 0.5f)); // the corner above is not it
    CHECK(!input::inNetInfoButton(1.0f - 1.5f * input::kButtonCornerWidth, by)); // nor the emote choices beside it
    CHECK(input::touchHit(c, bx, by).has_value()); // offline: the spot fires like any other
    c.netInfo = true;
    CHECK(!input::touchHit(c, bx, by).has_value());
    CHECK(input::touchHit(c, bx, input::kButtonCornerHeight * 2.5f)->action == input::Action::Fire);
}

TEST_CASE(online_host_plays_a_preset_room) {
    Cabinet c(LoopbackLink::FriendRole::Join);
    arcade::MatchPreset p;
    p.name = "quickfire";
    p.mode = gameplay::ModeId::Battle;
    p.tries = 1;
    p.roundSeconds = 10;
    p.startRound = 6;
    p.rings.clear();
    arcade::MatchPreset pairs;
    pairs.name = "pairs";
    pairs.mode = gameplay::ModeId::Teams;
    c.online.setPresets({p, pairs});
    REQUIRE(c.online.open());
    c.online.select(); // host a room
    REQUIRE(c.runUntil([&] { return c.online.page() == OnlinePage::Lobby; }, 10 * kSecond));
    REQUIRE(c.runUntil([&] { return c.online.client()->roster().humans() == 2; }, 10 * kSecond));
    REQUIRE(c.selectRow("rules"));
    CHECK(c.online.roomPreset() == nullptr);
    c.online.adjust(1);
    REQUIRE(c.online.roomPreset() != nullptr);
    CHECK_EQ(c.online.roomPreset()->name, std::string("quickfire"));
    c.online.adjust(1); // teams with two players: offered, but it says why it will not play
    REQUIRE(c.online.roomPreset() != nullptr);
    const auto& rows = c.online.menu().items();
    const auto rulesRow = std::find_if(rows.begin(), rows.end(), [](const menus::MenuItem& m) { return m.label == "rules"; });
    REQUIRE(rulesRow != rows.end());
    CHECK(rulesRow->value().find("needs 4") != std::string::npos);
    c.online.adjust(-1);
    REQUIRE(c.selectRow("start"));
    c.online.select();
    REQUIRE(c.online.page() == OnlinePage::Match);
    CHECK(c.online.matchMode() == gameplay::ModeId::Battle);
    REQUIRE(c.arcade.match() != nullptr);
    CHECK_EQ(c.arcade.match()->config().startRound, 6);
    CHECK_EQ(c.arcade.match()->config().tries, 1);
    CHECK(std::abs(c.arcade.match()->config().roundTimeLimit - 10.0) < 1e-9);
    CHECK(c.arcade.match()->config().powerups.empty());
    // The friend builds the same match from the setup: the same hash at the end.
    REQUIRE(c.runUntil([&] { return c.online.page() == OnlinePage::Results; }, 400 * kSecond));
    REQUIRE(c.runUntil([&] { return c.link()->friendOver(); }, 20 * kSecond));
    REQUIRE(c.online.lastMatchHash().has_value());
    CHECK(c.link()->friendHash() == c.online.lastMatchHash());
}

TEST_CASE(online_watch_a_room_to_the_end) {
    // The friend hosts with a CPU in seat 2; this cabinet watches with the room's code.
    gameplay::LevelScript levels;
    ArcadeMachine arcade(onlineSettings(), levels, factory(), {}, 7);
    arcade.setReplayBuild(kBuild);
    OnlinePlay online(arcade, levels, factory(), 99);
    arcade::OnlineSetup setup;
    setup.build = kBuild;
    setup.name = "EVE";
    online.configure(setup);
    LoopbackLink::Options o;
    o.conditions = {60.0, 10.0, 0.03};
    o.role = LoopbackLink::FriendRole::Host;
    o.build = kBuild;
    o.seed = 21;
    o.hostCpu = 2;
    o.hostConfig = arcade.configFor(gameplay::ModeId::Battle);
    auto made = std::make_unique<LoopbackLink>(o, online.levels());
    LoopbackLink* link = made.get();
    for (int i = 0; i < 10 * kSecond && link->friendCode().empty(); ++i) link->pump(0);
    const std::string code = link->friendCode();
    REQUIRE(code.size() == net::kCodeLength);
    online.setLinkFactory([&made](const arcade::OnlineSetup&, std::string&) { return std::unique_ptr<arcade::OnlineLink>(std::move(made)); });

    REQUIRE(online.open());
    std::vector<std::string> labels;
    for (const auto& item : online.menu().items()) labels.push_back(item.label);
    REQUIRE(labels.size() == 5u);
    CHECK(labels[2] == "watch a room");
    online.move(2);
    online.select();
    REQUIRE(online.page() == OnlinePage::Code);
    CHECK(online.codeForWatching());
    for (char ch : code) online.typeChar(ch);
    online.select();
    REQUIRE(online.page() == OnlinePage::Connecting);
    CHECK(online.connectingText() == "watching " + code);
    CHECK(online.watching());
    std::uint64_t sounds = 0;
    const auto run = [&](const std::function<bool()>& done, int max) {
        for (int i = 0; i < max && !done(); ++i) {
            online.tick(0, 1); // a watcher's presses go nowhere
            arcade.tick({});
            for (const auto& e : arcade.takeEvents()) sounds += e.type == arcade::ArcadeEventType::Sound ? 1u : 0u;
            online.takeEvents();
        }
        return done();
    };
    REQUIRE(run([&] { return online.page() == OnlinePage::Lobby; }, 10 * kSecond));
    // The friend's match may already be under way: either way this device has no seat and no vote.
    CHECK(online.localStation() == -1);
    bool sawRows = false;
    if (online.page() == OnlinePage::Lobby) {
        std::vector<std::string> rows;
        for (const auto& item : online.menu().items()) rows.push_back(item.label);
        sawRows = rows == std::vector<std::string>{"watching", "copy code", "leave room"};
    }
    CHECK(sawRows);
    CHECK(!online.emoteReady());
    REQUIRE(run([&] { return online.page() == OnlinePage::Match; }, 20 * kSecond));
    CHECK(online.client()->watchAccepted());
    CHECK(arcade.lineup().humans == 0);
    CHECK(arcade.lineup().seats[0] == players::SeatKind::Remote);
    CHECK(arcade.lineup().seats[1] == players::SeatKind::Bot);
    CHECK(!online.emotesBetweenRounds());
    REQUIRE(run([&] { return online.page() == OnlinePage::Results; }, 500 * kSecond));
    CHECK(online.matchCounted());
    REQUIRE(run([&] { return link->friendOver(); }, 20 * kSecond));
    CHECK(link->friendHash() == online.lastMatchHash()); // the watcher saw the same match to the end
    CHECK(sounds > 0);
    // Watching earns nothing.
    CHECK(!arcade.progress().earned(arcade::Achievement::LongDistance));
    REQUIRE(online.menu().items().size() == 1);
    CHECK(online.menu().items()[0].label == "leave room");
    online.leaveRoom();
    CHECK(online.page() == OnlinePage::Menu);
    CHECK(!online.watching());
}
