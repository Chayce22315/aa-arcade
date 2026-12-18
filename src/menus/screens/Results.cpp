// The end of a match: initials for whoever made a high score table, then the results; plus the
// paused / disconnected overlays drawn over a match.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <string>

#include "arcade/CabinetEffects.hpp"
#include "arcade/DailyCode.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus::screens {

void drawInitialsState(const ScreenContext& c) {
    const gameplay::Match* m = c.arcade.match();
    const auto& lineup = c.arcade.lineup();
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto i = static_cast<std::size_t>(s);
        const auto* p = m ? &m->participant(s) : nullptr;
        if (!p || !*p) {
            drawStationHeader(c, s, "", colors::kFaint);
            continue;
        }
        const bool bot = lineup.seats[i] == players::SeatKind::Bot;
        drawStationHeader(c, s, bot ? "cpu" : "player", colors::kWhite);
        if (c.arcade.entry(s)) {
            drawInitialsColumn(c, s);
            continue;
        }
        // Everyone else: their final total, waiting quietly.
        const Vec2 centre = c.layout.circleCenter[i];
        const bool winner = m->winnerStation() == s;
        c.r.fillCircle(centre, px(c, 70), winner ? colors::kWhite : colors::kOut);
        const std::string score = std::to_string((*p)->score);
        const float cap = fitCap(score, px(c, 112), px(c, 36));
        c.r.text(score, {centre.x, centre.y - cap * 0.5f}, cap, colors::kBlack, Align::Center, cap * 0.13f);
        if (winner) drawStationStatus(c, s, "winner", colors::kWhite, 26);
    }
    if (m && m->crownHolder() >= 0) drawCrown(c, crownSpot(c, m->crownHolder()), px(c, 40), kGold);
    textAt(c, "new high score", midX(c), areaY(c, 22), 22, kGold);
}

namespace {

const char* placeName(int rank) {
    switch (rank) {
    case 1: return "1st";
    case 2: return "2nd";
    case 3: return "3rd";
    default: return "4th";
    }
}

// The match's awards: each goes to everyone sharing the best value (above zero).
std::array<std::string, gameplay::kMaxStations> awards(const gameplay::Match& m) {
    std::array<std::string, gameplay::kMaxStations> out{};
    struct Award {
        const char* name;
        int (*value)(const gameplay::Participant&);
    };
    const Award list[] = {
        {"crown king", [](const gameplay::Participant& p) { return p.crownsWon; }},
        {"best combo", [](const gameplay::Participant& p) { return p.bestCombo; }},
        {"close shaves", [](const gameplay::Participant& p) { return p.closeCalls; }},
        {"hot hands", [](const gameplay::Participant& p) { return p.ignitions; }},
    };
    for (const Award& a : list) {
        int best = 0;
        for (int s = 0; s < gameplay::kMaxStations; ++s)
            if (const auto& p = m.participant(s)) best = std::max(best, a.value(*p));
        if (best <= 0) continue;
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            const auto& p = m.participant(s);
            auto& slot = out[static_cast<std::size_t>(s)];
            if (p && slot.empty() && a.value(*p) == best) slot = std::format("{} {}", a.name, best);
        }
    }
    return out;
}

} // namespace

// Results: one card per player in their own column, with place, score and an award.
namespace {

// A fixed scramble of n as a share 0..1 (an integer hash: the looks below never touch a match's rng).
float unitHash(int n) {
    auto h = static_cast<std::uint32_t>(n) * 0x9E3779B1u + 0x7F4A7C15u;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    return static_cast<float>(h & 0xFFFFu) / 65536.0f;
}

// [Effects] victory, under the winner's column (crown is 1.2's look: the gold frame alone).
void drawVictoryUnder(const ScreenContext& c, const Rect& col, int winner) {
    const auto style = drawnEffects(c).victory;
    const float top = areaY(c, 0), floor = col.y + px(c, 660);
    const float t = static_cast<float>(c.time);
    switch (style) {
    case config::VictoryStyle::Crown: break;
    case config::VictoryStyle::Spotlight: {
        c.r.gradientRect({col.x, top, col.w, floor - top}, kGold.withAlpha(0.0f), kGold.withAlpha(0.16f));
        // The pool of light on the floor: a circle squashed flat.
        const float rx = col.w * 0.42f, ry = px(c, 26.0f);
        c.r.pushTransform(1.0f, ry / rx, {0.0f, floor * (1.0f - ry / rx)});
        c.r.fillCircle({col.x + col.w * 0.5f, floor}, rx, kGold.withAlpha(0.22f));
        c.r.popTransform();
        break;
    }
    case config::VictoryStyle::Fireworks: {
        constexpr float kBurstSeconds = 1.3f; // a new burst this often
        constexpr int kBursts = 2;            // bursts still showing at once
        constexpr int kSparks = 16;
        const int now = static_cast<int>(std::floor(t / kBurstSeconds));
        for (int b = 0; b < kBursts; ++b) {
            const int id = now - b;
            const float age = t - static_cast<float>(id) * kBurstSeconds;
            const float life = kBurstSeconds * static_cast<float>(kBursts);
            if (age < 0.0f || age >= life) continue;
            const float k = age / life;
            const Vec2 o{col.x + col.w * (0.2f + 0.6f * unitHash(id * 3)), col.y + px(c, 120.0f + 360.0f * unitHash(id * 3 + 1))};
            const Color tint = unitHash(id * 3 + 2) < 0.5f ? kGold : stationColor(c, winner);
            const float reach = px(c, 110.0f) * easeOut(std::min(1.0f, k * 2.5f));
            for (int i = 0; i < kSparks; ++i) {
                const float a = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(kSparks);
                const Vec2 d{std::cos(a), std::sin(a)};
                const float drop = px(c, 40.0f) * k * k; // sparks sink as they fade
                c.r.line({o.x + d.x * reach * 0.7f, o.y + d.y * reach * 0.7f + drop}, {o.x + d.x * reach, o.y + d.y * reach + drop}, px(c, 3.0f),
                         tint.withAlpha(1.0f - k));
            }
        }
        break;
    }
    case config::VictoryStyle::Confetti: {
        constexpr int kPieces = 44;
        const float height = floor - top;
        for (int i = 0; i < kPieces; ++i) {
            const float speed = px(c, 90.0f + 110.0f * unitHash(i * 5));
            const float y = top + std::fmod(t * speed + height * unitHash(i * 5 + 1), height);
            const float x = col.x + col.w * (0.08f + 0.84f * unitHash(i * 5 + 2)) + px(c, 10.0f) * std::sin(t * 2.0f + static_cast<float>(i));
            const float spin = t * (2.0f + 3.0f * unitHash(i * 5 + 3)) + static_cast<float>(i);
            const float half = px(c, 6.0f);
            const Vec2 d{std::cos(spin) * half, std::sin(spin) * half * 0.6f};
            const int pick = static_cast<int>(unitHash(i * 5 + 4) * 3.0f);
            const Color tint = pick == 0 ? kGold : pick == 1 ? stationColor(c, winner) : colors::kWhite;
            c.r.line({x - d.x, y - d.y}, {x + d.x, y + d.y}, px(c, 5.0f), tint.withAlpha(0.85f));
        }
        break;
    }
    }
}

// Spotlight: the other columns sit in the dark.
void drawVictoryOver(const ScreenContext& c, int winner) {
    if (drawnEffects(c).victory != config::VictoryStyle::Spotlight) return;
    for (int s = 0; s < gameplay::kMaxStations; ++s)
        if (s != winner) c.r.fillRect(c.layout.columns[static_cast<std::size_t>(s)], colors::kBlack.withAlpha(0.45f));
}

} // namespace

void drawGameOver(const ScreenContext& c) {
    const auto& res = c.arcade.lastResult();
    const gameplay::Match* m = c.arcade.match();
    scrim(c, 1.0f);
    const float cx = midX(c);
    for (int k = 1; k < 4; ++k) { // dividers below the title
        const Rect& col = c.layout.columns[static_cast<std::size_t>(k)];
        c.r.line({col.x, areaY(c, 170)}, {col.x, col.y + col.h - px(c, 30)}, 1.0f, colors::kFaint);
    }
    textAt(c, "game over", cx, areaY(c, 34), 46, colors::kWhite);
    if (!res || !m) return;
    std::string headline;
    if (res->winningTeam)
        headline = std::format("team {} wins  -  {}", *res->winningTeam + 1, gameplay::modeName(res->gameMode));
    else if (res->winner >= 0)
        headline = std::format("P{} wins  -  {}", res->winner + 1, gameplay::modeName(res->gameMode));
    else
        headline = std::format("{}  -  rounds cleared {}", gameplay::modeName(res->gameMode),
                               res->standings.empty() ? 0 : res->roundsCleared[static_cast<std::size_t>(res->standings.front())]);
    textAt(c, headline, cx, areaY(c, 100), 22, colors::kDim);
    const auto prizes = awards(*m);
    const auto end = gameplay::modeRules(res->gameMode).end;
    const int champion = res->winner >= 0 && !res->standings.empty() ? res->standings.front() : -1;
    if (champion >= 0) drawVictoryUnder(c, c.layout.columns[static_cast<std::size_t>(champion)], champion);
    for (std::size_t rank = 0; rank < res->standings.size(); ++rank) {
        const int s = res->standings[rank];
        const auto i = static_cast<std::size_t>(s);
        const Rect& col = c.layout.columns[i];
        const float x = col.x + col.w * 0.5f;
        const bool bot = res->lineup.seats[i] == players::SeatKind::Bot;
        const bool first = rank == 0 && res->winner >= 0;
        const Color hi = first ? kGold : colors::kWhite;
        textAt(c, std::format("P{}", s + 1), x, col.y + px(c, 196), 30, stationColor(c, s));
        const bots::BotController* brain = bot ? c.arcade.bot(s) : nullptr;
        const auto online = onlineLaneLabel(c, s);
        textAt(c, online ? *online : bot ? (brain ? brain->brain().name() : std::string("cpu")) : std::string("player"), x, col.y + px(c, 236), 16,
               colors::kDim);
        textAt(c, placeName(static_cast<int>(rank) + 1), x, col.y + px(c, 280), 64, hi);
        if (first) frame(c, {col.x + px(c, 24), col.y + px(c, 176), col.w - px(c, 48), px(c, 480)}, px(c, 2), kGold.withAlpha(blink(c.time, 0.8) ? 1.0f : 0.5f));
        textAt(c, std::to_string(res->scores[i]), x, col.y + px(c, 390), 46, colors::kWhite);
        textAt(c, "points", x, col.y + px(c, 448), 16, colors::kDim);
        const std::string extra = end == gameplay::MatchEnd::FirstTo ? std::format("rounds won {}", res->points[i])
                                  : end == gameplay::MatchEnd::Rounds ? std::format("crown points {}", res->points[i])
                                                                      : std::format("rounds cleared {}", res->roundsCleared[i]);
        textAt(c, extra, x, col.y + px(c, 510), 18, colors::kWhite);
        if (!prizes[i].empty()) textAt(c, prizes[i], x, col.y + px(c, 590), 20, kGold);
        // Daily: a code to share the score (a typo check, not proof).
        if (res->gameMode == gameplay::ModeId::Daily && !bot)
            if (const auto code = arcade::dailyCode(res->date, res->scores[i])) {
                textAt(c, "daily code", x, col.y + px(c, 650), 14, colors::kDim);
                const std::string shown = arcade::formatDailyCode(*code);
                c.r.text(shown, {x, col.y + px(c, 676)}, fitCap(shown, col.w - px(c, 30), capPx(c, 20)), colors::kWhite, Align::Center);
            }
    }
    if (champion >= 0) drawVictoryOver(c, champion);
}

// Rematch: the humans who played press start again within the time to play it again at once.
// "new record!" in the column of each human who set one this match, and a boss rush's clear.
void drawNewRecords(const ScreenContext& c) {
    if (const int cleared = c.arcade.bossRushCleared(); cleared > 0) {
        const float cx = midX(c);
        c.r.fillRect({0, areaY(c, 774), c.layout.width, px(c, cleared == 2 ? 92.0f : 56.0f)}, colors::kBlack.withAlpha(0.75f));
        textAt(c, "all ten bosses beaten!", cx, areaY(c, 782), 28, kFire);
        if (cleared == 2) textAt(c, "unlocked: obsidian needles + the boss slayer look", cx, areaY(c, 826), 17, kGold);
    }
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto kinds = c.arcade.newRecords(s);
        if (kinds.empty()) continue;
        const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
        const float cx = col.x + col.w * 0.5f;
        std::string what;
        for (std::size_t i = 0; i < kinds.size(); ++i) what += (i ? ", " : "") + std::string(arcade::recordName(kinds[i]));
        const float pulse = reduceFlashes(c) ? 1.0f : 0.75f + 0.25f * std::sin(static_cast<float>(c.time) * 6.0f);
        textAt(c, "new record!", cx, areaY(c, 700), 26, kGold.withAlpha(pulse));
        c.r.text(what, {cx, areaY(c, 738)}, fitCap(what, col.w - px(c, 30), capPx(c, 15)), colors::kWhite, Align::Center);
    }
}

void drawRematch(const ScreenContext& c) {
    const auto& a = c.arcade;
    if (!a.rematchOpen()) return;
    const float cx = midX(c);
    c.r.fillRect({0, areaY(c, 930), c.layout.width, px(c, 120)}, colors::kBlack.withAlpha(0.8f));
    const int left = static_cast<int>(std::ceil(a.rematchTimeLeft()));
    textAt(c, std::format("rematch?  {}", left), cx, areaY(c, 944), 30, kGold);
    promptAt(c, std::string(startPrompt(c)) + "  at your station", cx, areaY(c, 994), 18);
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        if (!a.rematchWanted(s)) continue;
        const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
        const bool in = a.rematchIn(s);
        textAt(c, in ? "in!" : "?", col.x + col.w * 0.5f, areaY(c, 880), 26, in ? kGold : colors::kDim);
    }
}

void drawDisconnectOverlay(const ScreenContext& c) {
    scrim(c, 0.88f);
    float y = 380;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        if (!c.arcade.stationWaitingForReconnect(s)) continue;
        textAt(c, std::format("P{} controller disconnected", s + 1), midX(c), areaY(c, y), 40, colors::kWhite);
        y += 80;
        textAt(c, std::format("reconnect it, press start on a free controller, or press P{} start on the keyboard", s + 1), midX(c),
               areaY(c, y), 18, colors::kDim);
        y += 70;
    }
    if (blink(c.time)) textAt(c, "paused", midX(c), areaY(c, 260), 26, colors::kWhite);
}

} // namespace spindle::menus::screens
