#include "Test.hpp"
#include "gameplay/BigSpindle.hpp"

using namespace spindle::gameplay::big;

namespace {
void run(BigMatch& m, std::uint64_t ticks, unsigned presses = 0) {
    for (std::uint64_t i = 0; i < ticks; ++i) m.tick(presses);
}
} // namespace

TEST_CASE(big_spindle_ignores_fire_during_the_break) {
    BigMatch m(0xF, 1);
    run(m, kBreakTicks, 0xF);
    CHECK(!m.station(0).flying);
    CHECK_EQ(m.remaining(), kGoals[0]);
}

TEST_CASE(big_spindle_four_throws_count_for_the_team) {
    BigMatch m(0xF, 1);
    run(m, kBreakTicks);
    m.tick(0xF);
    run(m, 60);
    CHECK_EQ(m.remaining(), kGoals[0] - 4);
    CHECK_EQ(m.lives(), kLives);
}

TEST_CASE(big_spindle_crashes_cost_shared_lives_until_the_team_loses) {
    BigMatch m(0x1, 1);
    for (int i = 0; i < 20000 && !m.over(); ++i) {
        // One player mashes while the CPUs stand in for the rest.
        m.tick(0x1);
    }
    CHECK(m.over());
    CHECK(m.station(0).crashes > 0);
}

TEST_CASE(big_spindle_cpus_alone_clear_the_first_phase) {
    BigMatch m(0, 3);
    run(m, kBreakTicks + kPhaseTicks);
    CHECK(m.phase() >= 1);
}

TEST_CASE(big_spindle_runs_out_of_time) {
    // Four people who never fire: no CPUs help, so the clock runs out.
    BigMatch m(0xF, 1);
    run(m, kBreakTicks + kPhaseTicks);
    CHECK(m.result() == Result::Lost);
    CHECK_EQ(m.lives(), kLives);
}
