#pragma once
// Backend-independent 2D drawing: a SpriteBatch records textured triangles
// into a DrawList (vertices plus state-change batches); a backend (vitaGL on
// the Vita, the software rasteriser in host tests) consumes the DrawList.
//
// Conventions (AndEngine/GLES1 as osu!droid uses it):
//  - Screen space in pixels, origin top-left, y down; 960x544 on the Vita.
//  - Vertex colour is a straight-alpha tint multiplied with the texture.
//  - Blend modes: Alpha (src*a + dst*(1-a)), Premultiplied (src + dst*(1-a),
//    BILINEAR_PREMULTIPLYALPHA textures), Additive (src*a + dst).
//  - Depth: test uses GL_LESS and the buffer clears to 1. osu!droid's slider
//    bodies draw every triangle at z = 0 after clearing depth, so each pixel
//    is written once per slider: the first layer drawn there wins.

#include <cstdint>
#include <vector>

namespace odv::gfx {

using TextureId = uint32_t;
constexpr TextureId kNoTexture = 0;  // untextured: vertex colour only

struct Rgba8 {
    uint8_t r = 255, g = 255, b = 255, a = 255;
    static Rgba8 fromFloat(float r, float g, float b, float a = 1.f);
    bool operator==(const Rgba8& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

struct Vertex {
    float x, y, z;
    float u, v;
    Rgba8 color;
};

enum class BlendMode : uint8_t { Alpha, Premultiplied, Additive };

struct DepthState {
    bool test = false;
    bool write = false;
    bool operator==(const DepthState& o) const { return test == o.test && write == o.write; }
};

struct DrawBatch {
    TextureId texture = kNoTexture;
    BlendMode blend = BlendMode::Alpha;
    DepthState depth;
    bool clearDepthBefore = false;
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;  // triangle list: a multiple of 3
};

struct DrawList {
    std::vector<Vertex> vertices;
    std::vector<DrawBatch> batches;
    void clear() {
        vertices.clear();
        batches.clear();
    }
};

// A region of a texture (an atlas entry or a whole texture), in texture pixels.
struct TextureRegion {
    TextureId texture = kNoTexture;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    int width = 0, height = 0;  // size in pixels, used as the default draw size
    bool valid() const { return width > 0 && height > 0; }
};

// 2D affine transform: x' = a*x + c*y + tx, y' = b*x + d*y + ty.
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    static Affine translation(float x, float y) { return {1, 0, 0, 1, x, y}; }
    static Affine scaling(float sx, float sy) { return {sx, 0, 0, sy, 0, 0}; }
    static Affine rotation(float radians);
    Affine operator*(const Affine& o) const;  // this after o
    void apply(float x, float y, float& ox, float& oy) const {
        ox = a * x + c * y + tx;
        oy = b * x + d * y + ty;
    }
};

class SpriteBatch {
public:
    explicit SpriteBatch(DrawList& list) : list_(list) {}

    void pushTransform(const Affine& t);
    void popTransform();
    const Affine& transform() const { return stack_.empty() ? identity_ : stack_.back(); }

    void setBlend(BlendMode b) { blend_ = b; }
    void setDepth(DepthState d) { depth_ = d; }
    void setZ(float z) { z_ = z; }
    // glClear(GL_DEPTH_BUFFER_BIT) before the next draw.
    void clearDepth() { pendingClear_ = true; }
    // Multiplies the alpha of everything drawn afterwards (a parent entity's alpha), 0..1.
    void setAlphaScale(float a) { alphaScale_ = a; }
    float alphaScale() const { return alphaScale_; }

    struct QuadOptions {
        float rotation = 0;           // radians, around the origin
        float originX = 0, originY = 0;  // pivot, in destination pixels from the top-left
        bool flipX = false, flipY = false;
    };
    // Draws `region` stretched to (x, y, w, h) before the transform.
    void drawQuad(const TextureRegion& region, float x, float y, float w, float h, Rgba8 color, const QuadOptions& opt);
    void drawQuad(const TextureRegion& region, float x, float y, float w, float h, Rgba8 color = {}) {
        drawQuad(region, x, y, w, h, color, QuadOptions{});
    }
    // Untextured triangles (pairs of floats, three points per triangle).
    void drawTriangles(const float* xy, size_t pointCount, Rgba8 color);

private:
    DrawList& list_;
    std::vector<Affine> stack_;
    Affine identity_;
    BlendMode blend_ = BlendMode::Alpha;
    DepthState depth_;
    float z_ = 0;
    float alphaScale_ = 1.f;
    bool pendingClear_ = false;

    DrawBatch& batchFor(TextureId texture);
    void emit(float x, float y, float u, float v, Rgba8 c);
};

} // namespace odv::gfx
