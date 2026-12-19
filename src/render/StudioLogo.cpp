#include "render/StudioLogo.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace spindle::render {

namespace {

// The approved drawing (the studio's draft 4), on a 512 x 512 board.
constexpr int kN = 512;
constexpr int kBlock = 64;                            // the board's blocks; inside them the squares get finer
constexpr std::array<int, 3> kSizes{64, 32, 16};      // coarse at the top-left, fine toward the bottom-right
constexpr int kBit = 8;                               // what the cut and the loose bits work in
constexpr std::array<std::string_view, 7> kP{"#####.", "##..##", "##..##", "#####.", "##....", "##....", "##...."};
constexpr int kCell = 40;                             // one of the P's cells
constexpr int kOx = kN - 6 * kCell - 30;              // the P's top-left
constexpr int kOy = kN - 7 * kCell - 30;
constexpr int kMargin = 26;                           // black between the board and the P
constexpr double kDetachFrom = 0.52;                  // how far toward the P's bottom-right bits start to come loose

struct Rgb {
    double r, g, b;
};
constexpr Rgb kLight0{226, 222, 232}, kLight1{190, 140, 255}; // light squares: soft white to lilac
constexpr Rgb kDark0{30, 28, 36}, kDark1{62, 22, 112};        // dark squares: charcoal to deep purple

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

Color mix(Rgb a, Rgb b, double t) {
    const auto channel = [t](double from, double to) { return static_cast<float>(std::round(from + (to - from) * t) / 255.0); };
    return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), 1.0f};
}

bool inP(int x, int y) {
    if (x < kOx || y < kOy) return false;
    const int cx = (x - kOx) / kCell, cy = (y - kOy) / kCell;
    return cx < 6 && cy < 7 && kP[static_cast<std::size_t>(cy)][static_cast<std::size_t>(cx)] == '#';
}

// The board's corner round the P, cut away (the P itself shows the board).
bool erased(int x, int y) { return x >= kOx - kMargin && y >= kOy - kMargin; }

// A fixed hash in [0, 1): the same picture every time. Unsigned arithmetic wraps, and only the low 32
// bits are kept, so it matches the drawing's arbitrary-precision original.
double hash(int i, int j, int k = 0) {
    std::uint64_t v = (static_cast<std::uint64_t>(i) * 73856093u) ^ (static_cast<std::uint64_t>(j) * 19349663u) ^
                      (static_cast<std::uint64_t>(k) * 83492791u);
    v = ((v ^ (v >> 13)) * 1274126177u) & 0xffffffffu;
    return static_cast<double>(v ^ (v >> 16)) / 4294967296.0;
}

// One 8-pixel bit of the board: drawn where it is, loose (drifted to `at` and smaller), or not drawn.
struct Bit {
    enum class Fate { Drawn, Drifted, Gone } fate = Fate::Drawn;
    Rect at;
};

Bit bitAt(int px, int py) {
    Bit b;
    b.at = {static_cast<float>(px), static_cast<float>(py), static_cast<float>(kBit), static_cast<float>(kBit)};
    const int cx = px + kBit / 2, cy = py + kBit / 2;
    const bool p = inP(cx, cy);
    if (!p && erased(cx, cy)) {
        b.fate = Bit::Fate::Gone;
        return b;
    }
    if (!p) return b;
    // How far toward the P's own bottom-right corner: 0 at its top-left, 1 at its bottom-right.
    const double u = (static_cast<double>(px - kOx) / (6 * kCell) + static_cast<double>(py - kOy) / (7 * kCell)) / 2.0;
    const double k = clamp01((u - kDetachFrom) / (1.0 - kDetachFrom));
    const int i = px / kBit, j = py / kBit;
    if (k <= 0.0 || hash(i, j) >= k * 0.9) return b;
    if (hash(i, j, 1) >= 0.55) { // some drift off, the rest are gone
        b.fate = Bit::Fate::Gone;
        return b;
    }
    const double off = 10.0 + 90.0 * k * hash(i, j, 2);
    const double jx = (hash(i, j, 3) - 0.5) * 0.6 * off; // not all on one line
    const double size = std::max(3.0, std::round(8.0 * (1.0 - 0.5 * k * hash(i, j, 4))));
    b.fate = Bit::Fate::Drifted;
    b.at = {static_cast<float>(px + off + jx), static_cast<float>(py + off - jx), static_cast<float>(size), static_cast<float>(size)};
    return b;
}

std::vector<LogoSquare> build() {
    std::vector<LogoSquare> out;
    for (int by = 0; by < kN / kBlock; ++by)
        for (int bx = 0; bx < kN / kBlock; ++bx) {
            const int s = kSizes[static_cast<std::size_t>(std::min(2, (bx + by) * 3 / 15))];
            for (int y = by * kBlock; y < (by + 1) * kBlock; y += s)
                for (int x = bx * kBlock; x < (bx + 1) * kBlock; x += s) {
                    const double t = clamp01((x + s / 2.0 + y + s / 2.0) / (2.0 * kN) * 1.15 - 0.05);
                    const Color c = ((x / s + y / s) % 2 == 0) ? mix(kLight0, kLight1, t) : mix(kDark0, kDark1, t);
                    // A square with every bit in place is one square; the rest go bit by bit.
                    bool whole = true;
                    for (int py = y; py < y + s && whole; py += kBit)
                        for (int px = x; px < x + s && whole; px += kBit)
                            if (bitAt(px, py).fate != Bit::Fate::Drawn) whole = false;
                    if (whole) {
                        out.push_back({{static_cast<float>(x), static_cast<float>(y), static_cast<float>(s), static_cast<float>(s)}, c});
                        continue;
                    }
                    for (int py = y; py < y + s; py += kBit)
                        for (int px = x; px < x + s; px += kBit)
                            if (const Bit b = bitAt(px, py); b.fate != Bit::Fate::Gone) out.push_back({b.at, c});
                }
        }
    return out;
}

} // namespace

const std::vector<LogoSquare>& studioLogo() {
    static const std::vector<LogoSquare> squares = build();
    return squares;
}

} // namespace spindle::render
