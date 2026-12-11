#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

// Trigonometry that gives the same bits on every platform (docs/DECISIONS.md "Deterministic math").
// libm's sin, cos and asin differ in their last bits between MSVC, glibc, Apple and Bionic, which is
// enough to make two devices disagree about a collision. These use only + - * / and sqrt (all
// correctly rounded by IEEE 754), floor (exact) and fixed polynomials evaluated in a fixed order, so
// the result depends on nothing but the input. They need the build's floating-point contraction off
// (cmake/Determinism.cmake): a fused multiply-add would round differently.
//
// Accuracy: within a few units in the last place of the libm result for |x| <= kReducedRange; larger
// arguments stay deterministic but lose accuracy (the simulation never gets near them).
namespace spindle::det {

inline constexpr double kReducedRange = 1.0e6;

namespace detail {

// pi/2 in three parts (Cody-Waite): the first two have 33 significant bits, so k * part is exact for
// |k| < 2^20, which covers kReducedRange.
inline constexpr double kPio2Hi = 0x1.921fb54400000p+0;
inline constexpr double kPio2Mid = 0x1.0b4611a600000p-34;
inline constexpr double kPio2Lo = 0x1.3198a2e037073p-69;
inline constexpr double kTwoOverPi = 0x1.45f306dc9c883p-1;
inline constexpr double kPio2 = 0x1.921fb54442d18p+0;

// Taylor coefficients, each the correctly rounded double of +-1/n!. On |r| <= pi/4 the first omitted
// term is below half an ulp of the result.
inline constexpr double kSin3 = -0x1.5555555555555p-3;
inline constexpr double kSin5 = 0x1.1111111111111p-7;
inline constexpr double kSin7 = -0x1.a01a01a01a01ap-13;
inline constexpr double kSin9 = 0x1.71de3a556c734p-19;
inline constexpr double kSin11 = -0x1.ae64567f544e4p-26;
inline constexpr double kSin13 = 0x1.6124613a86d09p-33;
inline constexpr double kSin15 = -0x1.ae7f3e733b81fp-41;
inline constexpr double kSin17 = 0x1.952c77030ad4ap-49;

inline constexpr double kCos4 = 0x1.5555555555555p-5;
inline constexpr double kCos6 = -0x1.6c16c16c16c17p-10;
inline constexpr double kCos8 = 0x1.a01a01a01a01ap-16;
inline constexpr double kCos10 = -0x1.27e4fb7789f5cp-22;
inline constexpr double kCos12 = 0x1.1eed8eff8d898p-29;
inline constexpr double kCos14 = -0x1.93974a8c07c9dp-37;
inline constexpr double kCos16 = 0x1.ae7f3e733b81fp-45;
inline constexpr double kCos18 = -0x1.6827863b97d97p-53;

// asin's Taylor series, (2n)! / (4^n (n!)^2 (2n+1)) for x^(2n+1), n = 1..25: enough for |x| <= 0.5.
inline constexpr double kAsin[25] = {
    0x1.5555555555555p-3, 0x1.3333333333333p-4, 0x1.6db6db6db6db7p-5, 0x1.f1c71c71c71c7p-6, 0x1.6e8ba2e8ba2e9p-6,
    0x1.1c4ec4ec4ec4fp-6, 0x1.c99999999999ap-7, 0x1.7a87878787878p-7, 0x1.3fde50d79435ep-7, 0x1.12ef3cf3cf3cfp-7,
    0x1.df3bd37a6f4dfp-8, 0x1.a6863d70a3d71p-8, 0x1.782dda12f684cp-8, 0x1.51ba308d3dcb1p-8, 0x1.31683bdef7bdfp-8,
    0x1.15ee9d45d1746p-8, 0x1.fcaf8fb6db6dbp-9, 0x1.d3d2a8e0dd67dp-9, 0x1.b026f57b13b14p-9, 0x1.90cb77f60c7cep-9,
    0x1.750de64d7d05fp-9, 0x1.5c5f56efaaaabp-9, 0x1.464c0950f7d47p-9, 0x1.3275586c5f2f0p-9, 0x1.208d3570ae5a6p-9};

// sin and cos of r in [-pi/4, pi/4].
inline double sinKernel(double r) {
    const double z = r * r;
    const double p = kSin3 + z * (kSin5 + z * (kSin7 + z * (kSin9 + z * (kSin11 + z * (kSin13 + z * (kSin15 + z * kSin17))))));
    return r + r * z * p;
}

inline double cosKernel(double r) {
    const double z = r * r;
    const double p = kCos4 + z * (kCos6 + z * (kCos8 + z * (kCos10 + z * (kCos12 + z * (kCos14 + z * (kCos16 + z * kCos18))))));
    return (1.0 - 0.5 * z) + z * z * p;
}

// x = k * pi/2 + r with r in about [-pi/4, pi/4]; returns r and puts k mod 4 in quadrant.
inline double reduce(double x, int& quadrant) {
    const double k = std::floor(x * kTwoOverPi + 0.5);
    const double r = ((x - k * kPio2Hi) - k * kPio2Mid) - k * kPio2Lo;
    const double m = k - 4.0 * std::floor(k * 0.25); // exact: k is an integer below 2^53
    quadrant = static_cast<int>(m);
    return r;
}

// asin on [0, 0.5].
inline double asinSeries(double x) {
    const double z = x * x;
    double p = kAsin[24];
    for (int i = 23; i >= 0; --i) p = kAsin[i] + z * p;
    return x + x * z * p;
}

} // namespace detail

inline double sin(double x) {
    if (!std::isfinite(x)) return std::numeric_limits<double>::quiet_NaN();
    int q = 0;
    const double r = detail::reduce(x, q);
    switch (q) {
    case 0: return detail::sinKernel(r);
    case 1: return detail::cosKernel(r);
    case 2: return -detail::sinKernel(r);
    default: return -detail::cosKernel(r);
    }
}

inline double cos(double x) {
    if (!std::isfinite(x)) return std::numeric_limits<double>::quiet_NaN();
    int q = 0;
    const double r = detail::reduce(x, q);
    switch (q) {
    case 0: return detail::cosKernel(r);
    case 1: return -detail::sinKernel(r);
    case 2: return -detail::cosKernel(r);
    default: return detail::sinKernel(r);
    }
}

// Defined on [-1, 1] (NaN outside), in [-pi/2, pi/2].
inline double asin(double x) {
    if (!(x >= -1.0 && x <= 1.0)) return std::numeric_limits<double>::quiet_NaN();
    const double a = x < 0.0 ? -x : x;
    double y = 0.0;
    if (a <= 0.5) {
        y = detail::asinSeries(a);
    } else {
        // asin(a) = pi/2 - 2 asin(sqrt((1 - a) / 2)); 1 - a is exact for a in [0.5, 1].
        const double s = std::sqrt((1.0 - a) * 0.5);
        y = detail::kPio2 - 2.0 * detail::asinSeries(s);
    }
    return x < 0.0 ? -y : y;
}

} // namespace spindle::det
