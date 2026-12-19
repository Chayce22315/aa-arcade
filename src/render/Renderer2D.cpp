#include "render/Renderer2D.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "render/StrokeFont.hpp"

namespace spindle::render {
namespace {
constexpr float kFeather = 1.0f;
constexpr std::size_t kFlushVertices = 60000;
} // namespace

void Renderer2D::begin(Color clearColor) {
    vertices_.clear();
    indices_.clear();
    batchTexture_ = nullptr;
    calls_ = 0;
    frameVertices_ = 0;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    remap_ = true;
    if (theme_ && !theme_->identity) clearColor = themeColor(*theme_, clearColor);
    SDL_SetRenderDrawColorFloat(renderer_, clearColor.r, clearColor.g, clearColor.b, 1.0f);
    SDL_RenderClear(renderer_);
}

void Renderer2D::end() {
    flush();
    lastVertices_ = frameVertices_;
    lastCalls_ = calls_;
}

void Renderer2D::flush() {
    if (indices_.empty()) return;
    SDL_RenderGeometry(renderer_, batchTexture_, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(),
                       static_cast<int>(indices_.size()));
    frameVertices_ += vertices_.size();
    ++calls_;
    vertices_.clear();
    indices_.clear();
}

void Renderer2D::prepare(SDL_Texture* texture) {
    if (texture != batchTexture_ || vertices_.size() > kFlushVertices) {
        flush();
        batchTexture_ = texture;
    }
}

int Renderer2D::vertex(float x, float y, Color c, float u, float v0) {
    SDL_Vertex v;
    v.position = {x * current_.scaleX + current_.offset.x, y * current_.scaleY + current_.offset.y};
    if (remap_ && theme_ && !theme_->identity && !batchTexture_) {
        if (c.r != remapIn_.r || c.g != remapIn_.g || c.b != remapIn_.b || c.a != remapIn_.a) {
            remapIn_ = c;
            remapOut_ = themeColor(*theme_, c);
        }
        c = remapOut_;
    }
    v.color = {c.r, c.g, c.b, c.a};
    v.tex_coord = {u, v0};
    vertices_.push_back(v);
    return static_cast<int>(vertices_.size() - 1);
}

void Renderer2D::tri(int a, int b, int c) {
    indices_.push_back(a);
    indices_.push_back(b);
    indices_.push_back(c);
}

const std::vector<Vec2>& Renderer2D::unitCircle(int segments) {
    auto it = circles_.find(segments);
    if (it != circles_.end()) return it->second;
    std::vector<Vec2> pts(static_cast<std::size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        const float a = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(segments);
        pts[static_cast<std::size_t>(i)] = {std::cos(a), std::sin(a)};
    }
    return circles_.emplace(segments, std::move(pts)).first->second;
}

void Renderer2D::fillRect(const Rect& r, Color c) {
    prepare(nullptr);
    const int a = vertex(r.x, r.y, c), b = vertex(r.x + r.w, r.y, c), d = vertex(r.x + r.w, r.y + r.h, c),
              e = vertex(r.x, r.y + r.h, c);
    tri(a, b, d);
    tri(a, d, e);
}

void Renderer2D::fillCircle(Vec2 center, float radius, Color c) {
    if (!(radius > 0.0f) || !std::isfinite(radius)) return;
    prepare(nullptr);
    const int segments = std::clamp(static_cast<int>(std::ceil(2.0f * std::numbers::pi_v<float> * radius / 2.5f)), 12, 256);
    const auto& unit = unitCircle(segments);
    const float inner = std::max(0.0f, radius - kFeather * 0.5f);
    const float outer = radius + kFeather * 0.5f;
    const Color edge = c.withAlpha(0.0f);
    const int centre = vertex(center.x, center.y, c);
    const int first = static_cast<int>(vertices_.size());
    for (const Vec2& u : unit) {
        vertex(center.x + u.x * inner, center.y + u.y * inner, c);
        vertex(center.x + u.x * outer, center.y + u.y * outer, edge);
    }
    for (int i = 0; i < segments; ++i) {
        const int j = (i + 1) % segments;
        const int in0 = first + 2 * i, out0 = in0 + 1, in1 = first + 2 * j, out1 = in1 + 1;
        tri(centre, in0, in1);
        tri(in0, out0, out1);
        tri(in0, out1, in1);
    }
}

void Renderer2D::ring(Vec2 center, float radius, float thickness, Color c) {
    if (!(radius > 0.0f) || !(thickness > 0.0f)) return;
    prepare(nullptr);
    const int segments = std::clamp(static_cast<int>(std::ceil(2.0f * std::numbers::pi_v<float> * radius / 2.5f)), 16, 256);
    const auto& unit = unitCircle(segments);
    const float alpha = std::min(1.0f, thickness);
    const Color solid = c.withAlpha(alpha);
    const Color edge = c.withAlpha(0.0f);
    const float half = std::max(0.0f, thickness * 0.5f - kFeather * 0.5f);
    const float r0 = radius - half - kFeather, r1 = radius - half, r2 = radius + half, r3 = radius + half + kFeather;
    const int first = static_cast<int>(vertices_.size());
    for (const Vec2& u : unit) {
        vertex(center.x + u.x * r0, center.y + u.y * r0, edge);
        vertex(center.x + u.x * r1, center.y + u.y * r1, solid);
        vertex(center.x + u.x * r2, center.y + u.y * r2, solid);
        vertex(center.x + u.x * r3, center.y + u.y * r3, edge);
    }
    for (int i = 0; i < segments; ++i) {
        const int j = (i + 1) % segments;
        for (int k = 0; k < 3; ++k) {
            const int a = first + 4 * i + k, b = first + 4 * i + k + 1, d = first + 4 * j + k, e = first + 4 * j + k + 1;
            tri(a, b, e);
            tri(a, e, d);
        }
    }
}

void Renderer2D::line(Vec2 a, Vec2 b, float thickness, Color c) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (!(thickness > 0.0f) || !std::isfinite(len)) return;
    prepare(nullptr);
    // Direction and normal; a zero-length line becomes a square dot.
    const float ux = len > 1e-6f ? dx / len : 1.0f, uy = len > 1e-6f ? dy / len : 0.0f;
    const float nx = -uy, ny = ux;
    const float alpha = std::min(1.0f, thickness);
    const float half = std::max(0.0f, thickness * 0.5f - kFeather * 0.5f);
    const Color solid = c.withAlpha(alpha);
    const Color edge = c.withAlpha(0.0f);
    // Inner rectangle extended by `half` along the line (square caps), outer one by a further feather.
    const float ix = ux * half, iy = uy * half, ox = ux * (half + kFeather), oy = uy * (half + kFeather);
    const float inx = nx * half, iny = ny * half, onx = nx * (half + kFeather), ony = ny * (half + kFeather);
    const int i0 = vertex(a.x - ix + inx, a.y - iy + iny, solid);
    const int i1 = vertex(b.x + ix + inx, b.y + iy + iny, solid);
    const int i2 = vertex(b.x + ix - inx, b.y + iy - iny, solid);
    const int i3 = vertex(a.x - ix - inx, a.y - iy - iny, solid);
    const int o0 = vertex(a.x - ox + onx, a.y - oy + ony, edge);
    const int o1 = vertex(b.x + ox + onx, b.y + oy + ony, edge);
    const int o2 = vertex(b.x + ox - onx, b.y + oy - ony, edge);
    const int o3 = vertex(a.x - ox - onx, a.y - oy - ony, edge);
    tri(i0, i1, i2);
    tri(i0, i2, i3);
    const int in[4] = {i0, i1, i2, i3};
    const int out[4] = {o0, o1, o2, o3};
    for (int k = 0; k < 4; ++k) {
        const int n = (k + 1) % 4;
        tri(in[k], out[k], out[n]);
        tri(in[k], out[n], in[n]);
    }
}

void Renderer2D::polyline(std::span<const Vec2> points, float thickness, Color c) {
    if (points.size() < 2) return;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) line(points[i], points[i + 1], thickness, c);
    // Round joins hide the square caps at corners of thick strokes.
    if (thickness > 2.5f)
        for (std::size_t i = 1; i + 1 < points.size(); ++i) fillCircle(points[i], thickness * 0.5f, c);
}

void Renderer2D::sprite(SDL_Texture* texture, Vec2 center, float w, float h, float angle, Color c, Rect uv) {
    if (!texture || !(w > 0.0f) || !(h > 0.0f) || !std::isfinite(w) || !std::isfinite(h) || !std::isfinite(angle)) return;
    prepare(texture);
    const float cs = std::cos(angle), sn = std::sin(angle);
    const auto corner = [&](float lx, float ly) { return Vec2{center.x + lx * cs - ly * sn, center.y + lx * sn + ly * cs}; };
    const float hw = w * 0.5f, hh = h * 0.5f;
    const Vec2 tl = corner(-hw, -hh), tr = corner(hw, -hh), br = corner(hw, hh), bl = corner(-hw, hh);
    const int a = vertex(tl.x, tl.y, c, uv.x, uv.y), b = vertex(tr.x, tr.y, c, uv.x + uv.w, uv.y),
              d = vertex(br.x, br.y, c, uv.x + uv.w, uv.y + uv.h), e = vertex(bl.x, bl.y, c, uv.x, uv.y + uv.h);
    tri(a, b, d);
    tri(a, d, e);
}

float Renderer2D::textWidth(std::string_view s, float capHeight) { return measureText(s, capHeight); }

void Renderer2D::gradientRect(const Rect& r, Color top, Color bottom) {
    if (!(r.w > 0.0f) || !(r.h > 0.0f)) return;
    prepare(nullptr);
    const int a = vertex(r.x, r.y, top), b = vertex(r.x + r.w, r.y, top), d = vertex(r.x + r.w, r.y + r.h, bottom),
              e = vertex(r.x, r.y + r.h, bottom);
    tri(a, b, d);
    tri(a, d, e);
}

void Renderer2D::gradientRectH(const Rect& r, Color left, Color right) {
    if (!(r.w > 0.0f) || !(r.h > 0.0f)) return;
    prepare(nullptr);
    const int a = vertex(r.x, r.y, left), b = vertex(r.x + r.w, r.y, right), d = vertex(r.x + r.w, r.y + r.h, right),
              e = vertex(r.x, r.y + r.h, left);
    tri(a, b, d);
    tri(a, d, e);
}

void Renderer2D::gradientQuad(SDL_Texture* texture, const Rect& dst, Color top, Color bottom) {
    if (!texture || !(dst.w > 0.0f) || !(dst.h > 0.0f)) return;
    prepare(texture);
    const int a = vertex(dst.x, dst.y, top, 0.0f, 0.0f), b = vertex(dst.x + dst.w, dst.y, top, 1.0f, 0.0f),
              d = vertex(dst.x + dst.w, dst.y + dst.h, bottom, 1.0f, 1.0f), e = vertex(dst.x, dst.y + dst.h, bottom, 0.0f, 1.0f);
    tri(a, b, d);
    tri(a, d, e);
}

void Renderer2D::pushTransform(float scale, Vec2 offset) { pushTransform(scale, scale, offset); }

void Renderer2D::pushTransform(float scaleX, float scaleY, Vec2 offset) {
    transforms_.push_back(current_);
    // New point = (p * scale + offset) mapped through the transform already in place.
    current_ = {current_.scaleX * scaleX, current_.scaleY * scaleY,
                {offset.x * current_.scaleX + current_.offset.x, offset.y * current_.scaleY + current_.offset.y}};
}

void Renderer2D::popTransform() {
    if (transforms_.empty()) return;
    current_ = transforms_.back();
    transforms_.pop_back();
}

bool Renderer2D::beginLayer(int slot, int w, int h, bool smooth) {
    if (!layersSupported_ || activeLayer_ >= 0 || slot < 0 || slot >= kLayerSlots || w <= 0 || h <= 0) return false;
    Layer& l = layers_[static_cast<std::size_t>(slot)];
    if (!l.texture || l.w != w || l.h != h) {
        if (l.texture) SDL_DestroyTexture(l.texture);
        l.texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, w, h);
        if (!l.texture) {
            SDL_Log("render: no render targets (%s); layers drawn flat", SDL_GetError());
            layersSupported_ = false;
            return false;
        }
        l.w = w;
        l.h = h;
        SDL_SetTextureBlendMode(l.texture, SDL_BLENDMODE_BLEND);
    }
    SDL_SetTextureScaleMode(l.texture, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    flush();
    if (!SDL_SetRenderTarget(renderer_, l.texture)) {
        SDL_Log("render: cannot draw into a layer (%s); layers drawn flat", SDL_GetError());
        layersSupported_ = false;
        return false;
    }
    SDL_SetRenderDrawColorFloat(renderer_, 0.0f, 0.0f, 0.0f, 0.0f);
    SDL_RenderClear(renderer_);
    activeLayer_ = slot;
    return true;
}

SDL_Texture* Renderer2D::endLayer() {
    if (activeLayer_ < 0) return nullptr;
    flush();
    SDL_SetRenderTarget(renderer_, nullptr);
    SDL_Texture* t = layers_[static_cast<std::size_t>(activeLayer_)].texture;
    activeLayer_ = -1;
    ++layersDrawn_;
    return t;
}

void Renderer2D::releaseLayers() {
    for (Layer& l : layers_) {
        if (l.texture) SDL_DestroyTexture(l.texture);
        l = {};
    }
    activeLayer_ = -1;
}

void Renderer2D::text(std::string_view s, Vec2 pos, float capHeight, Color c, Align align, float thickness) {
    if (s.empty() || !(capHeight > 0.0f)) return;
    const float w = measureText(s, capHeight);
    Vec2 origin = pos;
    if (align == Align::Center) origin.x -= w * 0.5f;
    if (align == Align::Right) origin.x -= w;
    const float t = thickness > 0.0f ? thickness : std::max(1.25f, capHeight * 0.11f);
    textScratch_.clear();
    layoutText(s, capHeight, origin, textScratch_);
    for (const auto& stroke : textScratch_) polyline(stroke, t, c);
}

} // namespace spindle::render
