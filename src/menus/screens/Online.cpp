// Online play (docs/ONLINE.md "Playing online"): the online menu, typing a code or a name, the room's
// line-up, and what an online match adds to the cabinet's screens: names and pings on the lanes, the
// emotes, the results' rematch rows and the banner for what just happened.

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "input/TouchZones.hpp"
#include "menus/screens/Common.hpp"
#include "render/StrokeFont.hpp"

namespace spindle::menus::screens {

namespace {

constexpr Color kOnlineAccent{0.36f, 0.86f, 0.78f, 1.0f};
constexpr Color kPanelText{0.75f, 0.78f, 0.84f, 1.0f};
constexpr Color kBad{1.0f, 0.5f, 0.45f, 1.0f};
constexpr Color kPingGood{0.4f, 0.9f, 0.5f, 1.0f};
constexpr Color kPingFair{1.0f, 0.82f, 0.3f, 1.0f};
constexpr Color kPingPoor{1.0f, 0.45f, 0.4f, 1.0f};

using arcade::OnlinePage;

arcade::MenuHits& rowHits(const ScreenContext& c) {
    static arcade::MenuHits unused;
    if (!c.onlineHits) {
        unused.clear();
        return unused;
    }
    return c.onlineHits->rows;
}

Color pingColor(int bars) { return bars >= 3 ? kPingGood : bars == 2 ? kPingFair : kPingPoor; }

// Three rising bars (dim where the ping does not reach), bottom-left at (x, y).
void pingBars(const ScreenContext& c, float x, float y, std::optional<std::uint32_t> ms) {
    const int bars = arcade::pingBars(ms);
    const float w = px(c, 7.0f), gap = px(c, 4.0f);
    for (int i = 0; i < 3; ++i) {
        const float h = px(c, 10.0f + 7.0f * static_cast<float>(i));
        const Color col = i < bars ? pingColor(bars) : colors::kWhite.withAlpha(0.15f);
        c.r.fillRect({x + static_cast<float>(i) * (w + gap), y - h, w, h}, col);
    }
}

void checkMark(const ScreenContext& c, Vec2 at, float size, Color col) {
    const Vec2 pts[] = {{at.x - size * 0.5f, at.y}, {at.x - size * 0.12f, at.y + size * 0.4f}, {at.x + size * 0.55f, at.y - size * 0.45f}};
    c.r.polyline(pts, std::max(2.0f, size * 0.16f), col);
}

// A speech bubble with an emote in it, popping in and fading out over its life (0..1).
void emoteBubble(const ScreenContext& c, Vec2 centre, std::string_view text, float life, float scale = 1.0f) {
    const float in = easeOut(std::clamp(life / 0.12f, 0.0f, 1.0f));
    const float out = std::clamp((1.0f - life) / 0.2f, 0.0f, 1.0f);
    const float a = std::min(in, out);
    const float k = (0.6f + 0.4f * in) * scale;
    const float cap = px(c, 34.0f) * k;
    const float w = render::measureText(text, cap) + px(c, 44.0f) * k, h = cap + px(c, 34.0f) * k;
    const Rect r{centre.x - w * 0.5f, centre.y - h * 0.5f, w, h};
    c.r.fillRect(r, Color{0.06f, 0.07f, 0.1f, 0.92f * a});
    frame(c, r, std::max(1.5f, px(c, 2.5f) * k), kOnlineAccent.withAlpha(a));
    const Vec2 tail[] = {{centre.x - px(c, 12.0f) * k, r.y + h}, {centre.x, r.y + h + px(c, 16.0f) * k}, {centre.x + px(c, 6.0f) * k, r.y + h}};
    c.r.polyline(tail, std::max(1.5f, px(c, 2.5f) * k), kOnlineAccent.withAlpha(a));
    c.r.text(text, {centre.x, centre.y - cap * 0.5f}, cap, colors::kWhite.withAlpha(a), Align::Center);
}

// A card in the middle of the screen with a title and a line under it; returns the card.
Rect centreCard(const ScreenContext& c, float w, float h, std::string_view title, std::string_view note, double time) {
    const float W = c.layout.width, H = c.layout.height;
    const float grow = easeOut(static_cast<float>(std::clamp(time / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f + px(c, 30.0f) * (1.0f - grow), w, h};
    drawCard(c, card, kOnlineAccent.withAlpha(grow));
    c.r.text(title, {card.x + px(c, 30.0f), card.y + px(c, 28.0f)}, capPx(c, 40.0f), colors::kWhite.withAlpha(grow));
    if (!note.empty())
        c.r.text(note, {card.x + px(c, 30.0f), card.y + px(c, 92.0f)}, fitCap(note, w - px(c, 60.0f), capPx(c, 16.0f)), kPanelText.withAlpha(grow));
    return card;
}

void hint(const ScreenContext& c, const Rect& card, std::string_view text) {
    c.r.text(text, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(text, card.w - px(c, 60.0f), capPx(c, 13.0f)), colors::kDim,
             Align::Center);
}

void drawMenuPage(const ScreenContext& c, const arcade::OnlinePlay& o) {
    const float W = c.layout.width, H = c.layout.height, gap = px(c, 16.0f);
    const MenuPage& page = o.menu();
    float rowH = menuRowHeight(c);
    const float head = px(c, 150.0f), foot = px(c, 64.0f);
    const float rows0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rows0 > H - 2.0f * gap && rows0 > 0.0f) rowH *= std::max(0.6f, (H - 2.0f * gap - head - foot) / rows0);
    const float cardW = std::min(px(c, 860.0f), W - 2.0f * gap);
    const auto problem = o.setupProblem();
    const std::string note = problem ? *problem : std::string("free play - up to four players, each on their own device, in a room with a code");
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    const Rect card = centreCard(c, cardW, head + foot + menuRowsHeight(c, page, rowH), "play online", note, o.pageTime());
    if (problem) c.r.text(*problem, {card.x + px(c, 30.0f), card.y + px(c, 92.0f)}, fitCap(*problem, cardW - px(c, 60.0f), capPx(c, 16.0f)), kBad);
    drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, o.pageTime(), rowHits(c));
    hint(c, card, c.touchUi ? "tap a row" : "up / down: choose     enter / fire: pick     back: title");
}

// The letters typed so far in their slots, the next slot blinking.
void drawSlots(const ScreenContext& c, const arcade::OnlinePlay& o, float cx, float y, std::size_t slots, float slotW) {
    const float total = static_cast<float>(slots) * slotW;
    const std::string& e = o.entry();
    for (std::size_t i = 0; i < slots; ++i) {
        const float x = cx - total * 0.5f + static_cast<float>(i) * slotW;
        const bool next = i == e.size();
        c.r.fillRect({x + slotW * 0.12f, y + slotW * 1.12f, slotW * 0.76f, std::max(2.0f, px(c, 4.0f))},
                     next && blink(c.time, 0.7) ? kOnlineAccent : colors::kWhite.withAlpha(0.25f));
        if (i < e.size()) c.r.text(std::string_view(&e[i], 1), {x + slotW * 0.5f, y + slotW * 0.2f}, slotW * 0.72f, colors::kWhite, Align::Center);
    }
}

// Phones: every key on a grid of taps.
void drawKeypad(const ScreenContext& c, const arcade::OnlinePlay& o, const Rect& area) {
    const auto& keys = o.keys();
    const int cols = o.keyColumns();
    const int letters = static_cast<int>(std::count_if(keys.begin(), keys.end(), [](const auto& k) { return k.action == arcade::KeyAction::Type; }));
    const int letterRows = (letters + cols - 1) / cols;
    const int rows = letterRows + 1; // the action keys share the last row
    const float kw = area.w / static_cast<float>(cols), kh = std::min(area.h / static_cast<float>(rows), kw * 1.1f);
    const float y0 = area.y + (area.h - kh * static_cast<float>(rows)) * 0.5f;
    const int actions = static_cast<int>(keys.size()) - letters;
    const float aw = area.w / static_cast<float>(std::max(1, actions));
    for (int i = 0; i < static_cast<int>(keys.size()); ++i) {
        const auto& k = keys[static_cast<std::size_t>(i)];
        Rect r;
        if (k.action == arcade::KeyAction::Type) {
            r = {area.x + static_cast<float>(i % cols) * kw, y0 + static_cast<float>(i / cols) * kh, kw, kh};
        } else {
            const int a = i - letters;
            r = {area.x + static_cast<float>(a) * aw, y0 + static_cast<float>(letterRows) * kh, aw, kh};
        }
        const Rect inner{r.x + px(c, 4.0f), r.y + px(c, 4.0f), r.w - px(c, 8.0f), r.h - px(c, 8.0f)};
        const bool at = i == o.keyCursor();
        const bool done = k.action == arcade::KeyAction::Done;
        c.r.fillRect(inner, (at ? kGold.withAlpha(0.22f) : done ? kOnlineAccent.withAlpha(0.18f) : colors::kWhite.withAlpha(0.06f)));
        frame(c, inner, std::max(1.0f, px(c, 1.5f)), at ? kGold : colors::kWhite.withAlpha(0.18f));
        const float cap = k.action == arcade::KeyAction::Type ? inner.h * 0.42f : fitCap(k.label, inner.w * 0.8f, inner.h * 0.3f);
        c.r.text(k.label, {inner.x + inner.w * 0.5f, inner.y + (inner.h - cap) * 0.5f}, cap, at ? kGold : colors::kWhite, Align::Center);
        if (c.onlineHits) c.onlineHits->keys.push_back({inner.x, inner.y, inner.x + inner.w, inner.y + inner.h, i});
    }
}

// Desktop: the wheel - the key under the cursor large, its neighbours fading away either side
// (spaced by their widths: "paste", "del" and "join" are words).
void drawWheel(const ScreenContext& c, const arcade::OnlinePlay& o, float cx, float y, float size) {
    const auto& keys = o.keys();
    const int n = static_cast<int>(keys.size());
    if (n == 0) return;
    const auto keyAt = [&o, &keys, n](int d) -> const arcade::KeypadKey& {
        return keys[static_cast<std::size_t>(((o.keyCursor() + d) % n + n) % n)];
    };
    const auto capOf = [size](int d, const arcade::KeypadKey& k) {
        return (d == 0 ? size : size * 0.55f) * (k.action == arcade::KeyAction::Type ? 1.0f : 0.5f);
    };
    const auto draw = [&c, y, size](const arcade::KeypadKey& k, float x, float cap, Color col) {
        c.r.text(k.label, {x, y + (size - cap) * 0.5f}, cap, col, Align::Center);
    };
    const float pad = size * 0.35f, arrow = size * 0.5f;
    const float cap0 = capOf(0, keyAt(0));
    const float half0 = render::measureText(keyAt(0).label, cap0) * 0.5f;
    draw(keyAt(0), cx, cap0, kGold);
    for (const int side : {-1, 1}) {
        const auto fs = static_cast<float>(side);
        c.r.text(side < 0 ? "<" : ">", {cx + fs * (half0 + pad * 0.5f + arrow * 0.25f), y + size * 0.25f}, arrow, kGold.withAlpha(0.6f), Align::Center);
        float edge = cx + fs * (half0 + pad + arrow * 0.9f);
        for (int step = 1; step <= 4; ++step) {
            const int d = side * step;
            const auto& k = keyAt(d);
            const float cap = capOf(d, k);
            const float w = render::measureText(k.label, cap);
            const float fall = 1.0f - static_cast<float>(step) * 0.2f;
            draw(k, edge + fs * w * 0.5f, cap, colors::kWhite.withAlpha(0.5f * fall));
            edge += fs * (w + pad);
        }
    }
}

void drawEntryPage(const ScreenContext& c, const arcade::OnlinePlay& o) {
    const float W = c.layout.width, H = c.layout.height, gap = px(c, 16.0f);
    const bool code = o.page() == OnlinePage::Code;
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    const float cardW = std::min(px(c, c.touchUi ? 1500.0f : 980.0f), W - 2.0f * gap);
    const float cardH = std::min(px(c, c.touchUi ? 900.0f : 620.0f), H - 2.0f * gap);
    const std::string note = code ? std::format("the {} letters on the host's screen", net::kCodeLength)
                                  : std::format("how the others see you: A-Z and 0-9, up to {} (empty: your seat, P1 - P4)", net::kMaxNameLength);
    const Rect card = centreCard(c, cardW, cardH, code ? "join a room" : "your name", note, o.pageTime());
    const std::size_t slots = code ? net::kCodeLength : net::kMaxNameLength;
    const float slotW = std::min(px(c, code ? 110.0f : 86.0f), (cardW - px(c, 80.0f)) / static_cast<float>(slots));
    const float slotsY = card.y + px(c, 140.0f);
    drawSlots(c, o, card.x + card.w * 0.5f, slotsY, slots, slotW);
    const float below = slotsY + slotW * 1.4f;
    if (c.touchUi) {
        drawKeypad(c, o, {card.x + px(c, 24.0f), below, card.w - px(c, 48.0f), card.y + card.h - px(c, 70.0f) - below});
        hint(c, card, code ? "tap the letters, or paste a code" : "tap the letters, then done");
    } else {
        drawWheel(c, o, card.x + card.w * 0.5f, below + px(c, 40.0f), px(c, 90.0f));
        hint(c, card, code ? "type the code (ctrl+v pastes) - or left / right and enter     backspace: erase / back"
                           : "type your name - or left / right and enter     backspace: erase / back");
    }
}

void drawConnecting(const ScreenContext& c, const arcade::OnlinePlay& o) {
    const float W = c.layout.width, H = c.layout.height, gap = px(c, 16.0f);
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    const MenuPage& page = o.menu();
    const float rowH = menuRowHeight(c);
    const float cardW = std::min(px(c, 760.0f), W - 2.0f * gap);
    const Rect card = centreCard(c, cardW, px(c, 300.0f) + menuRowsHeight(c, page, rowH), "online", "", o.pageTime());
    const Vec2 spin{card.x + px(c, 70.0f), card.y + px(c, 150.0f)};
    const float a = static_cast<float>(c.time * 4.0);
    arc(c.r, spin, px(c, 26.0f), a, a + 4.2f, px(c, 5.0f), kOnlineAccent);
    const std::string text = o.connectingText() + std::string(static_cast<std::size_t>(static_cast<int>(c.time * 2.0) % 4), '.');
    c.r.text(text, {card.x + px(c, 120.0f), spin.y - capPx(c, 24.0f) * 0.5f}, fitCap(text, cardW - px(c, 150.0f), capPx(c, 24.0f)), colors::kWhite);
    drawMenuRows(c, page, card.x, card.w, card.y + px(c, 220.0f), rowH, o.pageTime(), rowHits(c));
}

// A seat in the room's line-up: who sits there, their ping, whether they voted, what for.
void drawSeat(const ScreenContext& c, const arcade::OnlinePlay& o, int s, const Rect& r) {
    const net::OnlineClient& client = *o.client();
    const net::Seat& seat = client.roster().seats[static_cast<std::size_t>(s)];
    const bool me = s == o.localStation();
    c.r.fillRect(r, me ? kOnlineAccent.withAlpha(0.1f) : colors::kWhite.withAlpha(0.04f));
    const float cap = std::min(r.h * 0.34f, capPx(c, 30.0f));
    const float ty = r.y + (r.h - cap) * 0.5f;
    c.r.text(std::format("P{}", s + 1), {r.x + px(c, 18.0f), ty}, cap, stationColor(c, s));
    const float nameX = r.x + px(c, 18.0f) + cap * 2.2f;
    switch (seat.kind) {
    case net::SeatKind::Empty: c.r.text("open", {nameX, ty}, cap * 0.8f, colors::kOut); break;
    case net::SeatKind::Cpu: c.r.text(std::format("cpu  {}", arcade::cpuLevelName(seat.level)), {nameX, ty}, cap * 0.8f, colors::kDim); break;
    case net::SeatKind::Human: {
        std::string name = seat.name;
        if (me) name += "  (you)";
        c.r.text(name, {nameX, ty}, fitCap(name, r.w * 0.45f, cap), colors::kWhite);
        if (!me) pingBars(c, r.x + r.w * 0.6f, r.y + r.h * 0.5f + px(c, 12.0f), client.pingMs(s));
        if (seat.ready) checkMark(c, {r.x + r.w * 0.72f, r.y + r.h * 0.5f}, cap * 0.9f, kPingGood);
        if (seat.vote >= 0) {
            const auto mode = static_cast<gameplay::ModeId>(seat.vote);
            drawModeIcon(c, mode, {r.x + r.w * 0.8f, r.y + r.h * 0.5f}, cap * 0.55f, colors::kWhite.withAlpha(0.8f));
            const std::string_view mn = gameplay::modeName(mode);
            c.r.text(mn, {r.x + r.w - px(c, 14.0f), r.y + (r.h - cap * 0.5f) * 0.5f}, fitCap(mn, r.w * 0.14f, cap * 0.5f), colors::kDim, Align::Right);
        }
        break;
    }
    }
    // Its emote, over the seat.
    for (const auto& p : o.emotePops())
        if (p.station == s)
            emoteBubble(c, {r.x + r.w * 0.42f, r.y - px(c, 6.0f)}, arcade::emoteText(p.emote),
                        static_cast<float>(p.age / arcade::OnlinePlay::kEmoteSeconds), 0.8f);
}

void drawLobbyPage(const ScreenContext& c, const arcade::OnlinePlay& o) {
    if (!o.client()) return;
    const float W = c.layout.width, H = c.layout.height, gap = px(c, 24.0f);
    decorativeCircle(c, {W * 0.75f, H * 0.5f}, 1.1f, c.time); // behind the card: the seats stay clear
    scrim(c, 0.6f);
    const float leftW = W * 0.5f - gap * 1.5f;
    const float x = gap;
    float y = gap + px(c, 20.0f);
    textAt(c, o.hosting() ? "your room" : o.watching() ? "watching the room" : "the room", x + leftW * 0.5f, y, 22, kPanelText);
    y += px(c, 44.0f);
    // The code, big: it is what the others type.
    const std::string& code = o.roomCode();
    const float codeCap = std::min(px(c, 150.0f), leftW / (static_cast<float>(net::kCodeLength) * 1.05f));
    const float spacing = codeCap * 1.02f;
    for (std::size_t i = 0; i < code.size(); ++i) {
        const float cx = x + leftW * 0.5f + (static_cast<float>(i) - static_cast<float>(code.size() - 1) * 0.5f) * spacing;
        c.r.text(std::string_view(&code[i], 1), {cx, y}, codeCap * 0.78f, colors::kWhite, Align::Center, codeCap * 0.09f);
    }
    y += codeCap + px(c, 22.0f);
    const std::string sub = o.hosting()    ? "share the code - your friends pick \"join a room\" and type it"
                            : o.watching() ? "you watch: no seat, the host starts the match"
                                           : "waiting for the host to start";
    c.r.text(sub, {x + leftW * 0.5f, y}, fitCap(sub, leftW, capPx(c, 17.0f)), colors::kDim, Align::Center);
    y += px(c, 60.0f);
    const float seatH = std::min(px(c, 92.0f), (H - y - gap) / 4.4f);
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        drawSeat(c, o, s, {x, y, leftW, seatH - px(c, 8.0f)});
        y += seatH;
    }
    // The rows, on a card at the right.
    const MenuPage& page = o.menu();
    float rowH = menuRowHeight(c);
    const float head = px(c, 110.0f), foot = px(c, 64.0f);
    const float rows0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rows0 > H - 2.0f * gap && rows0 > 0.0f) rowH *= std::max(0.55f, (H - 2.0f * gap - head - foot) / rows0);
    const float cardH = head + foot + menuRowsHeight(c, page, rowH);
    const float grow = easeOut(static_cast<float>(std::clamp(o.pageTime() / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f + gap * 0.5f, std::max(gap, H * 0.5f - cardH * 0.5f), W * 0.5f - gap * 1.5f, cardH};
    drawCard(c, card, kOnlineAccent.withAlpha(grow));
    const net::Roster& r = o.client()->roster();
    std::string title = std::format("room  -  {} of {} seats", r.occupied(), gameplay::kMaxStations);
    if (r.watching() > 0) title += std::format("  -  {} watching", r.watching());
    c.r.text(title, {card.x + px(c, 30.0f), card.y + px(c, 30.0f)}, fitCap(title, card.w - px(c, 60.0f), capPx(c, 30.0f)), colors::kWhite);
    drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, o.pageTime(), rowHits(c));
    hint(c, card, c.touchUi ? "tap a row - a value's left half steps back" : "up / down: choose     left / right: change     enter: pick");
}

std::string laneLabel(const arcade::OnlinePlay& o, int s) {
    const net::Seat& seat = o.client()->roster().seats[static_cast<std::size_t>(s)];
    if (s == o.localStation()) return "you";
    if (seat.kind == net::SeatKind::Cpu) return std::format("cpu {}", arcade::cpuLevelName(seat.level));
    return seat.name.empty() ? std::string("player") : seat.name;
}

bool onlineLanes(const ScreenContext& c) { return c.online && c.online->client() && c.arcade.linked(); }

// An emote pops in the lane's header, right of "Pn" and the name: clear of the round's word below.
void laneEmotes(const ScreenContext& c, const arcade::OnlinePlay& o) {
    for (const auto& p : o.emotePops()) {
        if (p.station < 0 || p.station >= gameplay::kMaxStations) continue;
        const Rect& col = c.layout.columns[static_cast<std::size_t>(p.station)];
        emoteBubble(c, {col.x + col.w * 0.62f, col.y + px(c, 86.0f)}, arcade::emoteText(p.emote),
                    static_cast<float>(p.age / arcade::OnlinePlay::kEmoteSeconds), 0.85f);
    }
}

void drawPhoneEmotes(const ScreenContext& c, const arcade::OnlinePlay& o) {
    const float W = c.layout.width, H = c.layout.height;
    const float bw = W * input::kButtonCornerWidth, bh = H * input::kButtonCornerHeight;
    const Vec2 btn{W * (1.0f - 1.5f * input::kButtonCornerWidth), bh * 0.5f};
    const float r = std::min(bw, bh) * 0.28f;
    const Color col = o.emoteReady() ? colors::kDim : colors::kOut;
    // A speech bubble.
    c.r.ring(btn, r, std::max(2.0f, r * 0.14f), col);
    const Vec2 tail[] = {{btn.x - r * 0.5f, btn.y + r * 0.75f}, {btn.x - r * 0.8f, btn.y + r * 1.2f}, {btn.x - r * 0.05f, btn.y + r * 0.95f}};
    c.r.polyline(tail, std::max(2.0f, r * 0.14f), col);
    for (int i = -1; i <= 1; ++i) c.r.fillCircle({btn.x + static_cast<float>(i) * r * 0.42f, btn.y}, r * 0.1f, col);
    if (!o.phoneEmotesOpen()) return;
    for (int i = 0; i < input::kEmoteChoices; ++i) {
        const Rect cell{W * (1.0f - 2.0f * input::kButtonCornerWidth), bh * static_cast<float>(1 + i), bw, bh};
        const Rect inner{cell.x + px(c, 4.0f), cell.y + px(c, 4.0f), cell.w - px(c, 8.0f), cell.h - px(c, 8.0f)};
        c.r.fillRect(inner, Color{0.06f, 0.07f, 0.1f, 0.92f});
        frame(c, inner, std::max(1.0f, px(c, 2.0f)), kOnlineAccent);
        const std::string_view t = arcade::emoteText(arcade::kEmoteOrder[static_cast<std::size_t>(i)]);
        const float cap = fitCap(t, inner.w * 0.8f, inner.h * 0.4f);
        c.r.text(t, {inner.x + inner.w * 0.5f, inner.y + (inner.h - cap) * 0.5f}, cap, colors::kWhite, Align::Center);
    }
}

} // namespace

void drawOnlineLaneEmotes(const ScreenContext& c, int s) {
    if (!onlineLanes(c)) return;
    for (const auto& p : c.online->emotePops()) {
        if (p.station != s) continue;
        const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
        emoteBubble(c, {col.x + col.w * 0.62f, col.y + px(c, 86.0f)}, arcade::emoteText(p.emote),
                    static_cast<float>(p.age / arcade::OnlinePlay::kEmoteSeconds), 0.85f);
    }
}

std::optional<std::string> onlineLaneLabel(const ScreenContext& c, int s) {
    if (!onlineLanes(c)) return std::nullopt;
    return laneLabel(*c.online, s);
}

void drawOnlineLaneMarks(const ScreenContext& c, int s) {
    if (!onlineLanes(c) || s == c.online->localStation()) return;
    const net::Seat& seat = c.online->client()->roster().seats[static_cast<std::size_t>(s)];
    if (seat.kind != net::SeatKind::Human) return;
    const Rect& r = c.layout.columns[static_cast<std::size_t>(s)];
    const int bars = arcade::pingBars(c.online->pingMs(s));
    const Vec2 at{r.x + px(c, 40.0f) + render::measureText(std::format("P{}", s + 1), px(c, 30.0f)) + px(c, 16.0f), r.y + px(c, 87.0f)};
    c.r.fillCircle(at, px(c, 6.0f), bars == 0 ? colors::kOut : pingColor(bars));
}

void drawOnlineBanner(const ScreenContext& c) {
    if (!c.online || !c.online->banner()) return;
    const auto& b = *c.online->banner();
    const float life = static_cast<float>(b.age / arcade::OnlinePlay::kBannerSeconds);
    const float a = std::min(easeOut(std::clamp(life * 12.0f, 0.0f, 1.0f)), std::clamp((1.0f - life) * 6.0f, 0.0f, 1.0f));
    const float cap = capPx(c, 22.0f);
    const float w = std::min(render::measureText(b.text, cap) + px(c, 70.0f), c.layout.width - px(c, 40.0f));
    const float h = cap + px(c, 36.0f);
    const Rect r{c.layout.width * 0.5f - w * 0.5f, px(c, 18.0f) - (1.0f - a) * h, w, h};
    c.r.fillRect(r, Color{0.05f, 0.06f, 0.09f, 0.94f * a});
    frame(c, r, std::max(1.0f, px(c, 2.0f)), (b.bad ? kBad : kOnlineAccent).withAlpha(a));
    c.r.text(b.text, {r.x + w * 0.5f, r.y + (h - cap) * 0.5f}, fitCap(b.text, w - px(c, 40.0f), cap), (b.bad ? kBad : colors::kWhite).withAlpha(a), Align::Center);
}

void drawOnlineMenu(const ScreenContext& c) {
    if (!c.online) return;
    switch (c.online->page()) {
    case OnlinePage::Menu: drawMenuPage(c, *c.online); break;
    case OnlinePage::Name:
    case OnlinePage::Code: drawEntryPage(c, *c.online); break;
    case OnlinePage::Connecting: drawConnecting(c, *c.online); break;
    default: break;
    }
}

void drawOnlineLobby(const ScreenContext& c) {
    if (c.online && c.online->page() == OnlinePage::Lobby) drawLobbyPage(c, *c.online);
}

void drawOnlineMatch(const ScreenContext& c) {
    if (!onlineLanes(c)) return;
    const arcade::OnlinePlay& o = *c.online;
    if (!c.spectator) laneEmotes(c, o); // the spectator view pops them on its own lanes
    const int me = o.localStation();
    if (c.touchUi) {
        if (!o.watching()) drawPhoneEmotes(c, o);
    } else if (me >= 0 && o.emotesBetweenRounds()) {
        // Between rounds: the four emotes under this device's lane, left / right to choose.
        const Rect& col = c.layout.columns[static_cast<std::size_t>(me)];
        const float cap = capPx(c, 18.0f);
        const float cell = col.w / static_cast<float>(net::kEmoteCount);
        const float y = col.y + col.h - px(c, 150.0f);
        for (int i = 0; i < net::kEmoteCount; ++i) {
            const bool at = i == o.emoteChoice();
            const std::string_view t = arcade::emoteText(arcade::kEmoteOrder[static_cast<std::size_t>(i)]);
            const float cx = col.x + cell * (static_cast<float>(i) + 0.5f);
            if (at) frame(c, {cx - cell * 0.42f, y - px(c, 10.0f), cell * 0.84f, cap + px(c, 20.0f)}, std::max(1.0f, px(c, 2.0f)), kGold);
            c.r.text(t, {cx, y}, cap, at ? kGold : colors::kWhite.withAlpha(0.55f), Align::Center);
        }
        const char* say = o.emoteReady() ? "left / right, then O: say it" : "...";
        c.r.text(say, {col.x + col.w * 0.5f, y + cap + px(c, 26.0f)}, capPx(c, 13.0f), colors::kDim, Align::Center);
    }
}

void drawOnlineResults(const ScreenContext& c) {
    if (!c.online || c.online->page() != OnlinePage::Results) return;
    const arcade::OnlinePlay& o = *c.online;
    const float W = c.layout.width, H = c.layout.height, gap = px(c, 16.0f);
    const MenuPage& page = o.menu();
    const float rowH = menuRowHeight(c) * 0.9f;
    const float head = px(c, 70.0f);
    const float cardH = head + menuRowsHeight(c, page, rowH) + px(c, 18.0f);
    const float cardW = std::min(px(c, 640.0f), W - 2.0f * gap);
    const Rect card{W * 0.5f - cardW * 0.5f, H - cardH - gap, cardW, cardH};
    drawCard(c, card, kOnlineAccent);
    std::string line = std::format("room {}  -  {}", o.roomCode(), o.matchCounted() ? "this match counted" : "this match doesn't count");
    if (!o.hosting()) line += "  -  the host picks what's next";
    else if (o.pageTime() < arcade::OnlinePlay::kResultsMinSeconds) line += "  -  a moment...";
    c.r.text(line, {card.x + px(c, 30.0f), card.y + px(c, 26.0f)}, fitCap(line, cardW - px(c, 60.0f), capPx(c, 17.0f)),
             o.matchCounted() ? kPanelText : kBad);
    drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, o.pageTime(), rowHits(c));
    laneEmotes(c, o);
}

} // namespace spindle::menus::screens
