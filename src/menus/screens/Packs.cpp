// The level pack browser (a card of rows beside a preview of the pack's level) and the backup screen.

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "gameplay/Geometry.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus {

namespace {

using namespace screens;

constexpr float kMinRowScale = 0.62f; // rows shrink this far before the list scrolls instead

// The words of `text` in lines of at most `width` characters (a long word gets a line of its own).
std::vector<std::string> wrapWords(std::string_view text, std::size_t width) {
    std::vector<std::string> out;
    std::string line;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t end = std::min(text.find(' ', pos), text.size());
        const std::string_view word = text.substr(pos, end - pos);
        if (!word.empty()) {
            if (!line.empty() && line.size() + 1 + word.size() > width) {
                out.push_back(std::move(line));
                line.clear();
            }
            if (!line.empty()) line += ' ';
            line += word;
        }
        pos = end + 1;
    }
    if (!line.empty()) out.push_back(std::move(line));
    return out;
}

// Draws at most `fit` rows of a page, scrolled so the cursor's row shows; the hits keep the page's row
// numbers. Marks above and below say there is more. Returns where the rows end.
float drawRowWindow(const ScreenContext& c, const MenuPage& page, float x, float w, float y, float rowH, double slide, MenuHits& hits, int fit) {
    const int n = static_cast<int>(page.items().size());
    if (fit >= n || fit <= 0) return drawMenuRows(c, page, x, w, y, rowH, slide, hits);
    const int first = std::clamp(page.selected() - fit / 2, 0, n - fit);
    std::vector<MenuItem> rows(page.items().begin() + first, page.items().begin() + first + fit);
    MenuPage window(page.title(), std::move(rows));
    window.select(page.selected() - first);
    const float end = drawMenuRows(c, window, x, w, y, rowH, slide, hits);
    for (MenuRowHit& h : hits) h.index += first;
    const float cap = capPx(c, 14.0f);
    if (first > 0) c.r.text("more above", {x + w - px(c, 30.0f), y - cap - px(c, 4.0f)}, cap, colors::kDim, Align::Right);
    if (first + fit < n) c.r.text("more below", {x + w - px(c, 30.0f), end + px(c, 2.0f)}, cap, colors::kDim, Align::Right);
    return end + (first + fit < n ? cap + px(c, 4.0f) : 0.0f);
}

// One level on a small circle: its pre-placed needles, rings, the core with its number, the needles to
// place underneath. Not turning: a still picture of how the round starts.
void drawLevelPreview(const ScreenContext& c, const gameplay::LevelDef& level, int number, Vec2 centre, float radius, float alpha) {
    namespace geom = gameplay::geom;
    const float ball = radius * static_cast<float>(geom::kBallRadius / geom::kNeedleLength);
    const float core = radius * static_cast<float>(geom::kCoreRadius / geom::kNeedleLength);
    const auto onCircle = [&](double a) {
        return Vec2{centre.x + radius * static_cast<float>(std::cos(a)), centre.y + radius * static_cast<float>(std::sin(a))};
    };
    if (level.boss) c.r.ring(centre, radius * 1.18f, std::max(2.0f, px(c, 3.0f)), kMissRed.withAlpha(0.7f * alpha));
    c.r.ring(centre, radius, std::max(1.0f, px(c, 1.0f)), colors::kFaint.withAlpha(alpha));
    for (double pin : level.prepins) {
        c.r.line(centre, onCircle(pin), std::max(1.0f, px(c, 2.0f)), colors::kWhite.withAlpha(alpha));
        c.r.fillCircle(onCircle(pin), ball, colors::kWhite.withAlpha(alpha));
    }
    for (const auto& ring : level.pickups) drawPowerupIcon(c.r, ring.kind, onCircle(ring.angle), ball * 1.1f, kGold.withAlpha(alpha));
    c.r.fillCircle(centre, core, colors::kWhite.withAlpha(alpha));
    const std::string num = std::to_string(number);
    c.r.text(num, {centre.x, centre.y - core * 0.45f}, fitCap(num, core * 1.5f, core * 0.9f), colors::kBlack.withAlpha(alpha), Align::Center);
    // The needles each player places.
    const int n = std::max(0, level.launchCount);
    const float gap = std::min(ball * 2.6f, radius * 2.4f / static_cast<float>(std::max(1, n)));
    const float y = centre.y + radius * 1.18f + ball * 2.2f;
    const float x0 = centre.x - gap * static_cast<float>(n - 1) * 0.5f;
    for (int i = 0; i < n; ++i) c.r.fillCircle({x0 + gap * static_cast<float>(i), y}, std::min(ball, gap * 0.4f), colors::kWhite.withAlpha(0.8f * alpha));
}

// "8 needles   4 pins   2 rings   turns 3 times"
std::string levelFacts(const gameplay::LevelDef& level) {
    int turns = 0;
    const auto& seg = level.rotation.segments;
    const auto sign = [](double v) { return v > 0.0 ? 1 : v < 0.0 ? -1 : 0; };
    if (seg.size() > 1)
        for (std::size_t i = 0; i < seg.size(); ++i)
            if (sign(seg[i].targetSpeed) != sign(seg[(i + seg.size() - 1) % seg.size()].targetSpeed)) ++turns;
    std::string out = std::format("{} needle{}", level.launchCount, level.launchCount == 1 ? "" : "s");
    if (!level.prepins.empty()) out += std::format("   {} pin{}", level.prepins.size(), level.prepins.size() == 1 ? "" : "s");
    if (!level.pickups.empty()) out += std::format("   {} ring{}", level.pickups.size(), level.pickups.size() == 1 ? "" : "s");
    out += turns > 0 ? std::format("   changes {} time{}", turns, turns == 1 ? "" : "s") : std::string("   one way round");
    return out;
}

} // namespace

void drawPackBrowser(const ScreenContext& c, const arcade::PackBrowser& menu, MenuHits& hits) {
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const MenuPage& page = menu.menu();
    const arcade::PackEntry* shown = menu.shown();
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    scrim(c, 0.6f);

    // The card of rows on the left.
    float rowH = menuRowHeight(c);
    const float head = px(c, 140.0f), foot = px(c, 120.0f);
    const float room = H - 2.0f * gap - head - foot;
    int fit = static_cast<int>(page.items().size());
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (rowsH0 > room && rowsH0 > 0.0f) {
        rowH *= std::max(kMinRowScale, room / rowsH0);
        if (menuRowsHeight(c, page, rowH) > room) fit = std::max(3, static_cast<int>((room - px(c, 40.0f)) / (rowH + px(c, 4.0f))));
    }
    const float rowsH = fit < static_cast<int>(page.items().size()) ? static_cast<float>(fit) * rowH + px(c, 60.0f) : menuRowsHeight(c, page, rowH);
    const float cardW = std::min(px(c, 860.0f), W * 0.56f - gap);
    const float cardH = head + foot + rowsH;
    const Rect card{gap + px(c, 24.0f), H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    drawCard(c, card, kGold.withAlpha(grow));
    const float pad = px(c, 30.0f);
    std::string title = "level packs";
    std::string note = "built in, yours and imported - left / right on sort and show";
    if (menu.page() == arcade::PackBrowserPage::Pack && shown) {
        title = shown->title();
        note = shown->broken() ? std::string("this file does not read as a pack") : std::string(arcade::packOriginName(shown->origin));
        if (shown->origin == arcade::PackOrigin::Mine) note = "one of yours";
        if (!shown->broken() && !shown->pack->author.empty()) note += std::format(" - by {}", shown->pack->author);
    }
    const float titleW = cardW - 2.0f * pad;
    c.r.text(title, {card.x + pad, card.y + px(c, 26.0f)}, fitCap(title, titleW, capPx(c, 38.0f)), colors::kWhite.withAlpha(grow));
    c.r.text(note, {card.x + pad, card.y + px(c, 86.0f)}, fitCap(note, titleW, capPx(c, 16.0f)), colors::kDim.withAlpha(grow));
    const float rowsEnd = drawRowWindow(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits, fit);
    if (!menu.message().empty())
        c.r.text(menu.message(), {card.x + card.w * 0.5f, rowsEnd + px(c, 18.0f)}, fitCap(menu.message(), card.w - 2.0f * pad, capPx(c, 16.0f)),
                 kGold.withAlpha(grow), Align::Center);
    const std::string hint = c.touchUi ? "tap a row - tap a value's left half to step it back"
                                       : "up / down: choose     left / right: change     enter / fire: pick     esc: back";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, card.w - 2.0f * pad, capPx(c, 13.0f)),
             colors::kDim.withAlpha(grow), Align::Center);

    // The preview on the right: the pack, its level and how hard it looks.
    const float panelX = card.x + card.w + gap * 2.0f;
    const float panelW = W - gap - px(c, 24.0f) - panelX;
    if (!shown || panelW < px(c, 200.0f)) return;
    const float cx = panelX + panelW * 0.5f;
    const float lineCap = capPx(c, 17.0f);
    const float lineH = std::max(px(c, 28.0f), lineCap * 1.7f);
    float y = card.y + px(c, 10.0f);
    c.r.text(shown->title(), {cx, y}, fitCap(shown->title(), panelW, capPx(c, 30.0f)), colors::kWhite.withAlpha(grow), Align::Center);
    y += std::max(px(c, 44.0f), capPx(c, 30.0f) * 1.5f);
    if (shown->broken()) {
        c.r.text("broken", {cx, y}, capPx(c, 22.0f), kMissRed.withAlpha(grow), Align::Center);
        y += std::max(px(c, 40.0f), capPx(c, 22.0f) * 1.7f);
        const std::size_t perLine = std::max<std::size_t>(16, static_cast<std::size_t>(panelW / std::max(1.0f, lineCap * 0.62f)));
        for (const std::string& l : wrapWords(shown->error, perLine)) {
            c.r.text(l, {cx, y}, fitCap(l, panelW, lineCap), colors::kWhite.withAlpha(0.85f * grow), Align::Center);
            y += lineH;
        }
        y += lineH * 0.5f;
        const std::string fix = shown->builtIn() ? "this build is missing a file - reinstall spindle" : "fix the line in a text editor, or delete the file";
        c.r.text(fix, {cx, y}, fitCap(fix, panelW, capPx(c, 15.0f)), colors::kDim.withAlpha(grow), Align::Center);
        return;
    }
    const gameplay::LevelPack& pack = *shown->pack;
    if (!pack.description.empty()) {
        c.r.text(pack.description, {cx, y}, fitCap(pack.description, panelW, lineCap), colors::kDim.withAlpha(grow), Align::Center);
        y += lineH;
    }
    // How hard: a word, the number and a bar.
    const std::string hard = std::format("{} level{}   {}  {:.1f} / 10", pack.levels.size(), pack.levels.size() == 1 ? "" : "s",
                                         arcade::difficultyName(shown->difficulty), shown->difficulty);
    c.r.text(hard, {cx, y}, fitCap(hard, panelW, lineCap), colors::kWhite.withAlpha(grow), Align::Center);
    y += lineH;
    {
        const float barW = std::min(panelW * 0.7f, px(c, 420.0f)), barH = std::max(3.0f, px(c, 8.0f));
        const Rect bar{cx - barW * 0.5f, y, barW, barH};
        c.r.fillRect(bar, colors::kWhite.withAlpha(0.1f * grow));
        const float k = static_cast<float>(shown->difficulty / arcade::kMaxDifficulty);
        c.r.fillRect({bar.x, bar.y, bar.w * std::clamp(k, 0.0f, 1.0f), bar.h}, lerpColor(kGold, kMissRed, k).withAlpha(grow));
        y += barH + lineH * 0.8f;
    }
    if (pack.levels.empty()) return;
    const int at = std::clamp(menu.level(), 0, static_cast<int>(pack.levels.size()) - 1);
    const gameplay::LevelDef& level = pack.levels[static_cast<std::size_t>(at)];
    // The circle fills what is left above the two lines under it.
    const float below = lineH * 2.4f;
    const float bottom = std::min(H - gap, card.y + card.h);
    const float radius = std::max(px(c, 40.0f), std::min(panelW * 0.3f, (bottom - y - below) * 0.36f));
    const Vec2 centre{cx, y + radius * 1.25f};
    drawLevelPreview(c, level, at + 1, centre, radius, grow);
    float ly = centre.y + radius * 1.18f + radius * 0.35f + lineH * 0.4f;
    std::string head2 = std::format("level {} of {}", at + 1, pack.levels.size());
    if (level.boss) head2 += " - boss";
    c.r.text(head2, {cx, ly}, fitCap(head2, panelW, capPx(c, 18.0f)), (level.boss ? kMissRed : colors::kWhite).withAlpha(grow), Align::Center);
    ly += lineH;
    const std::string facts = levelFacts(level);
    c.r.text(facts, {cx, ly}, fitCap(facts, panelW, capPx(c, 15.0f)), colors::kDim.withAlpha(grow), Align::Center);
}

void drawBackup(const ScreenContext& c, const arcade::BackupMenu& menu, MenuHits& hits) {
    const float W = c.layout.width, H = c.layout.height;
    const float gap = px(c, 16.0f);
    const MenuPage& page = menu.menu();
    const float grow = easeOut(static_cast<float>(std::clamp(menu.time() / 0.25, 0.0, 1.0)));
    scrim(c, 0.6f);
    const float pad = px(c, 30.0f);
    const float lineCap = capPx(c, 16.0f);
    const float lineH = std::max(px(c, 40.0f), lineCap * 1.7f);
    const bool confirm = menu.page() == arcade::BackupPage::Confirm;
    const float textH = confirm ? lineH * (static_cast<float>(menu.summary().size()) + 1.5f) : lineH * 2.2f;
    float rowH = menuRowHeight(c);
    const float head = px(c, 140.0f) + textH, foot = px(c, 120.0f);
    const float rowsH0 = menuRowsHeight(c, page, rowH);
    if (head + foot + rowsH0 > H - 2.0f * gap && rowsH0 > 0.0f) rowH *= std::max(0.5f, (H - 2.0f * gap - head - foot) / rowsH0);
    const float cardW = std::min(px(c, 1100.0f), W - 2.0f * gap);
    const float cardH = std::min(H - 2.0f * gap, head + foot + menuRowsHeight(c, page, rowH));
    const Rect card{W * 0.5f - cardW * 0.5f, H * 0.5f - cardH * 0.5f + px(c, 30.0f) * (1.0f - grow), cardW, cardH};
    drawCard(c, card, kGold.withAlpha(grow));
    const float textW = cardW - 2.0f * pad;
    std::string title = page.title();
    std::string note = menu.phone() ? "progress, records, presets, settings and packs as one text to keep"
                                    : "progress, records, presets, settings and packs as one text file";
    if (confirm) note = menu.from();
    c.r.text(title, {card.x + pad, card.y + px(c, 26.0f)}, fitCap(title, textW, capPx(c, 38.0f)), colors::kWhite.withAlpha(grow));
    c.r.text(note, {card.x + pad, card.y + px(c, 86.0f)}, fitCap(note, textW, capPx(c, 16.0f)), colors::kDim.withAlpha(grow));
    float y = card.y + px(c, 140.0f);
    if (confirm) {
        for (const std::string& l : menu.summary()) {
            c.r.text(l, {card.x + pad, y}, fitCap(l, textW, lineCap), colors::kWhite.withAlpha(0.9f * grow));
            y += lineH;
        }
        const char* keep = "the best of both sides is kept: nothing earned here is lost";
        c.r.text(keep, {card.x + pad, y + lineH * 0.2f}, fitCap(keep, textW, capPx(c, 15.0f)), colors::kDim.withAlpha(grow));
    } else {
        const std::string how = menu.phone() ? "share it somewhere safe; to bring it back, copy the whole text and import it"
                                             : "exports/ gets a new file; put a backup in imports/ to read it on this machine";
        const std::string how2 = "importing asks first, then keeps the best of both sides (old files stay as .bak)";
        c.r.text(how, {card.x + pad, y}, fitCap(how, textW, capPx(c, 15.0f)), colors::kWhite.withAlpha(0.8f * grow));
        c.r.text(how2, {card.x + pad, y + lineH}, fitCap(how2, textW, capPx(c, 15.0f)), colors::kDim.withAlpha(grow));
    }
    const float rowsEnd = drawMenuRows(c, page, card.x, card.w, card.y + head, rowH, menu.time(), hits);
    if (!menu.message().empty())
        c.r.text(menu.message(), {card.x + card.w * 0.5f, rowsEnd + px(c, 18.0f)}, fitCap(menu.message(), textW, capPx(c, 16.0f)), kGold.withAlpha(grow),
                 Align::Center);
    const std::string hint = c.touchUi ? "tap a row" : "up / down: choose     enter / fire: pick     esc: back";
    c.r.text(hint, {card.x + card.w * 0.5f, card.y + card.h - px(c, 44.0f)}, fitCap(hint, textW, capPx(c, 13.0f)), colors::kDim.withAlpha(grow),
             Align::Center);
}

} // namespace spindle::menus
