// The world championship: its setup on a card, two columns of who plays, the card before each heat
// ("pass the cabinet"), the bracket, and the champion under a spotlight with the championship's stats.

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>
#include <string>
#include <vector>

#include "menus/screens/Common.hpp"

namespace spindle::menus {

namespace {

using namespace screens;
using arcade::Championship;
using arcade::ChampionshipPage;
using arcade::Entrant;

constexpr double kSlide = 0.22, kStagger = 0.03; // rows slide in like the menus'

// One row in the menus' style, at any place (the two-column pages draw their own).
void row(const ScreenContext& c, const menus::MenuItem& item, bool selected, int index, Rect r, double time, MenuHits& hits) {
    using namespace screens;
    const auto t = static_cast<float>((time - kStagger * static_cast<double>(index)) / kSlide);
    const float k = easeOut(std::clamp(t, 0.0f, 1.0f));
    const float dx = px(c, 40.0f) * (1.0f - k);
    const float cap = std::min(capPx(c, c.touchUi ? 22.0f : 21.0f), r.h * 0.5f);
    const float pad = px(c, 16.0f);
    if (selected) {
        const float pulse = 0.14f + 0.05f * std::sin(static_cast<float>(c.time) * 5.0f);
        c.r.fillRect({r.x + dx, r.y + px(c, 2.0f), r.w, r.h - px(c, 4.0f)}, kGold.withAlpha(pulse * k));
        c.r.fillRect({r.x + dx, r.y + px(c, 2.0f), std::max(2.0f, px(c, 5.0f)), r.h - px(c, 4.0f)}, kGold.withAlpha(k));
    }
    const Color col = (!item.enabled ? colors::kOut : selected ? colors::kWhite : Color{0.7f, 0.72f, 0.76f, 1.0f}).withAlpha(k);
    const float ty = r.y + (r.h - cap) * 0.5f;
    c.r.text(item.label, {r.x + pad + dx, ty}, fitCap(item.label, r.w * 0.5f - pad, cap), col);
    if (item.value) {
        std::string v = item.value();
        if (selected && item.adjust && item.enabled) v = "<  " + v + "  >";
        c.r.text(v, {r.x + r.w - pad + dx, ty}, fitCap(v, r.w * 0.5f - pad, cap), (selected ? kGold : colors::kWhite).withAlpha(item.enabled ? k : 0.4f * k),
                 Align::Right);
    }
    hits.push_back({r.x, r.y, r.x + r.w, r.y + r.h, item.value ? r.x + r.w * 0.5f : r.x + r.w, index});
}

std::string entrantLine(const Entrant& e) { return e.human ? e.name : std::format("{}  (cpu {})", e.name, config::difficultyName(e.skill)); }

// The setup pages: a card of rows, the entrants in two columns.
void drawSetupCard(const ScreenContext& c, const arcade::ChampionshipMenu& menu, MenuHits& hits) {
    using namespace screens;
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f), pad = px(c, 30.0f);
    const MenuPage& page = menu.menu();
    const bool twoColumns = menu.page() == ChampionshipPage::Entrants;
    const std::size_t n = menu.entrants().size();
    const std::size_t perColumn = twoColumns ? (n + 1) / 2 : 0;
    float rowH = menuRowHeight(c);
    const float head = px(c, 150.0f), foot = px(c, 120.0f);
    const float rowsH0 = twoColumns ? rowH * static_cast<float>(perColumn + 1) + px(c, 14.0f) : menuRowsHeight(c, page, rowH);
    if (head + foot + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.55f, (H - 2.0f * gap - head - foot) / rowsH0);
    const float rowsH = twoColumns ? rowH * static_cast<float>(perColumn + 1) + px(c, 14.0f) : menuRowsHeight(c, page, rowH);
    const float cardW = std::min(px(c, twoColumns ? 1100.0f : 900.0f), W - 2.0f * gap);
    const float cardH = head + foot + rowsH;
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.55f);
    drawCard(c, card, kGold.withAlpha(grow));
    std::string title = "world championship", note = "2 to 16 players in heats of up to four - each heat's winner goes through";
    if (menu.page() == ChampionshipPage::Entrants) {
        title = "who plays";
        note = "left / right: player or a CPU's skill - enter on a player: their initials";
    } else if (menu.page() == ChampionshipPage::Name) {
        title = "initials";
        note = std::format("entrant {}: three letters, as on the high score table", menu.naming() + 1);
    } else if (!menu.canPlay()) {
        note = "set it up now - the heats are drawn and played in free play";
    }
    const float titleW = cardW - 2.0f * pad - px(c, 90.0f);
    c.r.text(title, {card.x + pad, card.y + px(c, 28.0f)}, fitCap(title, titleW, capPx(c, 40.0f)), colors::kWhite.withAlpha(grow));
    c.r.text(note, {card.x + pad, card.y + px(c, 92.0f)}, fitCap(note, titleW, capPx(c, 16.0f)), colors::kDim.withAlpha(grow));
    if (menu.page() != ChampionshipPage::Name)
        drawModeIcon(c, menu.heatMode(), {card.x + card.w - px(c, 70.0f), card.y + px(c, 70.0f)}, px(c, 34.0f), kGold.withAlpha(grow));
    float rowsEnd = 0.0f;
    if (twoColumns) {
        hits.clear();
        const float colW = (card.w - 3.0f * px(c, 14.0f)) * 0.5f;
        const auto& items = page.items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            Rect r;
            if (i < n) {
                const std::size_t column = i / perColumn, line = i % perColumn;
                r = {card.x + px(c, 14.0f) + static_cast<float>(column) * (colW + px(c, 14.0f)), card.y + head + rowH * static_cast<float>(line), colW, rowH};
            } else { // done, under both columns
                r = {card.x + px(c, 14.0f), card.y + head + rowH * static_cast<float>(perColumn) + px(c, 14.0f), card.w - 2.0f * px(c, 14.0f), rowH};
            }
            row(c, items[i], static_cast<int>(i) == page.selected(), static_cast<int>(i), r, menu.time(), hits);
        }
        rowsEnd = card.y + head + rowsH;
    } else {
        rowsEnd = drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
    }
    if (menu.page() == ChampionshipPage::Name) { // the letters so far, large, beside the rows
        const std::string letters = menu.initials();
        for (std::size_t k = 0; k < letters.size(); ++k) {
            const bool at = static_cast<int>(k) == page.selected();
            const float x = card.x + card.w * 0.5f + px(c, 70.0f) * (static_cast<float>(k) - 1.0f);
            const std::string ch = letters[k] == ' ' ? std::string("-") : std::string(1, letters[k]);
            c.r.text(ch, {x, card.y + px(c, 26.0f)}, capPx(c, 44.0f), (at ? kGold : colors::kWhite).withAlpha(grow), Align::Center);
        }
    }
    std::string line = menu.message();
    if (line.empty() && menu.page() == ChampionshipPage::Setup) {
        const int heats = static_cast<int>(arcade::heatSizes(static_cast<int>(n)).size());
        const int rounds = arcade::championshipRounds(static_cast<int>(n));
        line = rounds <= 1 ? std::string("one heat: it is the final")
                           : std::format("{} heats in round 1, then the final ({} rounds in all)", heats, rounds);
    }
    if (!line.empty())
        c.r.text(line, {card.x + card.w * 0.5f, rowsEnd + px(c, 22.0f)}, fitCap(line, card.w - 2.0f * pad, capPx(c, 16.0f)),
                 (menu.message().empty() ? colors::kWhite.withAlpha(0.85f) : kGold).withAlpha(grow), Align::Center);
    const std::string hint = c.touchUi ? "tap a row - tap a value's left half to step it back"
                                       : "up / down: choose     left / right: change     enter / fire: pick     esc: back";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, card.w - 2.0f * pad, capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
}

// Before each heat: who sits at which station, then the rows.
void drawNext(const ScreenContext& c, const arcade::ChampionshipMenu& menu, MenuHits& hits) {
    using namespace screens;
    const Championship& ch = menu.championship();
    const arcade::Heat* heat = ch.currentHeat();
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f), pad = px(c, 30.0f);
    const MenuPage& page = menu.menu();
    const float rowH = menuRowHeight(c);
    const float lineH = px(c, 54.0f);
    const std::size_t seats = heat ? heat->entrants.size() : 0;
    const float head = px(c, 200.0f) + lineH * static_cast<float>(seats) + px(c, 30.0f), foot = px(c, 40.0f);
    const float cardW = std::min(px(c, 900.0f), W - 2.0f * gap);
    const float cardH = std::min(H - 2.0f * gap, head + foot + menuRowsHeight(c, page, rowH));
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.6f);
    drawCard(c, card, kGold.withAlpha(grow));
    const std::string label = ch.heatLabel();
    c.r.text(label, {card.x + pad, card.y + px(c, 28.0f)}, fitCap(label, cardW - 2.0f * pad - px(c, 90.0f), capPx(c, 40.0f)), kGold.withAlpha(grow));
    drawModeIcon(c, ch.heatMode(), {card.x + card.w - px(c, 70.0f), card.y + px(c, 70.0f)}, px(c, 34.0f), kGold.withAlpha(grow));
    std::string rules = std::string(gameplay::modeName(ch.heatMode()));
    if (ch.preset()) rules += std::format("  -  {}", ch.preset()->name);
    c.r.text(rules, {card.x + pad, card.y + px(c, 92.0f)}, fitCap(rules, cardW - 2.0f * pad - px(c, 90.0f), capPx(c, 16.0f)), colors::kDim.withAlpha(grow));
    const std::string line = menu.message().empty() ? std::string("pass the cabinet: each of you to your station") : menu.message();
    c.r.text(line, {card.x + pad, card.y + px(c, 132.0f)}, fitCap(line, cardW - 2.0f * pad, capPx(c, 17.0f)),
             (menu.message().empty() ? colors::kWhite : kGold).withAlpha(grow));
    if (heat) {
        for (std::size_t i = 0; i < seats; ++i) {
            const Entrant& e = ch.entrants()[static_cast<std::size_t>(heat->entrants[i])];
            const float y = card.y + px(c, 190.0f) + lineH * static_cast<float>(i);
            const Color sc = stationColor(c, static_cast<int>(i));
            drawLabelBall(c, {card.x + pad + px(c, 20.0f), y + lineH * 0.5f}, 18.0f, std::to_string(i + 1), sc.withAlpha(grow));
            c.r.text(std::format("station {}", i + 1), {card.x + pad + px(c, 56.0f), y + lineH * 0.5f - capPx(c, 12.0f) * 0.5f}, capPx(c, 12.0f),
                     colors::kDim.withAlpha(grow));
            c.r.text(e.name, {card.x + pad + px(c, 250.0f), y + lineH * 0.5f - capPx(c, 26.0f) * 0.5f}, capPx(c, 26.0f), colors::kWhite.withAlpha(grow));
            const std::string kind = e.human ? std::string("player - fire to play") : std::format("cpu {}", config::difficultyName(e.skill));
            c.r.text(kind, {card.x + card.w - pad, y + lineH * 0.5f - capPx(c, 14.0f) * 0.5f}, capPx(c, 14.0f),
                     (e.human ? sc : colors::kDim).withAlpha(grow), Align::Right);
        }
    }
    drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
}

// The bracket: a column per round, a box per heat; winners in gold, the heat up next outlined.
void drawBracket(const ScreenContext& c, const arcade::ChampionshipMenu& menu, MenuHits& hits) {
    using namespace screens;
    const Championship& ch = menu.championship();
    const float W = c.layout.width, H = c.layout.height;
    scrim(c, 0.85f);
    const float top = px(c, 40.0f);
    c.r.text("bracket", {W * 0.5f, top}, capPx(c, 34.0f), colors::kWhite, Align::Center);
    std::string sub = std::format("{} entrants  -  {}", ch.entrants().size(), gameplay::modeName(ch.heatMode()));
    if (ch.preset()) sub += std::format("  -  {}", ch.preset()->name);
    c.r.text(sub, {W * 0.5f, top + px(c, 52.0f)}, fitCap(sub, W - px(c, 60.0f), capPx(c, 15.0f)), colors::kDim, Align::Center);
    const int columns = std::max(1, ch.totalRounds());
    const float areaTop = top + px(c, 100.0f);
    const float rowsH = menuRowsHeight(c, menu.menu(), menuRowHeight(c));
    const float areaBottom = H - rowsH - px(c, 30.0f);
    const float margin = px(c, 30.0f);
    const float colGap = px(c, 40.0f);
    const float colW = (W - 2.0f * margin - colGap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    const float nameCap = capPx(c, 15.0f);
    const float nameH = std::max(px(c, 30.0f), nameCap * 1.7f);
    const float boxW = std::min(colW, px(c, 380.0f));
    std::vector<std::vector<Vec2>> exits(static_cast<std::size_t>(columns)); // each box's right-middle, for the lines
    for (int r = 0; r < columns; ++r) {
        const float colX = margin + static_cast<float>(r) * (colW + colGap);
        const float x = colX + (colW - boxW) * 0.5f;
        const std::string head = ch.roundLabel(r);
        c.r.text(head, {colX + colW * 0.5f, areaTop}, capPx(c, 16.0f), kGold, Align::Center);
        const float boxesTop = areaTop + px(c, 36.0f);
        if (static_cast<std::size_t>(r) >= ch.rounds().size()) { // not drawn yet
            const float boxH = nameH * 2.0f + px(c, 16.0f);
            const Rect box{x, boxesTop + (areaBottom - boxesTop - boxH) * 0.5f, boxW, boxH};
            frame(c, box, std::max(1.0f, px(c, 1.5f)), colors::kOut);
            c.r.text(std::format("the winners of {}", ch.roundLabel(r - 1)), {box.x + box.w * 0.5f, box.y + box.h * 0.5f - capPx(c, 14.0f) * 0.5f},
                     fitCap("the winners of round 9", box.w - px(c, 20.0f), capPx(c, 14.0f)), colors::kDim, Align::Center);
            exits[static_cast<std::size_t>(r)].push_back({box.x + box.w, box.y + box.h * 0.5f});
            for (const Vec2& from : exits[static_cast<std::size_t>(r - 1)]) // every winner of the round before goes here
                c.r.line(from, {box.x, box.y + box.h * 0.5f}, std::max(1.0f, px(c, 1.0f)), colors::kOut);
            continue;
        }
        const auto& heats = ch.rounds()[static_cast<std::size_t>(r)].heats;
        const float slot = (areaBottom - boxesTop) / static_cast<float>(heats.size());
        for (std::size_t h = 0; h < heats.size(); ++h) {
            const arcade::Heat& heat = heats[h];
            const float boxH = nameH * static_cast<float>(heat.entrants.size()) + px(c, 16.0f);
            const Rect box{x, boxesTop + slot * static_cast<float>(h) + (slot - boxH) * 0.5f, boxW, boxH};
            const bool next = ch.active() && r == ch.roundIndex() && static_cast<int>(h) == ch.heatIndex();
            c.r.fillRect(box, Color{1.0f, 1.0f, 1.0f, 0.04f});
            frame(c, box, std::max(1.0f, px(c, next ? 2.5f : 1.5f)), next ? kGold.withAlpha(0.6f + 0.4f * std::sin(static_cast<float>(c.time) * 4.0f)) : colors::kOut);
            for (std::size_t i = 0; i < heat.entrants.size(); ++i) {
                const int who = heat.entrants[i];
                const Entrant& e = ch.entrants()[static_cast<std::size_t>(who)];
                const bool won = heat.winner == who;
                const Color col = !heat.played() ? colors::kWhite : won ? kGold : colors::kOut;
                const std::string text = e.human ? e.name : e.name + "  cpu";
                c.r.text(text, {box.x + px(c, 12.0f), box.y + px(c, 8.0f) + nameH * static_cast<float>(i) + (nameH - nameCap) * 0.5f},
                         fitCap(text, box.w - px(c, 24.0f), nameCap), col);
            }
            exits[static_cast<std::size_t>(r)].push_back({box.x + box.w, box.y + box.h * 0.5f});
            if (r > 0) { // a line from the heat each entrant came from
                for (std::size_t from = 0; from < ch.rounds()[static_cast<std::size_t>(r - 1)].heats.size(); ++from) {
                    const int w = ch.rounds()[static_cast<std::size_t>(r - 1)].heats[from].winner;
                    if (w < 0 || std::find(heat.entrants.begin(), heat.entrants.end(), w) == heat.entrants.end()) continue;
                    const auto& prev = exits[static_cast<std::size_t>(r - 1)];
                    if (from >= prev.size()) continue;
                    c.r.line(prev[from], {x, box.y + box.h * 0.5f}, std::max(1.0f, px(c, 1.5f)), kGold.withAlpha(0.5f));
                }
            }
        }
    }
    if (const auto champ = ch.champion())
        c.r.text(std::format("champion: {}", ch.entrants()[static_cast<std::size_t>(*champ)].name), {W * 0.5f, areaBottom + px(c, 2.0f)},
                 capPx(c, 18.0f), kGold, Align::Center);
    const float rowsW = std::min(px(c, 500.0f), W - px(c, 32.0f));
    drawMenuRows(c, menu.menu(), W * 0.5f - rowsW * 0.5f, rowsW, H - rowsH - px(c, 16.0f), menuRowHeight(c), menu.time(), hits);
}

// A simple cup: bowl, handles, stem and base.
void drawTrophy(const ScreenContext& c, Vec2 at, float size, Color col) {
    const float t = std::max(2.0f, size * 0.06f);
    const float w = size * 0.7f, h = size * 0.55f;
    const Vec2 bowl[] = {{at.x - w * 0.5f, at.y - h}, {at.x - w * 0.42f, at.y - h * 0.35f}, {at.x - w * 0.18f, at.y - h * 0.05f},
                         {at.x + w * 0.18f, at.y - h * 0.05f}, {at.x + w * 0.42f, at.y - h * 0.35f}, {at.x + w * 0.5f, at.y - h}};
    c.r.polyline(bowl, t, col);
    c.r.line({at.x - w * 0.5f, at.y - h}, {at.x + w * 0.5f, at.y - h}, t, col);
    screens::arc(c.r, {at.x - w * 0.5f, at.y - h * 0.68f}, h * 0.24f, 1.57f, 4.71f, t, col);
    screens::arc(c.r, {at.x + w * 0.5f, at.y - h * 0.68f}, h * 0.24f, -1.57f, 1.57f, t, col);
    c.r.line({at.x, at.y - h * 0.05f}, {at.x, at.y + size * 0.2f}, t, col);
    c.r.fillRect({at.x - w * 0.3f, at.y + size * 0.2f, w * 0.6f, t * 2.0f}, col);
    screens::sparkle(c, {at.x + w * 0.2f, at.y - h * 0.6f}, size * 0.08f, col);
}

// The champion: a spotlight, the cup, confetti (not with reduce flashes), and everyone's numbers.
void drawWinner(const ScreenContext& c, const arcade::ChampionshipMenu& menu, MenuHits& hits) {
    using namespace screens;
    const Championship& ch = menu.championship();
    const float W = c.layout.width, H = c.layout.height;
    scrim(c, 0.88f);
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.6, 0.0, 1.0)));
    const Vec2 spot{W * 0.5f, H * 0.16f};
    for (int i = 6; i >= 1; --i) c.r.fillCircle(spot, px(c, 40.0f) * static_cast<float>(i), kGold.withAlpha(0.035f * grow));
    drawTrophy(c, {spot.x, spot.y + px(c, 10.0f)}, px(c, 120.0f) * grow, kGold.withAlpha(grow));
    if (!reduceFlashes(c)) {
        for (int i = 0; i < 60; ++i) {
            const float x = effectNoise(7, i) * W;
            const float speed = 60.0f + 80.0f * effectNoise(11, i);
            const float y = std::fmod(static_cast<float>(c.time) * px(c, speed) + effectNoise(13, i) * H, H);
            const float wobble = std::sin(static_cast<float>(c.time) * 3.0f + static_cast<float>(i)) * px(c, 8.0f);
            c.r.fillRect({x + wobble, y, px(c, 6.0f), px(c, 10.0f)}, hsv(effectNoise(17, i), 0.7f, 1.0f, 0.8f * grow));
        }
    }
    const auto champ = ch.champion();
    const std::string name = champ ? ch.entrants()[static_cast<std::size_t>(*champ)].name : std::string("?");
    c.r.text("world champion", {W * 0.5f, H * 0.29f}, capPx(c, 16.0f), colors::kDim.withAlpha(grow), Align::Center);
    c.r.text(name, {W * 0.5f, H * 0.29f + capPx(c, 16.0f) * 1.8f}, capPx(c, 46.0f) * grow, kGold, Align::Center);
    // Everyone's championship, the champion first, then by heats won and best heat.
    std::vector<int> order(ch.entrants().size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        if (champ && a == *champ) return b != *champ;
        if (champ && b == *champ) return false;
        const Entrant& ea = ch.entrants()[static_cast<std::size_t>(a)];
        const Entrant& eb = ch.entrants()[static_cast<std::size_t>(b)];
        if (ea.heatsWon != eb.heatsWon) return ea.heatsWon > eb.heatsWon;
        return ea.bestHeatScore > eb.bestHeatScore;
    });
    const float rowsH = menuRowsHeight(c, menu.menu(), menuRowHeight(c));
    const float cap = capPx(c, 14.0f);
    const float tableTop = H * 0.29f + capPx(c, 16.0f) * 1.8f + capPx(c, 46.0f) + px(c, 40.0f), tableBottom = H - rowsH - px(c, 26.0f);
    const float lineH = std::max(px(c, 30.0f), cap * 1.75f);
    const std::size_t fits = static_cast<std::size_t>(std::max(1.0f, std::floor((tableBottom - tableTop) / lineH) - 1.0f));
    const float tableW = std::min(px(c, 900.0f), W - px(c, 32.0f));
    const float x0 = W * 0.5f - tableW * 0.5f;
    const float cols[] = {x0, x0 + tableW * 0.50f, x0 + tableW * 0.63f, x0 + tableW * 0.77f, x0 + tableW};
    const auto header = [&](const char* s, float x, Align a) { c.r.text(s, {x, tableTop}, cap, colors::kDim.withAlpha(grow), a); };
    header("entrant", cols[0], Align::Left);
    header("won", cols[1], Align::Center);
    header("needles", cols[2], Align::Center);
    header("out", cols[3], Align::Center);
    header("best heat", cols[4], Align::Right);
    const std::size_t shown = std::min(order.size(), fits);
    for (std::size_t i = 0; i < shown; ++i) {
        const Entrant& e = ch.entrants()[static_cast<std::size_t>(order[i])];
        const float y = tableTop + lineH * static_cast<float>(i + 1);
        const Color col = (i == 0 && champ ? kGold : colors::kWhite).withAlpha(grow);
        c.r.text(entrantLine(e), {cols[0], y}, fitCap(entrantLine(e), tableW * 0.44f, cap), col);
        c.r.text(std::to_string(e.heatsWon), {cols[1], y}, cap, col, Align::Center);
        c.r.text(std::to_string(e.needles), {cols[2], y}, cap, col, Align::Center);
        c.r.text(std::to_string(e.knockouts), {cols[3], y}, cap, col, Align::Center);
        c.r.text(std::to_string(e.bestHeatScore), {cols[4], y}, cap, col, Align::Right);
    }
    if (shown < order.size())
        c.r.text(std::format("and {} more - the bracket has everyone", order.size() - shown), {W * 0.5f, tableTop + lineH * static_cast<float>(shown + 1)}, cap,
                 colors::kDim.withAlpha(grow), Align::Center);
    const float rowsW = std::min(px(c, 500.0f), W - px(c, 32.0f));
    drawMenuRows(c, menu.menu(), W * 0.5f - rowsW * 0.5f, rowsW, H - rowsH - px(c, 12.0f), menuRowHeight(c), menu.time(), hits);
}

} // namespace

void drawChampionship(const ScreenContext& c, const arcade::ChampionshipMenu& menu, MenuHits& hits) {
    switch (menu.page()) {
    case ChampionshipPage::Setup:
    case ChampionshipPage::Entrants:
    case ChampionshipPage::Name: drawSetupCard(c, menu, hits); break;
    case ChampionshipPage::Next: drawNext(c, menu, hits); break;
    case ChampionshipPage::Bracket: drawBracket(c, menu, hits); break;
    case ChampionshipPage::Winner: drawWinner(c, menu, hits); break;
    }
}

} // namespace spindle::menus
