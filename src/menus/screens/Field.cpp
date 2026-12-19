// The match: four columns, each with its circle, queue, fire meter and status line.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>

#include "arcade/CabinetEffects.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus::screens {
namespace {

constexpr Color kJunk{1.0f, 0.5f, 0.22f, 1.0f};
constexpr Color kBoss{1.0f, 0.32f, 0.5f, 1.0f}; // boss rounds
constexpr float kBlindShow = 0.5f, kBlindFade = 0.3f; // seconds a needle shows, then fades, in a blind round

std::string clockText(double seconds) {
    const int s = static_cast<int>(std::ceil(std::max(0.0, seconds)));
    return std::format("{}:{:02}", s / 60, s % 60);
}

// The line across the top: the mode, its clock or count, and the round intro while players get ready.
void drawModeBanner(const ScreenContext& c, const gameplay::Match& m, bool demo) {
    const auto& mode = m.mode();
    const float cx = midX(c);
    std::string line(gameplay::modeName(mode.id));
    switch (mode.id) {
    case gameplay::ModeId::Race: line += std::format("  first to {}", mode.target); break;
    case gameplay::ModeId::Crown: line += std::format("  round {} of {}", std::min(mode.target, m.roundsPlayed() + 1), mode.target); break;
    case gameplay::ModeId::Daily: line += std::format("  {}", c.arcade.highScores().today()); break;
    case gameplay::ModeId::OneShot: line += "  one try"; break;
    case gameplay::ModeId::Bounty: line += std::format("  first to {},{:03}", mode.target / 1000, mode.target % 1000); break;
    case gameplay::ModeId::Gauntlet: line += std::format("  stage {} of {}", std::min(m.round(), mode.target), mode.target); break;
    case gameplay::ModeId::Infinite: line += std::format("  round {}", m.round()); break;
    case gameplay::ModeId::BossRush: line += std::format("  {} of {}", std::min(m.round(), mode.target), mode.target); break;
    default: break;
    }
    if (!demo && mode.levelPack && c.arcade.extraGame() && c.arcade.extraGame()->finale)
        line = std::format("the last spin  stage {} of {}", std::min(m.round(), mode.target), mode.target);
    if (demo) line = (c.arcade.showingReplay() ? "replay  " : "demo  ") + line;
    if (m.suddenDeath()) line = "sudden death";
    if (m.phase() == gameplay::MatchPhase::Ready) {
        textAt(c, std::format("round {}", m.round()), cx, areaY(c, 4), 30, colors::kWhite);
        if (m.bossRound()) {
            // The boss banner slams in and throbs.
            const float k = easeOut(static_cast<float>(std::min(1.0, m.phaseTime() / 0.35)));
            const float throb = 1.0f + 0.06f * std::sin(static_cast<float>(m.phaseTime()) * 12.0f);
            textAt(c, "boss round  x2", cx, areaY(c, 42), 24.0f * (1.6f - 0.6f * k) * throb, kBoss.withAlpha(k));
        } else if (m.mutator() != gameplay::Mutator::None) {
            textAt(c, gameplay::mutatorName(m.mutator()), cx, areaY(c, 44), 18, kGold);
        }
    } else if (mode.end == gameplay::MatchEnd::Clock) {
        const double left = m.clockLeft();
        textAt(c, clockText(left), cx, areaY(c, 6), 30, left <= 10.0 ? kMissRed : colors::kWhite);
    } else {
        textAt(c, line, cx, areaY(c, 22), m.suddenDeath() ? 20.0f : 15.0f, m.suddenDeath() ? colors::kWhite : colors::kDim);
    }
    if (m.phase() == gameplay::MatchPhase::Playing && m.mutator() != gameplay::Mutator::None)
        textAt(c, gameplay::mutatorName(m.mutator()), cx, areaY(c, 44), 14, kGold.withAlpha(0.7f));
    if (m.phase() == gameplay::MatchPhase::Playing && m.bossRound()) textAt(c, "boss round  x2", cx, areaY(c, 44), 15, kBoss.withAlpha(0.85f));
}

// Under a station's header: race wins, crown points or its team.
void drawModeCounts(const ScreenContext& c, const gameplay::Match& m, int s) {
    const auto& mode = m.mode();
    const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
    const auto& p = *m.participant(s);
    // Under the tries on the right: the left strip belongs to the style meter.
    if (mode.end == gameplay::MatchEnd::FirstTo) {
        for (int k = 0; k < mode.target; ++k) {
            const Vec2 pt{col.x + col.w - px(c, 46 + 22.0f * static_cast<float>(k)), col.y + px(c, 140)};
            if (k < p.raceWins) c.r.fillCircle(pt, px(c, 7), kGold);
            else c.r.ring(pt, px(c, 7), px(c, 1.6f), colors::kOut);
        }
    } else if (mode.end == gameplay::MatchEnd::Rounds) {
        textAt(c, std::format("crown points {}", p.crownPoints), col.x + col.w - px(c, 24), col.y + px(c, 130), 14, kGold, Align::Right);
    }
}

// 0..1 strength of the "on fire" look: quick flare-up, steady, then dying down over the last moments.
float fireStrength(const gameplay::Playfield& f, std::uint64_t now) {
    if (f.fireUntilTick() == 0 || now < f.fireStartTick()) return 0.0f;
    const double since = ticksToSeconds(f.fireStartTick(), now);
    const double left = f.onFire(now) ? ticksToSeconds(now, f.fireUntilTick()) : -ticksToSeconds(f.fireUntilTick(), now);
    if (left < -0.3) return 0.0f;
    const double in = std::min(1.0, since / 0.12);
    const double out = std::clamp((left + 0.3) / 0.5, 0.0, 1.0);
    return static_cast<float>(std::min(in, out));
}

// The meter: the flame image, grey when empty, filling in colour from the bottom as the combo grows.
// While on fire it is full and burns down with the time left.
void drawFireMeter(const ScreenContext& c, int s, const gameplay::Playfield& f, std::uint64_t now) {
    if (!f.config().fireEnabled) return;
    const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
    const float w = px(c, 46), h = px(c, 92);
    const Vec2 base{col.x + px(c, 64), col.y + px(c, 1012)};
    const bool burning = f.onFire(now);
    double fill = f.comboFill();
    if (burning) {
        const double total = ticksToSeconds(f.fireStartTick(), f.fireUntilTick());
        fill = total > 0.0 ? ticksToSeconds(now, f.fireUntilTick()) / total : 0.0;
    }
    const float flick = burning ? 1.0f + 0.06f * std::sin(static_cast<float>(c.time) * 31.0f) : 1.0f;
    if (c.flame && !lookOn(c, arcade::Look::BlueFlames)) {
        c.r.sprite(c.flame, {base.x, base.y - h * 0.5f}, w, h, 0.0f, Color{0.5f, 0.5f, 0.5f, 0.42f});
        if (fill > 0.0) {
            const float fh = h * static_cast<float>(fill);
            const Color tint = burning ? kFireHot : colors::kWhite;
            c.r.sprite(c.flame, {base.x, base.y - fh * 0.5f * flick}, w * flick, fh * flick, 0.0f, tint,
                       Rect{0.0f, 1.0f - static_cast<float>(fill), 1.0f, static_cast<float>(fill)});
        }
    } else {
        c.r.ring({base.x, base.y - h * 0.45f}, w * 0.42f, px(c, 1.5f), colors::kDim);
        if (fill > 0.0) c.r.fillCircle({base.x, base.y - h * 0.45f}, w * 0.42f * static_cast<float>(fill), fireColor(c));
    }
    if (burning) {
        c.r.text("fire", {base.x + px(c, 34), base.y - px(c, 56)}, capPx(c, 22), fireColor(c));
    } else if (f.combo() > 0) {
        c.r.text(std::format("x{}", f.combo()), {base.x + px(c, 34), base.y - px(c, 56)}, capPx(c, 22), colors::kWhite);
        // The chain: a bar that runs out if the next needle is too slow.
        const int left = f.chainTicksLeft(now);
        const int window = std::max(1, f.config().chainWindowTicks);
        const float bw = px(c, 48) * static_cast<float>(std::clamp(static_cast<double>(left) / window, 0.0, 1.0));
        c.r.fillRect({base.x + px(c, 34), base.y - px(c, 22), bw, px(c, 3)}, colors::kDim);
    }
}

// An X over a ball that touched (so a fail never relies on red alone).
void cross(const ScreenContext& c, Vec2 p, float r) {
    const float k = r * 0.62f, t = std::max(1.5f, r * 0.28f);
    c.r.line({p.x - k, p.y - k}, {p.x + k, p.y + k}, t, colors::kBlack);
    c.r.line({p.x - k, p.y + k}, {p.x + k, p.y - k}, t, colors::kBlack);
}

void drawField(const ScreenContext& c, int s, const gameplay::Match& m, const StationLook& look, Vec2 shake) {
    const gameplay::Playfield& f = m.field(s);
    const Vec2 centre{c.layout.circleCenter[static_cast<std::size_t>(s)].x + shake.x, c.layout.circleCenter[static_cast<std::size_t>(s)].y + shake.y};
    const auto& rotor = m.rotor().state();
    double angle = rotor.angle;
    if (m.phase() == gameplay::MatchPhase::Playing && !m.paused() && f.status() == gameplay::FieldStatus::Playing)
        angle += rotor.speed * std::min(c.subTick, geom::kTickSeconds);
    const Color fg = look.fg;
    const float needle = px(c, 2.2f);
    const float L = static_cast<float>(f.config().needleLength > 0 ? f.config().needleLength : geom::kNeedleLength);

    const float ball = static_cast<float>(f.ballRadius() > 0.0 ? f.ballRadius() : geom::kBallRadius);
    const auto onCircle = [&](double rel) {
        const double a = rel + angle;
        return Vec2{centre.x + px(c, L) * static_cast<float>(std::cos(a)), centre.y + px(c, L) * static_cast<float>(std::sin(a))};
    };
    const std::uint64_t now = m.tickCount();
    const float core = px(c, static_cast<float>(geom::kCoreRadius));

    // On fire: the whole circle burns, flames standing out of the rim and around the core.
    if (const float heat = fireStrength(f, now); heat > 0.0f) {
        const float t = static_cast<float>(c.time);
        constexpr int kRim = 18, kCore = 9;
        for (int i = 0; i < kRim; ++i) {
            const float a = static_cast<float>(angle) + kTau * static_cast<float>(i) / kRim;
            const float flick = 0.75f + 0.25f * std::sin(t * 17.0f + static_cast<float>(i) * 2.3f);
            const float r = px(c, L + ball * 0.6f);
            flame(c, {centre.x + r * std::cos(a), centre.y + r * std::sin(a)}, px(c, 30) * heat, px(c, 58) * heat * flick,
                  a + std::numbers::pi_v<float> * 0.5f, colors::kWhite.withAlpha(heat));
        }
        for (int i = 0; i < kCore; ++i) {
            const float a = -static_cast<float>(angle) * 0.5f + kTau * static_cast<float>(i) / kCore;
            const float flick = 0.7f + 0.3f * std::sin(t * 21.0f + static_cast<float>(i) * 1.7f);
            flame(c, {centre.x + core * 0.8f * std::cos(a), centre.y + core * 0.8f * std::sin(a)}, px(c, 34) * heat,
                  px(c, 50) * heat * flick, a + std::numbers::pi_v<float> * 0.5f, colors::kWhite.withAlpha(heat));
        }
        // Embers drifting up off the rim, each on its own loop (on the match clock, so they replay the same).
        const double mt = static_cast<double>(now) * geom::kTickSeconds;
        constexpr int kEmbers = 14;
        constexpr double kLife = 1.1;
        for (int i = 0; i < kEmbers; ++i) {
            const double cyc = (mt + static_cast<double>(effectNoise(0xE3B, i)) * kLife) / kLife;
            const auto n = static_cast<std::uint64_t>(std::floor(cyc));
            const float u = static_cast<float>(cyc - std::floor(cyc));
            const float a = kTau * effectNoise(n, i);
            const float r0 = px(c, L + ball);
            const float sway = px(c, 10.0f) * std::sin(u * 9.0f + static_cast<float>(i));
            const Vec2 p{centre.x + r0 * std::cos(a) + sway, centre.y + r0 * std::sin(a) - px(c, 120.0f) * u};
            c.r.fillCircle(p, px(c, 2.4f * (1.0f - u) + 0.8f), (i % 3 == 0 ? kGold : fireHotColor(c)).withAlpha(heat * (1.0f - u)));
        }
    }

    // A boss round: a slow red pulse around every circle.
    if (m.bossRound()) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(static_cast<double>(now) * geom::kTickSeconds) * 4.0f);
        c.r.ring(centre, px(c, L + ball * 2.6f), px(c, 3.0f), kBoss.withAlpha(0.25f + 0.25f * pulse));
    }
    // Powerup rings still to be taken, turning with the circle.
    for (const auto& ring : f.pickups())
        if (!ring.claimed)
            drawPowerupIcon(c.r, ring.pickup.kind, onCircle(ring.pickup.angle), px(c, static_cast<float>(geom::kBallRadius) * 1.05f),
                            fg.withAlpha(0.9f));

    if (s == 0 && c.arcade.practicing() && c.arcade.practice().aimGuide) drawAimGuide(c, m, centre, angle, px(c, ball), needle);

    const auto& attached = f.attached();
    const bool blind = m.mutator() == gameplay::Mutator::Blind && m.phase() == gameplay::MatchPhase::Playing;
    for (std::size_t i = 0; i < attached.size(); ++i) {
        const Vec2 p = onCircle(attached[i].angle);
        const bool hit = f.status() == gameplay::FieldStatus::Failed && f.conflictAttached() && *f.conflictAttached() == i;
        Color col = hit ? Color{1.0f, 0.35f, 0.35f, 1.0f} : lookColor(look, static_cast<float>(attached[i].angle + angle), c.time);
        if (!hit && attached[i].junk) col = kJunk.withAlpha(col.a); // sabotage: sent by a rival
        if (blind && !hit && !attached[i].preplaced) {
            // Blind: a needle shows for a moment after it sticks, then fades away.
            const float age = static_cast<float>(ticksToSeconds(attached[i].tick, now));
            const float a = std::clamp(1.0f - (age - kBlindShow) / kBlindFade, 0.0f, 1.0f);
            if (a <= 0.0f) continue;
            col = col.withAlpha(col.a * a);
        }
        // The cabinet's needle skin; the needle that was hit and a rival's junk stay classic.
        drawNeedle(c.r, hit || attached[i].junk ? render::NeedleSkin::Classic : c.arcade.needleSkin(), centre, p, needle, px(c, ball), col);
        if (hit) cross(c, p, px(c, ball));
    }
    // A needle just stuck: sparks fly off its ball, and a ripple runs round the core for the newest one.
    float ripple = -1.0f;
    for (const gameplay::AttachedNeedle& a : attached) {
        if (a.preplaced || a.tick == 0 || now < a.tick) continue;
        const float age = static_cast<float>(ticksToSeconds(a.tick, now));
        if (age >= 0.35f) continue;
        const float k = age / 0.35f;
        ripple = ripple < 0.0f ? k : std::min(ripple, k);
        const Vec2 p = onCircle(a.angle);
        const float out = static_cast<float>(a.angle + angle);
        for (int i = 0; i < 6; ++i) {
            const float dir = out + (effectNoise(a.tick, i) - 0.5f) * 1.8f;
            const float d = px(c, ball * (1.0f + (1.2f + 3.5f * effectNoise(a.tick, i + 7)) * easeOut(k)));
            c.r.fillCircle({p.x + std::cos(dir) * d, p.y + std::sin(dir) * d}, px(c, 2.2f * (1.0f - k) + 0.6f),
                           (i % 2 ? kGold : colors::kWhite).withAlpha(1.0f - k));
        }
    }
    // A close call: a gold arc between the new needle and the one it nearly touched, with a glint.
    if (const gameplay::CloseCallMark& cc = f.lastCloseCall(); cc.tick > 0 && now >= cc.tick) {
        const float age = static_cast<float>(ticksToSeconds(cc.tick, now));
        if (age < 0.6f) {
            const float k = age / 0.6f;
            const float a0 = static_cast<float>(cc.angle + angle);
            const float span = std::remainder(static_cast<float>(cc.neighbour - cc.angle), kTau);
            arc(c.r, centre, px(c, L), a0, a0 + span, px(c, 3.0f * (1.0f - k) + 1.0f), kGold.withAlpha(1.0f - k));
            const float mid = a0 + span * 0.5f;
            const float rr = px(c, L + ball * 2.2f);
            sparkle(c, {centre.x + rr * std::cos(mid), centre.y + rr * std::sin(mid)}, px(c, 10.0f * (1.0f - k) + 3.0f), kGold.withAlpha(1.0f - k));
        }
    }
    // Burnt needles flare up and vanish where they were.
    for (const gameplay::BurnMark& b : f.burns()) {
        const double since = ticksToSeconds(b.tick, now);
        if (now < b.tick || since >= 0.45) continue;
        const float k = static_cast<float>(since / 0.45);
        const Vec2 p = onCircle(b.angle);
        const float a = static_cast<float>(b.angle + angle) + std::numbers::pi_v<float> * 0.5f;
        flame(c, p, px(c, 34) * (1.0f + k), px(c, 60) * (0.6f + k), a, colors::kWhite.withAlpha(1.0f - k));
        c.r.ring(p, px(c, ball * (1.0f + 2.2f * k)), px(c, 2.0f), fireColor(c).withAlpha(1.0f - k));
    }
    for (std::size_t i = 0; i < f.flying().size(); ++i) {
        const auto& fl = f.flying()[i];
        const Vec2 p{centre.x, centre.y + px(c, static_cast<float>(fl.distance))};
        const bool hit = f.status() == gameplay::FieldStatus::Failed && f.conflictFlying() && *f.conflictFlying() == i;
        if (fl.fire && !lookOn(c, arcade::Look::Trails)) { // a hot streak back towards the launcher
            const float len = px(c, static_cast<float>(std::min(static_cast<double>(ball) * 9.0, geom::kLaunchDistance - fl.distance)));
            for (int k = 0; k < 3; ++k)
                c.r.line(p, {p.x, p.y + len * (1.0f - 0.25f * static_cast<float>(k))}, px(c, ball * (1.4f - 0.4f * static_cast<float>(k))),
                         fireHotColor(c).withAlpha(0.18f + 0.12f * static_cast<float>(k)));
        }
        if (fl.fire) flame(c, p, px(c, ball * 2.6f), px(c, ball * 5.5f), std::numbers::pi_v<float>, colors::kWhite);
        if (fl.ghost) c.r.ring(p, px(c, ball * 1.7f), px(c, 1.5f), fg.withAlpha(0.5f));
        if (lookOn(c, arcade::Look::Trails)) // a comet tail back towards the launcher
            for (int k = 1; k <= 5; ++k) {
                const float back = static_cast<float>(k) * ball * 1.15f;
                if (fl.distance + static_cast<double>(back) > geom::kLaunchDistance) break;
                c.r.fillCircle({p.x, p.y + px(c, back)}, px(c, ball * (1.0f - 0.14f * static_cast<float>(k))),
                               (fl.fire ? fireHotColor(c) : fg).withAlpha(0.42f - 0.07f * static_cast<float>(k)));
            }
        drawBall(c, p, ball, fl.number, hit ? Color{1.0f, 0.35f, 0.35f, 1.0f} : fl.fire ? fireHotColor(c) : fl.ghost ? fg.withAlpha(0.45f) : fg, !hit);
        if (hit) cross(c, p, px(c, ball));
    }
    // A miss: the two balls that touched burst into shards that tumble and fall away.
    if (f.status() == gameplay::FieldStatus::Failed && f.failReason() == gameplay::FailReason::Collision && now >= f.failTick()) {
        const float age = static_cast<float>(ticksToSeconds(f.failTick(), now));
        if (age < 0.7f) {
            std::array<Vec2, 2> from{};
            int n = 0;
            if (f.conflictAttached() && *f.conflictAttached() < attached.size()) from[static_cast<std::size_t>(n++)] = onCircle(attached[*f.conflictAttached()].angle);
            if (f.conflictFlying() && *f.conflictFlying() < f.flying().size())
                from[static_cast<std::size_t>(n++)] = {centre.x, centre.y + px(c, static_cast<float>(f.flying()[*f.conflictFlying()].distance))};
            const float k = age / 0.7f, g = px(c, 700.0f);
            for (int b = 0; b < n; ++b) {
                const std::uint64_t seed = f.failTick() * 4 + static_cast<std::uint64_t>(b);
                const Vec2 o = from[static_cast<std::size_t>(b)];
                for (int i = 0; i < 9; ++i) {
                    const float dir = kTau * (static_cast<float>(i) + effectNoise(seed, i)) / 9.0f;
                    const float speed = px(c, 80.0f + 100.0f * effectNoise(seed, i + 20));
                    const Vec2 p{o.x + std::cos(dir) * speed * age, o.y + std::sin(dir) * speed * age + 0.5f * g * age * age};
                    const float spin = dir + age * (6.0f + 8.0f * effectNoise(seed, i + 40));
                    const float len = px(c, ball * (0.4f + 0.6f * effectNoise(seed, i + 60)));
                    const Vec2 d{std::cos(spin) * len, std::sin(spin) * len};
                    c.r.line({p.x - d.x, p.y - d.y}, {p.x + d.x, p.y + d.y}, px(c, 2.0f), (i % 2 ? kMissRed : colors::kWhite).withAlpha(1.0f - k));
                }
            }
        }
    }
    // Waiting needles: the next one sits at the launcher, the rest queue below it.
    const int left = f.needlesLeft();
    const int shown = std::min(left, 10);
    // Launched now, it would be a fire needle (or a ghost, when a ghost ring is armed).
    const Color next = f.onFire(now) ? fireHotColor(c) : f.ghostArmed() ? fg.withAlpha(0.45f) : fg;
    for (int k = 0; k < shown; ++k) {
        const float y = static_cast<float>(geom::kLaunchDistance + geom::kQueueSpacing * k);
        const Color col = k == 0 ? next : fg.withAlpha(std::max(0.25f, 1.0f - 0.07f * static_cast<float>(k)));
        if (k == 0 && f.ghostArmed() && !f.onFire(now)) c.r.ring({centre.x, centre.y + px(c, y)}, px(c, ball * 1.7f), px(c, 1.5f), fg.withAlpha(0.5f));
        drawBall(c, {centre.x, centre.y + px(c, y)}, ball, left - k, col, true);
    }
    // Magnet armed: two little poles either side of the launcher. Twin armed: a ghost ball where the twin
    // will stick, at the top of the circle opposite the landing spot.
    if (left > 0 && f.magnetArmed()) {
        const float y = centre.y + px(c, static_cast<float>(geom::kLaunchDistance));
        for (float side : {-1.0f, 1.0f}) c.r.fillRect({centre.x + side * px(c, ball * 2.0f) - px(c, 2.5f), y - px(c, ball), px(c, 5.0f), px(c, ball * 2.0f)}, fg.withAlpha(0.7f));
    }
    if (left > 0 && f.twinArmed()) c.r.ring({centre.x, centre.y - px(c, L)}, px(c, ball), px(c, 1.6f), fg.withAlpha(0.55f));
    // Christmas: a holly wreath with ornaments around the core of a Christmas match.
    if (m.config().christmas) drawWreath(c, centre, core + px(c, 6.0f), 1.0f);
    // The boss slayer look: embers drifting up and out around the core, each on its own slow cycle.
    if (lookOn(c, arcade::Look::BossSlayer)) {
        constexpr int kEmbers = 14;
        const float t = static_cast<float>(c.time);
        for (int i = 0; i < kEmbers; ++i) {
            const float seed = static_cast<float>((i * 37) % 23) / 23.0f;
            const float life = std::fmod(t * (0.35f + 0.25f * seed) + seed, 1.0f); // 0 born at the core, 1 gone
            const float a = kTau * (static_cast<float>(i) + seed) / kEmbers + 0.4f * std::sin(t * 0.7f + static_cast<float>(i));
            const float r = core + px(c, 8.0f + 46.0f * life);
            const Vec2 p{centre.x + r * std::cos(a), centre.y + r * std::sin(a) - px(c, 18.0f) * life};
            const float glow = reduceFlashes(c) ? 0.6f : 0.65f + 0.35f * std::sin(t * 9.0f + static_cast<float>(i) * 1.7f);
            const float fade = std::sin(std::numbers::pi_v<float> * life);
            c.r.fillCircle(p, px(c, 4.0f) * (1.0f - 0.5f * life), kFire.withAlpha(0.35f * fade * glow));
            c.r.fillCircle(p, px(c, 1.8f) * (1.0f - 0.4f * life), kFireHot.withAlpha(0.9f * fade * glow));
        }
    }
    // Gold: a gold halo around the core that shrinks away with the time left.
    if (f.gold(now)) {
        const double goldLeft = ticksToSeconds(now, f.goldUntilTick());
        const float k = static_cast<float>(std::clamp(goldLeft / gameplay::powerup::kGoldSeconds, 0.0, 1.0));
        c.r.ring(centre, core + px(c, 14.0f + 10.0f * k), px(c, 2.5f), kGold.withAlpha(0.35f + 0.65f * k));
    }
    // Shield: a halo around the core while armed, a burst when it saves a needle.
    if (f.shieldArmed()) c.r.ring(centre, core + px(c, 9), px(c, 2.2f), fg);
    if (f.shieldBreakTick() > 0 && now >= f.shieldBreakTick()) {
        const double since = static_cast<double>(now - f.shieldBreakTick()) * geom::kTickSeconds;
        if (since < 0.45) {
            const float k = static_cast<float>(since / 0.45);
            c.r.ring(centre, core + px(c, 9.0f + 40.0f * k), px(c, 2.2f), fg.withAlpha(1.0f - k));
        }
    }
    // Core with the round number (rainbow for the crown holder), and the ripple of the latest needle.
    c.r.fillCircle(centre, core, fg);
    if (ripple >= 0.0f) c.r.ring(centre, core + px(c, 3.0f + 20.0f * easeOut(ripple)), px(c, 2.0f), fg.withAlpha(0.6f * (1.0f - ripple)));
    if (look.rainbow) rainbowRim(c, centre, core - px(c, 3), px(c, 7));
    const std::string round = std::to_string(m.round());
    const float cap = px(c, round.size() > 2 ? 22.0f : 28.0f);
    c.r.text(round, {centre.x, centre.y - cap * 0.5f}, cap, colors::kBlack, Align::Center, cap * 0.12f);
}

// Tries as little needles hanging from the top-right corner; the one just lost pops.
void drawTries(const ScreenContext& c, int s, const gameplay::Participant& p, int maxTries, std::uint64_t now) {
    const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
    const float r = px(c, 8);
    const double sinceLost = p.tryLostTick > 0 ? ticksToSeconds(p.tryLostTick, now) : 99.0;
    for (int i = 0; i < maxTries; ++i) {
        const Vec2 ballAt{col.x + col.w - px(c, 46) - px(c, 28) * static_cast<float>(i), col.y + px(c, 100)};
        const Vec2 top{ballAt.x, ballAt.y - px(c, 22)};
        if (i < p.tries) {
            c.r.line(top, ballAt, px(c, 2), colors::kWhite);
            c.r.fillCircle(ballAt, r, colors::kWhite);
        } else {
            c.r.ring(ballAt, r, px(c, 1.6f), colors::kOut);
            if (i == p.tries && sinceLost < 0.5) {
                const float k = static_cast<float>(sinceLost / 0.5);
                c.r.ring(ballAt, r * (1.0f + 2.5f * k), px(c, 2), kMissRed.withAlpha(1.0f - k));
            }
        }
    }
}

} // namespace

// One station's lane: header, tries, the circle and everything around it.
// ghostName: this is the ghost's lane (the record's holder), headed "ghost" and their name.
// fieldZoom: the circle is drawn this much bigger again (the spectator view's lane in focus).
static void drawLane(const ScreenContext& c, const gameplay::Match& m, int s, bool demo, std::string_view ghostName = {}, float fieldZoom = 1.0f) {
    const auto& lineup = c.arcade.lineup();
    const std::uint64_t now = m.tickCount();
    const bool tally = m.phase() == gameplay::MatchPhase::Tally;

    const auto& p = m.participant(s);
    const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
    if (!p) {
        drawStationHeader(c, s, "", colors::kFaint);
        textAt(c, "-", c.layout.circleCenter[static_cast<std::size_t>(s)].x, col.y + px(c, 380), 30, colors::kFaint);
        return;
    }
    const gameplay::Playfield& f = m.field(s);
    const bool out = p->eliminated && !m.stationInRound(s);
    const bool bot = lineup.seats[static_cast<std::size_t>(s)] == players::SeatKind::Bot;
    // A knocked-out player with a high score shoots their initials here while the others play on.
    if (!demo && out && c.arcade.entry(s) && !(tally && m.tallied(s))) {
        drawStationHeader(c, s, "player", colors::kWhite);
        drawInitialsColumn(c, s);
        return;
    }
    // Fail: the column glows dark red and fades, and only this column gives a short shake (the
    // shared circle never stutters).
    Vec2 shake{0.0f, 0.0f};
    if (!tally && f.status() == gameplay::FieldStatus::Failed && f.failReason() != gameplay::FailReason::Clock && now >= f.failTick()) {
        const double since = static_cast<double>(now - f.failTick()) * geom::kTickSeconds;
        if (since < 0.6) {
            const float a = static_cast<float>(1.0 - since / 0.6);
            c.r.fillRect(col, colors::kFail.withAlpha(reduceFlashes(c) ? a * 0.3f : a));
        }
        if (since < 0.3 && !reduceFlashes(c)) {
            const float k = static_cast<float>(1.0 - since / 0.3);
            shake.x = std::sin(static_cast<float>(since) * 90.0f) * px(c, 9) * k;
        }
    }
    StationLook look;
    look.fg = stationColor(c, s);
    if (out) look.fg = colors::kOut;
    look.rainbow = !out && m.crownHolder() == s && !tally;
    const bots::BotController* brain = bot ? c.arcade.bot(s) : nullptr;
    std::string kind = bot ? (brain ? brain->brain().name() : std::string("cpu")) : "player";
    if (const auto online = onlineLaneLabel(c, s)) kind = *online; // "you", a name, a CPU's level
    if (p->team >= 0) kind += std::format("  team {}", p->team + 1);
    if (!ghostName.empty()) kind = std::string(ghostName);
    // A championship heat: the entrant's name under the station (and the CPU's skill after it).
    if (const std::string_view entrant = demo ? std::string_view{} : c.arcade.heatName(s); !entrant.empty())
        kind = bot ? std::format("{}  ({})", entrant, kind) : std::string(entrant);
    drawStationHeader(c, s, kind, out ? colors::kOut : colors::kWhite, ghostName.empty() ? std::string_view{} : std::string_view("ghost"));
    drawOnlineLaneMarks(c, s);
    if (m.mode().knockouts || m.mode().teams) drawTries(c, s, *p, m.maxTries(), now);
    drawModeCounts(c, m, s);
    if (tally && m.tallied(s)) {
        drawTallyStation(c, m, s);
        return;
    }
    if (out) {
        drawStationStatus(c, s, "out", colors::kOut);
        const Vec2 centre = c.layout.circleCenter[static_cast<std::size_t>(s)];
        c.r.fillCircle(centre, px(c, static_cast<float>(geom::kCoreRadius)), colors::kOut);
        textAt(c, std::to_string(p->score), centre.x, centre.y + px(c, 90), 26, colors::kOut);
        return;
    }
    if (!m.stationInRound(s)) {
        drawStationStatus(c, s, "waiting", colors::kDim, 22);
        c.r.ring(c.layout.circleCenter[static_cast<std::size_t>(s)], px(c, static_cast<float>(geom::kCoreRadius)), px(c, 2), colors::kDim);
        return;
    }
    // The ready pause: the circle gives a little beat on each count of the 3-2-1.
    const double countStep = std::max(0.1, m.config().readyDelay) / 3.0;
    // Back from the pause menu: the same beat on each count of the resume 3-2-1.
    const bool resuming = !demo && c.arcade.resuming();
    const float beat = m.phase() == gameplay::MatchPhase::Ready
                           ? 1.0f - easeOut(static_cast<float>(std::fmod(m.phaseTime(), countStep) / countStep))
                           : resuming ? 1.0f - easeOut(static_cast<float>(c.arcade.resumeFraction())) : 0.0f;
    {
        // The circle is drawn a little smaller (the style meter needs the left strip).
        const Vec2 o = c.layout.circleCenter[static_cast<std::size_t>(s)];
        const float k = render::ScreenLayout::kFieldScale * fieldZoom * (1.0f + 0.035f * beat);
        c.r.pushTransform(k, {o.x * (1.0f - k), o.y * (1.0f - k)});
        drawField(c, s, m, look, shake);
        c.r.popTransform();
    }
    // Clear: a ring bursts out of the circle and confetti in the station's colour pops up and flutters down.
    if (f.status() == gameplay::FieldStatus::Cleared && now >= f.clearTick()) {
        const double since = static_cast<double>(now - f.clearTick()) * geom::kTickSeconds;
        const Vec2 centre = c.layout.circleCenter[static_cast<std::size_t>(s)];
        if (since < 0.7) {
            const float k = static_cast<float>(since / 0.7);
            c.r.ring(centre, px(c, 60.0f + 140.0f * k), px(c, reduceFlashes(c) ? 2.0f : 3.0f), colors::kWhite.withAlpha(1.0f - k));
        }
        if (since < 1.4) {
            const float t = static_cast<float>(since);
            const Color accent = look.fg;
            const int pieces = reduceFlashes(c) ? 14 : 28;
            const std::uint64_t seed = f.clearTick() * 8 + static_cast<std::uint64_t>(s);
            const float fade = 1.0f - std::clamp((t - 0.9f) / 0.5f, 0.0f, 1.0f);
            for (int i = 0; i < pieces; ++i) {
                const float dir = -std::numbers::pi_v<float> * 0.5f + (effectNoise(seed, i) - 0.5f) * 1.8f;
                const float speed = px(c, 240.0f + 220.0f * effectNoise(seed, i + 50));
                constexpr float kDrag = 0.35f; // sideways drift dies off, so the confetti stays over its lane
                const float x = std::cos(dir) * speed * kDrag * (1.0f - std::exp(-t / kDrag));
                const float y = std::sin(dir) * speed * t + 0.5f * px(c, 900.0f) * t * t;
                const float flip = std::fabs(std::sin(t * (8.0f + 6.0f * effectNoise(seed, i + 90)) + static_cast<float>(i)));
                const float w = px(c, 9.0f) * (0.2f + 0.8f * flip), h = px(c, 5.0f);
                const Color tint = i % 3 == 0 ? accent : i % 3 == 1 ? kGold : colors::kWhite;
                c.r.fillRect({centre.x + x - w * 0.5f, centre.y + y - h * 0.5f, w, h}, tint.withAlpha(fade));
            }
        }
        drawStationStatus(c, s, "clear", colors::kWhite);
    } else if (f.status() == gameplay::FieldStatus::Failed) {
        drawStationStatus(c, s, f.failReason() == gameplay::FailReason::Timeout ? "time" : "miss", kMissRed);
    } else if (resuming) {
        drawStationStatus(c, s, std::to_string(c.arcade.resumeCount()), colors::kWhite, 34.0f * (1.0f + 0.45f * beat));
    } else if (m.phase() == gameplay::MatchPhase::Ready) {
        if (m.junkFor(s) > 0) {
            drawStationStatus(c, s, std::format("+{} junk", m.junkFor(s)), kJunk, 24);
        } else {
            // A 3-2-1 over the ready pause, each number popping in.
            drawStationStatus(c, s, std::to_string(m.readyCount()), colors::kWhite, 34.0f * (1.0f + 0.45f * beat));
        }
    } else if (f.onFire(now)) {
        drawStationStatus(c, s, "on fire!", fireColor(c), 28);
    } else if (f.lastClaim() && now >= f.lastClaimTick() &&
               static_cast<double>(now - f.lastClaimTick()) * geom::kTickSeconds < 0.9) {
        const std::string label = powerupLabel(*f.lastClaim());
        drawStationStatus(c, s, f.lastClaimWasPresent() ? "present: " + label : label, colors::kWhite, 26);
    }
    // A close call pops up next to the circle (no numbers: scores stay hidden till the round ends).
    if (p->closeCallTick > 0 && now >= p->closeCallTick && f.status() == gameplay::FieldStatus::Playing) {
        const double since = ticksToSeconds(p->closeCallTick, now);
        if (since < 0.7) {
            const float k = static_cast<float>(since / 0.7);
            textAt(c, "close call!", c.layout.circleCenter[static_cast<std::size_t>(s)].x, col.y + px(c, 228.0f - 26.0f * k), 18, kGold.withAlpha(1.0f - k));
        }
    }
    drawFireMeter(c, s, f, now);
    if (m.phase() == gameplay::MatchPhase::Playing && f.status() == gameplay::FieldStatus::Playing) {
        const double left = m.roundTimeLeft();
        if (left <= 10.0) textAt(c, std::format("{}", static_cast<int>(std::ceil(left))), c.layout.circleCenter[static_cast<std::size_t>(s)].x, col.y + px(c, 1000), 20,
                                 Color{1.0f, 0.5f, 0.5f, 1.0f});
    }
}

// The SPINDLE rank: the lane is drawn into a small layer and blown back up with chunky pixels, washed in
// a purple gradient that fades to white. It slams in with big pixels and melts back over the last second.
static void drawSpindleLane(const ScreenContext& c, const gameplay::Match& m, int s, bool demo) {
    const auto& p = *m.participant(s);
    const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
    const auto total = static_cast<std::uint32_t>(std::llround(gameplay::style::kSpindleSeconds * geom::kTickRate));
    const double elapsed = static_cast<double>(total - std::min(total, p.style.spindleTicksLeft())) * geom::kTickSeconds;
    const double left = static_cast<double>(p.style.spindleTicksLeft()) * geom::kTickSeconds;
    float block = 6.0f;
    if (elapsed < 0.3) block = 24.0f - 18.0f * static_cast<float>(elapsed / 0.3);
    if (left < 1.0) block = 1.0f + 5.0f * static_cast<float>(left);
    const float fade = static_cast<float>(std::clamp(left / 1.0, 0.0, 1.0)); // the colour melts away with the pixels
    const Color purple{0.62f, 0.32f, 1.0f, 1.0f};
    const Color bottom = lerpColor(colors::kWhite, purple, fade);
    c.r.gradientRect(col, purple.withAlpha(0.0f), purple.withAlpha(0.32f * fade));
    const float scale = c.layout.scale * block;
    const int w = std::max(8, static_cast<int>(std::ceil(col.w / scale)));
    const int h = std::max(8, static_cast<int>(std::ceil(col.h / scale)));
    if (block > 1.3f && c.r.beginLayer(s, w, h)) {
        c.r.pushTransform(1.0f / scale, {-col.x / scale, -col.y / scale});
        drawLane(c, m, s, demo);
        drawStyleHud(c, m, s);
        c.r.popTransform();
        if (SDL_Texture* t = c.r.endLayer()) c.r.gradientQuad(t, col, colors::kWhite, bottom);
        return;
    }
    // No render targets (or the last moment): the lane as usual under the purple wash.
    drawLane(c, m, s, demo);
    drawStyleHud(c, m, s);
    c.r.gradientRect(col, purple.withAlpha(0.0f), purple.withAlpha(0.28f * fade));
}

// Ghost of your best: the record game's lane, drawn into the free column it was given and laid over the
// screen see-through. A copy of the layout puts the record holder's station in that column.
static void drawGhostLane(const ScreenContext& c) {
    const gameplay::Match* g = c.arcade.ghost();
    const int gs = c.arcade.ghostStation(), at = c.arcade.ghostColumn();
    if (!g || gs < 0 || gs >= gameplay::kMaxStations || at < 0 || at >= gameplay::kMaxStations || !g->participant(gs)) return;
    render::ScreenLayout layout = c.layout;
    layout.columns[static_cast<std::size_t>(gs)] = c.layout.columns[static_cast<std::size_t>(at)];
    layout.circleCenter[static_cast<std::size_t>(gs)] = c.layout.circleCenter[static_cast<std::size_t>(at)];
    const ScreenContext gc{c.r, layout, c.arcade, c.time, c.subTick, c.exitHold, c.exitHoldLimit, c.flame, c.touchUi, nullptr, nullptr};
    const Rect& col = c.layout.columns[static_cast<std::size_t>(at)];
    constexpr Color kGhost{0.78f, 0.86f, 1.0f, 0.45f};
    const int w = std::max(8, static_cast<int>(std::ceil(col.w))), h = std::max(8, static_cast<int>(std::ceil(col.h)));
    if (c.r.beginLayer(at, w, h, true)) {
        c.r.pushTransform(1.0f, {-col.x, -col.y});
        drawLane(gc, *g, gs, true, c.arcade.ghostName());
        c.r.popTransform();
        if (SDL_Texture* t = c.r.endLayer()) c.r.gradientQuad(t, col, kGhost, kGhost.withAlpha(0.3f));
    } else {
        drawLane(gc, *g, gs, true, c.arcade.ghostName()); // no render targets: the lane as it is, under the label
    }
    // The record's score as it stands, next to yours.
    c.r.fillRect({col.x, col.y + px(c, 996), col.w, px(c, 52)}, colors::kBlack.withAlpha(0.55f));
    textAt(c, std::format("ghost  {}", g->liveScore(gs)), col.x + col.w * 0.5f, col.y + px(c, 1012), 18, kGhost.withAlpha(1.0f));
}

// [Effects] elimination: the lane of a player just knocked out turns to "out" as the next round
// gets ready (or at once on a forfeit). Shatter is 1.2's look (the miss's own shards, nothing
// more); the others take the lane's circle away their own way over the "out" core.
static void drawElimination(const ScreenContext& c, const gameplay::Match& m, int s) {
    const auto& p = m.participant(s);
    if (!p || !p->eliminated || m.stationInRound(s)) return;
    const auto style = drawnEffects(c).elimination;
    if (style == config::EliminationStyle::Shatter) return;
    double since = -1.0;
    if (p->forfeited) {
        if (m.tickCount() >= p->eliminatedTick) since = static_cast<double>(m.tickCount() - p->eliminatedTick) * geom::kTickSeconds;
    } else if (m.phase() == gameplay::MatchPhase::Ready && p->eliminatedRound == m.round() - 1) {
        since = m.phaseTime();
    }
    if (since < 0.0) return;
    const float k = arcade::eliminationProgress(since);
    if (k >= 1.0f) return;
    const Vec2 o = c.layout.circleCenter[static_cast<std::size_t>(s)];
    const float reach = px(c, static_cast<float>(geom::kNeedleLength + geom::kBallRadius)) * render::ScreenLayout::kFieldScale;
    const float core = px(c, static_cast<float>(geom::kCoreRadius));
    const Color tint = stationColor(c, s);
    const float width = px(c, 3.0f);
    switch (style) {
    case config::EliminationStyle::Shatter: break;
    case config::EliminationStyle::Fade:
        c.r.ring(o, reach, width, tint.withAlpha(1.0f - k));
        c.r.fillCircle(o, core, tint.withAlpha(1.0f - k));
        break;
    case config::EliminationStyle::Dissolve: {
        constexpr int kPieces = 48; // the circle's rim, cut into this many pieces
        constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
        for (int i = 0; i < kPieces; ++i) {
            if (arcade::dissolveCellGone(i, k)) continue;
            const float a0 = kTurn * static_cast<float>(i) / static_cast<float>(kPieces);
            const float a1 = kTurn * static_cast<float>(i + 1) / static_cast<float>(kPieces);
            c.r.line({o.x + std::cos(a0) * reach, o.y + std::sin(a0) * reach}, {o.x + std::cos(a1) * reach, o.y + std::sin(a1) * reach}, width * 1.6f, tint);
        }
        break;
    }
    case config::EliminationStyle::Implode: {
        const float r = core + (reach - core) * (1.0f - easeInOut(k));
        c.r.ring(o, r, width, tint);
        c.r.ring(o, r * 0.7f, width * 0.6f, tint.withAlpha(0.6f));
        break;
    }
    }
}

void drawWatchedLane(const ScreenContext& c, const gameplay::Match& m, int s, float fieldZoom) {
    drawLane(c, m, s, true, {}, fieldZoom);
    drawStyleHud(c, m, s);
    // SPINDLE: the lane under its purple wash (the chunky-pixel layer is the cabinet view's own).
    const auto& p = m.participant(s);
    if (p && m.phase() != gameplay::MatchPhase::Tally && !p->eliminated && p->style.spindle()) {
        const Color purple{0.62f, 0.32f, 1.0f, 1.0f};
        const double left = static_cast<double>(p->style.spindleTicksLeft()) * geom::kTickSeconds;
        const float fade = static_cast<float>(std::clamp(left, 0.0, 1.0));
        const Rect& col = c.layout.columns[static_cast<std::size_t>(s)];
        c.r.gradientRect(col, purple.withAlpha(0.0f), purple.withAlpha(0.3f * fade));
    }
}

void drawMatch(const ScreenContext& c, const gameplay::Match& m, bool demo) {
    const bool tally = m.phase() == gameplay::MatchPhase::Tally;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& p = m.participant(s);
        if (p && !tally && !p->eliminated && p->style.spindle()) {
            drawSpindleLane(c, m, s, demo);
            continue;
        }
        if (!demo && s == c.arcade.ghostColumn() && !p) continue; // the ghost's lane goes here
        drawLane(c, m, s, demo);
        drawStyleHud(c, m, s);
        drawElimination(c, m, s);
    }
    if (!demo) drawGhostLane(c);
    // Someone just reached SPINDLE: a short purple flash over the whole screen.
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto& p = m.participant(s);
        if (!p || !p->style.spindle()) continue;
        const auto total = static_cast<std::uint32_t>(std::llround(gameplay::style::kSpindleSeconds * geom::kTickRate));
        const double since = static_cast<double>(total - std::min(total, p->style.spindleTicksLeft())) * geom::kTickSeconds;
        if (since < 0.25)
            c.r.fillRect({0.0f, 0.0f, c.layout.width, c.layout.height},
                         Color{0.62f, 0.32f, 1.0f, (reduceFlashes(c) ? 0.12f : 0.35f) * static_cast<float>(1.0 - since / 0.25)});
    }
    drawCrownLayer(c, m);
    if (m.phase() != gameplay::MatchPhase::Over && m.phase() != gameplay::MatchPhase::Tally) drawModeBanner(c, m, demo);
    if (const arcade::Replay* r = c.arcade.showingReplay(); demo && r) {
        band(c, 540, 130, 0.85f); // whose record this is, and the call to play
        textAt(c, std::format("record game  {}  {}", r->name, r->score), midX(c), areaY(c, 552), 24, kGold);
        promptAt(c, startPrompt(c), midX(c), areaY(c, 604), 36);
    } else if (demo) {
        band(c, 570, 90, 0.85f); // the call to play stays readable over four busy circles
        promptAt(c, startPrompt(c), midX(c), areaY(c, 594), 40);
    }
}

} // namespace spindle::menus::screens
