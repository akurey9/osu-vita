#pragma once
// vitaGL backend for IRenderBackend (built when ODV_RENDERER_VITAGL is on).

#include <map>

#include "odv/platform/IRenderer.h"

namespace odv {

class VitaGLRenderer final : public IRenderBackend {
public:
    Status init(int width = kScreenWidth, int height = kScreenHeight) override;
    void shutdown() override;
    gfx::TextureId createTexture(const gfx::Image& image, bool premultiply = false) override;
    void destroyTexture(gfx::TextureId id) override;
    size_t textureBytesInUse() const override { return textureBytes_; }
    void beginFrame(const gfx::Rgba8& clear) override;
    void submit(const gfx::DrawList& list) override;
    void endFrame() override;

    // vglInit clamped the framebuffer to the display's maximum resolution.
    bool downscaled() const { return downscaled_; }
    // While a system dialog (the on-screen keyboard) is open, vglSwapBuffers(GL_TRUE) lets vitaGL
    // composite it (sceCommonDialogUpdate) over each frame.
    void setCommonDialogActive(bool active) { commonDialog_ = active; }
    // Free memory in vitaGL's pools (vglMemFree over all types), for the log.
    size_t freeMemory() const;

private:
    bool commonDialog_ = false;
    bool ready_ = false;
    bool downscaled_ = false;
    std::map<gfx::TextureId, size_t> sizes_;
    size_t textureBytes_ = 0;
};

} // namespace odv
