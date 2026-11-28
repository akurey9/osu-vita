// vitaGL renderer.
// Uses vitaGL's fixed-function emulation with client-side vertex arrays, which
// maps directly onto DrawList batches.

#include "platform/vita/VitaGLRenderer.h"

#include <psp2/kernel/sysmem.h>
#include <vitaGL.h>

#include <cstring>

#include <vector>

#include "gfx/DrawList.h"
#include "gfx/Image.h"

namespace odv {

namespace {
std::string freeSystemMemory() {
    SceKernelFreeMemorySizeInfo info;
    std::memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetFreeMemorySize(&info) < 0) return "unknown";
    return "RAM " + std::to_string(info.size_user / (1024 * 1024)) + " MiB, video " + std::to_string(info.size_cdram / (1024 * 1024)) +
           " MiB, contiguous " + std::to_string(info.size_phycont / (1024 * 1024)) + " MiB";
}
} // namespace

Status VitaGLRenderer::init(int width, int height) {
    if (ready_) return Status::Ok;
    // vglInit's result is not a success flag: in the installed vitaGL it is GL_TRUE only when the requested
    // framebuffer size exceeded sceDisplayGetMaximumFrameBufResolution and was clamped (GL_FALSE at 960x544).
    // Treating GL_FALSE as failure stopped the app on hardware after a successful init.
    // 8 MiB pool for vitaGL's internal allocations; 32 MiB of system RAM left outside it (the AV player's
    // modules and threads need it: with 16 it could not start), and video memory and contiguous RAM left
    // for the video decoders' frames (see kVideoCdramReserve). The C heap is reserved before this.
    // Explicit pool sizes: the free memory less what is left outside. The common-dialog memory is left
    // entirely to the system (pool size 0): the on-screen keyboard draws itself there.
    const std::string before = freeSystemMemory();
    SceKernelFreeMemorySizeInfo info;
    std::memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    sceKernelGetFreeMemorySize(&info);
    auto less = [](int freeBytes, int keep) { return freeBytes > keep ? freeBytes - keep : 0; };
    downscaled_ = vglInitWithCustomSizes(0x800000, width, height, less(info.size_user, 0x2000000),
                                         less(info.size_cdram, kVideoCdramReserve), less(info.size_phycont, kVideoPhycontReserve), 0,
                                         SCE_GXM_MULTISAMPLE_NONE) == GL_TRUE;
    memoryReport_ = "free before vitaGL: " + before + "; after: " + freeSystemMemory();

    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, width, height, 0, -1, 1);  // pixels, origin top-left, y down; z = 0 -> depth 0.5
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glDepthFunc(GL_LESS);
    glClearDepthf(1.0f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    ready_ = true;
    return Status::Ok;
}

void VitaGLRenderer::shutdown() {
    if (!ready_) return;
    for (const auto& [id, bytes] : sizes_) {
        (void)bytes;
        GLuint t = id;
        glDeleteTextures(1, &t);
    }
    sizes_.clear();
    textureBytes_ = 0;
    // The installed vitaGL has no shutdown call (vglEnd was removed); the GPU is released at process exit.
    ready_ = false;
}

gfx::TextureId VitaGLRenderer::createTexture(const gfx::Image& image, bool premultiply) {
    if (image.width <= 0 || image.height <= 0) return gfx::kNoTexture;
    // Copy only when premultiplying (an atlas page is 16 MiB; startup memory is tight).
    std::vector<uint8_t> premultiplied;
    const uint8_t* data = image.rgba.data();
    if (premultiply) {
        premultiplied = image.rgba;
        for (size_t i = 0; i < premultiplied.size(); i += 4) {
            const unsigned a = premultiplied[i + 3];
            for (int c = 0; c < 3; ++c) premultiplied[i + c] = static_cast<uint8_t>((premultiplied[i + c] * a + 127) / 255);
        }
        data = premultiplied.data();
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    const size_t bytes = static_cast<size_t>(image.width) * image.height * 4;
    sizes_[id] = bytes;
    textureBytes_ += bytes;
    return id;
}

void VitaGLRenderer::destroyTexture(gfx::TextureId id) {
    auto it = sizes_.find(id);
    if (it == sizes_.end()) return;
    textureBytes_ -= it->second;
    sizes_.erase(it);
    GLuint t = id;
    glDeleteTextures(1, &t);
}

void VitaGLRenderer::beginFrame(const gfx::Rgba8& c) {
    glDepthMask(GL_TRUE);
    glClearColor(c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void VitaGLRenderer::submit(const gfx::DrawList& list) {
    if (list.vertices.empty()) return;
    const GLsizei stride = sizeof(gfx::Vertex);
    const gfx::Vertex* v = list.vertices.data();
    glVertexPointer(3, GL_FLOAT, stride, &v->x);
    glColorPointer(4, GL_UNSIGNED_BYTE, stride, &v->color);
    glTexCoordPointer(2, GL_FLOAT, stride, &v->u);

    for (const gfx::DrawBatch& b : list.batches) {
        if (b.clearDepthBefore) {
            glDepthMask(GL_TRUE);
            glClear(GL_DEPTH_BUFFER_BIT);
        }
        if (b.depth.test) glEnable(GL_DEPTH_TEST);
        else glDisable(GL_DEPTH_TEST);
        glDepthMask(b.depth.write ? GL_TRUE : GL_FALSE);

        switch (b.blend) {
            case gfx::BlendMode::Alpha: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
            case gfx::BlendMode::Premultiplied: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
            case gfx::BlendMode::Additive: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
        }

        if (b.texture != gfx::kNoTexture) {
            glEnable(GL_TEXTURE_2D);
            glEnableClientState(GL_TEXTURE_COORD_ARRAY);
            glBindTexture(GL_TEXTURE_2D, b.texture);
        } else {
            glDisable(GL_TEXTURE_2D);
            glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        }
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(b.firstVertex), static_cast<GLsizei>(b.vertexCount));
    }
    glDisable(GL_DEPTH_TEST);
}

size_t VitaGLRenderer::freeMemory() const { return ready_ ? vglMemFree(VGL_MEM_ALL) : 0; }

void VitaGLRenderer::endFrame() { vglSwapBuffers(commonDialog_ ? GL_TRUE : GL_FALSE); }

} // namespace odv
