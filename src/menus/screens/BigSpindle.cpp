// One Big Spindle (spindle plus): the boss circle, the team's lives, the phases.

#include <algorithm>
#include <cmath>
#include <format>

#include "gameplay/BigSpindle.hpp"
#include "menus/Screens.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus {

void drawBigSpindle(const ScreenContext& c, const gameplay::big::BigMatch* match, unsigned joined) {
    using namespace screens;
    namespace turf = gameplay::turf;
    namespace big = gameplay::big;
    constexpr std::array<Color, turf::kStations> kColors{{{1.0f, 0.35f, 0.4f, 1.0f}, {0.3f, 0.7f, 1.0f, 1.0f},
                                                          {0.4f, 0.9f, 0.45f, 1.0f}, {1.0f, 0.82f, 0.3f, 1.0f}}};
    const auto colorOf = [&kColors](int i) { return kColors[static_cast<std::size_t>(i)]; };
    scrim(c, 0.92f);
    const Rect area = c.layout.area;
    const Vec2 mid{midX(c), area.y + area.h * 0.56f};
    const float k = std::min(area.w, area.h) / 1060.0f;
    const auto at = [&](double angle, double radius) {
        return Vec2{mid.x + static_cast<float>(std::cos(angle) * radius) * k, mid.y + static_cast<float>(std::sin(angle) * radius) * k};
    };

    textAt(c, "ONE BIG SPINDLE", mid.x, areaY(c, 30), 30, colors::kWhite);
    // Inside the corner that App::updateTurf treats as "leave".
    if (c.touchUi) {
        const Rect b{c.layout.width * 0.035f, c.layout.height * 0.03f, c.layout.width * 0.08f, c.layout.height * 0.10f};
        frame(c, b, px(c, 2.5f), colors::kWhite);
        textAt(c, "< BACK", b.x + b.w * 0.5f, b.y + b.h * 0.5f - capPx(c, 22) * 0.5f, 22, colors::kWhite);
    }

    if (!match) {
        c.r.ring(mid, static_cast<float>(turf::kNeedleLength) * k, 2.0f * k, colors::kFaint);
        for (int s = 0; s < turf::kStations; ++s) {
            const bool in = (joined >> s) & 1u;
            const Vec2 p = at(turf::stationAngle(s), turf::kNeedleLength);
            c.r.fillCircle(p, (in ? 34.0f : 26.0f) * k, colorOf(s).withAlpha(in ? 1.0f : 0.35f));
            textAt(c, in ? std::string("READY") : std::format("P{}", s + 1), p.x, p.y + 46 * k, 20, in ? colors::kWhite : colors::kFaint);
        }
        textAt(c, c.touchUi ? "TAP YOUR COLUMN TO JOIN" : "FIRE TO JOIN", mid.x, areaY(c, 930), 26, colors::kWhite);
        textAt(c, joined ? "START, OR ANY JOINED PLAYER FIRES AGAIN" : "FILL THE BOSS TOGETHER. CPUS HELP.", mid.x, areaY(c, 980), 18,
               colors::kWhite.withAlpha(0.7f));
        return;
    }

    const big::BigMatch& m = *match;
    const double spin = m.rotor().angle;
    const std::uint64_t now = m.now();

    // The boss: a pulsing core showing how many needles are still wanted.
    const float pulse = reduceFlashes(c) ? 0.0f : static_cast<float>(std::sin(static_cast<double>(now) / 40.0)) * 3.0f;
    c.r.ring(mid, (105.0f + pulse) * k, 5.0f * k, m.phase() == 0 ? colors::kWhite : m.phase() == 1 ? kGold : kMissRed);
    for (const big::Needle& n : m.needles()) {
        const float pop = std::max(0.0f, 1.0f - static_cast<float>(now - n.stuckAt) / 36.0f);
        const Vec2 ball = at(spin + n.angle, turf::kNeedleLength);
        c.r.line(at(spin + n.angle, turf::kCoreRadius), ball, 2.5f * k, colors::kWhite);
        c.r.fillCircle(ball, static_cast<float>(turf::kBallRadius) * k * (1.0f + 0.6f * pop), colorOf(n.owner));
    }
    c.r.fillCircle(mid, static_cast<float>(turf::kCoreRadius) * k, colors::kWhite);
    textAt(c, std::format("{}", std::max(0, m.remaining())), mid.x, mid.y - 20 * k, 40, colors::kBlack);

    for (int s = 0; s < turf::kStations; ++s) {
        const turf::Station& st = m.station(s);
        const double dir = turf::stationAngle(s);
        const bool stunned = st.crashed && now - st.crashedAt < turf::kStunTicks;
        const Vec2 home = at(dir, turf::kLaunchDistance);
        if (st.flying) {
            for (int g = 3; g >= 0; --g)
                c.r.fillCircle(at(dir, st.distance + g * 14.0), static_cast<float>(turf::kBallRadius) * k * (1.0f - 0.18f * static_cast<float>(g)),
                               colorOf(s).withAlpha(1.0f - 0.27f * static_cast<float>(g)));
        } else {
            c.r.fillCircle(home, 16.0f * k, (stunned ? kMissRed : colorOf(s)).withAlpha(now >= st.readyAt ? 1.0f : 0.35f));
        }
        textAt(c, st.human ? std::format("P{}", s + 1) : std::string("CPU"), home.x, home.y + 26 * k, 22, colorOf(s));
    }

    // Shared lives, the phase and its clock.
    for (int i = 0; i < big::kLives; ++i)
        c.r.fillCircle({mid.x + static_cast<float>(i - big::kLives / 2) * 30.0f * k, areaY(c, 95)}, 9.0f * k,
                       i < m.lives() ? kMissRed : colors::kWhite.withAlpha(0.15f));
    textAt(c, std::format("PHASE {}/{}   {}s", m.phase() + 1, big::kPhases, m.ticksLeft() / gameplay::geom::kTickRate), mid.x, areaY(c, 120), 20,
           colors::kWhite);

    if (m.over()) {
        const bool won = m.result() == big::Result::Won;
        band(c, 870, 110, 0.85f);
        textAt(c, won ? "THE BOSS IS DOWN!" : "THE BOSS WINS", mid.x, areaY(c, 890), 40, won ? kGold : kMissRed);
        textAt(c, c.touchUi ? "tap: again" : "fire: again   back: leave", mid.x, areaY(c, 945), 18, colors::kFaint);
    } else if (m.onBreak()) {
        textAt(c, std::format("PHASE {} IN {}", m.phase() + 1, m.breakTicksLeft() / gameplay::geom::kTickRate + 1), mid.x, areaY(c, 940), 32, kGold);
    }
}

} // namespace spindle::menus
