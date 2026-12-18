// The extras' reading pages (records, statistics, the archives, your spindle story) on a big card with a
// few rows under it, the attract loop's statistics pages and archive card, and the story card itself.

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Archives.hpp"
#include "arcade/Boards.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus {

namespace screens {

namespace {

constexpr Color kLabel{0.7f, 0.72f, 0.76f, 1.0f};
constexpr std::size_t kShortBoardLines = 6;
constexpr float kOneColumnWidth = 1100.0f; // reference px
constexpr std::size_t kOneColumnLines = 10; // more lines than this take two columns

// A padlock (a locked development note), centred on o, `size` tall.
void drawPadlock(const ScreenContext& c, Vec2 o, float size, Color col) {
    const float t = std::max(1.5f, size * 0.07f);
    const float w = size * 0.7f, h = size * 0.5f;
    frame(c, {o.x - w * 0.5f, o.y, w, h}, t, col);
    arc(c.r, {o.x, o.y}, size * 0.22f, 3.14159265f, 6.28318531f, t, col);
    c.r.fillCircle({o.x, o.y + h * 0.45f}, t * 1.2f, col);
}

} // namespace

std::vector<std::string> wrapWords(std::string_view s, float width, float cap) {
    std::vector<std::string> out;
    std::string line;
    std::size_t pos = 0;
    while (pos < s.size()) {
        while (pos < s.size() && s[pos] == ' ') ++pos;
        if (pos >= s.size()) break;
        std::size_t end = s.find(' ', pos);
        if (end == std::string_view::npos) end = s.size();
        const std::string_view word = s.substr(pos, end - pos);
        pos = end;
        std::string next = line.empty() ? std::string(word) : line + " " + std::string(word);
        if (!line.empty() && render::Renderer2D::textWidth(next, cap) > width) {
            out.push_back(std::move(line));
            line = std::string(word);
        } else {
            line = std::move(next);
        }
    }
    if (!line.empty()) out.push_back(std::move(line));
    return out;
}

void drawBoardContent(const ScreenContext& c, const arcade::BoardPage& page, const Rect& area, float alpha) {
    if (area.w <= 0.0f || area.h <= 0.0f) return;
    if (page.locked) {
        const float size = std::min(area.h * 0.35f, px(c, 120.0f));
        drawPadlock(c, {area.x + area.w * 0.5f, area.y + area.h * 0.5f - size * 0.6f}, size, colors::kOut.withAlpha(alpha));
        c.r.text("locked", {area.x + area.w * 0.5f, area.y + area.h * 0.5f + size * 0.25f}, capPx(c, 22.0f), colors::kOut.withAlpha(alpha), Align::Center);
        return;
    }
    float y = area.y;
    const float textShare = page.lines.empty() ? 1.0f : page.text.empty() ? 0.0f : 0.35f;
    // Label / value lines: one column, or two when there are many.
    if (!page.lines.empty()) {
        const float linesH = area.h * (1.0f - textShare);
        const std::size_t n = page.lines.size();
        const std::size_t columns = n > kOneColumnLines ? 2 : 1;
        const std::size_t perColumn = (n + columns - 1) / columns;
        // A short board (a mode's four records) reads larger.
        const bool shortBoard = n <= kShortBoardLines && page.text.empty();
        const float maxCap = capPx(c, shortBoard ? 28.0f : 22.0f), maxRow = px(c, shortBoard ? 84.0f : 62.0f);
        const float cap = std::min(maxCap, std::max(px(c, 12.0f), linesH / static_cast<float>(perColumn) / 1.7f));
        const float rowH = std::max(std::min(maxRow, linesH / static_cast<float>(perColumn)), cap * 1.7f);
        const float colGap = px(c, 60.0f);
        // Without notes a value sits at its column's right edge, and one column stays narrow enough to read across.
        const bool notes = std::ranges::any_of(page.lines, [](const arcade::BoardLine& l) { return !l.note.empty(); });
        const float colW = columns == 1 ? (notes ? area.w : std::min(area.w, px(c, kOneColumnWidth)))
                                        : (area.w - colGap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
        const float valueFrac = !notes ? 1.0f : columns == 1 ? 0.55f : 0.6f;
        for (std::size_t i = 0; i < n; ++i) {
            const arcade::BoardLine& l = page.lines[i];
            const float x = area.x + static_cast<float>(i / perColumn) * (colW + colGap);
            const float ly = y + static_cast<float>(i % perColumn) * rowH;
            const float valueRight = x + colW * valueFrac;
            const float valueCap = cap * 1.08f;
            const float valueW = std::min(render::Renderer2D::textWidth(l.value, valueCap), colW * 0.4f);
            c.r.text(l.label, {x, ly}, fitCap(l.label, valueRight - valueW - x - px(c, 24.0f), cap), (l.faint ? colors::kOut : kLabel).withAlpha(alpha));
            c.r.text(l.value, {valueRight, ly - (valueCap - cap) * 0.5f}, fitCap(l.value, colW * 0.4f, valueCap),
                     (l.faint ? colors::kOut : colors::kWhite).withAlpha(alpha), Align::Right);
            if (!l.note.empty()) {
                const float noteX = valueRight + px(c, 28.0f);
                const float noteW = x + colW - noteX;
                if (noteW > px(c, 40.0f))
                    c.r.text(l.note, {noteX, ly + cap * 0.1f}, fitCap(l.note, noteW, cap * 0.85f), colors::kDim.withAlpha(alpha));
            }
            // A hairline under every row keeps the long boards readable.
            c.r.fillRect({x, ly + rowH - cap * 0.55f, colW, std::max(1.0f, px(c, 1.0f))}, colors::kWhite.withAlpha(0.05f * alpha));
        }
        y += static_cast<float>(perColumn) * rowH + px(c, 20.0f);
    }
    // Prose: word-wrapped, the text shrunk until it fits.
    if (!page.text.empty()) {
        const float bottom = area.y + area.h;
        float cap = capPx(c, 24.0f);
        std::vector<std::vector<std::string>> wrapped;
        float step = 0.0f, total = 0.0f;
        for (int attempt = 0; attempt < 6; ++attempt) {
            wrapped.clear();
            step = std::max(px(c, 50.0f) * cap / capPx(c, 24.0f), cap * 1.7f);
            total = 0.0f;
            for (const std::string& para : page.text) {
                wrapped.push_back(wrapWords(para, area.w, cap));
                total += static_cast<float>(wrapped.back().size()) * step + px(c, 8.0f);
            }
            if (y + total <= bottom || cap <= px(c, 10.0f)) break;
            cap *= 0.88f;
        }
        for (std::size_t p = 0; p < wrapped.size(); ++p) {
            for (std::size_t i = 0; i < wrapped[p].size(); ++i) {
                // A dash marks each paragraph (a line of the file); its continuation lines indent under it.
                if (i == 0) c.r.text("-", {area.x, y}, cap, kGold.withAlpha(0.8f * alpha));
                c.r.text(wrapped[p][i], {area.x + cap * 1.4f, y}, fitCap(wrapped[p][i], area.w - cap * 1.4f, cap), colors::kWhite.withAlpha(0.9f * alpha));
                y += step;
            }
            y += px(c, 8.0f);
        }
    }
}

namespace {

// The story card's sizes follow the card, so the saved picture is the card at any size: `ref` is a
// size on a card 1300 units wide, never smaller than the screen's own size for it (readable on phones).
struct StoryScale {
    const ScreenContext& c;
    float unit; // pixels per reference unit on this card
    float len(float ref) const { return std::max(ref * unit, px(c, ref)); }
    float cap(float ref) const { return std::max(ref * unit, capPx(c, ref)); }
};

// A tile of the story card: a big value over its label.
void storyTile(const StoryScale& k, const Rect& r, std::string_view value, std::string_view label, Color valueCol, float alpha) {
    const ScreenContext& c = k.c;
    frame(c, r, std::max(1.0f, k.len(1.5f)), colors::kWhite.withAlpha(0.14f * alpha));
    const float cap = std::min(k.cap(54.0f), r.h * 0.38f);
    const float labelCap = std::min(k.cap(16.0f), r.h * 0.16f);
    const float valueY = r.y + (r.h - labelCap * 2.2f) * 0.5f - cap * 0.5f;
    c.r.text(value, {r.x + r.w * 0.5f, valueY}, fitCap(value, r.w - k.len(30.0f), cap), valueCol.withAlpha(alpha), Align::Center);
    c.r.text(label, {r.x + r.w * 0.5f, r.y + r.h - labelCap * 2.2f}, fitCap(label, r.w - k.len(20.0f), labelCap), colors::kDim.withAlpha(alpha), Align::Center);
}

} // namespace

void drawStoryCard(const ScreenContext& c, const arcade::SpindleStory& s, const Rect& r, float alpha) {
    constexpr float kRefWidth = 1300.0f;
    const StoryScale k{c, r.w / kRefWidth};
    drawCard(c, r, kGold.withAlpha(alpha));
    const float pad = std::min(k.len(40.0f), r.w * 0.05f);
    // The spindle circle as a logo, top right.
    const float logoR = std::min(r.h * 0.09f, k.len(56.0f)); // decorativeCircle reaches px(161) x its scale
    decorativeCircle(c, {r.x + r.w - pad - logoR, r.y + pad + logoR}, logoR / px(c, 161.0f), c.time * 0.5);
    const float titleCap = std::min(k.cap(44.0f), r.h * 0.07f);
    c.r.text("your spindle story", {r.x + pad, r.y + pad}, fitCap("your spindle story", r.w * 0.7f, titleCap), colors::kWhite.withAlpha(alpha));
    const std::string since = s.since.empty() ? std::string("this cabinet's time with spindle") : std::format("this cabinet's time with spindle, since {}", s.since);
    const float subCap = std::min(k.cap(18.0f), r.h * 0.035f);
    c.r.text(since, {r.x + pad, r.y + pad + titleCap * 1.7f}, fitCap(since, r.w * 0.7f, subCap), colors::kDim.withAlpha(alpha));

    // Six tiles, three by two.
    const float top = r.y + pad + titleCap * 1.7f + subCap * 2.6f;
    const float bottomBand = r.h * 0.2f;
    const float gridH = r.y + r.h - pad - bottomBand - top;
    const float gap = k.len(18.0f);
    const float tileW = (r.w - 2.0f * pad - 2.0f * gap) / 3.0f, tileH = (gridH - gap) / 2.0f;
    const auto tile = [&](int i) { return Rect{r.x + pad + static_cast<float>(i % 3) * (tileW + gap), top + static_cast<float>(i / 3) * (tileH + gap), tileW, tileH}; };
    storyTile(k, tile(0), arcade::groupedNumber(static_cast<std::int64_t>(std::min<std::uint64_t>(s.matches, 1ull << 62))), "games played", colors::kWhite, alpha);
    storyTile(k, tile(1), arcade::groupedNumber(static_cast<std::int64_t>(std::min<std::uint64_t>(s.needles, 1ull << 62))), "needles placed", colors::kWhite, alpha);
    storyTile(k, tile(2), arcade::durationText(s.playSeconds), "time played", colors::kWhite, alpha);
    {
        const Rect t = tile(3);
        if (s.favouriteMode) {
            const float labelCap = std::min(k.cap(16.0f), t.h * 0.16f);
            const float cap = std::min(k.cap(24.0f), t.h * 0.14f);
            const float rad = std::min(t.h * 0.2f, k.len(34.0f));
            // The icon and the name, centred together above the label.
            const float blockH = rad * 2.0f + cap * 1.6f;
            const float iconY = t.y + (t.h - labelCap * 2.2f) * 0.5f - blockH * 0.5f + rad;
            drawModeIcon(c, *s.favouriteMode, {t.x + t.w * 0.5f, iconY}, rad, kGold.withAlpha(alpha));
            frame(c, t, std::max(1.0f, k.len(1.5f)), colors::kWhite.withAlpha(0.14f * alpha));
            const std::string name(gameplay::modeName(*s.favouriteMode));
            c.r.text(name, {t.x + t.w * 0.5f, iconY + rad + cap * 0.6f}, fitCap(name, t.w - k.len(20.0f), cap), colors::kWhite.withAlpha(alpha), Align::Center);
            c.r.text("favourite mode", {t.x + t.w * 0.5f, t.y + t.h - labelCap * 2.2f}, fitCap("favourite mode", t.w - k.len(20.0f), labelCap),
                     colors::kDim.withAlpha(alpha), Align::Center);
        } else {
            storyTile(k, t, "-", "favourite mode", colors::kOut, alpha);
        }
    }
    storyTile(k, tile(4), s.matches > 0 ? arcade::rankText(s.bestRank) : std::string("-"), "best style rank", kGold, alpha);
    storyTile(k, tile(5), std::to_string(s.bestCombo), "longest combo", colors::kWhite, alpha);

    // The medals: a disc per tier with how many stand at exactly that tier (they add up to the
    // medals), and the best score and records.
    const float by = r.y + r.h - pad - bottomBand + gap;
    const float bandH = bottomBand - gap;
    const float cap = std::min(k.cap(20.0f), bandH * 0.22f);
    const std::string medals = std::format("{} of {} medals", s.medals, arcade::kAchievementCount);
    c.r.text(medals, {r.x + pad, by + bandH * 0.18f}, fitCap(medals, r.w * 0.3f, cap * 1.2f), colors::kWhite.withAlpha(alpha));
    const std::array<std::pair<arcade::Tier, int>, 4> tiers{{{arcade::Tier::Bronze, std::max(0, s.medals - s.silver)},
                                                             {arcade::Tier::Silver, std::max(0, s.silver - s.gold)},
                                                             {arcade::Tier::Gold, std::max(0, s.gold - s.platinum)},
                                                             {arcade::Tier::Platinum, s.platinum}}};
    const float discR = std::min(bandH * 0.18f, k.len(20.0f));
    float x = r.x + pad + discR;
    const float dy = by + bandH * 0.68f;
    for (const auto& [tier, n] : tiers) {
        c.r.fillCircle({x, dy}, discR, tierColor(tier).withAlpha(alpha * (n > 0 ? 1.0f : 0.3f)));
        const std::string count = std::to_string(n);
        c.r.text(count, {x + discR * 1.6f, dy - cap * 0.5f}, cap, colors::kWhite.withAlpha(alpha));
        x += discR * 2.0f + render::Renderer2D::textWidth(count, cap) + k.len(30.0f);
    }
    const std::string best = std::format("best score {}", arcade::groupedNumber(s.bestScore));
    const std::string records = std::format("{} record{} standing", s.recordsHeld, s.recordsHeld == 1 ? "" : "s");
    const float right = r.x + r.w - pad;
    c.r.text(best, {right, by + bandH * 0.18f}, fitCap(best, r.w * 0.4f, cap), colors::kWhite.withAlpha(alpha), Align::Right);
    c.r.text(records, {right, dy - cap * 0.5f}, fitCap(records, r.w * 0.4f, cap), colors::kDim.withAlpha(alpha), Align::Right);
    // The game's name, small, centred along the bottom.
    const float footCap = std::min(k.cap(14.0f), pad * 0.4f);
    c.r.text("spindle", {r.x + r.w * 0.5f, r.y + r.h - footCap * 1.9f}, footCap, kGold.withAlpha(0.8f * alpha), Align::Center);
}

// The attract loop's statistics pages after "this machine": one board page at a time.
void drawStatsBoard(const ScreenContext& c, int index) {
    const auto pages = arcade::statisticsBoard(c.arcade.progress());
    if (pages.empty()) return;
    const arcade::BoardPage& page = pages[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(pages.size()) - 1))];
    const float cx = midX(c);
    textAt(c, page.title, cx, areaY(c, 90), 48, colors::kWhite);
    c.r.text(page.subtitle, {cx, areaY(c, 168)}, fitCap(page.subtitle, px(c, 1500.0f), capPx(c, 20.0f)), colors::kDim, Align::Center);
    const bool oneColumn = page.lines.size() <= kOneColumnLines && std::ranges::none_of(page.lines, [](const arcade::BoardLine& l) { return !l.note.empty(); });
    const float w = std::min(px(c, oneColumn ? kOneColumnWidth : 1500.0f), c.layout.width - px(c, 80.0f));
    drawBoardContent(c, page, {cx - w * 0.5f, areaY(c, 250), w, areaY(c, 900) - areaY(c, 250)}, 1.0f);
    if (blink(c.time)) textAt(c, startPrompt(c), cx, areaY(c, 960), 34, colors::kWhite);
}

// The attract loop's archive card: one history entry or unlocked development note.
void drawArchiveCard(const ScreenContext& c) {
    const auto card = arcade::archiveCard(c.arcade.archives(), c.arcade.progress(), c.arcade.archiveCardIndex());
    const float cx = midX(c);
    const double t = c.arcade.pageTime();
    const float k = reduceFlashes(c) ? 1.0f : easeOut(static_cast<float>(std::clamp(t / 0.6, 0.0, 1.0)));
    textAt(c, "from the spindle archives", cx, areaY(c, 70), 20, kGold.withAlpha(k));
    if (!card) return;
    textAt(c, card->title, cx, areaY(c, 130) - px(c, 30.0f) * (1.0f - k), 56, colors::kWhite.withAlpha(k));
    textAt(c, card->subtitle, cx, areaY(c, 220), 22, colors::kDim.withAlpha(k));
    const float w = std::min(px(c, 1300.0f), c.layout.width - px(c, 80.0f));
    drawBoardContent(c, *card, {cx - w * 0.5f, areaY(c, 300), w, areaY(c, 880) - areaY(c, 300)}, k);
    if (blink(c.time)) textAt(c, startPrompt(c), cx, areaY(c, 960), 34, colors::kWhite);
}

} // namespace screens

void drawPages(const ScreenContext& c, const arcade::PagesMenu& menu, MenuHits& hits, bool capture) {
    using namespace screens;
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const float grow = capture ? 1.0f : easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    if (menu.kind() == arcade::PagesKind::Story) {
        const arcade::SpindleStory story = arcade::spindleStory(c.arcade.progress(), c.arcade.records());
        if (capture) {
            // The picture: the card alone, as large as the screen allows at its shape.
            const float cw = std::min(W - 2.0f * gap, (H - 2.0f * gap) * 1.6f);
            const float ch = std::min(H - 2.0f * gap, cw / 1.6f);
            c.r.fillRect({0.0f, 0.0f, W, H}, colors::kBlack);
            drawStoryCard(c, story, {W * 0.5f - cw * 0.5f, H * 0.5f - ch * 0.5f, cw, ch}, 1.0f);
            hits.clear();
            return;
        }
        decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
        scrim(c, 0.6f);
        const MenuPage& page = menu.menu();
        const float rowH = menuRowHeight(c);
        const float rowsH = menuRowsHeight(c, page, rowH);
        const float foot = px(c, 70.0f) + (menu.message().empty() ? 0.0f : px(c, 40.0f));
        const float avail = H - 2.0f * gap - rowsH - foot;
        const float cw = std::min(W - 2.0f * gap, std::min(px(c, 1300.0f), avail * 1.6f));
        const float ch = std::min(avail, cw / 1.6f);
        const float top = gap + (avail - ch) * 0.5f + px(c, 30.0f) * (1.0f - grow);
        drawStoryCard(c, story, {W * 0.5f - cw * 0.5f, top, cw, ch}, grow);
        const float rowsW = std::min(px(c, 900.0f), W - 2.0f * gap);
        float y = top + ch + px(c, 12.0f);
        if (!menu.message().empty()) {
            c.r.text(menu.message(), {W * 0.5f, y + px(c, 6.0f)}, fitCap(menu.message(), rowsW, capPx(c, 18.0f)), kGold.withAlpha(grow), Align::Center);
            y += px(c, 40.0f);
        }
        drawMenuRows(c, page, W * 0.5f - rowsW * 0.5f, rowsW, y, rowH, menu.time(), hits);
        const std::string hint = c.touchUi ? "tap a row" : "enter / fire: pick     esc: back";
        c.r.text(hint, {W * 0.5f, H - gap - px(c, 30.0f)}, fitCap(hint, rowsW, capPx(c, 13.0f)), colors::kDim.withAlpha(grow), Align::Center);
        return;
    }

    decorativeCircle(c, {W * 0.5f, H * 0.5f}, 1.3f, c.time);
    scrim(c, 0.6f);
    const MenuPage& page = menu.menu();
    const float rowH = menuRowHeight(c);
    const float rowsH = menuRowsHeight(c, page, rowH);
    const float cardW = std::min(px(c, 1560.0f), W - 2.0f * gap);
    const float cardH = std::min(px(c, 1040.0f), H - 2.0f * gap);
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    drawCard(c, card, kGold.withAlpha(grow));
    const float pad = px(c, 36.0f);
    const arcade::BoardPage* bp = menu.current();
    const float titleCap = capPx(c, 40.0f), subCap = capPx(c, 17.0f);
    const float titleY = card.y + px(c, 26.0f);
    const float subY = titleY + std::max(px(c, 62.0f), titleCap * 1.5f);
    const float headH = subY - card.y + std::max(px(c, 64.0f), subCap * 3.2f);
    const float iconW = bp && bp->icon ? px(c, 100.0f) : 0.0f;
    if (bp) {
        c.r.text(bp->title, {card.x + pad, titleY}, fitCap(bp->title, card.w - 2.0f * pad - iconW, titleCap), colors::kWhite.withAlpha(grow));
        c.r.text(bp->subtitle, {card.x + pad, subY}, fitCap(bp->subtitle, card.w - 2.0f * pad - iconW, subCap),
                 (bp->locked ? colors::kOut : colors::kDim).withAlpha(grow));
        if (bp->icon) drawModeIcon(c, *bp->icon, {card.x + card.w - pad - px(c, 36.0f), card.y + px(c, 66.0f)}, px(c, 34.0f), kGold.withAlpha(grow));
    }
    // Rows along the bottom, the hint under them.
    const float hintH = std::max(px(c, 56.0f), capPx(c, 13.0f) * 3.0f);
    const float rowsW = std::min(px(c, 900.0f), card.w - 2.0f * pad);
    const float rowsY = card.y + card.h - hintH - rowsH;
    float contentBottom = rowsY - px(c, 24.0f);
    if (!menu.message().empty()) {
        contentBottom -= px(c, 40.0f);
        c.r.text(menu.message(), {card.x + card.w * 0.5f, contentBottom + px(c, 10.0f)}, fitCap(menu.message(), card.w - 2.0f * pad, capPx(c, 18.0f)),
                 kGold.withAlpha(grow), Align::Center);
    }
    if (bp) drawBoardContent(c, *bp, {card.x + pad, card.y + headH, card.w - 2.0f * pad, contentBottom - (card.y + headH)}, grow);
    drawMenuRows(c, page, card.x + card.w * 0.5f - rowsW * 0.5f, rowsW, rowsY, rowH, menu.time(), hits);
    const std::string hint = c.touchUi ? "tap the page row's left or right half to turn the page"
                                       : "left / right: turn the page     up / down: choose     esc: back";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - hintH * 0.5f - capPx(c, 13.0f) * 0.5f}, fitCap(hint, card.w - 2.0f * pad, capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);
}

} // namespace spindle::menus
