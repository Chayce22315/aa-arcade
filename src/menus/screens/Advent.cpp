// Christmas (docs/RULES.md "Christmas"): the attract loop's holidays card and the advent calendar.

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

#include "menus/screens/Common.hpp"

namespace spindle::menus {

using namespace screens;

namespace {

constexpr Color kCardText{0.75f, 0.78f, 0.84f, 1.0f};

// A five-point star: a fan of thick strokes from the middle to its points, then the outline.
void star(const ScreenContext& c, Vec2 o, float r, Color col) {
    Vec2 pts[11];
    for (int i = 0; i < 10; ++i) {
        const float a = -kTau / 4.0f + kTau * static_cast<float>(i) / 10.0f;
        const float k = i % 2 ? 0.45f : 1.0f;
        pts[i] = {o.x + std::cos(a) * r * k, o.y + std::sin(a) * r * k};
    }
    pts[10] = pts[0];
    for (int i = 0; i < 10; i += 2) c.r.line(o, pts[i], r * 0.42f, col);
    c.r.fillCircle(o, r * 0.45f, col);
    c.r.polyline(pts, std::max(1.0f, r * 0.12f), col);
}

std::string thousands(std::int64_t v) {
    std::string digits = std::to_string(v);
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), ",");
    return digits;
}

// Where to find the calendar from here (free play only, like practice).
std::string adventHint(const ScreenContext& c) {
    if (!c.arcade.settings().arcade.freePlay) return "the advent calendar opens on free play";
    return c.touchUi ? "advent calendar: in the gear menu" : "C: the advent calendar";
}

} // namespace

namespace screens {

void drawHolidays(const ScreenContext& c) {
    const float cx = midX(c);
    const double t = c.arcade.pageTime();
    const bool calm = reduceFlashes(c);
    // A circle in a wreath, presents beneath it.
    const Vec2 o{cx, areaY(c, 565)};
    decorativeCircle(c, o, 0.75f, c.time);
    drawWreath(c, o, px(c, 46) * 0.75f + px(c, 8), 1.0f);
    drawWreath(c, o, px(c, 178), 0.9f);
    for (int i = -1; i <= 1; ++i)
        drawPowerupIcon(c.r, gameplay::PowerupKind::Present, {cx + px(c, 110) * static_cast<float>(i), areaY(c, 818) - (i == 0 ? px(c, 8) : 0.0f)},
                        px(c, i == 0 ? 38.0f : 30.0f), colors::kWhite);
    // The greeting drops in word by word.
    const std::string words[2] = {"happy", "holidays"};
    const float cap = capPx(c, 96);
    const float gap = cap * 0.5f;
    const float w0 = render::Renderer2D::textWidth(words[0], cap), w1 = render::Renderer2D::textWidth(words[1], cap);
    float x = cx - (w0 + gap + w1) * 0.5f;
    for (int i = 0; i < 2; ++i) {
        const double at = 0.15 + 0.35 * i;
        const float k = calm ? (t >= at ? 1.0f : 0.0f) : easeOut(static_cast<float>(std::clamp((t - at) / 0.4, 0.0, 1.0)));
        const float y = areaY(c, 130) - px(c, 60) * (1.0f - k);
        c.r.text(words[i], {x, y}, cap, (i == 0 ? kSantaRed : kHollyGreen).withAlpha(k), Align::Left);
        x += (i == 0 ? w0 : w1) + gap;
    }
    // A few glints around the greeting (none with reduce flashes).
    if (!calm)
        for (int i = 0; i < 6; ++i) {
            const float a = static_cast<float>(std::fmod(c.time * 0.8 + i / 6.0, 1.0));
            const float sx = cx + (effectNoise(0xC4, i) - 0.5f) * px(c, 1100);
            const float sy = areaY(c, 110) + effectNoise(0xC5, i) * px(c, 150);
            sparkle(c, {sx, sy}, px(c, 9) * std::sin(a * 3.14159f), kGold.withAlpha(0.8f));
        }
    textAt(c, "presents in the rings - each opens into a surprise", cx, areaY(c, 300), 22, kCardText);
    const int open = c.arcade.adventDoorsOpen();
    const std::string doors = open >= arcade::christmas::kDoors ? std::string("every advent door is open")
                                                                : std::format("advent calendar: door {} is open today", open);
    if (t > 1.0) {
        textAt(c, doors, cx, areaY(c, 880), 22, kGold);
        textAt(c, adventHint(c), cx, areaY(c, 922), 16, colors::kDim);
    }
    if (blink(c.time)) textAt(c, startPrompt(c), cx, areaY(c, 968), 32, colors::kWhite);
}

// An advent door is a solo game: the empty stations show which door, which try and the best so far.
void drawAdventPanel(const ScreenContext& c) {
    const auto& a = c.arcade;
    const Rect& first = c.layout.columns[1];
    const Rect& last = c.layout.columns[3];
    const Rect area{first.x, first.y, last.x + last.w - first.x, first.h};
    c.r.fillRect(area, colors::kBlack); // over the empty stations
    const float w = std::min(px(c, 640.0f), area.w - px(c, 60.0f));
    const float x = area.x + (area.w - w) * 0.5f;
    float y = area.y + px(c, 150.0f);
    c.r.text("advent calendar", {x, y}, fitCap("advent calendar", w, capPx(c, 40.0f)), kGold);
    y += px(c, 70.0f);
    const int door = a.adventDoor();
    const std::string title = std::format("door {}", door);
    c.r.text(title, {x, y}, capPx(c, 32.0f), colors::kWhite);
    y += px(c, 60.0f);
    const int tryNo = std::clamp(arcade::christmas::kAdventTries - a.adventTriesLeft() + 1, 1, arcade::christmas::kAdventTries);
    const std::string tries = std::format("try {} of {}", tryNo, arcade::christmas::kAdventTries);
    c.r.text(tries, {x, y}, capPx(c, 22.0f), kHollyGreen);
    y += px(c, 46.0f);
    if (a.adventBest() > 0) {
        const std::string best = std::format("best this visit: {}", thousands(a.adventBest()));
        c.r.text(best, {x, y}, fitCap(best, w, capPx(c, 18.0f)), kCardText);
        y += px(c, 36.0f);
    }
    const auto kept = a.progress().door(door);
    if (kept.best > 0 || kept.cleared) {
        const std::string before = std::format("this door before: {}{}", thousands(kept.best), kept.cleared ? " - cleared" : "");
        const float cap = capPx(c, 18.0f);
        c.r.text(before, {x, y}, fitCap(before, w - cap * 2.0f, cap), kept.cleared ? kGold : kCardText);
        if (kept.cleared) star(c, {x + render::Renderer2D::textWidth(before, fitCap(before, w - cap * 2.0f, cap)) + cap, y + cap * 0.5f}, cap * 0.7f, kGold);
        y += px(c, 36.0f);
    }
    y += px(c, 30.0f);
    const char* how = "clear the circle for the door's star - a crash uses a try";
    const char* gifts = "presents in the rings open into a surprise";
    const float hintCap = std::min(fitCap(how, w, capPx(c, 16.0f)), fitCap(gifts, w, capPx(c, 16.0f)));
    c.r.text(how, {x, y}, hintCap, colors::kDim);
    y += px(c, 34.0f);
    c.r.text(gifts, {x, y}, hintCap, colors::kDim);
}

} // namespace screens

void drawAdventCalendar(const ScreenContext& c, const arcade::AdventMenu& menu, MenuHits& hits) {
    hits.clear();
    const float W = c.layout.width, H = c.layout.height;
    const bool calm = reduceFlashes(c);
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.3, 0.0, 1.0)));
    scrim(c, 0.5f);
    const float margin = px(c, 24);
    const float head = px(c, 150), foot = px(c, 120);
    const float cell = std::min((W - 2.0f * margin) / static_cast<float>(arcade::kAdventColumns),
                                (H - head - foot) / static_cast<float>(arcade::christmas::kDoors / arcade::kAdventColumns));
    const float gridW = cell * static_cast<float>(arcade::kAdventColumns);
    const float x0 = W * 0.5f - gridW * 0.5f, y0 = head;

    // The title, how many doors are done, and the back button (touch).
    const float titleCap = fitCap("advent calendar", W * 0.6f, capPx(c, 48));
    c.r.text("advent calendar", {W * 0.5f, px(c, 30)}, titleCap, colors::kWhite.withAlpha(grow), Align::Center);
    const int cleared = c.arcade.progress().doorsCleared();
    const std::string done = std::format("{} / {} doors cleared", cleared, arcade::christmas::kDoors);
    const float doneCap = capPx(c, 18);
    const float doneW = render::Renderer2D::textWidth(done, doneCap);
    star(c, {W * 0.5f - doneW * 0.5f - doneCap, px(c, 30) + titleCap + px(c, 30) + doneCap * 0.5f}, doneCap * 0.7f, kGold.withAlpha(grow));
    c.r.text(done, {W * 0.5f + doneCap * 0.5f, px(c, 30) + titleCap + px(c, 30)}, doneCap, kGold.withAlpha(grow), Align::Center);
    if (c.touchUi) {
        const Rect back{margin, margin, px(c, 150), px(c, 70)};
        frame(c, back, px(c, 2), colors::kDim);
        c.r.text("back", {back.x + back.w * 0.5f, back.y + back.h * 0.5f - capPx(c, 20) * 0.5f}, capPx(c, 20), colors::kWhite, Align::Center);
        hits.push_back({back.x, back.y, back.x + back.w, back.y + back.h, back.x + back.w, -1});
    }

    // The doors, mixed up like a real calendar's; the open ones bright, a gold star on each cleared one.
    for (int slot = 0; slot < arcade::christmas::kDoors; ++slot) {
        const int door = arcade::kAdventLayout[static_cast<std::size_t>(slot)];
        const int col = slot % arcade::kAdventColumns, row = slot / arcade::kAdventColumns;
        const float pad = cell * 0.07f;
        const float pop = calm ? 1.0f : easeOut(static_cast<float>(std::clamp((menu.time() - 0.02 * slot) / 0.25, 0.0, 1.0)));
        const bool picked = slot == menu.selectedSlot();
        const float inset = pad + (1.0f - pop) * cell * 0.2f - (picked ? cell * 0.03f : 0.0f);
        const Rect r{x0 + cell * static_cast<float>(col) + inset, y0 + cell * static_cast<float>(row) + inset, cell - 2.0f * inset, cell - 2.0f * inset};
        const bool open = menu.doorOpen(door);
        const auto result = c.arcade.progress().door(door);
        const bool big = door == arcade::christmas::kDoors;
        const Color face = result.cleared ? kGold : open ? colors::kWhite : colors::kFaint;
        c.r.fillRect(r, (result.cleared ? kGold : big ? kSantaRed : kHollyGreen).withAlpha((open ? 0.22f : 0.08f) * pop));
        frame(c, r, px(c, picked ? 4.0f : 2.0f), (picked ? kGold : face).withAlpha(pop));
        if (big) frame(c, {r.x + px(c, 7), r.y + px(c, 7), r.w - px(c, 14), r.h - px(c, 14)}, px(c, 1.5f), face.withAlpha(0.6f * pop));
        const std::string n = std::to_string(door);
        const float cap = std::min(r.h * 0.38f, capPx(c, 44));
        c.r.text(n, {r.x + r.w * 0.5f, r.y + r.h * 0.5f - cap * 0.62f}, cap, (open ? face : colors::kDim).withAlpha(pop), Align::Center);
        if (open && result.best > 0) {
            const std::string best = thousands(result.best);
            c.r.text(best, {r.x + r.w * 0.5f, r.y + r.h * 0.5f + cap * 0.55f}, fitCap(best, r.w * 0.8f, std::min(cap * 0.42f, capPx(c, 16))),
                     kCardText.withAlpha(pop), Align::Center);
        }
        if (result.cleared) star(c, {r.x + r.w - cell * 0.15f, r.y + cell * 0.15f}, cell * 0.1f, kGold.withAlpha(pop));
        if (!open) // a ribbon across a door still shut
            c.r.line({r.x + r.w * 0.2f, r.y + r.h * 0.8f}, {r.x + r.w * 0.8f, r.y + r.h * 0.2f}, px(c, 2), colors::kFaint.withAlpha(pop));
        if (picked && !calm) c.r.ring({r.x + r.w * 0.5f, r.y + r.h * 0.5f}, cell * (0.5f + 0.04f * std::sin(static_cast<float>(c.time) * 4.0f)), px(c, 1.5f),
                                      kGold.withAlpha(0.3f));
        hits.push_back({r.x, r.y, r.x + r.w, r.y + r.h, r.x + r.w, slot});
    }

    // The picked door, and how to play.
    const int door = menu.selected();
    const auto result = c.arcade.progress().door(door);
    std::string line;
    if (!menu.doorOpen(door))
        line = door <= arcade::christmas::kDoors ? std::format("door {} opens on {} december", door, door) : "";
    else if (result.cleared)
        line = std::format("door {} - cleared - best {}", door, thousands(result.best));
    else if (result.best > 0)
        line = std::format("door {} - best {} - {} tries to clear it", door, thousands(result.best), arcade::christmas::kAdventTries);
    else
        line = std::format("door {} - {} tries to clear it", door, arcade::christmas::kAdventTries);
    const float lineY = y0 + cell * static_cast<float>(arcade::christmas::kDoors / arcade::kAdventColumns) + px(c, 16);
    c.r.text(line, {W * 0.5f, lineY}, fitCap(line, W - 2.0f * margin, capPx(c, 22)), colors::kWhite.withAlpha(grow), Align::Center);
    const std::string hint = c.touchUi ? "tap a door, tap it again to play" : "arrows: choose     enter / fire: play     esc: back";
    c.r.text(hint, {W * 0.5f, lineY + px(c, 50)}, fitCap(hint, W - 2.0f * margin, capPx(c, 14)), colors::kDim.withAlpha(grow), Align::Center);
    drawAchievementToasts(c);
}

} // namespace spindle::menus
