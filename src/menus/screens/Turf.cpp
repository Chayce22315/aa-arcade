// Turf (spindle plus): the one big circle, four launchers, the ownership ring and its effects.

#include <algorithm>
#include <cmath>
#include <format>

#include "gameplay/Turf.hpp"
#include "menus/Screens.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus {

void drawTurf(const ScreenContext& c, const gameplay::turf::TurfMatch* match, unsigned joined) {
    using namespace screens;
    namespace turf = gameplay::turf;
    constexpr std::array<Color, turf::kStations> kColors{{{1.0f, 0.35f, 0.4f, 1.0f}, {0.3f, 0.7f, 1.0f, 1.0f},
                                                          {0.4f, 0.9f, 0.45f, 1.0f}, {1.0f, 0.82f, 0.3f, 1.0f}}};
    const auto colorOf = [&kColors](int i) { return kColors[static_cast<std::size_t>(i)]; };
    const auto nameOf = [](int i) { return std::format("P{}", i + 1); };
    scrim(c, 0.92f);
    const Rect area = c.layout.area;
    const Vec2 mid{midX(c), area.y + area.h * 0.52f};
    const float k = std::min(area.w, area.h) / 980.0f; // field units to pixels
    const auto at = [&](double angle, double radius) {
        return Vec2{mid.x + static_cast<float>(std::cos(angle) * radius) * k, mid.y + static_cast<float>(std::sin(angle) * radius) * k};
    };

    textAt(c, "WHO CAN TAKE UP THE WHOLE CIRCLE?", mid.x, areaY(c, 30), 30, colors::kWhite);

    // Phones: the back button. It sits inside the corner that App::updateTurf treats as "leave".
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
            textAt(c, in ? std::string("READY") : nameOf(s), p.x, p.y + 46 * k, 20, in ? colors::kWhite : colors::kFaint);
        }
        textAt(c, c.touchUi ? "TAP YOUR COLUMN TO JOIN" : "FIRE TO JOIN", mid.x, areaY(c, 930), 26, colors::kWhite);
        textAt(c, joined ? "START, OR ANY JOINED PLAYER FIRES AGAIN" : "CPUS FILL EMPTY SIDES", mid.x, areaY(c, 980), 18, colors::kWhite.withAlpha(0.7f));
        return;
    }

    const turf::TurfMatch& m = *match;
    const double spin = m.rotor().angle;
    const std::uint64_t now = m.now();
    const double step = gameplay::geom::kTwoPi / turf::kSectors;

    // The ownership ring, drawn in runs of one owner.
    c.r.ring(mid, 120.0f * k, 34.0f * k, colors::kWhite.withAlpha(0.08f));
    for (int i = 0; i < turf::kSectors;) {
        const int owner = m.ownerAt(i);
        int end = i + 1;
        while (end < turf::kSectors && m.ownerAt(end) == owner) ++end;
        if (owner != turf::kNoOwner)
            arc(c.r, mid, 120.0f * k, static_cast<float>(spin + i * step), static_cast<float>(spin + end * step), 34.0f * k, colorOf(owner));
        i = end;
    }
    c.r.fillCircle(mid, static_cast<float>(turf::kCoreRadius) * k, colors::kWhite);

    for (const turf::Needle& n : m.needles()) {
        const float age = static_cast<float>(now - n.stuckAt);
        const float pop = std::max(0.0f, 1.0f - age / 36.0f);
        const float fade = std::min(1.0f, static_cast<float>(turf::kNeedleLife - (now - n.stuckAt)) / 240.0f);
        const Vec2 ball = at(spin + n.angle, turf::kNeedleLength);
        c.r.line(at(spin + n.angle, turf::kCoreRadius), ball, 2.5f * k, colors::kWhite.withAlpha(fade));
        c.r.fillCircle(ball, static_cast<float>(turf::kBallRadius) * k * (1.0f + 0.6f * pop), colorOf(n.owner).withAlpha(fade));
    }

    // A claim's flash and ripple.
    if (!reduceFlashes(c))
        for (const turf::Claim& cl : m.claims()) {
            const float t = static_cast<float>(now - cl.tick) / 240.0f;
            const float half = static_cast<float>((turf::kClaimHalfWidth + 0.5) * step);
            const float a = static_cast<float>(spin + cl.angle);
            arc(c.r, mid, (120.0f + 60.0f * easeOut(t)) * k, a - half, a + half, 8.0f * k * (1.0f - t), colorOf(cl.owner).withAlpha(1.0f - t));
            if (cl.stolen > 0) sparkle(c, at(static_cast<double>(a), turf::kNeedleLength + 40.0 * static_cast<double>(easeOut(t))), 16.0f * k * (1.0f - t), colorOf(cl.owner));
        }

    for (int s = 0; s < turf::kStations; ++s) {
        const turf::Station& st = m.station(s);
        const double dir = turf::stationAngle(s);
        const bool stunned = st.crashed && now - st.crashedAt < turf::kStunTicks;
        Vec2 home = at(dir, turf::kLaunchDistance);
        if (stunned && !reduceFlashes(c)) {
            const float shake = 8.0f * k * (1.0f - static_cast<float>(now - st.crashedAt) / turf::kStunTicks);
            home.x += (now / 4 % 2 ? shake : -shake);
        }
        if (st.flying) {
            // a short trail behind the needle
            for (int g = 3; g >= 0; --g)
                c.r.fillCircle(at(dir, st.distance + g * 14.0), static_cast<float>(turf::kBallRadius) * k * (1.0f - 0.18f * static_cast<float>(g)),
                               colorOf(s).withAlpha(1.0f - 0.27f * static_cast<float>(g)));
        } else {
            const bool ready = now >= st.readyAt;
            c.r.fillCircle(home, 16.0f * k, (stunned ? kMissRed : colorOf(s)).withAlpha(ready ? 1.0f : 0.35f));
        }
        const std::string label = std::format("{} {}%", st.human ? nameOf(s) : std::string("CPU"), m.owned(s) * 100 / turf::kSectors);
        textAt(c, label, home.x, home.y + 26 * k, 22, colorOf(s));
    }

    if (m.counting()) {
        const auto left = (turf::kCountdownTicks - now) / gameplay::geom::kTickRate + 1;
        textAt(c, std::format("{}", left), mid.x, mid.y - 24 * k, 48, colors::kBlack);
    } else if (!m.over()) {
        const auto seconds = m.ticksLeft() / gameplay::geom::kTickRate;
        textAt(c, std::format("{}", seconds), mid.x, mid.y - 14 * k, 28, colors::kBlack);
    } else {
        const int w = m.winner();
        const std::string line = w == turf::kNoOwner ? std::string("TIE!")
                                 : std::format("{} TAKES THE CIRCLE", m.station(w).human ? nameOf(w) : std::string("CPU"));
        band(c, 870, 110, 0.85f);
        textAt(c, line, mid.x, areaY(c, 890), 40, w == turf::kNoOwner ? colors::kWhite : colorOf(w));
        textAt(c, c.touchUi ? "tap: again   back: leave" : "fire: again   back: leave", mid.x, areaY(c, 945), 18, colors::kFaint);
    }
}

} // namespace spindle::menus
