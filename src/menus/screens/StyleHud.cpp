// The style meter down the left strip of each lane (docs/RULES.md "Style meter"): the live score on top,
// the rank's half-arc gauge below it (made of square cells that grow bigger, more pixelated, with every
// rank), and the score log below both.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <string>

#include "arcade/CabinetEffects.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus::screens {
namespace {

using gameplay::style::Rank;

constexpr float kLeft = 14.0f, kWidth = 108.0f;              // the strip, reference px (clear of the fire ring)
constexpr float kLogWidth = 120.0f;                           // the log reaches a little further (it sits below the ring's widest point)
constexpr float kScoreY = 146.0f;
constexpr float kArcX = 68.0f, kArcR = 46.0f, kArcThick = 12.0f;
constexpr double kLogSeconds = 2.5;
constexpr int kLogLines = 5;

Color rankColor(Rank r) {
    switch (r) {
    case Rank::D: return {0.55f, 0.57f, 0.62f, 1.0f};
    case Rank::C: return {0.8f, 0.82f, 0.86f, 1.0f};
    case Rank::B: return colors::kWhite;
    case Rank::A: return {0.6f, 0.85f, 1.0f, 1.0f};
    case Rank::S: return {1.0f, 0.82f, 0.3f, 1.0f};
    case Rank::SS: return {1.0f, 0.6f, 0.25f, 1.0f};
    case Rank::SSS: return {1.0f, 0.36f, 0.5f, 1.0f};
    case Rank::Spindle: return {0.74f, 0.45f, 1.0f, 1.0f};
    }
    return colors::kWhite;
}

// Cell size of the pixelated arc, reference px: finer at D, chunkier with every rank.
float cellSize(Rank r) {
    constexpr float k[gameplay::style::kRankCount] = {2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 9.0f, 9.0f};
    return k[static_cast<int>(r)];
}

std::uint32_t hashCell(int x, int y, int slot) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^ static_cast<std::uint32_t>(slot) * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    return h ^ (h >> 15);
}

void drawArc(const ScreenContext& c, const Rect& col, float cy, Rank rank, double gauge, bool dimmed) {
    const float cell = px(c, cellSize(rank));
    const float cx = col.x + px(c, kArcX);
    const float r = px(c, kArcR), half = px(c, kArcThick) * 0.5f;
    const Color on = dimmed ? colors::kOut : rankColor(rank);
    const Color off = colors::kFaint.withAlpha(0.35f);
    const bool flicker = !reduceFlashes(c) && !dimmed && static_cast<int>(rank) >= static_cast<int>(Rank::SS);
    const int slot = static_cast<int>(c.time * 14.0);
    const float gap = cell >= px(c, 4.0f) ? std::max(1.0f, cell * 0.12f) : 0.0f;
    const int n = static_cast<int>(std::ceil((r + half) * 2.0f / cell));
    const float x0 = cx - r - half, y0 = cy - r - half;
    for (int iy = 0; iy < n; ++iy) {
        const float yc = y0 + (static_cast<float>(iy) + 0.5f) * cell;
        if (yc > cy + cell * 0.5f) break; // the top half only
        for (int ix = 0; ix < n; ++ix) {
            const float xc = x0 + (static_cast<float>(ix) + 0.5f) * cell;
            const float d = std::hypot(xc - cx, yc - cy);
            if (std::fabs(d - r) > half) continue;
            const float t = std::atan2(cy - yc, xc - cx); // pi at the left end, 0 at the right
            const float along = 1.0f - std::clamp(t, 0.0f, std::numbers::pi_v<float>) / std::numbers::pi_v<float>;
            const bool filled = along <= static_cast<float>(gauge);
            if (filled && flicker && hashCell(ix, iy, slot) % 11 == 0) continue;
            c.r.fillRect({xc - cell * 0.5f + gap * 0.5f, yc - cell * 0.5f + gap * 0.5f, cell - gap, cell - gap}, filled ? on : off);
        }
    }
}

std::string logLine(const gameplay::LogEntry& e) {
    using gameplay::LogKind;
    const char* what = "";
    switch (e.kind) {
    case LogKind::Needle: what = "hit"; break;
    case LogKind::CloseCall: what = "close"; break;
    case LogKind::Ring: what = "ring"; break;
    case LogKind::Burn: what = "burn"; break;
    case LogKind::Clear: what = "clear"; break;
    case LogKind::TimeBonus: what = "time"; break;
    case LogKind::FirstClear: what = "first"; break;
    case LogKind::Penalty: what = "miss"; break;
    case LogKind::Spindle: return "SPINDLE!";
    }
    // A needle names what doubled it (the rank's multiplier is shown under the arc).
    if (e.kind == LogKind::Needle && (e.onFire || e.gold)) what = e.onFire && e.gold ? "fire gold" : e.onFire ? "fire" : "gold";
    return e.points < 0 ? std::format("{} {}", e.points, what) : std::format("+{} {}", e.points, what);
}

} // namespace

void drawStyleHud(const ScreenContext& c, const gameplay::Match& m, int s) {
    const auto& p = m.participant(s);
    if (!p) return;
    const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
    const bool out = p->eliminated && !m.stationInRound(s);
    if (out && c.arcade.entry(s)) return; // the lane is busy with initials
    const float x = col.x + px(c, kLeft), w = px(c, kWidth);

    // Laid out top to bottom by the real text sizes (phones and small windows raise the small caps).
    float y = col.y + px(c, kScoreY);

    // Score: sized by the final number; the [Effects] score animation plays on the newest change.
    const std::int64_t live = m.liveScore(s);
    const std::string score = std::to_string(live);
    const float scoreCap = fitCap(score, w, capPx(c, 26));
    std::string shown = score;
    float shownCap = scoreCap;
    if (const gameplay::LogEntry* e = p->recentLog(0); e && !out && e->points != 0 && m.tickCount() >= e->tick) {
        const double since = static_cast<double>(m.tickCount() - e->tick) * geom::kTickSeconds;
        switch (drawnEffects(c).score) {
        case config::ScoreAnimation::Classic: break;
        case config::ScoreAnimation::SlotRoll: shown = arcade::slotRollText(live - e->points, live, since); break;
        case config::ScoreAnimation::Typewriter:
            shown = arcade::typewriterText(live, since);
            shownCap = std::min(scoreCap, fitCap(shown, w, scoreCap));
            break;
        case config::ScoreAnimation::Pop: shownCap = scoreCap * arcade::popScale(since); break;
        }
    }
    c.r.text(shown, {x, y - (shownCap - scoreCap)}, shownCap, out ? colors::kOut : colors::kWhite, Align::Left);
    if (out) return;
    y += scoreCap + px(c, 26.0f);

    // The rank arc with its letter inside, then the rank word and the multiplier under it.
    const auto& st = p->style;
    const Rank rank = st.rank();
    const float r = px(c, kArcR), half = px(c, kArcThick) * 0.5f;
    const float arcY = y + r + half;
    drawArc(c, col, arcY, rank, st.spindle() ? 1.0 : st.gauge(), false);
    const float ax = col.x + px(c, kArcX);
    const std::string_view letter = gameplay::style::rankLetter(rank);
    // The letter pops when the rank changes.
    const float since = p->rankTick > 0 ? static_cast<float>(static_cast<double>(m.tickCount() - std::min(m.tickCount(), p->rankTick)) * gameplay::geom::kTickSeconds) : 9.0f;
    const float pop = 1.0f + 0.35f * (1.0f - std::clamp(since / 0.25f, 0.0f, 1.0f));
    const float letterCap = pop * fitCap(letter, r * 1.5f, std::min(capPx(c, rank == Rank::Spindle ? 16.0f : 26.0f), r * 0.7f));
    c.r.text(letter, {ax, arcY - letterCap - px(c, 4.0f)}, letterCap, rankColor(rank), Align::Center);
    y = arcY + px(c, 8.0f);
    const float small = capPx(c, 11);
    const std::string_view word = gameplay::style::rankWord(rank);
    if (!word.empty()) c.r.text(word, {ax, y}, small, colors::kDim, Align::Center);
    y += small * 1.7f;
    c.r.text(std::format("x{:.2f}", st.multiplier()), {ax, y}, small, rankColor(rank).withAlpha(0.85f), Align::Center);
    y += small * 2.4f;

    // The score log: newest on top, each line fading out.
    const std::uint64_t now = m.tickCount();
    // One size for every line (sized for a typical long one), so lines don't jump between sizes.
    const float logW = px(c, kLogWidth);
    const float logCap = fitCap("+888 clear", logW, capPx(c, 13));
    int lines = 0;
    for (std::size_t n = 0; lines < kLogLines; ++n) {
        const gameplay::LogEntry* e = p->recentLog(n);
        if (!e) break;
        const double age = now >= e->tick ? static_cast<double>(now - e->tick) * gameplay::geom::kTickSeconds : 0.0;
        if (age > kLogSeconds) break;
        const float a = static_cast<float>(1.0 - std::clamp((age - kLogSeconds * 0.6) / (kLogSeconds * 0.4), 0.0, 1.0));
        const float slide = reduceFlashes(c) ? 0.0f : px(c, 10.0f) * (1.0f - static_cast<float>(std::clamp(age / 0.15, 0.0, 1.0)));
        const std::string line = logLine(*e);
        const Color col2 = e->kind == gameplay::LogKind::Spindle ? rankColor(Rank::Spindle)
                           : e->points < 0                       ? kMissRed
                           : e->kind == gameplay::LogKind::Needle ? colors::kWhite
                                                                  : kGold;
        c.r.text(line, {x, y - slide}, fitCap(line, logW, logCap), col2.withAlpha(a), Align::Left);
        y += logCap * 1.75f;
        ++lines;
    }
}

} // namespace spindle::menus::screens
