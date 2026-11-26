#pragma once
// Texture atlas packing and the slider-body draw pass.
//
// Atlas: skin textures are packed into a few large pages (shelf packing,
// tallest first) so a frame binds few textures. Each entry is padded by
// copying its edge pixels outwards, so bilinear filtering never samples a
// neighbour. Entries larger than a page get a page of their own.
//
// osu!droid uploads every texture separately (one BitmapTextureAtlas each);
// packing is a Vita-side optimisation and does not change what is drawn.

#include <string>
#include <vector>

#include "gfx/DrawList.h"
#include "gfx/Image.h"
#include "gfx/SliderGeometry.h"

namespace odv::gfx {

struct AtlasPlacement {
    int page = -1;
    int x = 0, y = 0;  // top-left of the image (inside the padding)
};

struct AtlasLayout {
    int pageSize = 0;
    int padding = 0;
    std::vector<AtlasPlacement> placements;  // same order as the input sizes
    std::vector<std::pair<int, int>> pageSizes;  // per page (oversized entries get their own size)
};

// Packs rectangles (width, height) into square pages of `pageSize`.
AtlasLayout packAtlas(const std::vector<std::pair<int, int>>& sizes, int pageSize = 2048, int padding = 2);

struct AtlasPages {
    std::vector<Image> pages;
    // UVs per input image, for page textures created in page order (texture ids filled by the caller).
    std::vector<TextureRegion> regions;
};

// Packs and composes the images (edge-extruded padding). Region texture ids
// are page indices + 1 until the caller uploads the pages and remaps them.
AtlasPages buildAtlas(const std::vector<const Image*>& images, int pageSize = 2048, int padding = 2);

// SliderBody's draw pass: clear depth, then hint, body and border with depth
// test + write (GL_LESS, z = 0), so each pixel takes the first layer that
// covers it. `alpha` is the slider's fade, multiplied into every layer.
struct SliderBodyColors {
    Rgba8 hint{255, 255, 255, 77};
    Rgba8 body{0, 0, 0, 178};
    Rgba8 border{255, 255, 255, 255};
};
void drawSliderBody(SpriteBatch& batch, const SliderBodyLayers& layers, const SliderBodyColors& colors, float alpha);

} // namespace odv::gfx
