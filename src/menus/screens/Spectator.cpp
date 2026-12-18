// Watching a match (docs/RULES.md "Watch", docs/ONLINE.md "Watching a room"): the lane in focus big,
// the others small beside it, a live scoreboard and a feed of who lost a try or went out; and the
// extras' watch page that sets one up.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "menus/screens/Common.hpp"
#include "render/StrokeFont.hpp"

namespace spindle::menus::screens {
namespace {

constexpr Color kWatchAccent{0.55f, 0.72f, 1.0f, 1.0f};
constexpr Color kPanelBg{0.035f, 0.04f, 0.06f, 0.9f};
constexpr Color kThumbBg{0.0f, 0.0f, 0.0f, 0.35f};
constexpr float kLineGap = 1.7f; // text rows: at least this many cap heights apart
constexpr double kFeedFadeSeconds = 8.0; // a feed line dims to half over this long

float rowStep(const ScreenContext& c, float refPx, float cap) { return std::max(px(c, refPx), cap * kLineGap); }

std::string laneName(const ScreenContext& c, int s) {
    if (const auto online = onlineLaneLabel(c, s)) return *online;
    if (c.arcade.lineup().seats[static_cast<std::size_t>(s)] == players::SeatKind::Bot) {
        if (const bots::BotController* b = c.arcade.bot(s)) return b->brain().name();
        return "cpu";
    }
    if (const arcade::Replay* r = c.arcade.watchedRecord(); r && r->station == s && !r->name.empty()) return r->name;
    return "player";
}

std::string feedText(const ScreenContext& c, const arcade::FeedEntry& e) {
    const std::string who = std::format("P{} {}", e.station + 1, laneName(c, e.station));
    switch (e.kind) {
    case arcade::FeedKind::TryLost: return std::format("{} lost a try - {} left", who, e.value);
    case arcade::FeedKind::Out: return std::format("{} is out in round {}", who, e.value);
    case arcade::FeedKind::Left: return std::format("{} left the match", who);
    case arcade::FeedKind::Wins: return std::format("{} wins!", who);
    case arcade::FeedKind::TeamWins: return std::format("team {} wins!", e.station + 1);
    }
    return who;
}

Color feedColor(const arcade::FeedEntry& e) {
    switch (e.kind) {
    case arcade::FeedKind::TryLost: return kMissRed;
    case arcade::FeedKind::Out:
    case arcade::FeedKind::Left: return colors::kDim;
    case arcade::FeedKind::Wins:
    case arcade::FeedKind::TeamWins: return kGold;
    }
    return colors::kWhite;
}

// What is being watched, and how far the match is.
std::string watchTitle(const ScreenContext& c) {
    if (c.online && c.online->watching()) return std::format("watching room {}", c.online->roomCode());
    if (const arcade::Replay* r = c.arcade.watchedRecord()) return std::format("record game  {}  {}", r->name, r->score);
    return "cpu exhibition";
}

std::string matchLine(const gameplay::Match& m) {
    const auto& mode = m.mode();
    std::string line(gameplay::modeName(mode.id));
    if (m.suddenDeath()) return line + "  sudden death";
    if (mode.end == gameplay::MatchEnd::Clock) {
        const int s = static_cast<int>(std::ceil(std::max(0.0, m.clockLeft())));
        return line + std::format("  {}:{:02}", s / 60, s % 60);
    }
    if (mode.end == gameplay::MatchEnd::FirstTo) return line + std::format("  first to {}  round {}", mode.target, m.round());
    if (mode.end == gameplay::MatchEnd::Rounds) return line + std::format("  round {} of {}", std::min(mode.target, m.roundsPlayed() + 1), mode.target);
    return line + std::format("  round {}", m.round());
}

void drawBoard(const ScreenContext& c, const gameplay::Match& m, const arcade::SpectatorView& v, const Rect& r) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    c.r.fillRect(r, kPanelBg);
    frame(c, r, std::max(1.0f, px(c, 2.0f)), colors::kWhite.withAlpha(0.14f));
    c.r.fillRect({r.x, r.y, r.w, std::max(2.0f, px(c, 4.0f))}, kWatchAccent);
    const float pad = px(c, 22.0f);
    float y = r.y + pad;
    const std::string title = watchTitle(c);
    const float titleCap = fitCap(title, r.w - 2.0f * pad, capPx(c, 26.0f));
    c.r.text(title, {r.x + pad, y}, titleCap, colors::kWhite);
    y += rowStep(c, 44.0f, titleCap);
    const std::string line = matchLine(m);
    const float lineCap = fitCap(line, r.w - 2.0f * pad, capPx(c, 17.0f));
    c.r.text(line, {r.x + pad, y}, lineCap, kWatchAccent);
    y += rowStep(c, 40.0f, lineCap);

    const auto rows = arcade::scoreboard(m);
    if (rows.empty()) return;
    const float bottom = r.y + r.h - pad;
    const float cap0 = capPx(c, 20.0f);
    float step = rowStep(c, 52.0f, cap0);
    float cap = cap0;
    const float need = step * static_cast<float>(rows.size());
    if (need > bottom - y && need > 0.0f) { // a short panel: the rows (and their text) shrink to fit
        const float k = std::max(0.5f, (bottom - y) / need);
        step *= k;
        cap = std::max(kMinCapPx, cap * k);
    }
    const int winner = m.over() ? m.winnerStation() : -1;
    const bool knockouts = m.mode().knockouts || m.mode().teams;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const arcade::ScoreRow& row = rows[i];
        const float top = y + step * static_cast<float>(i);
        if (top + cap > bottom) break;
        const bool gone = row.out || row.left;
        const Color fg = gone ? colors::kOut : stationColor(c, row.station);
        if (row.station == v.focus()) c.r.fillRect({r.x + pad * 0.5f, top - (step - cap) * 0.5f, r.w - pad, step}, kWatchAccent.withAlpha(0.14f));
        const float mid = top + cap * 0.5f;
        if (row.station == winner) drawCrown(c, {r.x + pad + cap * 0.6f, mid + cap * 0.25f}, cap * 1.2f, kGold);
        else c.r.text(std::format("{}", i + 1), {r.x + pad + cap * 0.6f, top}, cap, colors::kDim, Align::Center);
        float x = r.x + pad + cap * 1.8f;
        const std::string who = std::format("P{} {}", row.station + 1, laneName(c, row.station));
        const float nameW = r.w * 0.42f;
        c.r.text(who, {x, top}, fitCap(who, nameW, cap), fg);
        x += nameW + cap;
        // The mode's count, the tries left (knockouts), out or left.
        std::string mid2;
        if (row.left) mid2 = "left";
        else if (row.out) mid2 = "out";
        else if (m.mode().end == gameplay::MatchEnd::FirstTo) mid2 = std::format("{} won", row.points);
        else if (m.mode().end == gameplay::MatchEnd::Rounds) mid2 = std::format("{} pts", row.points);
        if (row.team >= 0) mid2 += std::format("{}team {}", mid2.empty() ? "" : "  ", row.team + 1);
        if (!mid2.empty()) c.r.text(mid2, {x, top}, cap * 0.85f, gone ? colors::kOut : colors::kDim);
        if (knockouts && !gone) // the tries left, as dots
            for (int t = 0; t < std::min(row.tries, 9); ++t)
                c.r.fillCircle({x + static_cast<float>(t) * cap * 0.9f + cap * 0.35f, mid}, cap * 0.26f, fg.withAlpha(0.8f));
        const std::string score = std::format("{}", row.score);
        c.r.text(score, {r.x + r.w - pad, top}, cap, gone ? colors::kOut : colors::kWhite, Align::Right);
    }
}

void drawFeed(const ScreenContext& c, const gameplay::Match& m, const arcade::SpectatorView& v, const Rect& r) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    c.r.fillRect(r, kPanelBg);
    frame(c, r, std::max(1.0f, px(c, 2.0f)), colors::kWhite.withAlpha(0.14f));
    const float pad = px(c, 22.0f);
    float y = r.y + pad;
    const float headCap = capPx(c, 16.0f);
    c.r.text("feed", {r.x + pad, y}, headCap, colors::kDim);
    // The hint sits at the bottom; the feed lines fill what is between.
    const std::string hint = c.touchUi ? "tap a lane to follow it"
                             : c.arcade.watching() ? "left / right: follow a lane     start / P: menu"
                                                   : "left / right: follow a lane";
    const float hintCap = fitCap(hint, r.w - 2.0f * pad, capPx(c, 13.0f));
    const float hintY = r.y + r.h - pad - hintCap;
    c.r.text(hint, {r.x + pad, hintY}, hintCap, colors::kDim);
    y += rowStep(c, 34.0f, headCap);
    const float cap = capPx(c, 16.0f);
    const float step = rowStep(c, 34.0f, cap);
    const auto& feed = v.feed();
    if (feed.empty()) {
        c.r.text("nothing yet", {r.x + pad, y}, cap, colors::kOut);
        return;
    }
    // Newest first, as many as fit above the hint.
    const std::uint64_t now = m.tickCount();
    int shown = 0;
    for (auto it = feed.rbegin(); it != feed.rend(); ++it, ++shown) {
        const float top = y + step * static_cast<float>(shown);
        if (top + cap > hintY - cap * 0.6f) break;
        const double age = now >= it->tick ? static_cast<double>(now - it->tick) * geom::kTickSeconds : 0.0;
        const float a = 1.0f - 0.5f * static_cast<float>(std::clamp(age / kFeedFadeSeconds, 0.0, 1.0));
        const std::string t = feedText(c, *it);
        c.r.text(t, {r.x + pad, top}, fitCap(t, r.w - 2.0f * pad, cap), feedColor(*it).withAlpha(a));
    }
}

// One lane in its place: its header, circle, style meter, emotes and the crown when it holds it.
void drawLaneAt(const ScreenContext& lc, const gameplay::Match& m, int s, float zoom) {
    drawWatchedLane(lc, m, s, zoom);
    drawOnlineLaneEmotes(lc, s);
    if (m.crownHolder() == s && m.phase() != gameplay::MatchPhase::Tally) drawCrown(lc, crownSpot(lc, s), px(lc, 40.0f), kGold);
}

// Under a small lane: who plays it and their score, at a size that can be read.
void thumbCaption(const ScreenContext& c, const gameplay::Match& m, int s, const Rect& lane) {
    const float cap = capPx(c, 15.0f);
    const float h = std::max(px(c, 34.0f), cap * kLineGap);
    const Rect bar{lane.x, lane.y + lane.h - h, lane.w, h};
    c.r.fillRect(bar, colors::kBlack.withAlpha(0.7f));
    const float pad = std::max(px(c, 8.0f), cap * 0.4f);
    const bool out = m.participant(s) && m.participant(s)->eliminated;
    const std::string score = std::format("{}", m.liveScore(s));
    const float scoreW = render::measureText(score, cap);
    const std::string who = std::format("P{} {}", s + 1, laneName(c, s));
    const float y = bar.y + (h - cap) * 0.5f;
    c.r.text(who, {bar.x + pad, y}, fitCap(who, std::max(0.0f, bar.w - 3.0f * pad - scoreW), cap), out ? colors::kOut : stationColor(c, s));
    c.r.text(score, {bar.x + bar.w - pad, y}, cap, out ? colors::kOut : colors::kWhite, Align::Right);
}

} // namespace

void drawSpectator(const ScreenContext& c, const gameplay::Match& m) {
    const arcade::SpectatorView& v = *c.spectator;
    const arcade::SpectatorLayout l = arcade::spectatorLayout(c.layout, v.focus(), arcade::lanesInPlay(m));
    int focus = -1;
    for (int s = 0; s < gameplay::kMaxStations && focus < 0; ++s)
        if (s == v.focus() && l.lanes[static_cast<std::size_t>(s)]) focus = s;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& lane = l.lanes[static_cast<std::size_t>(s)];
        if (!lane) continue;
        const bool focused = s == focus;
        if (focused) {
            // The circle drawn bigger moves right by what it grew, so its left edge stays clear of the
            // style meter's strip (its right edge still fits the lane).
            render::ScreenLayout ll = arcade::laneLayout(c.layout, s, *lane, l.scales[static_cast<std::size_t>(s)]);
            const float grew = (arcade::kFocusFieldZoom - 1.0f) * render::ScreenLayout::kFieldScale *
                               static_cast<float>(geom::kNeedleLength + geom::kBallRadius);
            ll.circleCenter[static_cast<std::size_t>(s)].x += grew * ll.scale;
            drawLaneAt({c.r, ll, c.arcade, c.time, c.subTick, c.exitHold, c.exitHoldLimit, c.flame, c.touchUi, c.online, nullptr}, m, s,
                       arcade::kFocusFieldZoom);
        } else {
            // A small lane is drawn at the cabinet's own lane size into a layer, then shrunk: its text
            // shrinks with it instead of piling up at the smallest readable size.
            c.r.fillRect(*lane, kThumbBg);
            const float big = c.layout.scale;
            const int w = std::max(8, static_cast<int>(std::ceil(render::ScreenLayout::kRefColumnWidth * big)));
            const int h = std::max(8, static_cast<int>(std::ceil(render::ScreenLayout::kRefColumnHeight * big)));
            const Rect at{lane->x, lane->y, static_cast<float>(w), static_cast<float>(h)};
            const render::ScreenLayout bl = arcade::laneLayout(c.layout, s, at, big);
            const ScreenContext bc{c.r, bl, c.arcade, c.time, c.subTick, c.exitHold, c.exitHoldLimit, c.flame, c.touchUi, c.online, nullptr};
            if (c.r.beginLayer(s, w, h, true)) {
                c.r.pushTransform(1.0f, {-at.x, -at.y});
                drawLaneAt(bc, m, s, 1.0f);
                c.r.popTransform();
                if (SDL_Texture* t = c.r.endLayer()) c.r.gradientQuad(t, *lane, colors::kWhite, colors::kWhite);
            } else { // no render targets: the lane drawn small as it is
                const render::ScreenLayout ll = arcade::laneLayout(c.layout, s, *lane, l.scales[static_cast<std::size_t>(s)]);
                drawLaneAt({c.r, ll, c.arcade, c.time, c.subTick, c.exitHold, c.exitHoldLimit, c.flame, c.touchUi, c.online, nullptr}, m, s, 1.0f);
            }
            thumbCaption(c, m, s, *lane);
        }
        frame(c, *lane, std::max(1.0f, px(c, focused ? 3.0f : 1.5f)), focused ? kWatchAccent : colors::kWhite.withAlpha(0.12f));
    }
    drawBoard(c, m, v, l.board);
    drawFeed(c, m, v, l.feed);
}

} // namespace spindle::menus::screens

namespace spindle::menus {

// ---- the extras' watch page: the same card as the other extras pages.
void drawWatch(const ScreenContext& c, const arcade::WatchMenu& menu, MenuHits& hits) {
    using namespace screens;
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const MenuPage& page = menu.menu();
    float rowH = menuRowHeight(c);
    const float head = px(c, 150.0f), foot = px(c, 130.0f);
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.5f, (H - 2.0f * gap - head - foot) / rowsH0);
    const float cardH = head + foot + menuRowsHeight(c, page, rowH);
    const float cardW = std::min(px(c, 900.0f), W - 2.0f * gap);
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    drawCard(c, card, kWatchAccent.withAlpha(grow));
    const float pad = px(c, 30.0f);
    c.r.text("watch", {card.x + pad, card.y + px(c, 28.0f)}, capPx(c, 40.0f), colors::kWhite.withAlpha(grow));
    const bool exhibition = menu.kind() == arcade::WatchKind::Exhibition;
    const std::string note = exhibition ? "cpus play a match while you watch - nothing is kept"
                             : menu.record() ? "a record game, played back to its end"
                                             : "no record games yet - set one in any mode";
    c.r.text(note, {card.x + pad, card.y + px(c, 92.0f)}, fitCap(note, cardW - 2.0f * pad - px(c, 90.0f), capPx(c, 16.0f)), colors::kDim.withAlpha(grow));
    const std::optional<gameplay::ModeId> icon = exhibition ? std::optional(menu.mode()) : menu.record() ? std::optional(menu.record()->mode) : std::nullopt;
    if (icon) drawModeIcon(c, *icon, {card.x + card.w - px(c, 70.0f), card.y + px(c, 70.0f)}, px(c, 34.0f), kWatchAccent.withAlpha(grow));
    const float rowsEnd = drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
    if (!menu.message().empty()) {
        const float cap = fitCap(menu.message(), card.w - 2.0f * pad, capPx(c, 16.0f));
        c.r.text(menu.message(), {card.x + card.w * 0.5f, rowsEnd + std::max(px(c, 22.0f), cap * 0.8f)}, cap, kGold.withAlpha(grow), Align::Center);
    }
    const std::string hint = c.touchUi ? "tap a row - a value's left half steps back"
                                       : "up / down: choose     left / right: change     enter: pick     back: extras";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, card.w - 2.0f * pad, capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
}

} // namespace spindle::menus
