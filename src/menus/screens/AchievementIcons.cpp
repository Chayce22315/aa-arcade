// The achievements' line-art icons: lines, circles and the stroke font, like everything else.

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <vector>

#include "menus/screens/Common.hpp"

namespace spindle::menus {

using arcade::Achievement;
using render::Color;
using render::Vec2;
using screens::kTau;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// Points are in units of the icon's radius, centred on o.
struct Pen {
    render::Renderer2D& r;
    Vec2 o;
    float rad;
    float t; // stroke thickness
    Color col;

    Vec2 at(float x, float y) const { return {o.x + x * rad, o.y + y * rad}; }
    void line(float x0, float y0, float x1, float y1) const { r.line(at(x0, y0), at(x1, y1), t, col); }
    void path(std::initializer_list<Vec2> pts) const {
        std::vector<Vec2> out;
        out.reserve(pts.size());
        for (Vec2 p : pts) out.push_back(at(p.x, p.y));
        r.polyline(out, t, col);
    }
    void dot(float x, float y, float radius) const { r.fillCircle(at(x, y), radius * rad, col); }
    void ring(float x, float y, float radius) const { r.ring(at(x, y), radius * rad, t, col); }
    void box(float x, float y, float w, float h) const { path({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x, y}}); }
    void label(std::string_view s, float y, float maxCap) const {
        const float cap = screens::fitCap(s, rad * 1.5f, maxCap * rad);
        const Vec2 p = at(0.0f, y);
        r.text(s, {p.x, p.y - cap * 0.5f}, cap, col, render::Align::Center, t);
    }
    void crown(float cx, float cy, float w) const {
        const float h = w * 0.75f;
        path({{cx - w, cy}, {cx - w, cy - h}, {cx - w * 0.5f, cy - h * 0.45f}, {cx, cy - h * 1.35f}, {cx + w * 0.5f, cy - h * 0.45f}, {cx + w, cy - h},
              {cx + w, cy}, {cx - w, cy}});
        for (float k : {-1.0f, 0.0f, 1.0f}) dot(cx + k * w, cy - (k == 0.0f ? h * 1.35f : h) - 0.06f, 0.07f);
    }
    void spark(float x, float y, float size) const {
        line(x - size, y, x + size, y);
        line(x, y - size, x, y + size);
    }
};

} // namespace

void drawAchievementIcon(render::Renderer2D& r, Achievement a, Vec2 o, float rad, Color col) {
    const Pen p{r, o, rad, std::max(1.5f, rad * 0.09f), col};
    switch (a) {
    case Achievement::FirstPin: // one needle in a core
        p.dot(0.0f, 0.42f, 0.22f);
        p.line(0.0f, 0.42f, 0.0f, -0.48f);
        p.dot(0.0f, -0.56f, 0.16f);
        break;
    case Achievement::Round10:
        p.label("10", 0.08f, 0.8f);
        p.path({{-0.3f, -0.58f}, {0.0f, -0.78f}, {0.3f, -0.58f}}); // up a level
        break;
    case Achievement::Round25:
        p.label("25", 0.08f, 0.8f);
        p.path({{-0.3f, -0.58f}, {0.0f, -0.78f}, {0.3f, -0.58f}});
        p.path({{-0.3f, -0.44f}, {0.0f, -0.64f}, {0.3f, -0.44f}});
        break;
    case Achievement::CloseShaves: // two needles all but touching, and the glint between them
        p.dot(0.0f, 0.6f, 0.16f);
        p.line(0.0f, 0.6f, -0.22f, -0.42f);
        p.line(0.0f, 0.6f, 0.22f, -0.42f);
        p.dot(-0.24f, -0.5f, 0.15f);
        p.dot(0.24f, -0.5f, 0.15f);
        p.spark(0.0f, -0.8f, 0.12f);
        break;
    case Achievement::HotHands: // a flame with a flame inside
        p.path({{0.0f, -0.82f}, {0.36f, -0.25f}, {0.46f, 0.2f}, {0.3f, 0.56f}, {0.0f, 0.72f}, {-0.3f, 0.56f}, {-0.46f, 0.2f}, {-0.36f, -0.25f}, {0.0f, -0.82f}});
        p.path({{0.0f, -0.12f}, {0.18f, 0.22f}, {0.12f, 0.46f}, {0.0f, 0.52f}, {-0.12f, 0.46f}, {-0.18f, 0.22f}, {0.0f, -0.12f}});
        break;
    case Achievement::Crowned: p.crown(0.0f, 0.42f, 0.62f); break;
    case Achievement::Royalty: // a crown under an arc of five
        p.crown(0.0f, 0.55f, 0.5f);
        for (int i = 0; i < 5; ++i) {
            const float ang = kPi * (1.15f + 0.175f * static_cast<float>(i));
            p.dot(0.72f * std::cos(ang), 0.05f + 0.72f * std::sin(ang), 0.07f);
        }
        break;
    case Achievement::RingCollector:
        p.ring(-0.34f, 0.16f, 0.32f);
        p.ring(0.34f, 0.16f, 0.32f);
        p.ring(0.0f, -0.3f, 0.32f);
        break;
    case Achievement::TenThousand: p.label("10K", 0.0f, 0.62f); break;
    case Achievement::SixFigures: p.label("100K", 0.0f, 0.56f); break;
    case Achievement::OnTheBoard: // a score table: initials and scores
        p.box(-0.7f, -0.6f, 1.4f, 1.2f);
        for (float y : {-0.28f, 0.02f, 0.32f}) {
            p.line(-0.48f, y, -0.18f, y);
            p.line(0.02f, y, 0.48f, y);
        }
        break;
    case Achievement::Flawless: // a cut diamond
        p.path({{-0.36f, -0.56f}, {0.36f, -0.56f}, {0.66f, -0.2f}, {0.0f, 0.7f}, {-0.66f, -0.2f}, {-0.36f, -0.56f}});
        p.line(-0.66f, -0.2f, 0.66f, -0.2f);
        p.path({{-0.36f, -0.56f}, {-0.16f, -0.2f}, {0.0f, 0.7f}});
        p.path({{0.36f, -0.56f}, {0.16f, -0.2f}, {0.0f, 0.7f}});
        break;
    case Achievement::Tourist: { // a globe
        p.ring(0.0f, 0.0f, 0.7f);
        std::vector<Vec2> meridian;
        for (int i = 0; i <= 24; ++i) {
            const float ang = kTau * static_cast<float>(i) / 24.0f;
            meridian.push_back(p.at(0.3f * std::cos(ang), 0.7f * std::sin(ang)));
        }
        r.polyline(meridian, p.t, col);
        p.line(-0.7f, 0.0f, 0.7f, 0.0f);
        for (float y : {-0.38f, 0.38f}) {
            const float half = std::sqrt(0.49f - y * y);
            p.line(-half, y, half, y);
        }
        break;
    }
    case Achievement::ThousandNeedles: // a full circle
        for (int i = 0; i < 12; ++i) {
            const float ang = kTau * static_cast<float>(i) / 12.0f;
            p.line(0.0f, 0.0f, 0.62f * std::cos(ang), 0.62f * std::sin(ang));
            p.dot(0.7f * std::cos(ang), 0.7f * std::sin(ang), 0.08f);
        }
        p.dot(0.0f, 0.0f, 0.24f);
        break;
    case Achievement::LongDistance: // two cabinets, a dashed arc between them
        p.dot(-0.56f, 0.32f, 0.16f);
        p.dot(0.56f, 0.32f, 0.16f);
        for (int i = 0; i < 7; ++i) {
            const float a0 = kPi + kPi * (static_cast<float>(i) + 0.15f) / 7.0f, a1 = kPi + kPi * (static_cast<float>(i) + 0.7f) / 7.0f;
            p.line(0.56f * std::cos(a0), 0.32f + 0.56f * std::sin(a0), 0.56f * std::cos(a1), 0.32f + 0.56f * std::sin(a1));
        }
        break;
    case Achievement::PurplePatch: { // the SPINDLE: a spiral wound out to a ball
        std::vector<Vec2> spiral;
        constexpr int kSteps = 60;
        constexpr float kTurns = 1.8f;
        for (int i = 0; i <= kSteps; ++i) {
            const float k = static_cast<float>(i) / kSteps;
            const float ang = kTau * kTurns * k - kPi * 0.5f;
            const float rr = 0.06f + 0.6f * k;
            spiral.push_back(p.at(rr * std::cos(ang), rr * std::sin(ang)));
        }
        r.polyline(spiral, p.t, col);
        const Vec2 end = spiral.back();
        r.fillCircle(end, 0.13f * rad, col);
        break;
    }
    case Achievement::SnowedIn: // a snowflake
        for (int i = 0; i < 3; ++i) {
            const float ang = kPi * 0.5f + kPi * static_cast<float>(i) / 3.0f;
            const float cx = std::cos(ang), sy = std::sin(ang);
            p.line(-0.75f * cx, -0.75f * sy, 0.75f * cx, 0.75f * sy);
            for (float side : {-1.0f, 1.0f}) {
                const float bx = 0.46f * cx * side, by = 0.46f * sy * side;
                for (float turn : {-0.7f, 0.7f}) {
                    const float ba = ang + (side < 0.0f ? kPi : 0.0f) + turn;
                    p.line(bx, by, bx + 0.24f * std::cos(ba), by + 0.24f * std::sin(ba));
                }
            }
        }
        break;
    case Achievement::Unwrapped: // a present with its bow
        p.box(-0.58f, -0.16f, 1.16f, 0.82f);
        p.box(-0.68f, -0.36f, 1.36f, 0.2f);
        p.line(0.0f, -0.36f, 0.0f, 0.66f);
        p.ring(-0.17f, -0.52f, 0.15f);
        p.ring(0.17f, -0.52f, 0.15f);
        break;
    case Achievement::DoorOpener: // a door standing open
        p.box(-0.46f, -0.72f, 0.92f, 1.44f);
        p.path({{-0.46f, -0.72f}, {0.14f, -0.56f}, {0.14f, 0.56f}, {-0.46f, 0.72f}});
        p.dot(0.04f, 0.04f, 0.06f);
        break;
    case Achievement::AllWrappedUp: // the calendar, every door done
        p.box(-0.66f, -0.66f, 1.32f, 1.32f);
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 5; ++x) p.dot(-0.44f + 0.22f * static_cast<float>(x), -0.44f + 0.22f * static_cast<float>(y), 0.055f);
        break;
    case Achievement::Goodbye: { // the sun going down over the horizon
        p.line(-0.8f, 0.3f, 0.8f, 0.3f);
        std::vector<Vec2> arc;
        for (int i = 0; i <= 12; ++i) {
            const float ang = kPi + kPi * static_cast<float>(i) / 12.0f;
            arc.push_back(p.at(0.42f * std::cos(ang), 0.3f + 0.42f * std::sin(ang)));
        }
        p.r.polyline(arc, p.t, p.col);
        for (float share : {-0.75f, -0.5f, -0.25f}) {
            const float ang = kPi * share;
            p.line(0.56f * std::cos(ang), 0.3f + 0.56f * std::sin(ang), 0.76f * std::cos(ang), 0.3f + 0.76f * std::sin(ang));
        }
        p.line(-0.5f, 0.52f, 0.5f, 0.52f);
        p.line(-0.28f, 0.7f, 0.28f, 0.7f);
        break;
    }
    case Achievement::Count: break;
    }
}

} // namespace spindle::menus
