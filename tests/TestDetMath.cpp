// Deterministic trigonometry (src/gameplay/DetMath.hpp): close to libm everywhere the simulation goes,
// exact at the special values, and the same bits for a few fixed inputs on every platform.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>

#include "Test.hpp"
#include "gameplay/DetMath.hpp"

using namespace spindle;

namespace {

// Distance in units in the last place between two finite doubles.
std::uint64_t ulps(double a, double b) {
    if (a == b) return 0;
    auto key = [](double v) {
        std::int64_t i = 0;
        std::memcpy(&i, &v, sizeof i);
        return i < 0 ? std::numeric_limits<std::int64_t>::min() - i : i;
    };
    const std::int64_t d = key(a) - key(b);
    return static_cast<std::uint64_t>(d < 0 ? -d : d);
}

// libm itself is allowed an ulp or so (MSVC, Apple and Bionic differ), so the bound leaves room.
constexpr std::uint64_t kMaxUlps = 4;

std::uint64_t bits(double v) { return std::bit_cast<std::uint64_t>(v); }

} // namespace

TEST_CASE(detmath_sin_and_cos_stay_within_a_few_ulps_of_libm) {
    std::uint64_t worstSin = 0, worstCos = 0;
    for (int i = -200000; i <= 200000; ++i) {
        const double x = static_cast<double>(i) * 1.0e-4; // [-20, 20]: two rotor turns plus a needle's angle, and more
        if (std::fabs(std::sin(x)) > 1e-300) worstSin = std::max(worstSin, ulps(det::sin(x), std::sin(x)));
        if (std::fabs(std::cos(x)) > 1e-300) worstCos = std::max(worstCos, ulps(det::cos(x), std::cos(x)));
        CHECK(std::fabs(det::sin(x) - std::sin(x)) <= 4.5e-16);
        CHECK(std::fabs(det::cos(x) - std::cos(x)) <= 4.5e-16);
    }
    CHECK(worstSin <= kMaxUlps);
    CHECK(worstCos <= kMaxUlps);
    // Larger arguments still reduce well up to the documented range.
    for (double x : {1000.25, -4321.5, 98765.4321, 999999.0}) {
        CHECK(std::fabs(det::sin(x) - std::sin(x)) <= 1e-12);
        CHECK(std::fabs(det::cos(x) - std::cos(x)) <= 1e-12);
    }
}

TEST_CASE(detmath_asin_stays_within_a_few_ulps_of_libm) {
    std::uint64_t worst = 0;
    for (int i = -100000; i <= 100000; ++i) {
        const double x = static_cast<double>(i) * 1.0e-5;
        worst = std::max(worst, ulps(det::asin(x), std::asin(x)));
    }
    CHECK(worst <= kMaxUlps);
    // The collision's own use: half a ball's angular size, r / L well inside (0, 1).
    for (double ratio : {0.05, 0.123, 0.2, 0.3333, 0.49, 0.51})
        CHECK(ulps(det::asin(ratio), std::asin(ratio)) <= kMaxUlps);
}

TEST_CASE(detmath_special_values) {
    CHECK(det::sin(0.0) == 0.0);
    CHECK(det::cos(0.0) == 1.0);
    CHECK(det::asin(0.0) == 0.0);
    CHECK(det::asin(1.0) == std::numbers::pi / 2.0);
    CHECK(det::asin(-1.0) == -std::numbers::pi / 2.0);
    CHECK(det::asin(-0.3) == -det::asin(0.3));
    CHECK(det::sin(-1.25) == -det::sin(1.25));
    CHECK(det::cos(-1.25) == det::cos(1.25));
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(std::isnan(det::sin(inf)));
    CHECK(std::isnan(det::cos(-inf)));
    CHECK(std::isnan(det::sin(nan)));
    CHECK(std::isnan(det::asin(1.0000001)));
    CHECK(std::isnan(det::asin(-2.0)));
    CHECK(std::isnan(det::asin(nan)));
}

// The exact results for a few inputs. These are what every platform must produce; a change here means
// the build lost its floating-point settings (cmake/Determinism.cmake) or the functions changed, and
// either one breaks online play and the determinism gate.
TEST_CASE(detmath_fixed_bit_patterns) {
    struct SinCos {
        double x;
        std::uint64_t sin, cos;
    };
    constexpr SinCos kSinCos[] = {
        {0x1.999999999999ap-4, 0x3fb98eaecb8bcb2cull, 0x3fefd712f9a817c0ull},
        {0x1p+0, 0x3feaed548f090ceeull, 0x3fe14a280fb5068cull},
        {0x1.4p+1, 0x3fe326af0dcfcab0ull, 0xbfe9a2f7ef858b7dull},
        {-0x1.d99999999999ap+1, 0x3fe0f46aec2e1b41ull, 0xbfeb23a2ad7dd937ull},
        {0x1.4p+3, 0xbfe1689ef5f34f53ull, 0xbfead9ac890c6b1full},
        {0x1.edd2f1a9fbe77p+6, 0xbfe9b9dadc41aeb5ull, 0xbfe307e5980a1559ull},
        {0x1.921fb54442d18p+2, 0xbcb1a62633145c07ull, 0x3ff0000000000000ull},
        {0x1.2d97c7f3321d2p+2, 0xbff0000000000000ull, 0xbcaa79394c9e8a0aull},
    };
    for (const SinCos& c : kSinCos) {
        CHECK(bits(det::sin(c.x)) == c.sin);
        CHECK(bits(det::cos(c.x)) == c.cos);
    }
    struct Asin {
        double x;
        std::uint64_t asin;
    };
    constexpr Asin kAsin[] = {
        {0x1.999999999999ap-4, 0x3fb9a49276037884ull}, {0x1.3333333333333p-2, 0x3fd380159e14f6feull},
        {0x1p-1, 0x3fe0c152382d7366ull},               {0x1.8p-1, 0x3feb235315c680dbull},
        {0x1.fae147ae147aep-1, 0x3ff6de3c6f33d51dull}, {0x1.3b13b13b13b14p-3, 0x3fc3c55506057c80ull},
    };
    for (const Asin& c : kAsin) CHECK(bits(det::asin(c.x)) == c.asin);
}
