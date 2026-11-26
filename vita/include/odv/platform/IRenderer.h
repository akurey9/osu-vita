#pragma once
// Rendering backend interface. Drawing code records into a gfx::DrawList
// through gfx::SpriteBatch (src/gfx/DrawList.h); a backend uploads textures
// and replays the DrawList. Backends: vitaGL on the Vita
// (src/platform/vita/VitaGLRenderer.cpp) and the software rasteriser used by
// the host tests (src/gfx/SoftwareRenderer.h).
//
// replaced the immediate-mode sketch (drawQuad/drawMesh calls on
// the backend) with this record-and-replay design, so the same frame can be
// checked pixel by pixel on the host.

#include <cstddef>
#include <cstdint>

#include "odv/core/Types.h"

namespace odv::gfx {
struct DrawList;
struct Image;
struct Rgba8;
using TextureId = uint32_t;
} // namespace odv::gfx

namespace odv {

class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    virtual Status init(int width = kScreenWidth, int height = kScreenHeight) = 0;
    virtual void shutdown() = 0;

    // `premultiply`: store colour * alpha (AndEngine's BILINEAR_PREMULTIPLYALPHA textures).
    virtual gfx::TextureId createTexture(const gfx::Image& image, bool premultiply = false) = 0;
    virtual void destroyTexture(gfx::TextureId id) = 0;
    virtual size_t textureBytesInUse() const = 0;  // for the VRAM budget

    virtual void beginFrame(const gfx::Rgba8& clear) = 0;
    virtual void submit(const gfx::DrawList& list) = 0;
    virtual void endFrame() = 0;  // present (vsync)
};

} // namespace odv
