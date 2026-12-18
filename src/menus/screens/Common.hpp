#pragma once

// Shared pieces of the cabinet screens (internal to src/menus/screens). Everything is drawn with
// lines, circles and the stroke font; sizes are reference pixels of a 1920 x 1080 screen.

#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Boards.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/Match.hpp"
#include "menus/Screens.hpp"

namespace spindle::menus::screens {

using render::Align;
using render::Color;
using render::Rect;
using render::Vec2;
namespace colors = render::colors;
namespace geom = gameplay::geom;

inline constexpr float kTau = 2.0f * std::numbers::pi_v<float>;
inline constexpr Color kFire{1.0f, 0.56f, 0.14f, 1.0f};
inline constexpr Color kFireHot{1.0f, 0.86f, 0.5f, 1.0f};
inline constexpr Color kMissRed{1.0f, 0.45f, 0.45f, 1.0f};
inline constexpr Color kGold{1.0f, 0.82f, 0.3f, 1.0f};
// Christmas (docs/RULES.md "Christmas").
inline constexpr Color kSantaRed{0.86f, 0.13f, 0.17f, 1.0f};
inline constexpr Color kPresentRed{0.8f, 0.14f, 0.2f, 1.0f};
inline constexpr Color kHollyGreen{0.16f, 0.62f, 0.3f, 1.0f};
// Snow (the festive theme's backdrop, and the event's snow over any other theme).
inline constexpr int kSnowFlakes = 70;
inline constexpr float kSnowSpeed = 26.0f;    // reference pixels a second, before each flake's own factor
inline constexpr float kSnowSway = 14.0f;     // reference pixels side to side
inline constexpr float kSnowMinRadius = 1.2f; // reference pixels
inline constexpr float kSnowMaxRadius = 3.4f;
inline constexpr float kSnowMinAlpha = 0.12f;
inline constexpr float kSnowMaxAlpha = 0.32f;

// ------------------------------------------------------------------ basics
bool blink(double t, double period = 1.0);
float px(const ScreenContext& c, float ref);
// Text sizes: small text never drops below a readable size, and is bumped up on phones.
inline constexpr float kMinCapPx = 11.0f;
float capPx(const ScreenContext& c, float refCap);
// Darkens everything drawn so far (behind an overlay's text), or one horizontal band of it.
void scrim(const ScreenContext& c, float alpha);
void band(const ScreenContext& c, float yRef, float hRef, float alpha);
// A station's colour: white, or its accent when accent colours are on.
Color stationColor(const ScreenContext& c, int s);
bool reduceFlashes(const ScreenContext& c);
void textAt(const ScreenContext& c, std::string_view s, float x, float y, float cap, Color col, Align a = Align::Center);
float midX(const ScreenContext& c);           // centre of the station area, for full-width messages
float areaY(const ScreenContext& c, float ref);
const char* startPrompt(const ScreenContext& c); // coins on a cabinet, a tap on a phone
// The [Effects] looks as drawn now: locked ones and (with reduce flashes) lively ones fall back to 1.2's.
config::Settings::Effects drawnEffects(const ScreenContext& c);
// The start line, blinking as [Cabinet] start_prompt says (white, centred).
void promptAt(const ScreenContext& c, std::string_view s, float x, float y, float cap);
void creditLine(const ScreenContext& c);
void dividers(const ScreenContext& c);
void exitHint(const ScreenContext& c);
double ticksToSeconds(std::uint64_t from, std::uint64_t to);
float easeOut(float t);   // 0..1 -> 0..1, fast start
float easeInOut(float t); // 0..1 -> 0..1, smooth both ends
Color hsv(float hueTurns, float saturation, float value, float alpha = 1.0f);
// A circular arc from angle `from` to `to` (radians, screen convention: 0 = right, clockwise).
void arc(render::Renderer2D& r, Vec2 centre, float radius, float from, float to, float thickness, Color col);
// A turning rainbow band around a circle (the crown holder's core).
void rainbowRim(const ScreenContext& c, Vec2 centre, float radius, float thickness);
// The largest cap height at which `s` fits in `width` (never above maxCap).
float fitCap(std::string_view s, float width, float maxCap);
// Deterministic 0..1 noise for effect particles (seeded by a tick and an index), so the same moment
// always looks the same: in replays, screenshots and the self-test.
float effectNoise(std::uint64_t seed, int i);
// A little four-point glint.
void sparkle(const ScreenContext& c, Vec2 p, float radius, Color col);

// ------------------------------------------------------------------ station pieces
struct StationLook {
    Color fg = colors::kWhite;
    bool rainbow = false; // the crown holder's circle
};
// The colour of a needle or ball at `angle` on the circle (rainbow for the crown holder).
Color lookColor(const StationLook& look, float angle, double time);

void drawBall(const ScreenContext& c, Vec2 p, float radius, int number, Color fg, bool showNumber);
void drawLabelBall(const ScreenContext& c, Vec2 p, float radius, std::string_view label, Color fg); // a ball carrying a digit or letter
void drawPowerupIcon(render::Renderer2D& r, gameplay::PowerupKind kind, Vec2 c, float radius, Color col);
const char* powerupBlurb(gameplay::PowerupKind kind);
const char* powerupLabel(gameplay::PowerupKind kind);
void flame(const ScreenContext& c, Vec2 base, float w, float h, float angle, Color tint);
// Unlockable looks (arcade/Progress): the fire's colours follow "blue flames".
bool lookOn(const ScreenContext& c, arcade::Look look);
Color fireColor(const ScreenContext& c);
Color fireHotColor(const ScreenContext& c);
void decorativeCircle(const ScreenContext& c, Vec2 centre, float scale, double t);
// title: replaces "P1".."P4" (the ghost's lane says "ghost").
void drawStationHeader(const ScreenContext& c, int s, std::string_view kind, Color col, std::string_view title = {});
void drawStationStatus(const ScreenContext& c, int s, std::string_view text, Color col, float cap = 30);
// A stroke-drawn crown; `base` is the middle of its band, `size` its width in screen pixels. During the
// Christmas event it wears a Santa hat.
void drawCrown(const ScreenContext& c, Vec2 base, float size, Color col);
void drawSantaHat(const ScreenContext& c, Vec2 brim, float width, float alpha);
// Falling snow over the whole screen: `flakes` of them, col's alpha scaling each flake's own.
void drawSnow(render::Renderer2D& r, const render::ScreenLayout& l, double time, int flakes, Color col);
// Christmas: a wreath of holly around a circle (the core of a Christmas match), with ornaments.
void drawWreath(const ScreenContext& c, Vec2 centre, float radius, float alpha);
Vec2 crownSpot(const ScreenContext& c, int s); // where a station's crown sits, next to its header
// A game mode's mark, drawn with lines inside a circle of `radius` (screen pixels).
void drawModeIcon(const ScreenContext& c, gameplay::ModeId mode, Vec2 centre, float radius, Color col);
// A rectangle outline.
void frame(const ScreenContext& c, const Rect& r, float thickness, Color col);

// ------------------------------------------------------------------ screens (one file each)
void drawMatch(const ScreenContext& c, const gameplay::Match& m, bool demo);       // Field.cpp
void drawStyleHud(const ScreenContext& c, const gameplay::Match& m, int s);       // StyleHud.cpp: score, rank arc, score log
// Field.cpp: one lane as the spectator view draws it (its layout already moved into place), the circle
// fieldZoom times its usual size, with its style meter and score.
void drawWatchedLane(const ScreenContext& c, const gameplay::Match& m, int s, float fieldZoom);
void drawSpectator(const ScreenContext& c, const gameplay::Match& m);              // Spectator.cpp
void drawNetMonitor(const ScreenContext& c);                                       // NetMonitor.cpp: the overlay
void drawNetInfoButton(const ScreenContext& c);                                    // NetMonitor.cpp: phones
inline Color lerpColor(Color a, Color b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}
void drawTallyStation(const ScreenContext& c, const gameplay::Match& m, int s);    // Tally.cpp
void drawCrownLayer(const ScreenContext& c, const gameplay::Match& m);             // Tally.cpp
void drawInitialsColumn(const ScreenContext& c, int s);                            // Initials.cpp
void drawTitle(const ScreenContext& c);                                             // Attract.cpp
void drawHowTo(const ScreenContext& c);
void drawWhatsNew(const ScreenContext& c);
void drawStats(const ScreenContext& c);
void drawAchievementToasts(const ScreenContext& c);
void drawHighScores(const ScreenContext& c);
void drawInsertCoin(const ScreenContext& c);
void drawVote(const ScreenContext& c);                                              // Lobby.cpp
void drawInitialsState(const ScreenContext& c);                                     // Results.cpp
void drawGameOver(const ScreenContext& c);
void drawRematch(const ScreenContext& c);
void drawNewRecords(const ScreenContext& c);
void drawIris(const ScreenContext& c, float t); // 0..1: a circle opens onto the new screen
void drawDisconnectOverlay(const ScreenContext& c);
void drawPracticePanel(const ScreenContext& c);                                     // Practice.cpp: stats beside the circle
void drawHolidays(const ScreenContext& c);                                          // Advent.cpp: the attract loop's Christmas card
// Pages.cpp: the extras' reading pages. A board page's lines and prose inside `area`; the story card; the
// attract loop's statistics board pages (after "this machine") and its archive card.
std::vector<std::string> wrapWords(std::string_view s, float width, float cap);
void drawBoardContent(const ScreenContext& c, const arcade::BoardPage& page, const Rect& area, float alpha);
void drawStoryCard(const ScreenContext& c, const arcade::SpindleStory& s, const Rect& r, float alpha);
void drawStatsBoard(const ScreenContext& c, int index);
void drawArchiveCard(const ScreenContext& c);
void drawAdventPanel(const ScreenContext& c);                                       // Advent.cpp: the door being played, beside the circle
// Pause.cpp: a card (dark glass, a thin rim, an accent line along the top), and a touch menu's rows in
// it, sliding in `slide` seconds after the page appeared. Fills hits; returns the y under the last row.
void drawCard(const ScreenContext& c, const Rect& r, Color accent);
// A medal tier's metal: bronze, silver, gold, platinum (None draws as bronze).
Color tierColor(arcade::Tier t);
float menuRowHeight(const ScreenContext& c);
float menuRowsHeight(const ScreenContext& c, const MenuPage& page, float rowH);
float drawMenuRows(const ScreenContext& c, const MenuPage& page, float x, float w, float y, float rowH, double slide, MenuHits& hits);
// Practice.cpp: where a needle thrown now would stick, on station 1's circle (centre on screen, the
// circle's drawn rotation angle).
void drawAimGuide(const ScreenContext& c, const gameplay::Match& m, Vec2 centre, double angle, float ballPx, float needlePx);
// Online.cpp: online play's pages (the menu, a code or name, connecting; the room), what an online
// match adds (emotes, the phone emote button), the results' rows, the banner; and on the lanes of an
// online match, the label ("you", a name, a CPU's level) and the ping dot by the header.
void drawOnlineMenu(const ScreenContext& c);
void drawOnlineLobby(const ScreenContext& c);
void drawOnlineMatch(const ScreenContext& c);
void drawOnlineResults(const ScreenContext& c);
void drawOnlineBanner(const ScreenContext& c);
std::optional<std::string> onlineLaneLabel(const ScreenContext& c, int s);
void drawOnlineLaneMarks(const ScreenContext& c, int s);
void drawOnlineLaneEmotes(const ScreenContext& c, int s); // one lane's emotes (the spectator view's lanes)

} // namespace spindle::menus::screens
