// The style meter (ranks, drain, misses, the SPINDLE buff), the round-end safe (carried powers) and the
// score log, from the meter alone up to whole matches.

#include <algorithm>
#include <functional>

#include "Test.hpp"
#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/Playfield.hpp"
#include "gameplay/StyleMeter.hpp"

using namespace spindle::gameplay;
using style::Gain;
using style::Rank;
using style::StyleMeter;

namespace {

LevelDef constantLevel(int launch, double speed) {
    LevelDef d;
    d.launchCount = launch;
    d.rotation.initialSpeed = speed;
    d.rotation.segments = {{speed, 0.0, 30.0}};
    return d;
}

void run(Playfield& f, Rotor& rotor, const std::vector<std::uint64_t>& fireTicks, int ticks) {
    for (std::uint64_t tick = 1; tick <= static_cast<std::uint64_t>(ticks) && f.status() == FieldStatus::Playing; ++tick) {
        const double before = rotor.state().angle;
        rotor.advance(geom::kTickSeconds);
        const double delta = spindle::collision::wrapAngle(rotor.state().angle - before);
        for (std::uint64_t t : fireTicks)
            if (t == tick) f.fire(tick);
        f.step(tick, geom::kTickSeconds, before, delta);
    }
}

double landingAngle(const LevelDef& level, std::uint64_t fireTick) {
    Rotor rotor(level.rotation);
    Playfield f;
    LevelDef one = level;
    one.pickups.clear();
    one.launchCount = 1;
    f.begin(one, makeFieldConfig(1.0));
    run(f, rotor, {fireTick}, 240);
    return f.attached().empty() ? 0.0 : f.attached().back().angle;
}

int ticksOf(double seconds) { return static_cast<int>(std::llround(seconds * geom::kTickRate)); }

} // namespace

TEST_CASE(style_climbs_drains_and_drops_on_misses) {
    StyleMeter m;
    CHECK(m.rank() == Rank::D);
    for (int i = 0; i < 6; ++i) m.gain(Gain::Needle); // 0.96 at D
    CHECK(m.rank() == Rank::D);
    m.gain(Gain::Needle);
    CHECK(m.rank() == Rank::C);
    auto c = m.take();
    CHECK_EQ(c.up, 1);
    CHECK(m.take().up == 0); // taken once
    // Higher ranks are harder: the same gain moves the gauge less.
    const double before = m.gauge();
    m.gain(Gain::Needle);
    CHECK(m.gauge() - before < style::gainAmount(Gain::Needle));
    // Doing nothing drains it, then drops a rank with the gauge refilled.
    for (int i = 0; i < ticksOf(30.0) && m.rank() == Rank::C; ++i) m.tick();
    CHECK(m.rank() == Rank::D);
    CHECK(m.take().down == 1);
    // Misses: two ranks, a shield bounce one.
    for (int i = 0; i < 30; ++i) m.gain(Gain::CloseCall);
    const int r = static_cast<int>(m.rank());
    CHECK(r >= 3);
    m.miss(false);
    CHECK_EQ(static_cast<int>(m.rank()), r - 2);
    CHECK_NEAR(m.gauge(), style::kMissRefill, 1e-9);
    m.miss(true);
    CHECK_EQ(static_cast<int>(m.rank()), r - 3);
    m.reset();
    m.miss(false);
    CHECK(m.rank() == Rank::D); // never below D
}

TEST_CASE(style_spindle_rank_is_a_timed_buff) {
    StyleMeter m;
    for (int i = 0; i < 400 && !m.spindle(); ++i) m.gain(Gain::Ring);
    REQUIRE(m.spindle());
    CHECK(m.rank() == Rank::Spindle);
    CHECK(m.take().spindleStarted);
    CHECK_NEAR(m.multiplier(), 3.0, 1e-12);
    // Locked full: gains and bounces change nothing.
    m.gain(Gain::Needle);
    m.miss(true);
    CHECK(m.rank() == Rank::Spindle);
    const int buff = ticksOf(style::kSpindleSeconds);
    for (int i = 0; i < buff - 1; ++i) m.tick();
    CHECK(m.spindle());
    m.tick();
    CHECK(!m.spindle());
    CHECK(m.rank() == Rank::SSS);
    CHECK_NEAR(m.gauge(), style::kAfterSpindle, 1e-9);
    CHECK(m.take().spindleEnded);
    // It cannot come straight back: SPINDLE waits out a cooldown of play first.
    CHECK(m.cooldownTicksLeft() > 0);
    for (int i = 0; i < 50; ++i) m.gain(Gain::Ring);
    CHECK(!m.spindle());
    CHECK(m.rank() == Rank::SSS);
    for (int i = 0; i < ticksOf(style::kSpindleCooldownSeconds) + 1; ++i) {
        m.tick();
        m.gain(Gain::Needle); // keep the gauge up while the cooldown runs
    }
    CHECK_EQ(m.cooldownTicksLeft(), 0u);
    // A real miss ends the buff early.
    for (int i = 0; i < 400 && !m.spindle(); ++i) m.gain(Gain::Ring);
    REQUIRE(m.spindle());
    m.miss(false);
    CHECK(!m.spindle());
    CHECK(m.rank() == Rank::SS);
}

TEST_CASE(style_multiplier_table_climbs_to_x3) {
    double last = 0.0;
    for (int i = 0; i < style::kRankCount; ++i) {
        const double x = style::rankMultiplier(static_cast<Rank>(i));
        CHECK(x > last);
        last = x;
    }
    CHECK_NEAR(style::rankMultiplier(Rank::D), 1.0, 1e-12);
    CHECK_NEAR(style::rankMultiplier(Rank::SSS), 1.9, 1e-12);
    CHECK(style::rankLetter(Rank::Spindle) == "SPINDLE");
    CHECK(style::rankWord(Rank::SSS) == "savage");
}

TEST_CASE(safe_carries_gold_and_shield_into_the_next_round) {
    for (PowerupKind kind : {PowerupKind::Gold, PowerupKind::Shield, PowerupKind::Ghost}) {
        LevelDef level = constantLevel(1, 1.0);
        level.pickups = {{landingAngle(level, 10), kind}};
        Rotor rotor(level.rotation);
        Playfield f;
        f.begin(level, makeFieldConfig(1.0));
        run(f, rotor, {10}, 240);
        REQUIRE(f.status() == FieldStatus::Cleared); // one needle: it takes the ring and clears
        const PowerCarry carry = f.takeCarry();
        Playfield next;
        next.begin(constantLevel(3, 1.0), makeFieldConfig(1.0));
        const std::uint64_t start = 5000;
        next.restoreCarry(carry, start);
        if (kind == PowerupKind::Gold) {
            CHECK(carry.goldTicks > 0);
            CHECK(next.gold(start + carry.goldTicks - 1));
            CHECK(!next.gold(start + carry.goldTicks));
        } else if (kind == PowerupKind::Shield) {
            CHECK(carry.shield);
            CHECK(next.shieldArmed());
        } else {
            CHECK(carry.ghost);
            CHECK(next.ghostArmed());
        }
    }
    // Nothing active, nothing carried.
    Playfield plain;
    plain.begin(constantLevel(1, 1.0), makeFieldConfig(1.0));
    CHECK(plain.takeCarry() == PowerCarry{});
}

TEST_CASE(spindle_buff_bounces_touches_back) {
    const LevelDef level = constantLevel(4, 0.5);
    const FieldConfig cfg = makeFieldConfig(1.0);
    const auto gap = static_cast<std::uint64_t>(cfg.minFireIntervalTicks);
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, cfg);
    f.setUntouchable(true);
    run(f, rotor, {10, 10 + gap, 10 + 2 * gap}, 10 + static_cast<int>(gap) * 2 + 80);
    CHECK(f.status() == FieldStatus::Playing);
    CHECK(f.takeBounces() >= 1);
    CHECK_EQ(f.placed(), 1);
}

namespace {

class FixedLevels final : public LevelProvider {
public:
    LevelDef level(int round, std::uint32_t, const std::vector<PowerupKind>&) override {
        LevelDef d = constantLevel(5, 2.0);
        d.round = round;
        return d;
    }
};

int oracle(const Match& m, int station) {
    const Playfield& f = m.field(station);
    if (!f.canFireAt(m.tickCount() + 1) || f.inFlight() > 0) return 0;
    const auto& c = f.config();
    const double flight = (c.launchDistance - c.needleLength) / c.needleSpeed;
    const RotorState& r = m.rotor().state();
    const double land = spindle::collision::wrapAngle(geom::kAttachAngle - (r.angle + r.speed * (flight + geom::kTickSeconds)));
    for (double a : f.attachedAngles())
        if (spindle::collision::angularDistance(land, a) < 2.5 * c.minSeparation) return 0;
    return 1;
}

void step(Match& m, int station) {
    std::array<int, 4> fire{};
    if (m.phase() == MatchPhase::Playing && m.stationInRound(station)) fire[static_cast<std::size_t>(station)] = oracle(m, station);
    m.tick(fire);
}

MatchConfig config() {
    MatchConfig c;
    c.tries = 3;
    c.roundTimeLimit = 20.0;
    c.readyDelay = 0.5;
    c.tally = scoring::TallyStyle::Off;
    c.seed = 7;
    return c;
}

} // namespace

TEST_CASE(match_style_climbs_logs_points_and_freezes_between_rounds) {
    FixedLevels levels;
    Match m(config(), {{0, ParticipantKind::Human}}, levels);
    for (int i = 0; i < 60 * geom::kTickRate && m.phase() != MatchPhase::Tally; ++i) step(m, 0);
    REQUIRE(m.phase() == MatchPhase::Tally);
    const Participant& p = *m.participant(0);
    CHECK(static_cast<int>(p.style.rank()) >= static_cast<int>(Rank::C)); // five needles and a clear
    // Needle lines in the log add up to the needle points; then the clear bonus lines.
    std::int64_t needles = 0;
    bool sawClear = false;
    for (std::size_t n = 0; const LogEntry* e = p.recentLog(n); ++n) {
        if (e->kind == LogKind::Needle || e->kind == LogKind::CloseCall) needles += e->points;
        sawClear = sawClear || e->kind == LogKind::Clear;
    }
    CHECK(sawClear);
    CHECK(needles > 0 && needles <= p.roundPoints);
    // Frozen over the round end and the ready pause: nothing drains until play starts again.
    const Rank rank = p.style.rank();
    const double gauge = p.style.gauge();
    for (int i = 0; i < 30 * geom::kTickRate && m.phase() != MatchPhase::Playing; ++i) step(m, 0);
    REQUIRE(m.phase() == MatchPhase::Playing);
    CHECK(m.participant(0)->style.rank() == rank);
    CHECK_NEAR(m.participant(0)->style.gauge(), gauge, 1e-9);
    // The live score shows this round's points as they come in.
    for (int i = 0; i < 10 * geom::kTickRate && m.participant(0)->roundPoints == 0; ++i) step(m, 0);
    CHECK_EQ(m.liveScore(0), m.participant(0)->score + m.participant(0)->roundPoints);
}

TEST_CASE(spindle_bounce_locks_the_launcher) {
    const LevelDef level = constantLevel(4, 0.5);
    const FieldConfig cfg = makeFieldConfig(1.0);
    const auto gap = static_cast<std::uint64_t>(cfg.minFireIntervalTicks);
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, cfg);
    f.setUntouchable(true);
    run(f, rotor, {10, 10 + gap}, 10 + static_cast<int>(gap) + 40);
    REQUIRE(f.takeBounces() == 1);
    // The bounce happened while running; well after it the launcher is open again, just after it is not.
    const auto lock = static_cast<std::uint64_t>(std::llround(powerup::kBounceLockSeconds * geom::kTickRate));
    CHECK(!f.canFireAt(10 + gap + 40));       // just after the bounce: locked
    CHECK(f.canFireAt(10 + gap + 40 + lock)); // the lock has passed
}

TEST_CASE(safe_fire_and_spindle_carry_over_only_once) {
    // Fire carried into a round does not carry again from it.
    LevelDef level = constantLevel(1, 1.0);
    FieldConfig cfg = makeFieldConfig(1.0);
    cfg.fireEnabled = true;
    cfg.fireTicks = 360;
    Rotor rotor(level.rotation);
    Playfield f;
    f.begin(level, cfg);
    PowerCarry in;
    in.fireTicks = 300;
    f.restoreCarry(in, 1);
    CHECK(f.onFire(2));
    run(f, rotor, {10}, 240);
    REQUIRE(f.status() == FieldStatus::Cleared);
    CHECK(f.onFire(f.clearTick())); // still burning when the round ended...
    CHECK_EQ(f.takeCarry().fireTicks, 0u); // ...but it does not carry a second time
    // The SPINDLE buff likewise: a buff that started this round carries once, then ends with the next.
    StyleMeter m;
    m.roundStarted();
    for (int i = 0; i < 400 && !m.spindle(); ++i) m.gain(Gain::Ring);
    REQUIRE(m.spindle());
    m.roundEnded();
    CHECK(m.spindle()); // started this round: carried into the next
    m.roundStarted();
    m.tick();
    m.roundEnded();
    CHECK(!m.spindle()); // carried once already: over
    CHECK(m.rank() == Rank::SSS);
    CHECK(m.take().spindleEnded);
}
