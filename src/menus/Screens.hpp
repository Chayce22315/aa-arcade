#pragma once

#include <optional>
#include <vector>

#include "arcade/AdventMenu.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/BackupMenu.hpp"
#include "arcade/EndCredits.hpp"
#include "arcade/ExtrasMenu.hpp"
#include "arcade/ChampionshipMenu.hpp"
#include "arcade/PresetsMenu.hpp"
#include "arcade/OnlinePlay.hpp"
#include "arcade/PackBrowser.hpp"
#include "arcade/PagesMenu.hpp"
#include "arcade/PauseMenu.hpp"
#include "arcade/PracticeMenu.hpp"
#include "arcade/Spectate.hpp"
#include "arcade/WatchMenu.hpp"
#include "net/NetMonitor.hpp"
#include "render/Layout.hpp"
#include "render/Renderer2D.hpp"

namespace spindle::gameplay::turf {
class TurfMatch;
}
namespace spindle::gameplay::big {
class BigMatch;
}

namespace spindle::menus {

// Where online play's pages drew their rows and keypad keys in the last frame (screen pixels), for taps.
struct OnlineHits {
    arcade::MenuHits rows;
    struct Key {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        int index = 0;
    };
    std::vector<Key> keys;
    void clear() {
        rows.clear();
        keys.clear();
    }
    std::optional<int> keyAt(float x, float y) const {
        for (const Key& k : keys)
            if (x >= k.x0 && x < k.x1 && y >= k.y0 && y < k.y1) return k.index;
        return std::nullopt;
    }
};

struct ScreenContext {
    render::Renderer2D& r;
    const render::ScreenLayout& layout;
    const arcade::ArcadeMachine& arcade;
    double time = 0.0;      // seconds since boot, for blinking and idle animation
    double subTick = 0.0;   // seconds since the last simulation tick (rotation extrapolation)
    double exitHold = 0.0;  // seconds the exit key has been held
    double exitHoldLimit = 0.0;
    SDL_Texture* flame = nullptr; // data/art/flame.png; null if it failed to load
    bool touchUi = false;         // phones and tablets: "tap" prompts instead of buttons
    const arcade::OnlinePlay* online = nullptr; // online play: its pages, and the names on the lanes
    OnlineHits* onlineHits = nullptr;           // filled by the online pages for taps
    // Watching a match (a local exhibition or record game, or an online room as a watcher): the
    // spectator view instead of the four lanes.
    const arcade::SpectatorView* spectator = nullptr;
    const net::NetMonitor* monitor = nullptr; // online: the connection monitor, while it is showing
    bool netInfoButton = false;               // phones in an online room: the monitor's button under the corner
};

// Draws the whole cabinet screen for the current arcade state (everything procedural).
void drawArcade(const ScreenContext& ctx);

// Themes and needle skins (docs/RULES.md "Themes and needle skins"), in screens/Appearance.cpp.
// The renderer's theme's backdrop, drawn right after Renderer2D::begin, and its overlay (phosphor
// scanlines), drawn last. Both are in the theme's final colours. eventSnow: the Christmas event's snow
// falls over a theme that has none of its own.
void drawThemeBackdrop(render::Renderer2D& r, const render::ScreenLayout& layout, double time, bool eventSnow = false);
void drawThemeOverlay(render::Renderer2D& r, const render::ScreenLayout& layout);
// One needle from a circle's centre to its ball at `tip`, in a skin (screen pixels). col is the plain
// needle colour; a skin's own colour replaces plain white, station accents and the crown rainbow stay.
void drawNeedle(render::Renderer2D& r, render::NeedleSkin skin, render::Vec2 centre, render::Vec2 tip, float thickness, float ballRadius,
                render::Color col);
// The pickers' live preview: a small turning circle with needles in `skin`, in the current theme.
void drawAppearancePreview(render::Renderer2D& r, render::NeedleSkin skin, render::Vec2 centre, float radius, double time, bool accentColors);

// An achievement's line-art icon inside a circle of `radius` (screen pixels), in screens/
// AchievementIcons.cpp: on the pop-up's medal, the stats page, and exported by the self-test.
void drawAchievementIcon(render::Renderer2D& r, arcade::Achievement a, render::Vec2 centre, float radius, render::Color col);

// Where a touch menu's rows were drawn in the last frame, for taps (arcade/PauseMenu.hpp).
using MenuRowHit = arcade::MenuRowHit;
using MenuHits = arcade::MenuHits;
using arcade::hitRow;

// The pause menu over the frozen match: the frame frosted behind a card of rows (screens/Pause.cpp).
void drawPaused(const ScreenContext& ctx, const arcade::PauseMenu& menu, MenuHits& hits);
// Practice mode's setup screen (screens/Practice.cpp).
void drawPracticeSetup(const ScreenContext& ctx, const arcade::PracticeMenu& menu, MenuHits& hits);
// The Christmas advent calendar (screens/Advent.cpp): hits get one entry per door (index = its slot)
// and one for the back button (index = -1).
void drawAdventCalendar(const ScreenContext& ctx, const arcade::AdventMenu& menu, MenuHits& hits);
// The extras (screens/Extras.cpp): a card of rows, the picked row's blurb below them.
void drawExtras(const ScreenContext& ctx, const arcade::ExtrasMenu& menu, MenuHits& hits);
// Custom match (screens/Extras.cpp): the presets, one preset's rules, its rings.
void drawPresets(const ScreenContext& ctx, const arcade::PresetsMenu& menu, MenuHits& hits);
// The world championship (screens/Championship.cpp): its setup, the card before each heat, the
// bracket and the champion.
void drawChampionship(const ScreenContext& ctx, const arcade::ChampionshipMenu& menu, MenuHits& hits);
// The level pack browser and the backup screen (docs/RULES.md "Level packs and share codes", "Backups").
void drawPackBrowser(const ScreenContext& ctx, const arcade::PackBrowser& menu, MenuHits& hits);
void drawBackup(const ScreenContext& ctx, const arcade::BackupMenu& menu, MenuHits& hits);
// The extras' reading pages (screens/Pages.cpp): records, statistics, the archives and your spindle
// story. capture: the story card alone, as the picture that is saved or shared.
void drawPages(const ScreenContext& ctx, const arcade::PagesMenu& menu, MenuHits& hits, bool capture = false);
// Watch (screens/Spectator.cpp): an exhibition's mode and CPUs, or a record game, to watch.
void drawWatch(const ScreenContext& ctx, const arcade::WatchMenu& menu, MenuHits& hits);
// The end credits (screens/EndCredits.cpp): the roll over black, the studio's logo, the last card.
void drawEndCredits(const ScreenContext& ctx, const arcade::EndCredits& roll);
// Turf (screens/Turf.cpp): match == nullptr draws the join page, joined = one bit per station.
void drawTurf(const ScreenContext& ctx, const gameplay::turf::TurfMatch* match, unsigned joined);
void drawBigSpindle(const ScreenContext& ctx, const gameplay::big::BigMatch* match, unsigned joined); // screens/BigSpindle.cpp

} // namespace spindle::menus
