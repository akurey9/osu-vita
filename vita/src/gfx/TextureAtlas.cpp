#include "gfx/TextureAtlas.h"

#include <algorithm>
#include <cstring>
#include <numeric>

namespace odv::gfx {

AtlasLayout packAtlas(const std::vector<std::pair<int, int>>& sizes, int pageSize, int padding) {
    AtlasLayout layout;
    layout.pageSize = pageSize;
    layout.padding = padding;
    layout.placements.assign(sizes.size(), AtlasPlacement{});

    std::vector<size_t> order(sizes.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (sizes[a].second != sizes[b].second) return sizes[a].second > sizes[b].second;
        return sizes[a].first > sizes[b].first;
    });

    struct Shelf {
        int y, height, x;
    };
    struct Page {
        std::vector<Shelf> shelves;
        int nextY = 0;
    };
    std::vector<Page> pages;

    for (size_t idx : order) {
        const int w = sizes[idx].first + 2 * padding;
        const int h = sizes[idx].second + 2 * padding;
        if (sizes[idx].first <= 0 || sizes[idx].second <= 0) continue;

        if (w > pageSize || h > pageSize) {
            // Its own page, sized to fit.
            layout.placements[idx] = AtlasPlacement{static_cast<int>(layout.pageSizes.size()), padding, padding};
            layout.pageSizes.emplace_back(w, h);
            pages.emplace_back();
            pages.back().nextY = pageSize + 1;  // never reused
            continue;
        }

        bool placed = false;
        for (size_t p = 0; p < pages.size() && !placed; ++p) {
            Page& page = pages[p];
            for (Shelf& s : page.shelves) {
                if (h <= s.height && s.x + w <= pageSize) {
                    layout.placements[idx] = AtlasPlacement{static_cast<int>(p), s.x + padding, s.y + padding};
                    s.x += w;
                    placed = true;
                    break;
                }
            }
            if (!placed && page.nextY + h <= pageSize) {
                page.shelves.push_back(Shelf{page.nextY, h, w});
                layout.placements[idx] = AtlasPlacement{static_cast<int>(p), padding, page.nextY + padding};
                page.nextY += h;
                placed = true;
            }
        }
        if (!placed) {
            pages.emplace_back();
            layout.pageSizes.emplace_back(pageSize, pageSize);
            Page& page = pages.back();
            page.shelves.push_back(Shelf{0, h, w});
            page.nextY = h;
            layout.placements[idx] = AtlasPlacement{static_cast<int>(pages.size() - 1), padding, padding};
        }
    }
    // Memory: each page is cropped to the area its shelves use (a last, half-empty page was a full
    // pageSize x pageSize texture). Pages holding one oversized image already have its exact size.
    for (size_t p = 0; p < pages.size() && p < layout.pageSizes.size(); ++p) {
        if (pages[p].nextY > pageSize) continue;
        int usedWidth = 1;
        for (const Shelf& s : pages[p].shelves) usedWidth = std::max(usedWidth, s.x);
        layout.pageSizes[p] = {std::min(pageSize, usedWidth), std::min(pageSize, std::max(1, pages[p].nextY))};
    }
    return layout;
}

AtlasPages buildAtlas(const std::vector<const Image*>& images, int pageSize, int padding) {
    std::vector<std::pair<int, int>> sizes;
    for (const Image* img : images) sizes.emplace_back(img ? img->width : 0, img ? img->height : 0);
    const AtlasLayout layout = packAtlas(sizes, pageSize, padding);

    AtlasPages out;
    for (const auto& [w, h] : layout.pageSizes) {
        Image page;
        page.width = w;
        page.height = h;
        page.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
        out.pages.push_back(std::move(page));
    }
    out.regions.assign(images.size(), TextureRegion{});

    for (size_t i = 0; i < images.size(); ++i) {
        const Image* img = images[i];
        const AtlasPlacement& pl = layout.placements[i];
        if (!img || pl.page < 0) continue;
        Image& page = out.pages[pl.page];

        // Copy with edge extrusion into the padding.
        for (int y = -padding; y < img->height + padding; ++y) {
            const int sy = std::clamp(y, 0, img->height - 1);
            const int dy = pl.y + y;
            if (dy < 0 || dy >= page.height) continue;
            for (int x = -padding; x < img->width + padding; ++x) {
                const int sx = std::clamp(x, 0, img->width - 1);
                const int dx = pl.x + x;
                if (dx < 0 || dx >= page.width) continue;
                std::memcpy(&page.rgba[(static_cast<size_t>(dy) * page.width + dx) * 4],
                            &img->rgba[(static_cast<size_t>(sy) * img->width + sx) * 4], 4);
            }
        }

        TextureRegion r;
        r.texture = static_cast<TextureId>(pl.page + 1);
        r.width = img->width;
        r.height = img->height;
        r.u0 = static_cast<float>(pl.x) / page.width;
        r.v0 = static_cast<float>(pl.y) / page.height;
        r.u1 = static_cast<float>(pl.x + img->width) / page.width;
        r.v1 = static_cast<float>(pl.y + img->height) / page.height;
        out.regions[i] = r;
    }
    return out;
}

void drawSliderBody(SpriteBatch& batch, const SliderBodyLayers& layers, const SliderBodyColors& colors, float alpha) {
    auto faded = [alpha](Rgba8 c) {
        c.a = static_cast<uint8_t>(std::lround(std::clamp(alpha, 0.f, 1.f) * c.a));
        return c;
    };
    auto draw = [&](const TriangleList& t, Rgba8 c) {
        if (t.vertices.empty()) return;
        std::vector<float> xy;
        xy.reserve(t.vertices.size() * 2);
        for (const auto& v : t.vertices) {
            xy.push_back(v.x);
            xy.push_back(v.y);
        }
        batch.drawTriangles(xy.data(), t.vertices.size(), faded(c));
    };

    batch.setBlend(BlendMode::Alpha);
    batch.setZ(0);
    batch.setDepth(DepthState{true, true});
    batch.clearDepth();
    draw(layers.hint, colors.hint);
    draw(layers.body, colors.body);
    draw(layers.border, colors.border);
    batch.setDepth(DepthState{});
}

} // namespace odv::gfx
