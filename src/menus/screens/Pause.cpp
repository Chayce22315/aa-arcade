// The pause menu: the frozen match frosted behind a card of rows, with what is being paused on top.

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "menus/screens/Common.hpp"

namespace spindle::menus {

namespace screens {
namespace {

// The frozen frame is drawn this many times smaller, then halved once per further overlay slot with
// smooth filtering (each halving averages 2 x 2 pixels) and stretched back: a soft blur that reads as
// frosted glass. Uncalibrated.
constexpr float kFrostFirstDivisor = 2.0f;
constexpr Color kFrostTint{0.02f, 0.03f, 0.07f, 0.45f};
constexpr double kRowSlideSeconds = 0.22; // each row slides in this long...
constexpr double kRowStagger = 0.035;     // ...this long after the one above it
constexpr double kCardInSeconds = 0.2;    // the card grows into place
constexpr float kCardWidth = 820.0f;      // reference pixels
constexpr Color kPauseAccent{0.45f, 0.75f, 1.0f, 1.0f};

// What is paused, in a line or two under the heading.
std::vector<std::string> summary(const ScreenContext& c) {
    const auto& a = c.arcade;
    const gameplay::Match* m = a.match();
    std::vector<std::string> out;
    if (!m) return out;
    if (a.practicing()) {
        const arcade::PracticeStats& st = a.practiceRoundStats();
        out.push_back(std::format("{}  -  {}", arcade::practiceRoundName(a.practice()), arcade::practiceStyleName(a.practice().style)));
        std::string line = std::format("tries {}   clears {}", st.attempts, st.clears);
        if (st.bestClear > 0.0) line += std::format("   best {:.2f} s", st.bestClear);
        out.push_back(line);
        return out;
    }
    if (a.testPlaying()) {
        out.emplace_back("trying out a level from the editor");
        return out;
    }
    out.push_back(std::format("{}  -  round {}", gameplay::modeName(m->mode().id), m->round()));
    std::string scores;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& p = m->participant(s);
        if (!p || a.lineup().seats[static_cast<std::size_t>(s)] != players::SeatKind::Human) continue;
        if (!scores.empty()) scores += "     ";
        scores += std::format("P{}  {}", s + 1, m->liveScore(s));
        if (m->mode().knockouts && !p->eliminated) scores += std::format("  ({} {})", p->tries, p->tries == 1 ? "try" : "tries");
    }
    if (!scores.empty()) out.push_back(scores);
    return out;
}

// The frosted frame, full screen. False where there are no render targets.
bool drawFrost(const ScreenContext& c) {
    using render::Renderer2D;
    const float W = c.layout.width, H = c.layout.height;
    SDL_Texture* blurred = nullptr;
    for (int pass = 0; pass < Renderer2D::kOverlaySlots; ++pass) {
        const float div = kFrostFirstDivisor * static_cast<float>(1 << pass);
        const int lw = std::max(1, static_cast<int>(W / div)), lh = std::max(1, static_cast<int>(H / div));
        if (!c.r.beginLayer(Renderer2D::kOverlaySlot + pass, lw, lh, true)) break;
        const float fw = static_cast<float>(lw), fh = static_cast<float>(lh);
        if (pass == 0) {
            c.r.fillRect({0.0f, 0.0f, fw, fh}, colors::kBlack); // opaque, so the halvings average colours only
            c.r.pushTransform(fw / W, {0.0f, 0.0f});
            drawArcade(c);
            c.r.popTransform();
        } else {
            c.r.sprite(blurred, {fw * 0.5f, fh * 0.5f}, fw, fh, 0.0f, colors::kWhite);
        }
        blurred = c.r.endLayer();
        if (!blurred) break;
    }
    if (!blurred) return false;
    c.r.sprite(blurred, {W * 0.5f, H * 0.5f}, W, H, 0.0f, colors::kWhite);
    c.r.fillRect({0.0f, 0.0f, W, H}, kFrostTint);
    return true;
}

} // namespace

void drawCard(const ScreenContext& c, const Rect& r, Color accent) {
    c.r.fillRect(r, Color{0.035f, 0.04f, 0.055f, 0.93f});
    frame(c, r, std::max(1.0f, px(c, 2.0f)), colors::kWhite.withAlpha(0.16f));
    c.r.fillRect({r.x, r.y, r.w, std::max(2.0f, px(c, 5.0f))}, accent);
}

float menuRowHeight(const ScreenContext& c) { return px(c, c.touchUi ? 66.0f : 50.0f); }

float menuRowsHeight(const ScreenContext& c, const MenuPage& page, float rowH) {
    float h = 0.0f;
    for (std::size_t i = 0; i < page.items().size(); ++i) h += rowH + (page.items()[i].separatorBefore && i > 0 ? px(c, 14.0f) : 0.0f);
    return h;
}

float drawMenuRows(const ScreenContext& c, const MenuPage& page, float x, float w, float y, float rowH, double slide, MenuHits& hits) {
    hits.clear();
    const float cap = capPx(c, c.touchUi ? 22.0f : 21.0f);
    const float pad = px(c, 30.0f);
    const float valueX = x + w * 0.5f;
    const auto& items = page.items();
    for (std::size_t i = 0; i < items.size(); ++i) {
        const MenuItem& item = items[i];
        if (item.separatorBefore && i > 0) {
            y += px(c, 14.0f);
            c.r.fillRect({x + pad, y - px(c, 8.0f), w - 2.0f * pad, std::max(1.0f, px(c, 1.0f))}, colors::kWhite.withAlpha(0.08f));
        }
        const auto t = static_cast<float>((slide - kRowStagger * static_cast<double>(i)) / kRowSlideSeconds);
        const float k = easeOut(std::clamp(t, 0.0f, 1.0f));
        const float dx = px(c, 56.0f) * (1.0f - k);
        const bool selected = static_cast<int>(i) == page.selected();
        Color col = !item.enabled ? colors::kOut : selected ? colors::kWhite : Color{0.7f, 0.72f, 0.76f, 1.0f};
        col = col.withAlpha(k);
        if (selected) {
            const float pulse = 0.14f + 0.05f * std::sin(static_cast<float>(c.time) * 5.0f);
            c.r.fillRect({x + px(c, 12.0f) + dx, y + px(c, 3.0f), w - px(c, 24.0f), rowH - px(c, 6.0f)}, kGold.withAlpha(pulse * k));
            c.r.fillRect({x + px(c, 12.0f) + dx, y + px(c, 3.0f), std::max(2.0f, px(c, 5.0f)), rowH - px(c, 6.0f)}, kGold.withAlpha(k));
        }
        const float ty = y + (rowH - cap) * 0.5f;
        c.r.text(item.label, {x + pad + dx, ty}, cap, col);
        if (item.value) {
            std::string v = item.value();
            if (selected && item.adjust && item.enabled) v = "<  " + v + "  >";
            const float room = x + w - pad - (valueX + px(c, 10.0f));
            c.r.text(v, {x + w - pad + dx, ty}, fitCap(v, room, cap), (selected ? kGold : colors::kWhite).withAlpha(item.enabled ? k : 0.4f * k), Align::Right);
        }
        hits.push_back({x, y, x + w, y + rowH, item.value ? valueX : x + w, static_cast<int>(i)});
        y += rowH;
    }
    return y;
}

} // namespace screens

void drawPaused(const ScreenContext& c, const arcade::PauseMenu& menu, MenuHits& hits) {
    using namespace screens;
    const float W = c.layout.width, H = c.layout.height;
    // The match frozen behind frosted glass (or simply darkened where there are no render targets).
    if (!drawFrost(c)) {
        drawArcade(c);
        scrim(c, 0.82f);
    }

    const MenuPage& page = menu.menu();
    const std::vector<std::string> lines = menu.page() == arcade::PausePage::Main ? summary(c) : std::vector<std::string>{};
    const std::vector<std::string>& howTo = arcade::PauseMenu::howToLines();
    const std::string question = menu.question();
    const float gap = px(c, 16.0f);
    const float cardW = std::min(px(c, kCardWidth), W - 2.0f * gap);
    // Heading, the summary or the page's text, the rows, the hint: shrink the rows if that would not fit.
    float textH = px(c, 92.0f) + static_cast<float>(lines.size()) * px(c, 34.0f);
    if (menu.page() == arcade::PausePage::HowTo) textH += static_cast<float>(howTo.size()) * px(c, 36.0f) + px(c, 10.0f);
    if (!question.empty()) textH += px(c, 48.0f);
    const float hintH = px(c, 56.0f);
    float rowH = menuRowHeight(c);
    const float fixed = textH + hintH + px(c, 24.0f);
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (fixed + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.6f, (H - 2.0f * gap - fixed) / rowsH0);
    const float cardH = fixed + menuRowsHeight(c, page, rowH);
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / kCardInSeconds, 0.0, 1.0)));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    drawCard(c, card, (c.arcade.practicing() ? kGold : kPauseAccent).withAlpha(grow));

    const float x = card.x + px(c, 30.0f);
    float y = card.y + px(c, 28.0f);
    c.r.text(menu.heading(), {x, y}, capPx(c, 40.0f), colors::kWhite.withAlpha(grow));
    y += px(c, 64.0f);
    for (const std::string& line : lines) {
        c.r.text(line, {x, y}, fitCap(line, cardW - px(c, 60.0f), capPx(c, 18.0f)), Color{0.75f, 0.78f, 0.84f, grow});
        y += px(c, 34.0f);
    }
    if (menu.page() == arcade::PausePage::HowTo) {
        for (const std::string& line : howTo) {
            c.r.fillCircle({x + px(c, 6.0f), y + capPx(c, 17.0f) * 0.5f}, px(c, 4.0f), kGold);
            c.r.text(line, {x + px(c, 24.0f), y}, fitCap(line, cardW - px(c, 84.0f), capPx(c, 17.0f)), colors::kWhite);
            y += px(c, 36.0f);
        }
        y += px(c, 10.0f);
    }
    if (!question.empty()) {
        c.r.text(question, {x, y}, fitCap(question, cardW - px(c, 60.0f), capPx(c, 18.0f)), Color{0.75f, 0.78f, 0.84f, 1.0f});
        y += px(c, 48.0f);
    }
    drawMenuRows(c, page, card.x, card.w, y, rowH, menu.pageTime(), hits);
    const std::string hint = c.touchUi ? "tap a row" : "up / down: choose     fire / enter: pick     start / P: resume";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 40.0f)}, fitCap(hint, card.w - px(c, 60.0f), capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
}

} // namespace spindle::menus
