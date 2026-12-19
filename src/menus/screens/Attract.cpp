// Attract pages (title, how to play, high scores) and the insert-coin screen.

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <vector>

#include <SDL3/SDL.h>

#include "arcade/Cabinet.hpp"
#include "engine/Branding.hpp"
#include "menus/AchievementAnim.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus::screens {

namespace {

// The local time for the title's clock ([Cabinet] clock); nothing when the clock is off.
std::string titleClock(const ScreenContext& c) {
    const auto style = c.arcade.settings().cabinet.clock;
    if (style == config::ClockStyle::Off) return {};
    SDL_Time now = 0;
    SDL_DateTime dt{};
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &dt, true)) return {};
    return arcade::formatClock(dt.hour, dt.minute, style);
}

} // namespace

void drawTitle(const ScreenContext& c) {
    const auto& cab = c.arcade.settings().cabinet;
    const float cx = midX(c);
    decorativeCircle(c, {cx, areaY(c, 640)}, 1.0f, c.time);
    const std::string title(kTitle);
    const float cap = capPx(c, 120);
    const float width = render::Renderer2D::textWidth(title, cap);
    const float x0 = cx - width * 0.5f, top = areaY(c, 170);
    const double t = c.arcade.pageTime();
    constexpr double kFirst = 0.25, kStep = 0.14, kFlight = 0.22;
    constexpr double kWaveSpeed = 2.4, kWaveLag = 0.55; // the wave: radians a second, and between letters
    constexpr float kWaveHeight = 0.08f;               // of the letters' height
    for (std::size_t i = 0; i < title.size(); ++i) {
        const float lx = x0 + render::Renderer2D::textWidth(std::string_view(title).substr(0, i), cap);
        const float lw = render::Renderer2D::textWidth(std::string_view(title).substr(i, 1), cap);
        const float mid = lx + lw * 0.5f;
        if (cab.logo == config::LogoStyle::Plain) {
            c.r.text(std::string_view(title).substr(i, 1), {lx, top}, cap, colors::kWhite, Align::Left);
            continue;
        }
        if (cab.logo == config::LogoStyle::Wave) {
            const float lift = reduceFlashes(c) ? 0.0f : std::sin(static_cast<float>(c.time * kWaveSpeed - kWaveLag * static_cast<double>(i))) * cap * kWaveHeight;
            c.r.text(std::string_view(title).substr(i, 1), {lx, top - lift}, cap, colors::kWhite, Align::Left);
            continue;
        }
        // Needles: the letters arrive one by one, each pinned by a needle shot up from below.
        const double hit = kFirst + kStep * static_cast<double>(i);
        if (t >= hit) {
            c.r.text(std::string_view(title).substr(i, 1), {lx, top}, cap, colors::kWhite, Align::Left);
            const float pop = static_cast<float>(std::clamp((t - hit) / 0.2, 0.0, 1.0));
            if (pop < 1.0f) c.r.ring({mid, top + cap * 0.5f}, cap * (0.3f + 0.4f * pop), px(c, 2), colors::kWhite.withAlpha(1.0f - pop));
        } else if (t >= hit - kFlight) {
            const float u = static_cast<float>((t - (hit - kFlight)) / kFlight);
            const float y = areaY(c, 900) + (top + cap - areaY(c, 900)) * u;
            c.r.fillCircle({mid, y}, px(c, 11), colors::kWhite);
        }
    }
    if (const std::string_view tagline = arcade::titleTagline(cab.tagline, kTagline); !tagline.empty()) {
        c.r.text(tagline, {cx, areaY(c, 372)}, fitCap(tagline, c.layout.area.w - px(c, 120), capPx(c, 22)), colors::kDim, Align::Center);
        // 1.3, the last update: a quiet goodbye under it (gone with the tagline when the operator hides it).
        textAt(c, "goodbye, spindle", cx, areaY(c, 412), 15, colors::kDim.withAlpha(0.6f));
    }
    if (const std::string clock = titleClock(c); !clock.empty())
        c.r.text(clock, {c.layout.area.x + c.layout.area.w - px(c, 40), areaY(c, 40)}, capPx(c, 26), colors::kDim, Align::Right);
    textAt(c, std::format("v{}", kVersion), cx, areaY(c, 1010), 14, colors::kFaint);
    promptAt(c, startPrompt(c), cx, areaY(c, 900), 40);
    // Practice is a free game: where to find it, on free play (docs/RULES.md "Practice").
    if (c.arcade.settings().arcade.freePlay && t > 1.5)
        textAt(c, c.touchUi ? "practice: in the gear menu" : "shift + P: practice", cx, areaY(c, 970), 16, colors::kDim);
}

// Once after an update: what this version brought, one line each, popping in one after another.
void drawWhatsNew(const ScreenContext& c) {
    const float cx = midX(c);
    textAt(c, "what's new", cx, areaY(c, 110), 48, colors::kWhite);
    textAt(c, std::format("v{}", c.arcade.whatsNewVersion()), cx, areaY(c, 182), 20, kGold);
    const auto& lines = c.arcade.whatsNew();
    const double t = c.arcade.pageTime();
    float y = 270.0f;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const double at = 0.3 + 0.25 * static_cast<double>(i);
        if (t < at) break;
        const float k = static_cast<float>(std::clamp((t - at) / 0.25, 0.0, 1.0));
        const float cap = fitCap(lines[i], px(c, 1500), capPx(c, 22));
        c.r.fillCircle({cx - px(c, 790), areaY(c, y) + cap * 0.5f}, px(c, 6), kGold.withAlpha(k));
        c.r.text(lines[i], {cx - px(c, 760), areaY(c, y)}, cap, colors::kWhite.withAlpha(k), Align::Left);
        y += 66.0f;
    }
    promptAt(c, startPrompt(c), cx, areaY(c, 960), 32);
}

namespace {

// One how-to card: a small looping animation over a short line of text.
void howToCard(const ScreenContext& c, float x, std::string_view title, std::string_view line, int kind) {
    const Vec2 o{x, areaY(c, 380)};
    const float scale = 0.55f;
    const double loop = std::fmod(c.time, 2.4);
    textAt(c, title, x, areaY(c, 170), 30, colors::kWhite);
    switch (kind) {
    case 0: { // fire a needle: it flies up and sticks
        decorativeCircle(c, o, scale, c.time * 0.7);
        const float u = static_cast<float>(std::min(loop / 0.6, 1.0));
        const float d = px(c, (300.0f - 150.0f * u) * scale);
        if (loop < 0.6) c.r.fillCircle({o.x, o.y + d}, px(c, 11) * scale, colors::kWhite);
        break;
    }
    case 1: { // take a ring: a needle lands on it and it pops
        decorativeCircle(c, o, scale, 0.4);
        const Vec2 ring{o.x, o.y + px(c, 150) * scale};
        const float k = static_cast<float>(std::clamp((loop - 0.6) / 0.4, 0.0, 1.0));
        if (loop < 0.6) {
            drawPowerupIcon(c.r, gameplay::PowerupKind::Shield, ring, px(c, 15) * scale * 1.6f, colors::kWhite);
            c.r.fillCircle({o.x, o.y + px(c, (300.0f - 150.0f * static_cast<float>(loop / 0.6)) * scale)}, px(c, 11) * scale, colors::kWhite);
        } else if (k < 1.0f) {
            c.r.ring(ring, px(c, 15) * scale * (1.6f + 2.0f * k), px(c, 2), kGold.withAlpha(1.0f - k));
        }
        break;
    }
    default: { // catch fire: the flame fills, then the circle burns
        const float fill = static_cast<float>(std::min(loop / 1.4, 1.0));
        decorativeCircle(c, o, scale, c.time * 0.7);
        if (fill >= 1.0f)
            for (int i = 0; i < 12; ++i) {
                const float a = kTau * static_cast<float>(i) / 12.0f + static_cast<float>(c.time);
                const float r = px(c, 165) * scale;
                flame(c, {o.x + r * std::cos(a), o.y + r * std::sin(a)}, px(c, 30) * scale, px(c, 58) * scale, a + std::numbers::pi_v<float> * 0.5f,
                      colors::kWhite);
            }
        if (c.flame) {
            const Vec2 m{o.x + px(c, 150), o.y + px(c, 60)};
            c.r.sprite(c.flame, {m.x, m.y}, px(c, 30), px(c, 60), 0.0f, Color{0.5f, 0.5f, 0.5f, 0.42f});
            c.r.sprite(c.flame, {m.x, m.y + px(c, 30) - px(c, 30) * fill}, px(c, 30), px(c, 60) * fill, 0.0f, colors::kWhite, Rect{0.0f, 1.0f - fill, 1.0f, fill});
        }
        break;
    }
    }
    textAt(c, line, x, areaY(c, 560), 18, colors::kDim);
}

} // namespace

void drawHowTo(const ScreenContext& c) {
    const float cx = midX(c);
    textAt(c, "how to play", cx, areaY(c, 70), 44, colors::kWhite);
    const auto& gp = c.arcade.settings().gameplay;
    howToCard(c, cx - px(c, 600), "fire a needle", c.touchUi ? "tap your column - needles must never touch" : "press fire - needles must never touch", 0);
    howToCard(c, cx, "take a ring", "land on a ring to take its power", 1);
    if (gp.fireMeter) howToCard(c, cx + px(c, 600), "catch fire", "quick needles fill the flame - full = on fire", 2);
    textAt(c, "every round, everyone gets the same circle", cx, areaY(c, 650), 22, colors::kWhite);
    textAt(c, "vote for a game when you join - battle: a touch or the timer costs a try, the last one standing wins", cx, areaY(c, 700), 17,
           colors::kDim);
    // Powerup legend (only the rings the operator enabled; heat only with the fire meter).
    auto kinds = gp.powerups ? gameplay::parsePowerupList(gp.powerupTypes) : std::vector<gameplay::PowerupKind>{};
    if (!gp.fireMeter) std::erase(kinds, gameplay::PowerupKind::Heat);
    if (!kinds.empty()) {
        const float spacing = std::min(230.0f, 1800.0f / static_cast<float>(kinds.size()));
        float x = cx - px(c, spacing) * 0.5f * static_cast<float>(kinds.size() - 1);
        for (gameplay::PowerupKind k : kinds) {
            drawPowerupIcon(c.r, k, {x, areaY(c, 790)}, px(c, 16), colors::kWhite);
            textAt(c, powerupLabel(k), x, areaY(c, 820), 18, colors::kWhite);
            const std::string_view blurb = powerupBlurb(k);
            c.r.text(blurb, {x, areaY(c, 850)}, fitCap(blurb, px(c, spacing) * 0.92f, capPx(c, 15)), colors::kDim, Align::Center);
            x += px(c, spacing);
        }
    }
    promptAt(c, startPrompt(c), cx, areaY(c, 960), 32);
}

namespace {

// One table: rank, name, score, round reached. topRef is in reference pixels from the top of the area.
void drawTable(const ScreenContext& c, const arcade::HighScoreTable& t, float centreX, float topRef, std::string_view title,
               std::string_view empty) {
    textAt(c, title, centreX, areaY(c, topRef), 26, colors::kWhite);
    if (t.empty()) {
        textAt(c, empty, centreX, areaY(c, topRef + 90.0f), 18, colors::kDim);
        return;
    }
    float y = topRef + 70.0f;
    for (std::size_t i = 0; i < t.rows().size(); ++i) {
        const auto& row = t.rows()[i];
        const Color col = i == 0 ? kGold : colors::kWhite;
        const float yy = areaY(c, y);
        c.r.text(std::format("{}", i + 1), {centreX - px(c, 300), yy}, px(c, 22), colors::kDim, Align::Right);
        c.r.text(row.name, {centreX - px(c, 270), yy}, px(c, 24), col, Align::Left);
        c.r.text(std::to_string(row.score), {centreX + px(c, 170), yy}, px(c, 24), col, Align::Right);
        c.r.text(std::format("r{}", row.round), {centreX + px(c, 300), yy}, px(c, 16), colors::kDim, Align::Right);
        y += 58.0f;
    }
}

} // namespace

void drawHighScores(const ScreenContext& c) {
    const float cx = midX(c);
    const auto& hs = c.arcade.highScores();
    const std::string_view table = c.arcade.attractTable();
    textAt(c, "high scores", cx, areaY(c, 90), 48, colors::kWhite);
    textAt(c, table, cx, areaY(c, 168), 20, colors::kDim);
    const auto& t = hs.tables(table);
    drawTable(c, t.allTime, cx - px(c, 430), 240.0f, "all time", "no scores yet");
    drawTable(c, t.today, cx + px(c, 430), 240.0f, "today", "no scores yet today");
    promptAt(c, startPrompt(c), cx, areaY(c, 960), 34);
}

// The cabinet's lifetime numbers and its achievements (earned in gold, the rest dim).
void drawStats(const ScreenContext& c) {
    // After "this machine", a few pages of the statistics board (docs/RULES.md "Statistics").
    const double statsSeconds = arcade::attractSeconds(c.arcade.settings().cabinet, arcade::AttractPage::Stats);
    if (const double t = c.arcade.pageTime(); t >= statsSeconds) {
        drawStatsBoard(c, static_cast<int>((t - statsSeconds) / arcade::kAttractBoardPageSeconds));
        return;
    }
    const float cx = midX(c);
    const auto& p = c.arcade.progress();
    const auto& st = p.stats();
    textAt(c, "this machine", cx, areaY(c, 90), 48, colors::kWhite);
    textAt(c, std::format("{} of {} achievements", p.earnedCount(), arcade::kAchievementCount), cx, areaY(c, 168), 20, colors::kDim);
    const std::pair<const char*, std::string> rows[] = {
        {"games played", std::to_string(st.matches)},     {"needles placed", std::to_string(st.needles)},
        {"rounds cleared", std::to_string(st.roundsCleared)}, {"close calls", std::to_string(st.closeCalls)},
        {"times on fire", std::to_string(st.fires)},      {"crowns taken", std::to_string(st.crowns)},
        {"SPINDLE ranks", std::to_string(st.spindles)},   {"best score", std::to_string(st.bestScore)},
        {"best round", std::to_string(st.bestRound)},
    };
    constexpr float kRowStep = 62.0f;
    float y = 250.0f;
    const float left = cx - px(c, 820), mid = cx - px(c, 260);
    for (const auto& [label, value] : rows) {
        c.r.text(label, {left, areaY(c, y)}, capPx(c, 22), colors::kDim, Align::Left);
        c.r.text(value, {mid, areaY(c, y)}, capPx(c, 24), colors::kWhite, Align::Right);
        y += kRowStep;
    }
    // Achievements: two columns of icons and names on the right.
    constexpr std::size_t kPerColumn = (arcade::kAchievementCount + 1) / 2;
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i) {
        const auto a = static_cast<arcade::Achievement>(i);
        const bool got = p.earned(a);
        const float x = cx + px(c, i < kPerColumn ? -120.0f : 400.0f);
        const float yy = areaY(c, 250.0f + kRowStep * static_cast<float>(i % kPerColumn));
        const float cap = capPx(c, 20);
        drawAchievementIcon(c.r, a, {x, yy + cap * 0.5f}, std::max(px(c, 15), cap * 0.8f), got ? kGold : colors::kFaint);
        c.r.text(arcade::achievementInfo(a).name, {x + px(c, 30), yy}, cap, got ? colors::kWhite : colors::kFaint, Align::Left);
    }
    promptAt(c, startPrompt(c), cx, areaY(c, 960), 34);
}

namespace {

// The achievement pop-up's placement in the earning player's column (reference units).
constexpr float kMedalY = 806.0f;      // the medal's centre, low in the column under the circle and its queue
constexpr float kMedalRadius = 38.0f;
constexpr float kCounterY = 34.0f;     // the "n / 20" trophy counter, top right of the column
constexpr float kFlightLift = 90.0f;   // how far the medal arcs up on its way to the counter
constexpr float kFlightShrink = 0.72f; // the medal ends its flight at 28% of its size, cup-sized
constexpr int kBurstRays = 12;
constexpr int kBurstSparks = 10;

// A small trophy cup, centred on o (size = its height).
void drawTrophy(const ScreenContext& c, Vec2 o, float size, Color col) {
    const float h = size * 0.5f, t = std::max(1.0f, size * 0.09f);
    const std::array<Vec2, 7> cup{{{o.x - h * 0.8f, o.y - h},
                                   {o.x - h * 0.7f, o.y - h * 0.25f},
                                   {o.x - h * 0.3f, o.y + h * 0.15f},
                                   {o.x + h * 0.3f, o.y + h * 0.15f},
                                   {o.x + h * 0.7f, o.y - h * 0.25f},
                                   {o.x + h * 0.8f, o.y - h},
                                   {o.x - h * 0.8f, o.y - h}}};
    c.r.polyline(cup, t, col);
    c.r.line({o.x, o.y + h * 0.15f}, {o.x, o.y + h * 0.7f}, t, col);
    c.r.line({o.x - h * 0.45f, o.y + h * 0.8f}, {o.x + h * 0.45f, o.y + h * 0.8f}, t * 1.4f, col);
}

// The medal at o: its back (a dark disc in a gold rim) until it turns face up, then a gold disc
// with the achievement's icon. flipScale squashes it horizontally about its own centre.
void drawMedal(const ScreenContext& c, arcade::Achievement a, Vec2 o, float rad, const AchievementFrame& f, float alpha, Color metal) {
    if (rad <= 0.0f || alpha <= 0.0f) return;
    c.r.pushTransform(f.flipScale, 1.0f, {o.x * (1.0f - f.flipScale), 0.0f});
    if (f.faceUp) {
        c.r.fillCircle(o, rad, metal.withAlpha(alpha));
        c.r.ring(o, rad * 0.86f, std::max(1.0f, rad * 0.06f), colors::kBlack.withAlpha(0.5f * alpha));
        drawAchievementIcon(c.r, a, o, rad * 0.6f, colors::kBlack.withAlpha(alpha));
    } else {
        c.r.fillCircle(o, rad, Color{0.12f, 0.1f, 0.06f, alpha});
        c.r.ring(o, rad * 0.94f, std::max(1.0f, rad * 0.12f), metal.withAlpha(alpha));
        const float k = rad * 0.32f;
        c.r.line({o.x - k, o.y}, {o.x + k, o.y}, std::max(1.0f, rad * 0.08f), metal.withAlpha(alpha));
        c.r.line({o.x, o.y - k}, {o.x, o.y + k}, std::max(1.0f, rad * 0.08f), metal.withAlpha(alpha));
    }
    c.r.popTransform();
}

} // namespace

// An achievement a player just earned (docs/RULES.md "Achievements"): a burst, a medal that flips
// over to show the icon, the name typing in under it with a shine, then the medal flies up to the
// column's trophy counter, which ticks up. Low in the column, so the header and the crown stay readable.
void drawAchievementToasts(const ScreenContext& c) {
    const bool gentle = reduceFlashes(c);
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& t = c.arcade.toast(s);
        if (!t) continue;
        const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
        const auto f = achievementAnim(static_cast<float>(arcade::ArcadeMachine::kToastSeconds - t->timeLeft), gentle);
        const auto info = arcade::achievementInfo(t->achievement);
        const bool raised = t->tier > arcade::Tier::Bronze; // a harder medal for one already earned
        const Color metal = tierColor(t->tier);
        const float cx = col.x + col.w * 0.5f, rad = px(c, kMedalRadius);
        const Vec2 home{cx, col.y + px(c, kMedalY)};

        // The trophy counter, top right of the column.
        const int n = achievementCounterValue(c.arcade.progress().earnedCount(), c.arcade.toastsQueued(s), f.landed);
        const std::string counter = std::format("{} / {}", n, arcade::kAchievementCount);
        const float counterCap = capPx(c, 16), right = col.x + col.w - px(c, 24), top = col.y + px(c, kCounterY);
        const Vec2 cup{right - render::Renderer2D::textWidth(counter, counterCap) - counterCap * 0.8f, top + counterCap * 0.5f};
        if (f.counterAlpha > 0.0f) {
            const float cap = counterCap * (1.0f + 0.4f * f.counterBump);
            const Color tint = (f.landed ? kGold : colors::kWhite).withAlpha(f.counterAlpha);
            c.r.text(counter, {right, top}, cap, tint, Align::Right);
            const float w = render::Renderer2D::textWidth(counter, cap);
            drawTrophy(c, {right - w - cap * 0.8f, top + cap * 0.5f}, cap * 1.1f, tint);
        }

        // The burst: a ring and rays thrown out from the medal, and a few sparks.
        if (f.burst > 0.0f && f.burst < 1.0f) {
            const float fade = 1.0f - f.burst;
            c.r.ring(home, rad * (1.0f + 1.6f * f.burst), px(c, 3) * fade, kFireHot.withAlpha(fade));
            for (int i = 0; i < kBurstRays; ++i) {
                const float ang = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(kBurstRays);
                const Vec2 dir{std::cos(ang), std::sin(ang)};
                const float r0 = rad * (1.1f + 0.9f * f.burst), r1 = r0 + rad * 0.7f * fade;
                c.r.line({home.x + dir.x * r0, home.y + dir.y * r0}, {home.x + dir.x * r1, home.y + dir.y * r1}, px(c, 3), kGold.withAlpha(fade));
            }
            for (int i = 0; i < kBurstSparks; ++i) {
                const float seed = static_cast<float>((static_cast<int>(t->achievement) * 31 + s * 7 + i * 13) % 97) / 97.0f;
                const float ang = 2.0f * std::numbers::pi_v<float> * (static_cast<float>(i) + seed) / static_cast<float>(kBurstSparks);
                const float d = rad * (1.0f + (1.8f + seed) * f.burst);
                c.r.fillCircle({home.x + std::cos(ang) * d, home.y + std::sin(ang) * d}, px(c, 4) * fade, kFireHot.withAlpha(fade));
            }
        }

        // The card under the medal: "achievement", the name typing in, the unlock once it has.
        if (f.cardAlpha > 0.0f) {
            const float a = f.cardAlpha;
            const std::string name(info.name);
            const std::string unlock = raised                ? arcade::tierGoal(t->achievement, t->tier)
                                       : info.grantsAnything() ? std::format("unlocked: {}", arcade::unlockText(info))
                                                               : std::string();
            const std::string label = raised ? std::format("{} medal", arcade::tierName(t->tier)) : std::string("achievement");
            const float w = col.w - px(c, 40), pad = px(c, 10);
            const float labelCap = capPx(c, 14), nameCap = fitCap(name, w - px(c, 24), capPx(c, 24));
            const float unlockCap = unlock.empty() ? 0.0f : fitCap(unlock, w - px(c, 24), capPx(c, 15));
            const float h = pad + labelCap * 1.6f + nameCap * 1.4f + (unlock.empty() ? 0.0f : unlockCap * 1.6f) + pad;
            const float y = home.y + rad + px(c, 12);
            c.r.fillRect({cx - w * 0.5f, y, w, h}, colors::kBlack.withAlpha(0.88f * a));
            frame(c, {cx - w * 0.5f, y, w, h}, px(c, 2), metal.withAlpha(a));
            float ty = y + pad;
            c.r.text(label, {cx, ty}, labelCap, metal.withAlpha(a), Align::Center);
            ty += labelCap * 1.6f;
            // Typed left-anchored at the name's final position, so the letters don't slide.
            const float nameW = render::Renderer2D::textWidth(name, nameCap), nameX = cx - nameW * 0.5f;
            const auto shown = static_cast<std::size_t>(std::lround(f.typed * static_cast<float>(name.size())));
            c.r.text(std::string_view(name).substr(0, std::min(shown, name.size())), {nameX, ty}, nameCap, colors::kWhite.withAlpha(a), Align::Left);
            if (f.shine >= 0.0f) {
                const float glow = std::sin(std::numbers::pi_v<float> * f.shine);
                const float sx = nameX - nameCap + (nameW + 2.0f * nameCap) * f.shine, lean = nameCap * 0.5f;
                c.r.line({sx - lean, ty + nameCap * 1.15f}, {sx + lean, ty - nameCap * 0.15f}, nameCap * 0.45f, kFireHot.withAlpha(0.45f * glow * a));
                c.r.line({sx - lean, ty + nameCap * 1.15f}, {sx + lean, ty - nameCap * 0.15f}, nameCap * 0.14f, colors::kWhite.withAlpha(0.9f * glow * a));
            }
            ty += nameCap * 1.4f;
            if (!unlock.empty() && f.typed >= 1.0f) c.r.text(unlock, {cx, ty}, unlockCap, metal.withAlpha(a), Align::Center);
        }

        // The medal: pops in at home, turns over, then arcs up to the cup, shrinking as it goes.
        const float u = f.fly;
        const Vec2 at{home.x + (cup.x - home.x) * u, home.y + (cup.y - home.y) * u - px(c, kFlightLift) * std::sin(std::numbers::pi_v<float> * u)};
        drawMedal(c, t->achievement, at, rad * f.pop * (1.0f - kFlightShrink * u), f, f.medalAlpha, metal);
    }
}

void drawInsertCoin(const ScreenContext& c) {
    const float cx = midX(c);
    const auto& credits = c.arcade.credits();
    // An extra game picked on the extras screen: what the next start plays.
    if (const auto& extra = c.arcade.extraGame()) {
        const gameplay::ModeId mode = extra->mode;
        drawModeIcon(c, mode, {cx, areaY(c, 64)}, px(c, 40), kGold);
        textAt(c, extra->finale ? std::string("the last spin") : std::string(gameplay::modeName(mode)), cx, areaY(c, 112), 40, kGold);
        textAt(c, extra->finale ? std::string_view("ten levels from everything spindle had - and a final boss") : gameplay::modeBlurb(mode), cx,
               areaY(c, 172), 18, colors::kDim);
    }
    textAt(c, credits.freePlay() ? std::string("FREE PLAY") : std::format("CREDIT {}", credits.credits()), cx, areaY(c, 300), 80,
           colors::kWhite);
    if (credits.canJoin()) {
        promptAt(c, startPrompt(c), cx, areaY(c, 520), 44);
        if (!credits.freePlay())
            textAt(c, std::format("{} credit{} per player", credits.config().creditsPerGame, credits.config().creditsPerGame > 1 ? "s" : ""),
                   cx, areaY(c, 620), 20, colors::kDim);
    } else {
        promptAt(c, "INSERT COIN", cx, areaY(c, 520), 44);
    }
}

} // namespace spindle::menus::screens
