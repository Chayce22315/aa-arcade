// Practice mode: the setup screen, the stats panel beside the circle, and the aim guide.

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "gameplay/AimGuide.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus {
namespace screens {
namespace {

constexpr Color kGuideClear{0.45f, 1.0f, 0.62f, 1.0f};
constexpr Color kPanelText{0.75f, 0.78f, 0.84f, 1.0f};
constexpr int kGuideDashes = 9;

// "1 try", "3 tries".
std::string tries(int n) { return std::format("{} {}", n, n == 1 ? "try" : "tries"); }

// "1.84 s", or a dash before the first clear.
std::string seconds(double s) { return s > 0.0 ? std::format("{:.2f} s", s) : std::string("-"); }

// The numbers of a practice session, one line each.
std::vector<std::pair<std::string, std::string>> statRows(const arcade::PracticeStats& st) {
    return {
        {"tries", std::to_string(st.attempts)},
        {"clears", st.clears + st.misses > 0 ? std::format("{}  ({}%)", st.clears, st.clearRate()) : std::to_string(st.clears)},
        {"streak", std::format("{}  (best {})", st.streak, st.bestStreak)},
        {"best clear", seconds(st.bestClear)},
        {"last clear", seconds(st.lastClear)},
        {"needles thrown", std::to_string(st.throws)},
        {"close calls", std::to_string(st.closeCalls)},
    };
}

float statTable(const ScreenContext& c, const std::vector<std::pair<std::string, std::string>>& rows, float x, float w, float y, float cap) {
    for (const auto& [label, value] : rows) {
        c.r.text(label, {x, y}, capPx(c, cap), kPanelText);
        c.r.text(value, {x + w, y}, capPx(c, cap), colors::kWhite, Align::Right);
        y += px(c, cap * 1.9f);
    }
    return y;
}

} // namespace

void drawPracticePanel(const ScreenContext& c) {
    const auto& a = c.arcade;
    const Rect& first = c.layout.columns[1];
    const Rect& last = c.layout.columns[3];
    const Rect area{first.x, first.y, last.x + last.w - first.x, first.h};
    c.r.fillRect(area, colors::kBlack); // over the empty stations
    const float w = std::min(px(c, 640.0f), area.w - px(c, 60.0f));
    const float x = area.x + (area.w - w) * 0.5f;
    float y = area.y + px(c, 150.0f);
    c.r.text("practice", {x, y}, capPx(c, 40.0f), kGold);
    y += px(c, 66.0f);
    const std::string what = std::format("{}  -  {}", arcade::practiceRoundName(a.practice()), arcade::practiceStyleName(a.practice().style));
    c.r.text(what, {x, y}, fitCap(what, w, capPx(c, 20.0f)), colors::kWhite);
    y += px(c, 34.0f);
    const std::string looks = std::format("aim guide {}   -   slow motion {}   -   speed {}%", a.practice().aimGuide ? "on" : "off",
                                          a.practice().slowMotion ? "on" : "off", a.practice().speedPercent);
    c.r.text(looks, {x, y}, fitCap(looks, w, capPx(c, 15.0f)), colors::kDim);
    y += px(c, 56.0f);
    c.r.text("this round", {x, y}, capPx(c, 15.0f), colors::kDim);
    y += px(c, 34.0f);
    y = statTable(c, statRows(a.practiceRoundStats()), x, w, y, 19.0f);
    y += px(c, 18.0f);
    const arcade::PracticeStats& session = a.practiceSessionStats();
    const std::string total = std::format("this session: {} {} in {}", session.clears, session.clears == 1 ? "clear" : "clears", tries(session.attempts));
    c.r.text(total, {x, y}, fitCap(total, w, capPx(c, 16.0f)), kPanelText);
    y += px(c, 60.0f);
    const char* hint = c.touchUi ? "the corner button opens the practice menu" : "P or start: practice menu (restart, rounds, slow motion)";
    c.r.text(hint, {x, y}, fitCap(hint, w, capPx(c, 14.0f)), colors::kDim);
}

void drawAimGuide(const ScreenContext& c, const gameplay::Match& m, Vec2 centre, double angle, float ballPx, float needlePx) {
    const gameplay::Playfield& f = m.field(0);
    if (m.phase() != gameplay::MatchPhase::Playing || f.status() != gameplay::FieldStatus::Playing || m.paused()) return;
    const gameplay::ThrowPreview p = gameplay::previewThrow(f, m.rotor(), m.tickCount());
    if (!p.valid) return;
    const Color tint = p.touches ? kMissRed : kGuideClear;
    const double a = p.relAngle + angle;
    const float L = px(c, static_cast<float>(f.config().needleLength > 0.0 ? f.config().needleLength : geom::kNeedleLength));
    const Vec2 dir{static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
    const Vec2 at{centre.x + dir.x * L, centre.y + dir.y * L};
    // A dashed needle where it would stand, and a ring where its ball would sit.
    for (int i = 0; i < kGuideDashes; ++i) {
        const float t0 = (static_cast<float>(i) + 0.15f) / kGuideDashes, t1 = (static_cast<float>(i) + 0.65f) / kGuideDashes;
        c.r.line({centre.x + dir.x * L * t0, centre.y + dir.y * L * t0}, {centre.x + dir.x * L * t1, centre.y + dir.y * L * t1}, needlePx,
                 tint.withAlpha(0.75f));
    }
    const float pulse = 0.8f + 0.2f * std::sin(static_cast<float>(c.time) * 8.0f);
    c.r.ring(at, ballPx, std::max(1.5f, px(c, 2.4f)), tint.withAlpha(pulse));
    if (p.touches) { // a cross through the ring: this one would touch
        const float d = ballPx * 0.6f;
        c.r.line({at.x - d, at.y - d}, {at.x + d, at.y + d}, std::max(1.5f, px(c, 2.4f)), tint);
        c.r.line({at.x - d, at.y + d}, {at.x + d, at.y - d}, std::max(1.5f, px(c, 2.4f)), tint);
    }
}

} // namespace screens

void drawPracticeSetup(const ScreenContext& c, const arcade::PracticeMenu& menu, MenuHits& hits) {
    using namespace screens;
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const MenuPage& page = menu.menu();
    float rowH = menuRowHeight(c);
    const float head = px(c, 150.0f), foot = px(c, 64.0f);
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.6f, (H - 2.0f * gap - head - foot) / rowsH0);
    const float cardH = head + foot + menuRowsHeight(c, page, rowH);
    const bool side = menu.last().has_value() && W >= px(c, 1500.0f); // room for the last session beside the setup
    const float cardW = std::min(px(c, 860.0f), W - 2.0f * gap);
    const float panelW = px(c, 520.0f);
    const float total = side ? cardW + px(c, 40.0f) + panelW : cardW;
    const float x0 = W * 0.5f - total * 0.5f;
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    const Rect card{x0, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    decorativeCircle(c, {card.x + card.w * 0.5f, H * 0.5f}, 1.3f, c.time); // turning behind the card
    scrim(c, 0.55f);
    drawCard(c, card, kGold.withAlpha(grow));
    c.r.text("practice", {card.x + px(c, 30.0f), card.y + px(c, 28.0f)}, capPx(c, 40.0f), colors::kWhite.withAlpha(grow));
    const char* note = "any round, as often as you like - no scores, replays or achievements";
    c.r.text(note, {card.x + px(c, 30.0f), card.y + px(c, 92.0f)}, fitCap(note, cardW - px(c, 60.0f), capPx(c, 16.0f)), kPanelText.withAlpha(grow));
    drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
    const std::string hint = c.touchUi ? "tap a row - tap a value's left half to step it back" : "up / down: choose     left / right: change     enter / start: play";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, card.w - px(c, 60.0f), capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
    if (side) {
        const auto rows = statRows(*menu.last());
        constexpr float kCap = 18.0f;
        const float panelH = px(c, 90.0f) + static_cast<float>(rows.size()) * px(c, kCap * 1.9f) + px(c, 20.0f);
        const Rect panel{card.x + cardW + px(c, 40.0f), card.y, panelW, std::min(cardH, panelH)};
        drawCard(c, panel, colors::kWhite.withAlpha(0.3f * grow));
        const float x = panel.x + px(c, 28.0f), w = panel.w - px(c, 56.0f);
        c.r.text("last session", {x, panel.y + px(c, 28.0f)}, capPx(c, 26.0f), colors::kWhite);
        statTable(c, rows, x, w, panel.y + px(c, 90.0f), kCap);
    }
}

} // namespace spindle::menus
