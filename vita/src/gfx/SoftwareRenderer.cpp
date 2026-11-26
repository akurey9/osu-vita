#include "gfx/SoftwareRenderer.h"

#include <algorithm>
#include <cmath>

namespace odv::gfx {

SoftwareRenderer::SoftwareRenderer(int width, int height)
    : width_(width), height_(height), color_(static_cast<size_t>(width) * height * 4, 0.f),
      depth_(static_cast<size_t>(width) * height, 1.f) {}

TextureId SoftwareRenderer::createTexture(const Image& image, bool premultiply) {
    const TextureId id = nextId_++;
    Image copy = image;
    if (premultiply) {
        for (size_t i = 0; i < copy.rgba.size(); i += 4) {
            const unsigned a = copy.rgba[i + 3];
            for (int c = 0; c < 3; ++c) copy.rgba[i + c] = static_cast<uint8_t>((copy.rgba[i + c] * a + 127) / 255);
        }
    }
    textures_[id] = std::move(copy);
    return id;
}

size_t SoftwareRenderer::textureBytesInUse() const {
    size_t total = 0;
    for (const auto& [id, img] : textures_) {
        (void)id;
        total += img.rgba.size();
    }
    return total;
}

void SoftwareRenderer::clear(Rgba8 c) {
    for (size_t i = 0; i < color_.size(); i += 4) {
        color_[i] = c.r / 255.f;
        color_[i + 1] = c.g / 255.f;
        color_[i + 2] = c.b / 255.f;
        color_[i + 3] = c.a / 255.f;
    }
    std::fill(depth_.begin(), depth_.end(), 1.f);
}

Rgba8 SoftwareRenderer::pixel(int x, int y) const {
    const float* p = &color_[(static_cast<size_t>(y) * width_ + x) * 4];
    return Rgba8::fromFloat(p[0], p[1], p[2], p[3]);
}

void SoftwareRenderer::sample(const Image& tex, float u, float v, float out[4]) const {
    // GL_LINEAR with GL_CLAMP_TO_EDGE.
    const float fx = u * tex.width - 0.5f, fy = v * tex.height - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - x0, ty = fy - y0;
    auto texel = [&](int x, int y, int c) {
        x = std::clamp(x, 0, tex.width - 1);
        y = std::clamp(y, 0, tex.height - 1);
        return tex.rgba[(static_cast<size_t>(y) * tex.width + x) * 4 + c] / 255.f;
    };
    for (int c = 0; c < 4; ++c) {
        const float top = texel(x0, y0, c) * (1 - tx) + texel(x0 + 1, y0, c) * tx;
        const float bottom = texel(x0, y0 + 1, c) * (1 - tx) + texel(x0 + 1, y0 + 1, c) * tx;
        out[c] = top * (1 - ty) + bottom * ty;
    }
}

void SoftwareRenderer::drawTriangle(const Vertex& a, const Vertex& b0, const Vertex& c0, const Image* tex,
                                    const DrawBatch& batch) {
    // Orient counter-clockwise in screen space (y down) so edge functions are positive inside.
    Vertex b = b0, c = c0;
    float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (area == 0) return;
    if (area < 0) {
        std::swap(b, c);
        area = -area;
    }

    const int minX = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    const int maxX = std::min(width_ - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    const int minY = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    const int maxY = std::min(height_ - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));

    // Top-left rule: a pixel exactly on an edge belongs to the triangle only for top or left edges.
    auto edge = [](const Vertex& p, const Vertex& q, float x, float y) { return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x); };
    auto isTopLeft = [](const Vertex& p, const Vertex& q) {
        const float dx = q.x - p.x, dy = q.y - p.y;
        return (dy == 0 && dx > 0) || dy < 0;  // with this winding: top edges go right, left edges go up
    };
    const bool tlA = isTopLeft(b, c), tlB = isTopLeft(c, a), tlC = isTopLeft(a, b);

    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            const float px = x + 0.5f, py = y + 0.5f;
            const float w0 = edge(b, c, px, py), w1 = edge(c, a, px, py), w2 = edge(a, b, px, py);
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            if ((w0 == 0 && !tlA) || (w1 == 0 && !tlB) || (w2 == 0 && !tlC)) continue;
            const float l0 = w0 / area, l1 = w1 / area, l2 = w2 / area;

            const size_t pi = static_cast<size_t>(y) * width_ + x;
            const float z = a.z * l0 + b.z * l1 + c.z * l2;
            if (batch.depth.test && !(z < depth_[pi])) continue;  // GL_LESS
            if (batch.depth.write) depth_[pi] = z;

            float src[4] = {
                (a.color.r * l0 + b.color.r * l1 + c.color.r * l2) / 255.f,
                (a.color.g * l0 + b.color.g * l1 + c.color.g * l2) / 255.f,
                (a.color.b * l0 + b.color.b * l1 + c.color.b * l2) / 255.f,
                (a.color.a * l0 + b.color.a * l1 + c.color.a * l2) / 255.f,
            };
            if (tex) {
                float t[4];
                sample(*tex, a.u * l0 + b.u * l1 + c.u * l2, a.v * l0 + b.v * l1 + c.v * l2, t);
                for (int k = 0; k < 4; ++k) src[k] *= t[k];
            }

            float* dst = &color_[pi * 4];
            const float sa = src[3];
            for (int k = 0; k < 4; ++k) {
                switch (batch.blend) {
                    case BlendMode::Alpha: dst[k] = src[k] * sa + dst[k] * (1 - sa); break;
                    case BlendMode::Premultiplied: dst[k] = src[k] + dst[k] * (1 - sa); break;
                    case BlendMode::Additive: dst[k] = std::min(1.f, src[k] * sa + dst[k]); break;
                }
            }
        }
    }
}

void SoftwareRenderer::render(const DrawList& list) {
    for (const DrawBatch& batch : list.batches) {
        if (batch.clearDepthBefore) std::fill(depth_.begin(), depth_.end(), 1.f);
        const Image* tex = nullptr;
        if (batch.texture != kNoTexture) {
            auto it = textures_.find(batch.texture);
            if (it == textures_.end()) continue;
            tex = &it->second;
        }
        for (uint32_t i = 0; i + 2 < batch.vertexCount; i += 3) {
            const Vertex* v = &list.vertices[batch.firstVertex + i];
            drawTriangle(v[0], v[1], v[2], tex, batch);
        }
    }
}

} // namespace odv::gfx
