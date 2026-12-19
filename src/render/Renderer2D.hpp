#pragma once

#include <array>
#include <map>
#include <span>
#include <string_view>
#include <vector>

#include <SDL3/SDL.h>

#include "render/Geometry2D.hpp"
#include "render/Theme.hpp"

namespace spindle::render {

enum class Align { Left, Center, Right };

// Immediate-mode 2D drawing batched into one SDL_RenderGeometry call per frame. Every edge gets a
// one-pixel alpha feather, which gives clean anti-aliased circles and lines on any SDL backend
// without shaders. Coordinates are output pixels, y down.
class Renderer2D {
public:
    explicit Renderer2D(SDL_Renderer* renderer) : renderer_(renderer) {}
    ~Renderer2D() { releaseLayers(); }
    Renderer2D(const Renderer2D&) = delete;
    Renderer2D& operator=(const Renderer2D&) = delete;

    void begin(Color clearColor);
    // The colour theme (render/Theme.hpp): the clear colour and every untextured vertex colour go
    // through it, so screens draw in the classic palette. Textured quads (sprites, layers drawn back)
    // keep their tint. nullptr = classic. setRemap(false) draws raw, for the theme's own backdrop.
    void setTheme(const Theme* theme) {
        theme_ = theme;
        remapIn_ = {-1.0f, -1.0f, -1.0f, -1.0f};
    }
    const Theme& theme() const { return theme_ ? *theme_ : render::theme(ThemeId::Classic); }
    void setRemap(bool on) { remap_ = on; }
    void end(); // flushes the batch

    void fillRect(const Rect& r, Color c);
    void fillCircle(Vec2 center, float radius, Color c);
    void ring(Vec2 center, float radius, float thickness, Color c);
    void line(Vec2 a, Vec2 b, float thickness, Color c);
    void polyline(std::span<const Vec2> points, float thickness, Color c);

    // Draws part of a texture as a quad of size w x h centred on center, rotated by angle radians
    // (clockwise on screen) and tinted by c. uv selects the texture region in 0..1 coordinates.
    // Textured quads share the batch with the shapes; changing texture flushes it, keeping draw order.
    void sprite(SDL_Texture* texture, Vec2 center, float w, float h, float angle, Color c, Rect uv = {0.0f, 0.0f, 1.0f, 1.0f});

    // Draws text with the built-in stroke font. pos is the cap-top anchor (left, centre or right).
    void text(std::string_view s, Vec2 pos, float capHeight, Color c, Align align = Align::Left, float thickness = 0.0f);
    static float textWidth(std::string_view s, float capHeight);

    // A vertical colour gradient over a rectangle (top colour to bottom colour).
    void gradientRect(const Rect& r, Color top, Color bottom);
    // A horizontal colour gradient over a rectangle (left colour to right colour).
    void gradientRectH(const Rect& r, Color left, Color right);
    // A texture drawn over dst with a vertical gradient tint (multiplied with the texture).
    void gradientQuad(SDL_Texture* texture, const Rect& dst, Color top, Color bottom);

    // Every vertex position is mapped p * scale + offset while a transform is pushed; transforms
    // compose. Used to draw a lane's circle smaller, and a lane into a small layer.
    void pushTransform(float scale, Vec2 offset);
    // The same with separate x and y scales (a medal turning over squashes only x).
    void pushTransform(float scaleX, float scaleY, Vec2 offset);
    void popTransform();

    // Off-screen layers: everything drawn between beginLayer and endLayer goes into a w x h texture
    // (one per slot, kept between frames) instead of the screen. beginLayer returns false when the
    // renderer has no render targets; nothing is redirected then. endLayer returns the texture,
    // filtered with nearest-neighbour sampling, so drawing it bigger gives chunky pixels (smooth: linear
    // filtering instead, so a small layer drawn big comes out soft).
    bool beginLayer(int slot, int w, int h, bool smooth = false);
    // Slots 0..3 belong to the stations' lanes; kOverlaySlot and the kOverlaySlots - 1 after it to
    // full-screen overlays (the pause menu's frost, made in passes).
    static constexpr int kOverlaySlot = 4;
    static constexpr int kOverlaySlots = 3;
    SDL_Texture* endLayer();
    void releaseLayers(); // the GPU device was reset: textures are made again on next use
    bool layersSupported() const { return layersSupported_; }
    std::size_t layersDrawn() const { return layersDrawn_; }

    std::size_t lastVertexCount() const { return lastVertices_; }
    std::size_t lastDrawCalls() const { return lastCalls_; }

private:
    void prepare(SDL_Texture* texture);
    int vertex(float x, float y, Color c, float u = 0.0f, float v = 0.0f);
    void tri(int a, int b, int c);
    const std::vector<Vec2>& unitCircle(int segments);
    void flush();

    struct Transform {
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        Vec2 offset{0.0f, 0.0f};
    };
    struct Layer {
        SDL_Texture* texture = nullptr;
        int w = 0;
        int h = 0;
    };
    static constexpr int kLayerSlots = kOverlaySlot + kOverlaySlots;

    SDL_Renderer* renderer_ = nullptr;
    std::vector<Transform> transforms_;
    Transform current_;
    std::array<Layer, kLayerSlots> layers_{};
    int activeLayer_ = -1;
    bool layersSupported_ = true;
    std::size_t layersDrawn_ = 0;
    SDL_Texture* batchTexture_ = nullptr;
    const Theme* theme_ = nullptr;
    bool remap_ = true;
    Color remapIn_{-1.0f, -1.0f, -1.0f, -1.0f}; // the last colour remapped (runs of vertices share one)
    Color remapOut_{};
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
    std::map<int, std::vector<Vec2>> circles_;
    std::vector<std::vector<Vec2>> textScratch_;
    std::size_t lastVertices_ = 0;
    std::size_t lastCalls_ = 0;
    std::size_t calls_ = 0;
    std::size_t frameVertices_ = 0;
};

} // namespace spindle::render
