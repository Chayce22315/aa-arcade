#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "gameplay/Match.hpp"
#include "render/Layout.hpp"

// Watching a match (docs/RULES.md "Watch", docs/ONLINE.md "Watching a room"): one lane in focus and
// drawn big, the others small beside it, a live scoreboard and a feed of who lost a try or went out.
// Pure: the app feeds it the match every tick and the screen draws what it says.
namespace spindle::arcade {

enum class FeedKind {
    TryLost,  // value: the tries left
    Out,      // value: the round they went out in
    Left,     // an online player left the match (their lane plays on empty)
    Wins,     // the match's winner
    TeamWins, // station: the team (0 or 1)
};

struct FeedEntry {
    FeedKind kind = FeedKind::Out;
    int station = -1;
    int value = 0;
    std::uint64_t tick = 0; // the match tick it was seen at
    bool operator==(const FeedEntry&) const = default;
};

struct ScoreRow {
    int station = 0;
    std::int64_t score = 0; // the live score (this round's points so far included)
    int points = 0;         // the mode's own count: race wins, crown points
    int tries = 0;
    int team = -1;
    bool out = false;
    bool left = false;
    bool operator==(const ScoreRow&) const = default;
};

// Every lane in the match, best first: the winner, those still in, the mode's count, the live score,
// then the station.
std::vector<ScoreRow> scoreboard(const gameplay::Match& m);

class SpectatorView {
public:
    static constexpr std::size_t kFeedLines = 6;

    void reset();
    // Every tick: new lost tries, knockouts, leavers and the winner go into the feed. A new match (its
    // tick went back) starts the feed again. When the lane in focus goes out while others play on, the
    // focus moves to the best lane still in.
    void observe(const gameplay::Match& m);
    // Left / right: the next lane with a player in it (out or not), wrapping round.
    void cycle(int dir, const gameplay::Match& m);
    // A tap on a lane: false when nobody plays there.
    bool focusOn(int station, const gameplay::Match& m);
    // The lane in focus (-1 until the first observe).
    int focus() const { return focus_; }
    const std::deque<FeedEntry>& feed() const { return feed_; }

private:
    void push(FeedEntry e);
    void settleFocus(const gameplay::Match& m);

    int focus_ = -1;
    bool seen_ = false;
    std::uint64_t lastTick_ = 0;
    std::array<int, gameplay::kMaxStations> tries_{};
    std::array<bool, gameplay::kMaxStations> out_{};
    std::array<bool, gameplay::kMaxStations> left_{};
    bool decided_ = false;
    std::deque<FeedEntry> feed_;
};

// The screen: where each lane goes (its 480 x 1080 reference column, scaled), and the scoreboard and
// feed panels. Wide screens: [scoreboard over feed | focused lane | the others in a 2 x 2 grid]; tall
// ones: the focused lane with the others in a column beside it, the panels below.
inline constexpr float kFocusShareWide = 0.34f; // the most of a wide area's width the focused lane takes
inline constexpr float kThumbShareWide = 0.25f; // the others' grid
inline constexpr float kFocusShareTall = 0.6f;  // a tall area: of the height
inline constexpr float kSpectatorGapRef = 14.0f; // reference px between the parts
inline constexpr float kBoardShare = 0.56f;      // the scoreboard's part of the panel, the feed below
// The focused lane's circle is drawn this much bigger again (it still clears the status line above it
// and the round clock below its queue of needles).
inline constexpr float kFocusFieldZoom = 1.12f;

struct SpectatorLayout {
    std::array<std::optional<render::Rect>, gameplay::kMaxStations> lanes{}; // on screen; empty: not shown
    std::array<float, gameplay::kMaxStations> scales{};                     // pixels per field unit per lane
    render::Rect board;
    render::Rect feed;
};
// The stations with a player in the match (out or not): the lanes the spectator view shows.
std::array<bool, gameplay::kMaxStations> lanesInPlay(const gameplay::Match& m);
// present: the stations with a player. A focus that is not present falls to the first that is.
SpectatorLayout spectatorLayout(const render::ScreenLayout& screen, int focus, const std::array<bool, gameplay::kMaxStations>& present);
// The layout a lane is drawn with: station s's column and circle moved into `column` at `scale`.
render::ScreenLayout laneLayout(const render::ScreenLayout& screen, int station, const render::Rect& column, float scale);
// The lane under a point (a tap), if any.
std::optional<int> laneAt(const SpectatorLayout& l, float x, float y);

} // namespace spindle::arcade
