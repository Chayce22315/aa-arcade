#include "arcade/Spectate.hpp"

#include <algorithm>

namespace spindle::arcade {

namespace {
constexpr float kRefW = render::ScreenLayout::kRefColumnWidth;
constexpr float kRefH = render::ScreenLayout::kRefColumnHeight;

bool present(const gameplay::Match& m, int s) { return s >= 0 && s < gameplay::kMaxStations && m.participant(s).has_value(); }

// The best lane still in, by the scoreboard's order (-1 when nobody is in).
int bestIn(const gameplay::Match& m) {
    for (const ScoreRow& r : scoreboard(m))
        if (!r.out && !r.left) return r.station;
    return -1;
}

render::Rect column(float x, float y, float scale) { return {x, y, kRefW * scale, kRefH * scale}; }
} // namespace

std::vector<ScoreRow> scoreboard(const gameplay::Match& m) {
    std::vector<ScoreRow> rows;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& p = m.participant(s);
        if (!p) continue;
        ScoreRow r;
        r.station = s;
        r.score = m.liveScore(s);
        r.points = m.modePoints(s);
        r.tries = p->tries;
        r.team = p->team;
        r.out = p->eliminated;
        r.left = p->forfeited;
        rows.push_back(r);
    }
    const int winner = m.winnerStation();
    std::stable_sort(rows.begin(), rows.end(), [winner](const ScoreRow& a, const ScoreRow& b) {
        if ((a.station == winner) != (b.station == winner)) return a.station == winner;
        if ((a.out || a.left) != (b.out || b.left)) return !(a.out || a.left);
        if (a.points != b.points) return a.points > b.points;
        return a.score > b.score;
    });
    return rows;
}

void SpectatorView::reset() { *this = SpectatorView{}; }

void SpectatorView::push(FeedEntry e) {
    feed_.push_back(e);
    while (feed_.size() > kFeedLines) feed_.pop_front();
}

void SpectatorView::settleFocus(const gameplay::Match& m) {
    if (present(m, focus_)) return;
    focus_ = -1;
    for (int s = 0; s < gameplay::kMaxStations && focus_ < 0; ++s)
        if (present(m, s)) focus_ = s;
}

void SpectatorView::observe(const gameplay::Match& m) {
    const std::uint64_t tick = m.tickCount();
    if (seen_ && tick < lastTick_) { // a new match (a restart, a rematch)
        const int keep = focus_;
        reset();
        focus_ = keep;
    }
    if (!seen_) {
        seen_ = true;
        for (int s = 0; s < gameplay::kMaxStations; ++s)
            if (const auto& p = m.participant(s)) {
                tries_[static_cast<std::size_t>(s)] = p->tries;
                out_[static_cast<std::size_t>(s)] = p->eliminated;
                left_[static_cast<std::size_t>(s)] = p->forfeited;
            }
    }
    lastTick_ = tick;
    settleFocus(m);
    bool focusOut = false;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& p = m.participant(s);
        if (!p) continue;
        const auto i = static_cast<std::size_t>(s);
        if (p->forfeited && !left_[i]) push({FeedKind::Left, s, 0, tick});
        if (p->eliminated && !out_[i] && !p->forfeited) {
            push({FeedKind::Out, s, p->eliminatedRound, tick});
            if (s == focus_) focusOut = true;
        } else if (!p->eliminated && p->tries < tries_[i]) {
            push({FeedKind::TryLost, s, p->tries, tick});
        }
        tries_[i] = p->tries;
        out_[i] = p->eliminated;
        left_[i] = p->forfeited;
    }
    if (m.over() && !decided_) {
        decided_ = true;
        if (m.mode().teams && m.winningTeam())
            push({FeedKind::TeamWins, *m.winningTeam(), 0, tick});
        else if (m.winnerStation() >= 0)
            push({FeedKind::Wins, m.winnerStation(), 0, tick});
    }
    if (focusOut && !m.over())
        if (const int next = bestIn(m); next >= 0) focus_ = next;
}

void SpectatorView::cycle(int dir, const gameplay::Match& m) {
    if (dir == 0) return;
    settleFocus(m);
    if (focus_ < 0) return;
    const int step = dir > 0 ? 1 : -1;
    for (int k = 1; k <= gameplay::kMaxStations; ++k) {
        const int s = ((focus_ + step * k) % gameplay::kMaxStations + gameplay::kMaxStations) % gameplay::kMaxStations;
        if (present(m, s)) {
            focus_ = s;
            return;
        }
    }
}

bool SpectatorView::focusOn(int station, const gameplay::Match& m) {
    if (!present(m, station)) return false;
    focus_ = station;
    return true;
}

std::array<bool, gameplay::kMaxStations> lanesInPlay(const gameplay::Match& m) {
    std::array<bool, gameplay::kMaxStations> in{};
    for (int s = 0; s < gameplay::kMaxStations; ++s) in[static_cast<std::size_t>(s)] = present(m, s);
    return in;
}

SpectatorLayout spectatorLayout(const render::ScreenLayout& screen, int focus, const std::array<bool, gameplay::kMaxStations>& present) {
    SpectatorLayout out;
    if (focus < 0 || focus >= gameplay::kMaxStations || !present[static_cast<std::size_t>(focus)]) {
        focus = -1;
        for (int s = 0; s < gameplay::kMaxStations && focus < 0; ++s)
            if (present[static_cast<std::size_t>(s)]) focus = s;
    }
    std::vector<int> others;
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (s != focus && present[static_cast<std::size_t>(s)]) others.push_back(s);
    const render::Rect a = screen.area;
    const float gap = kSpectatorGapRef * screen.scale;
    if (a.w <= 0.0f || a.h <= 0.0f) return out;

    if (a.w >= a.h) {
        const float fs = std::min(a.h / kRefH, a.w * kFocusShareWide / kRefW);
        const float fw = kRefW * fs;
        const float gridW = a.w * kThumbShareWide;
        const float ts = std::min((gridW - gap) / (2.0f * kRefW), (a.h - gap) / (2.0f * kRefH));
        const float panelW = std::max(0.0f, a.w - fw - gridW - 2.0f * gap);
        const float fx = a.x + panelW + gap;
        if (focus >= 0) {
            out.lanes[static_cast<std::size_t>(focus)] = column(fx, a.y + (a.h - kRefH * fs) * 0.5f, fs);
            out.scales[static_cast<std::size_t>(focus)] = fs;
        }
        // The grid: two across, top row first, the pair centred in its half of the height.
        const float gx = fx + fw + gap, tw = kRefW * ts, th = kRefH * ts;
        const float gy = a.y + (a.h - (2.0f * th + gap)) * 0.5f;
        for (std::size_t k = 0; k < others.size(); ++k) {
            const auto row = static_cast<float>(k / 2), col = static_cast<float>(k % 2);
            const float x0 = gx + (gridW - (2.0f * tw + gap)) * 0.5f + col * (tw + gap);
            out.lanes[static_cast<std::size_t>(others[k])] = column(x0, gy + row * (th + gap), ts);
            out.scales[static_cast<std::size_t>(others[k])] = ts;
        }
        out.board = {a.x, a.y, panelW, a.h * kBoardShare - gap * 0.5f};
        out.feed = {a.x, a.y + a.h * kBoardShare + gap * 0.5f, panelW, a.h * (1.0f - kBoardShare) - gap * 0.5f};
        return out;
    }
    // Tall: the focused lane top left, the others in a column on its right, the panels side by side below.
    const float fs = std::min(a.h * kFocusShareTall / kRefH, a.w * 0.62f / kRefW);
    const float fw = kRefW * fs, fh = kRefH * fs;
    const float colW = a.w - fw - gap;
    const float ts = std::max(0.0f, std::min(colW / kRefW, (fh - 2.0f * gap) / (3.0f * kRefH)));
    if (focus >= 0) {
        out.lanes[static_cast<std::size_t>(focus)] = column(a.x, a.y, fs);
        out.scales[static_cast<std::size_t>(focus)] = fs;
    }
    for (std::size_t k = 0; k < others.size(); ++k) {
        const float x0 = a.x + fw + gap + (colW - kRefW * ts) * 0.5f;
        out.lanes[static_cast<std::size_t>(others[k])] = column(x0, a.y + static_cast<float>(k) * (kRefH * ts + gap), ts);
        out.scales[static_cast<std::size_t>(others[k])] = ts;
    }
    const float py = a.y + fh + gap, ph = std::max(0.0f, a.h - fh - gap);
    out.board = {a.x, py, a.w * kBoardShare - gap * 0.5f, ph};
    out.feed = {a.x + a.w * kBoardShare + gap * 0.5f, py, a.w * (1.0f - kBoardShare) - gap * 0.5f, ph};
    return out;
}

render::ScreenLayout laneLayout(const render::ScreenLayout& screen, int station, const render::Rect& col, float scale) {
    render::ScreenLayout l = screen;
    if (station < 0 || station >= gameplay::kMaxStations) return l;
    const auto i = static_cast<std::size_t>(station);
    l.scale = scale;
    l.uiScale = screen.scale > 0.0f ? screen.uiScale * scale / screen.scale : screen.uiScale;
    l.columns[i] = col;
    l.circleCenter[i] = {col.x + col.w * 0.5f + render::ScreenLayout::kCircleShiftX * scale, col.y + render::ScreenLayout::kCircleY * scale};
    return l;
}

std::optional<int> laneAt(const SpectatorLayout& l, float x, float y) {
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (const auto& r = l.lanes[static_cast<std::size_t>(s)]; r && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h) return s;
    return std::nullopt;
}

} // namespace spindle::arcade
