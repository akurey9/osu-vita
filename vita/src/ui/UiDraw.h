#pragma once
// Shapes for the new-UI (com.reco1l.andengine) scenes: UIBox with a corner radius.

#include <algorithm>
#include <cmath>
#include <vector>

#include "gfx/DrawList.h"

namespace odv::ui {

// A filled rectangle with rounded corners (UIBox cornerRadius), as a triangle fan.
inline void fillRoundedRect(gfx::SpriteBatch& b, float x, float y, float w, float h, float radius, gfx::Rgba8 color) {
    if (w <= 0 || h <= 0 || color.a == 0) return;
    const float r = std::clamp(radius, 0.f, std::min(w, h) / 2);
    constexpr int kSegments = 8;  // per quarter circle
    std::vector<float> outline;
    auto corner = [&](float cx, float cy, float startDeg) {
        for (int i = 0; i <= kSegments; ++i) {
            const float a = (startDeg + 90.f * i / kSegments) * 3.14159265f / 180.f;
            outline.push_back(cx + r * std::cos(a));
            outline.push_back(cy + r * std::sin(a));
        }
    };
    corner(x + w - r, y + r, 270);      // top-right
    corner(x + w - r, y + h - r, 0);    // bottom-right
    corner(x + r, y + h - r, 90);       // bottom-left
    corner(x + r, y + r, 180);          // top-left
    const float cx = x + w / 2, cy = y + h / 2;
    std::vector<float> tris;
    const size_t n = outline.size() / 2;
    tris.reserve(n * 6);
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        tris.insert(tris.end(), {cx, cy, outline[2 * i], outline[2 * i + 1], outline[2 * j], outline[2 * j + 1]});
    }
    b.drawTriangles(tris.data(), tris.size() / 2, color);
}

// Color4 * k (rgb scaled, alpha kept), as Theme.accentColor * 0.1f.
inline gfx::Rgba8 scaleRgb(gfx::Rgba8 c, float k) {
    auto m = [k](uint8_t v) { return static_cast<uint8_t>(std::lround(std::clamp(v * k, 0.f, 255.f))); };
    return {m(c.r), m(c.g), m(c.b), c.a};
}

inline gfx::Rgba8 withAlpha(gfx::Rgba8 c, float a) {
    c.a = static_cast<uint8_t>(std::lround(std::clamp(a, 0.f, 1.f) * 255));
    return c;
}

} // namespace odv::ui
