#pragma once
// A reference rasteriser for DrawLists, so drawing code can be tested on the
// host pixel by pixel. It follows the GL rules the Vita backend relies on:
// pixel centres at +0.5, a top-left fill rule (shared edges are drawn once),
// bilinear sampling with edge clamping, GL_LESS depth with a 1.0 clear, and
// the three blend modes. Not optimised; not used on the Vita.

#include <map>
#include <vector>

#include "gfx/DrawList.h"
#include "gfx/Image.h"
#include "odv/platform/IRenderer.h"

namespace odv::gfx {

class SoftwareRenderer final : public IRenderBackend {
public:
    SoftwareRenderer(int width, int height);

    // IRenderBackend
    Status init(int, int) override { return Status::Ok; }
    void shutdown() override { textures_.clear(); }
    TextureId createTexture(const Image& image, bool premultiply = false) override;  // ids start at 1
    void destroyTexture(TextureId id) override { textures_.erase(id); }
    size_t textureBytesInUse() const override;
    void beginFrame(const Rgba8& clearColor) override { clear(clearColor); }
    void submit(const DrawList& list) override { render(list); }
    void endFrame() override {}

    void clear(Rgba8 color);
    void render(const DrawList& list);

    int width() const { return width_; }
    int height() const { return height_; }
    Rgba8 pixel(int x, int y) const;
    const std::vector<float>& colorBuffer() const { return color_; }  // RGBA float, 0..1

private:
    int width_, height_;
    std::vector<float> color_;
    std::vector<float> depth_;
    std::map<TextureId, Image> textures_;
    TextureId nextId_ = 1;

    void sample(const Image& tex, float u, float v, float out[4]) const;
    void drawTriangle(const Vertex& a, const Vertex& b, const Vertex& c, const Image* tex, const DrawBatch& batch);
};

} // namespace odv::gfx
