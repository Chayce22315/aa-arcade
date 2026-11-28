// 1.2 phase B: which sound a moment plays, the ready pause's 3-2-1 and the close-call mark the arc is
// drawn from.

#include <array>
#include <cmath>
#include <set>
#include <vector>

#include "Test.hpp"
#include "arcade/GameSounds.hpp"
#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/Playfield.hpp"
#include "gameplay/Rotor.hpp"

using namespace spindle;
using namespace spindle::gameplay;

namespace {

LevelDef stillLevel(int launch, std::vector<double> prepins = {}) {
    LevelDef d;
    d.launchCount = launch;
    d.prepins = std::move(prepins);
    d.rotation.initialSpeed = 0.0;
    d.rotation.segments = {{0.0, 0.0, 30.0}};
    return d;
}

// Fires once on the first tick and runs until the needle has stuck (or the field stopped).
void fireOnce(Playfield& f, Rotor& rotor) {
    for (std::uint64_t tick = 1; tick < 5 * geom::kTickRate && f.status() == FieldStatus::Playing; ++tick) {
        const int before = f.placed();
        const double angle = rotor.state().angle;
        rotor.advance(geom::kTickSeconds);
        if (tick == 1) f.fire(tick);
        f.step(tick, geom::kTickSeconds, angle, collision::wrapAngle(rotor.state().angle - angle));
        if (f.placed() > before) return;
    }
}

class StillLevels final : public LevelProvider {
public:
    LevelDef level(int round, std::uint32_t, const std::vector<PowerupKind>&) override {
        LevelDef d = stillLevel(4);
        d.round = round;
        return d;
    }
};

} // namespace

TEST_CASE(sounds_needle_tick_climbs_with_the_combo_and_tops_out_on_fire) {
    using audio::SoundId;
    FieldConfig cfg = makeFieldConfig(1.0);
    cfg.fireEnabled = true;
    Playfield f;
    f.begin(stillLevel(8), cfg);
    CHECK(arcade::needleSound(f, 1) == SoundId::Needle1);
    int last = static_cast<int>(SoundId::Needle1);
    for (int combo = 0; combo < cfg.fireCombo; ++combo) {
        f.setCombo(combo);
        const int now = static_cast<int>(arcade::needleSound(f, 1));
        CHECK(now >= last); // never steps back down as the combo grows
        CHECK(now >= static_cast<int>(SoundId::Needle1) && now <= static_cast<int>(SoundId::Needle5));
        last = now;
    }
    CHECK(arcade::needleSound(f, 1) == SoundId::Needle5); // one short of catching fire: the top cold step
    PowerCarry burning;
    burning.fireTicks = 100;
    f.restoreCarry(burning, 10);
    CHECK(f.onFire(11));
    CHECK(arcade::needleSound(f, 11) == SoundId::Needle6);
    // With the fire meter off the tick stays put.
    Playfield cold;
    cold.begin(stillLevel(8), makeFieldConfig(1.0));
    CHECK(arcade::needleSound(cold, 1) == SoundId::Needle1);
}

TEST_CASE(sounds_every_ring_has_its_own_pickup) {
    std::set<audio::SoundId> seen;
    for (PowerupKind k : kAllPowerups) {
        const audio::SoundId id = arcade::ringSound(k);
        CHECK(id != audio::SoundId::Powerup);
        seen.insert(id);
    }
    CHECK_EQ(seen.size(), kAllPowerups.size());
}

TEST_CASE(match_ready_pause_counts_three_two_one_then_go) {
    StillLevels levels;
    MatchConfig c;
    c.readyDelay = 0.9;
    c.tally = scoring::TallyStyle::Off;
    Match m(c, {{0, ParticipantKind::Human}}, levels);
    std::vector<int> said;
    for (int i = 0; i < 3 * geom::kTickRate && m.phase() != MatchPhase::Playing; ++i) {
        m.tick({});
        const int n = m.readyCount();
        if (m.phase() == MatchPhase::Ready && (said.empty() || said.back() != n)) said.push_back(n);
    }
    REQUIRE(m.phase() == MatchPhase::Playing);
    CHECK((said == std::vector<int>{3, 2, 1}));
    CHECK_EQ(m.readyCount(), 0);
}

TEST_CASE(playfield_close_call_marks_both_needles_for_the_arc) {
    const FieldConfig cfg = makeFieldConfig(1.0);
    // The circle stands still, so the needle lands at the attach angle; a pre-placed needle waits just
    // outside the minimum gap there (a close call), on the far side of the circle in the other level.
    const double land = collision::wrapAngle(geom::kAttachAngle);
    const double near = collision::wrapAngle(land + 1.2 * cfg.minSeparation);
    {
        const LevelDef level = stillLevel(2, {near});
        Rotor rotor(level.rotation);
        Playfield f;
        f.begin(level, cfg);
        fireOnce(f, rotor);
        REQUIRE(f.placed() == 1);
        const CloseCallMark& cc = f.lastCloseCall();
        CHECK(cc.tick > 0);
        CHECK(collision::angularDistance(cc.angle, land) < 1e-6);
        CHECK(collision::angularDistance(cc.neighbour, near) < 1e-6);
    }
    {
        const LevelDef level = stillLevel(2, {collision::wrapAngle(land + geom::kPi)});
        Rotor rotor(level.rotation);
        Playfield f;
        f.begin(level, cfg);
        fireOnce(f, rotor);
        REQUIRE(f.placed() == 1);
        CHECK_EQ(f.lastCloseCall().tick, std::uint64_t{0});
    }
}
