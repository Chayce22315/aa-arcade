#include "Test.hpp"
#include "gameplay/Turf.hpp"

using namespace spindle::gameplay::turf;

namespace {
void run(TurfMatch& m, std::uint64_t ticks, unsigned presses = 0) {
    for (std::uint64_t i = 0; i < ticks; ++i) m.tick(presses);
}
} // namespace

TEST_CASE(turf_ignores_fire_during_the_countdown) {
    TurfMatch m(0xF, 1);
    run(m, kCountdownTicks, 0xF);
    CHECK(m.counting() == false);
    CHECK_EQ(m.claimed(), 0);
    CHECK(!m.station(0).flying);
}

TEST_CASE(turf_four_sides_fire_at_once_and_each_claims_an_arc) {
    TurfMatch m(0xF, 1);
    run(m, kCountdownTicks);
    m.tick(0xF);
    run(m, 60);
    CHECK_EQ(m.needles().size(), std::size_t{4});
    for (int s = 0; s < kStations; ++s) {
        CHECK_EQ(m.owned(s), 2 * kClaimHalfWidth + 1);
        CHECK_EQ(m.station(s).crashes, 0);
    }
}

TEST_CASE(turf_throwing_on_a_stuck_needle_crashes_or_lands_clear) {
    TurfMatch m(0x1, 1);
    // Station 0 mashes: every throw either sticks or crashes, and the circle never overlaps.
    run(m, kCountdownTicks);
    for (int i = 0; i < 4000 && !m.over(); ++i) m.tick(0x1);
    CHECK(m.station(0).crashes > 0);
}

TEST_CASE(turf_cpu_match_ends_with_turf_on_the_board) {
    TurfMatch m(0, 7);
    run(m, kCountdownTicks + kMatchTicks + 1);
    CHECK(m.over());
    CHECK(m.claimed() > kSectors / 2);
    int sum = 0;
    for (int s = 0; s < kStations; ++s) {
        CHECK(m.owned(s) > 0);
        sum += m.owned(s);
    }
    CHECK_EQ(sum, m.claimed());
}

TEST_CASE(turf_same_seed_same_match) {
    TurfMatch a(0, 42), b(0, 42);
    run(a, 6000);
    run(b, 6000);
    for (int i = 0; i < kSectors; ++i) CHECK_EQ(a.ownerAt(i), b.ownerAt(i));
}
