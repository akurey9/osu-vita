#include "gfx/DrawList.h"

#include <algorithm>
#include <cmath>

namespace odv::gfx {

Rgba8 Rgba8::fromFloat(float r, float g, float b, float a) {
    auto c = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
    return {c(r), c(g), c(b), c(a)};
}

Affine Affine::rotation(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    return {c, s, -s, c, 0, 0};
}

Affine Affine::operator*(const Affine& o) const {
    return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.tx + c * o.ty + tx,
            b * o.tx + d * o.ty + ty};
}

void SpriteBatch::pushTransform(const Affine& t) { stack_.push_back(transform() * t); }

void SpriteBatch::popTransform() {
    if (!stack_.empty()) stack_.pop_back();
}

DrawBatch& SpriteBatch::batchFor(TextureId texture) {
    auto& b = list_.batches;
    const bool reuse = !b.empty() && !pendingClear_ && b.back().texture == texture && b.back().blend == blend_ &&
                       b.back().depth == depth_;
    if (!reuse) {
        DrawBatch nb;
        nb.texture = texture;
        nb.blend = blend_;
        nb.depth = depth_;
        nb.clearDepthBefore = pendingClear_;
        nb.firstVertex = static_cast<uint32_t>(list_.vertices.size());
        b.push_back(nb);
        pendingClear_ = false;
    }
    return b.back();
}

void SpriteBatch::emit(float x, float y, float u, float v, Rgba8 c) {
    float sx, sy;
    transform().apply(x, y, sx, sy);
    if (alphaScale_ < 1.f) c.a = static_cast<uint8_t>(static_cast<float>(c.a) * (alphaScale_ < 0.f ? 0.f : alphaScale_) + 0.5f);
    list_.vertices.push_back(Vertex{sx, sy, z_, u, v, c});
}

void SpriteBatch::drawQuad(const TextureRegion& region, float x, float y, float w, float h, Rgba8 color,
                           const QuadOptions& opt) {
    DrawBatch& batch = batchFor(region.texture);

    float u0 = region.u0, u1 = region.u1, v0 = region.v0, v1 = region.v1;
    if (opt.flipX) std::swap(u0, u1);
    if (opt.flipY) std::swap(v0, v1);

    // Corners relative to the pivot, rotated, then placed.
    const float px = x + opt.originX, py = y + opt.originY;
    const float cs = std::cos(opt.rotation), sn = std::sin(opt.rotation);
    auto corner = [&](float lx, float ly, float& ox, float& oy) {
        const float rx = lx - opt.originX, ry = ly - opt.originY;
        ox = px + rx * cs - ry * sn;
        oy = py + rx * sn + ry * cs;
    };
    float x0, y0, x1, y1, x2, y2, x3, y3;
    corner(0, 0, x0, y0);
    corner(w, 0, x1, y1);
    corner(w, h, x2, y2);
    corner(0, h, x3, y3);

    emit(x0, y0, u0, v0, color);
    emit(x1, y1, u1, v0, color);
    emit(x2, y2, u1, v1, color);
    emit(x0, y0, u0, v0, color);
    emit(x2, y2, u1, v1, color);
    emit(x3, y3, u0, v1, color);
    batch.vertexCount += 6;
}

void SpriteBatch::drawTriangles(const float* xy, size_t pointCount, Rgba8 color) {
    pointCount -= pointCount % 3;
    if (pointCount == 0) return;
    DrawBatch& batch = batchFor(kNoTexture);
    for (size_t i = 0; i < pointCount; ++i) emit(xy[2 * i], xy[2 * i + 1], 0, 0, color);
    batch.vertexCount += static_cast<uint32_t>(pointCount);
}

} // namespace odv::gfx
