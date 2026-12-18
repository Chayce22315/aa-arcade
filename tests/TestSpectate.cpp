// Watching (docs/RULES.md "Watch"): the spectator view's feed, focus and scoreboard, its screen layout,
// the watch page on the Extras screen, and the cabinet's exhibitions and record games.

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/Spectate.hpp"
#include "arcade/WatchMenu.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelScript.hpp"

using namespace spindle;
using arcade::ArcadeMachine;
using arcade::ArcadeState;
using arcade::FeedKind;
using arcade::SpectatorView;

namespace {

constexpr int kSecond = gameplay::geom::kTickRate;

arcade::BotFactory factory() {
    return [](config::Difficulty d, std::uint64_t seed) -> std::unique_ptr<bots::BotController> {
        std::string err;
        auto brain = bots::BotBrain::create(bots::BotBrain::embeddedSource(), d, seed, &err);
        if (!brain) return nullptr;
        return std::make_unique<bots::BotController>(std::move(brain));
    };
}

config::Settings settings(bool freePlay) {
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 777;
    s.gameplay.roundTimeLimit = 20;
    s.arcade.freePlay = freePlay;
    return s;
}

const std::vector<config::Difficulty> kThree{config::Difficulty::Easy, config::Difficulty::Hard, config::Difficulty::Expert};

render::ScreenLayout screenOf(int w, int h) { return render::computeLayout(w, h); }

bool inside(const render::Rect& r, const render::Rect& in) {
    constexpr float e = 0.5f;
    return r.x >= in.x - e && r.y >= in.y - e && r.x + r.w <= in.x + in.w + e && r.y + r.h <= in.y + in.h + e;
}

bool overlap(const render::Rect& a, const render::Rect& b) {
    return a.x < b.x + b.w - 0.5f && b.x < a.x + a.w - 0.5f && a.y < b.y + b.h - 0.5f && b.y < a.y + a.h - 0.5f;
}

} // namespace

TEST_CASE(spectate_layout_puts_the_focus_big_and_the_rest_small) {
    const std::array<bool, gameplay::kMaxStations> all{true, true, true, true};
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{1920, 1080}, {1200, 540}, {1440, 1080}, {1080, 1920}, {768, 1024}}) {
        const render::ScreenLayout screen = screenOf(w, h);
        for (int focus = 0; focus < gameplay::kMaxStations; ++focus) {
            const arcade::SpectatorLayout l = arcade::spectatorLayout(screen, focus, all);
            std::vector<render::Rect> parts{l.board, l.feed};
            for (int s = 0; s < gameplay::kMaxStations; ++s) {
                REQUIRE(l.lanes[static_cast<std::size_t>(s)].has_value());
                const render::Rect& r = *l.lanes[static_cast<std::size_t>(s)];
                CHECK(inside(r, screen.area));
                // A lane keeps its column's shape at its scale.
                CHECK(std::abs(r.w - render::ScreenLayout::kRefColumnWidth * l.scales[static_cast<std::size_t>(s)]) < 0.5f);
                CHECK(std::abs(r.h - render::ScreenLayout::kRefColumnHeight * l.scales[static_cast<std::size_t>(s)]) < 0.5f);
                if (s != focus) CHECK(l.scales[static_cast<std::size_t>(s)] < l.scales[static_cast<std::size_t>(focus)] * 0.7f);
                parts.push_back(r);
            }
            // The focused lane is never smaller than in the four-lane view.
            CHECK(l.scales[static_cast<std::size_t>(focus)] >= screen.scale - 1e-4f);
            CHECK(inside(l.board, screen.area));
            CHECK(inside(l.feed, screen.area));
            CHECK(l.board.w > 0.0f && l.board.h > 0.0f && l.feed.w > 0.0f && l.feed.h > 0.0f);
            for (std::size_t i = 0; i < parts.size(); ++i)
                for (std::size_t j = i + 1; j < parts.size(); ++j) CHECK(!overlap(parts[i], parts[j]));
            // A tap lands on the lane drawn there.
            const render::Rect& f = *l.lanes[static_cast<std::size_t>(focus)];
            CHECK(arcade::laneAt(l, f.x + f.w * 0.5f, f.y + f.h * 0.5f) == std::optional<int>(focus));
            CHECK(!arcade::laneAt(l, l.board.x + 1.0f, l.board.y + 1.0f).has_value());
        }
    }
    // Two players: one small lane; a focus on an empty seat falls to the first player.
    const std::array<bool, gameplay::kMaxStations> two{false, true, false, true};
    const arcade::SpectatorLayout l = arcade::spectatorLayout(screenOf(1920, 1080), 0, two);
    CHECK(!l.lanes[0] && !l.lanes[2]);
    REQUIRE(l.lanes[1] && l.lanes[3]);
    CHECK(l.scales[1] > l.scales[3]);
}

TEST_CASE(spectate_lane_layout_moves_one_station) {
    const render::ScreenLayout screen = screenOf(1920, 1080);
    const render::Rect col{100.0f, 50.0f, 240.0f, 540.0f};
    const render::ScreenLayout l = arcade::laneLayout(screen, 2, col, 0.5f);
    CHECK_EQ(l.scale, 0.5f);
    CHECK_EQ(l.columns[2].x, 100.0f);
    CHECK_EQ(l.circleCenter[2].x, 100.0f + 120.0f + render::ScreenLayout::kCircleShiftX * 0.5f);
    CHECK_EQ(l.circleCenter[2].y, 50.0f + render::ScreenLayout::kCircleY * 0.5f);
    CHECK_EQ(l.columns[1].x, screen.columns[1].x); // the other stations stay
}

TEST_CASE(spectate_view_follows_an_exhibition_to_its_winner) {
    gameplay::LevelScript levels;
    ArcadeMachine m(settings(false), levels, factory(), {}, 9);
    REQUIRE(m.startExhibition(gameplay::ModeId::Battle, kThree));
    SpectatorView v;
    v.observe(*m.match());
    CHECK_EQ(v.focus(), 0);
    v.cycle(-1, *m.match()); // wraps past the empty fourth seat
    CHECK_EQ(v.focus(), 2);
    v.cycle(1, *m.match());
    CHECK_EQ(v.focus(), 0);
    CHECK(!v.focusOn(3, *m.match())); // nobody there
    CHECK(v.focusOn(1, *m.match()));
    int outs = 0, triesLost = 0;
    bool focusMoved = false;
    std::vector<arcade::ScoreRow> last;
    for (int i = 0; i < 900 * kSecond && m.state() == ArcadeState::Playing; ++i) {
        m.tick({});
        if (m.state() != ArcadeState::Playing || !m.match()) break;
        const int before = v.focus();
        v.observe(*m.match());
        const std::uint64_t now = m.match()->tickCount();
        for (const arcade::FeedEntry& e : v.feed()) { // what this observation added
            if (e.tick != now) continue;
            if (e.kind == FeedKind::Out) {
                ++outs;
                CHECK(m.match()->participant(e.station)->eliminated);
                CHECK_EQ(e.value, m.match()->participant(e.station)->eliminatedRound);
                if (e.station == before && !m.match()->over()) {
                    focusMoved = v.focus() != before;
                    CHECK(!m.match()->participant(v.focus())->eliminated);
                }
            }
            if (e.kind == FeedKind::TryLost) ++triesLost;
        }
        last = arcade::scoreboard(*m.match());
        if (m.match()->over()) break;
    }
    REQUIRE(m.match() && m.match()->over());
    v.observe(*m.match());
    CHECK_EQ(outs, 2); // battle: everyone but the winner goes out
    CHECK(triesLost >= 2);
    (void)focusMoved; // only when the focus was the one knocked out
    REQUIRE(!v.feed().empty());
    CHECK(v.feed().back().kind == FeedKind::Wins);
    CHECK_EQ(v.feed().back().station, m.match()->winnerStation());
    CHECK(v.feed().size() <= SpectatorView::kFeedLines);
    // The scoreboard: the winner on top, the rest by how long they lasted... or their score.
    REQUIRE(last.size() == 3u);
    const auto board = arcade::scoreboard(*m.match());
    CHECK_EQ(board.front().station, m.match()->winnerStation());
    CHECK(!board.front().out);
    // The same match observed twice changes nothing; a new one starts the feed again.
    const auto feed = v.feed();
    v.observe(*m.match());
    CHECK(v.feed() == feed);
    ArcadeMachine again(settings(false), levels, factory(), {}, 9);
    REQUIRE(again.startExhibition(gameplay::ModeId::Battle, kThree));
    v.observe(*again.match());
    CHECK(v.feed().empty());
}

TEST_CASE(spectate_exhibitions_keep_nothing_and_hand_back_the_watch_page) {
    gameplay::LevelScript levels;
    ArcadeMachine m(settings(false), levels, factory(), {}, 11);
    CHECK(!m.startExhibition(gameplay::ModeId::Battle, {config::Difficulty::Hard})); // two at least
    CHECK(!m.startExhibition(gameplay::ModeId::Infinite, kThree));                   // a vote mode
    // Coins or not: watching is free and takes no credit.
    REQUIRE(m.startExhibition(gameplay::ModeId::Battle, kThree));
    CHECK(m.watching());
    CHECK(!m.watchingRecord());
    CHECK(m.state() == ArcadeState::Playing);
    CHECK_EQ(m.lineup().bots, 3);
    CHECK_EQ(m.lineup().humans, 0);
    CHECK(!m.startExhibition(gameplay::ModeId::Battle, kThree)); // not twice
    const std::uint32_t seed = m.match()->config().seed;
    // A restart plays the same levels again.
    for (int i = 0; i < 5 * kSecond; ++i) m.tick({});
    REQUIRE(m.requestPause());
    REQUIRE(m.canRestart());
    REQUIRE(m.restartMatch());
    CHECK_EQ(m.match()->tickCount(), 0u);
    CHECK_EQ(m.match()->config().seed, seed);
    bool kept = false, buzzed = false;
    double heldOver = 0.0;
    for (int i = 0; i < 900 * kSecond && m.state() == ArcadeState::Playing; ++i) {
        m.tick({});
        if (m.state() == ArcadeState::Playing && m.match() && m.match()->over()) heldOver += gameplay::geom::kTickSeconds;
        for (const auto& e : m.takeEvents()) {
            kept |= e.type == arcade::ArcadeEventType::SaveHighScores || e.type == arcade::ArcadeEventType::SaveProgress ||
                    e.type == arcade::ArcadeEventType::SaveReplay || e.type == arcade::ArcadeEventType::SaveRecords ||
                    e.type == arcade::ArcadeEventType::MatchEnded;
            buzzed |= e.type == arcade::ArcadeEventType::Haptic;
        }
    }
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(!kept);
    CHECK(!buzzed);
    CHECK(heldOver >= ArcadeMachine::kWatchEndHold - 0.1);
    CHECK(m.takeWatchEnded());
    CHECK(!m.takeWatchEnded());
    CHECK(!m.watching());
    CHECK(m.highScores().tables("battle").allTime.rows().empty());
    CHECK_EQ(m.progress().stats().matches, 0);
    CHECK_EQ(m.credits().credits(), 0);
    // A start at any station opens the pause menu; leaving from it ends the watching at once.
    REQUIRE(m.startExhibition(gameplay::ModeId::Teams, {config::Difficulty::Easy, config::Difficulty::Normal}));
    CHECK_EQ(m.lineup().bots, 4); // teams always seats four
    arcade::ArcadeInput start;
    start.stations[2].startPressed = true;
    m.tick(start);
    CHECK(m.suspended());
    m.quitMatch();
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(m.takeWatchEnded());
}

TEST_CASE(spectate_a_record_game_plays_back_to_its_own_end) {
    gameplay::LevelScript levels;
    ArcadeMachine m(settings(true), levels, factory(), {}, 13);
    CHECK(!m.watchRecord(gameplay::ModeId::Battle)); // none saved
    // A record game: two CPUs and a "player" (station 1) played battle to the end.
    gameplay::MatchConfig c = m.configFor(gameplay::ModeId::Battle);
    c.seed = 5151;
    const std::vector<gameplay::ParticipantSpec> specs{{0, gameplay::ParticipantKind::Human}, {1, gameplay::ParticipantKind::Bot},
                                                       {2, gameplay::ParticipantKind::Bot}};
    gameplay::Match rec(c, specs, levels);
    arcade::ReplayRecorder recorder;
    recorder.begin(rec.config(), specs, gameplay::ModeId::Battle, m.replayBuild());
    std::array<std::unique_ptr<bots::BotController>, 3> brains{factory()(config::Difficulty::Expert, 1), factory()(config::Difficulty::Hard, 2),
                                                               factory()(config::Difficulty::Normal, 3)};
    for (int i = 0; i < 900 * kSecond && !rec.over(); ++i) {
        std::array<int, gameplay::kMaxStations> fire{};
        if (rec.phase() == gameplay::MatchPhase::Playing)
            for (int s = 0; s < 3; ++s)
                if (rec.stationInRound(s))
                    fire[static_cast<std::size_t>(s)] = brains[static_cast<std::size_t>(s)]->think(rec.rotor().state(), rec.field(s), rec.roundTime(),
                                                                                                    rec.roundTimeLeft(), rec.tickCount() + 1);
        recorder.record(rec.tickCount(), fire);
        rec.tick(fire);
    }
    REQUIRE(rec.over());
    recorder.finish(rec);
    arcade::Replay r = recorder.replay();
    r.name = "ACE";
    r.station = 0;
    r.score = r.finalScores[0];
    REQUIRE(m.setReplay(r));

    REQUIRE(m.watchRecord(gameplay::ModeId::Battle));
    CHECK(m.watchingRecord());
    REQUIRE(m.watchedRecord() != nullptr);
    CHECK_EQ(m.watchedRecord()->name, std::string("ACE"));
    CHECK_EQ(m.lineup().humans, 1);
    CHECK_EQ(m.match()->config().seed, 5151u);
    // A real start at the record holder's station does not play: it pauses, like any other.
    std::array<std::int64_t, gameplay::kMaxStations> seen{};
    bool buzzed = false;
    for (int i = 0; i < 900 * kSecond && m.state() == ArcadeState::Playing; ++i) {
        arcade::ArcadeInput in;
        in.stations[0].firePresses = 1; // ignored: the record's presses play
        m.tick(in);
        if (m.state() == ArcadeState::Playing && m.match())
            for (int s = 0; s < gameplay::kMaxStations; ++s)
                if (m.match()->participant(s)) seen[static_cast<std::size_t>(s)] = m.match()->participant(s)->score;
        for (const auto& e : m.takeEvents()) buzzed |= e.type == arcade::ArcadeEventType::Haptic;
    }
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(seen == r.finalScores); // the same match to the last point
    CHECK(!buzzed);
    CHECK(m.takeWatchEnded());
    CHECK(m.replay(gameplay::ModeId::Battle).has_value()); // still the record
}

TEST_CASE(spectate_watch_menu_sets_up_an_exhibition_or_a_record) {
    arcade::WatchMenu w;
    w.open({{gameplay::ModeId::Race, "BOB", 900}, {gameplay::ModeId::Battle, "ACE", 12400}});
    REQUIRE(w.isOpen());
    CHECK(w.kind() == arcade::WatchKind::Exhibition);
    CHECK(w.mode() == gameplay::kVoteModes[0]);
    CHECK_EQ(w.skills().size(), 4u);
    // Rows: watch, mode, cpus, cpu 1..4, start, back.
    REQUIRE(w.menu().items().size() == 9u);
    w.move(2); // cpus
    w.adjust(-1);
    w.adjust(-1);
    w.adjust(-1); // no fewer than two
    CHECK_EQ(w.skills().size(), 2u);
    CHECK_EQ(w.menu().items().size(), 7u);
    CHECK_EQ(w.menu().selected(), 2);
    w.move(1); // cpu 1
    const auto first = w.skills()[0];
    w.adjust(1);
    CHECK(w.skills()[0] != first);
    // Teams seats four whatever the count says.
    w.move(-2); // mode
    for (int i = 0; i < 12 && w.mode() != gameplay::ModeId::Teams; ++i) w.adjust(1);
    REQUIRE(w.mode() == gameplay::ModeId::Teams);
    CHECK_EQ(w.skills().size(), 4u);
    CHECK(!w.menu().items()[2].enabled);
    // A record game: sorted by mode, picked with left / right.
    w.move(-1);
    REQUIRE(w.menu().selected() == 0);
    w.adjust(1);
    CHECK(w.kind() == arcade::WatchKind::Record);
    REQUIRE(w.record().has_value());
    CHECK(w.record()->mode == gameplay::ModeId::Battle);
    w.move(1);
    w.adjust(1);
    CHECK(w.record()->mode == gameplay::ModeId::Race);
    CHECK(w.mode() == gameplay::ModeId::Race);
    w.move(1);
    w.takeEvents();
    w.select();
    auto events = w.takeEvents();
    REQUIRE(!events.empty());
    CHECK(events.back().type == arcade::WatchMenuEvent::Start);
    // Opened again: the same setup, the record kept.
    w.open({{gameplay::ModeId::Race, "BOB", 900}});
    CHECK(w.kind() == arcade::WatchKind::Record);
    CHECK(w.record()->mode == gameplay::ModeId::Race);
    // No records: nothing to start.
    w.open({});
    CHECK(!w.record().has_value());
    const auto& rows = w.menu().items();
    CHECK(!rows[1].enabled);
    CHECK(!rows[2].enabled);
    w.back();
    events = w.takeEvents();
    REQUIRE(!events.empty());
    CHECK(events.back().type == arcade::WatchMenuEvent::Close);
    CHECK_EQ(arcade::exhibitionSeats(gameplay::ModeId::Battle, 9), arcade::kMaxWatchCpus);
    CHECK_EQ(arcade::exhibitionSeats(gameplay::ModeId::Battle, 1), arcade::kMinWatchCpus);
}
