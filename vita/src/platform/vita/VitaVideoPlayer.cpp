// SceAvPlayer (psp2/avplayer.h) over vitaGL.

#include "platform/vita/VitaVideoPlayer.h"

#include <psp2/avplayer.h>
#include <psp2/sysmodule.h>
#include <vitaGL.h>

#include <malloc.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

#include "platform/Mutex.h"

namespace odv {

namespace {

// Allocations the player asks for (it calls these from its own threads).
odv::Mutex& allocMutex() {
    static odv::Mutex m;
    return m;
}
std::map<void*, void*>& frameBlocks() {  // aligned pointer -> vglAlloc block
    static std::map<void*, void*> m;
    return m;
}

void* allocGeneric(void*, uint32_t alignment, uint32_t size) {
    if (alignment < 16) alignment = 16;
    return memalign(alignment, size);
}
void freeGeneric(void*, void* ptr) { std::free(ptr); }

// Video frames must be GPU-mapped, so the texture can sample them in place.
void* allocFrame(void*, uint32_t alignment, uint32_t size) {
    if (alignment < 0x100) alignment = 0x100;
    void* raw = vglAlloc(size + alignment, VGL_MEM_RAM);
    if (!raw) return nullptr;
    const uintptr_t aligned = (reinterpret_cast<uintptr_t>(raw) + alignment - 1) / alignment * alignment;
    std::lock_guard<odv::Mutex> lock(allocMutex());
    frameBlocks()[reinterpret_cast<void*>(aligned)] = raw;
    return reinterpret_cast<void*>(aligned);
}
void freeFrame(void*, void* ptr) {
    void* raw = nullptr;
    {
        std::lock_guard<odv::Mutex> lock(allocMutex());
        auto it = frameBlocks().find(ptr);
        if (it == frameBlocks().end()) return;
        raw = it->second;
        frameBlocks().erase(it);
    }
    vglFree(raw);
}

} // namespace

VitaVideoPlayer::~VitaVideoPlayer() { close(); }

bool VitaVideoPlayer::supported(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == "mp4" || ext == "m4v" || ext == "mov" || FfmpegVideo::supported(path);
}

bool VitaVideoPlayer::open(const std::string& path) {
    close();
    if (!supported(path)) return false;
    if (FfmpegVideo::supported(path)) {
        ff_ = std::make_unique<FfmpegVideo>();
        if (ff_->open(path)) return true;
        ff_.reset();
        return false;
    }
    // SceAvPlayer is a system module that must be loaded first: without it every sceAvPlayer* import is
    // unresolved and the first call jumps to address 0 (the crash on clicking a map with video on).
    static int moduleState = 0;  // 0 not tried, 1 loaded, -1 unavailable
    if (moduleState == 0) {
        const int r = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        moduleState = r >= 0 ? 1 : -1;
    }
    if (moduleState != 1) return false;
    SceAvPlayerInitData init;
    std::memset(&init, 0, sizeof(init));
    init.memoryReplacement.allocate = allocGeneric;
    init.memoryReplacement.deallocate = freeGeneric;
    init.memoryReplacement.allocateTexture = allocFrame;
    init.memoryReplacement.deallocateTexture = freeFrame;
    init.basePriority = 0xA0;
    init.numOutputVideoFrameBuffers = 4;  // the GPU may still read the shown frame while the next decodes
    init.autoStart = SCE_FALSE;
    init.defaultLanguage = "en";
    init.debugLevel = 0;
    const SceAvPlayerHandle handle = sceAvPlayerInit(&init);
    if (handle < 0) return false;
    if (sceAvPlayerAddSource(handle, path.c_str()) < 0) {
        sceAvPlayerClose(handle);
        return false;
    }
    handle_ = handle;
    started_ = paused_ = ended_ = hasFrame_ = false;
    lastSeekMs_ = -1e9;
    return true;
}

void VitaVideoPlayer::close() {
    ff_.reset();
    if (handle_ >= 0) {
        sceAvPlayerClose(handle_);
        handle_ = -1;
    }
    if (texture_) {
        // The texture points at a player frame (freed with the player): give it back its own storage
        // before deleting it, so vitaGL frees what it allocated.
        GLuint t = texture_;
        glBindTexture(GL_TEXTURE_2D, t);
        if (ownData_) vglOverloadTexDataPointer(GL_TEXTURE_2D, ownData_);
        glDeleteTextures(1, &t);
        texture_ = 0;
        ownData_ = nullptr;
    }
    width_ = height_ = 0;
    hasFrame_ = false;
}

void VitaVideoPlayer::update(double videoTimeMs, bool running) {
    if (ff_) {
        ff_->update(videoTimeMs, running);
        return;
    }
    if (handle_ < 0 || ended_) return;
    if (videoTimeMs < 0) return;  // before the video's start time
    if (!started_) {
        if (!running) return;
        sceAvPlayerStart(handle_);
        if (videoTimeMs > 100) sceAvPlayerJumpToTime(handle_, static_cast<uint64_t>(videoTimeMs));
        started_ = true;
        paused_ = false;
        lastSeekMs_ = videoTimeMs;
    }
    if (!running && !paused_) {
        sceAvPlayerPause(handle_);
        paused_ = true;
    } else if (running && paused_) {
        sceAvPlayerResume(handle_);
        paused_ = false;
    }
    if (!sceAvPlayerIsActive(handle_)) {
        ended_ = true;  // the last frame stays
        return;
    }

    // The video's own sound is not used, but its frames are consumed so the decoder keeps going.
    SceAvPlayerFrameInfo audio;
    while (sceAvPlayerGetAudioData(handle_, &audio)) {
    }

    SceAvPlayerFrameInfo frame;
    std::memset(&frame, 0, sizeof(frame));
    if (sceAvPlayerGetVideoData(handle_, &frame) && frame.pData) {
        const int w = static_cast<int>(frame.details.video.width), h = static_cast<int>(frame.details.video.height);
        if (w > 0 && h > 0) {
            if (!texture_ || w != width_ || h != height_) {
                if (texture_) {
                    GLuint t = texture_;
                    glBindTexture(GL_TEXTURE_2D, t);
                    if (ownData_) vglOverloadTexDataPointer(GL_TEXTURE_2D, ownData_);
                    glDeleteTextures(1, &t);
                }
                GLuint t = 0;
                glGenTextures(1, &t);
                glBindTexture(GL_TEXTURE_2D, t);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, VGL_YUV420P_NV12_BT601, w, h, 0, VGL_YUV420P_NV12_BT601, GL_UNSIGNED_BYTE, nullptr);
                ownData_ = vglGetTexDataPointer(GL_TEXTURE_2D);
                texture_ = t;
                width_ = w;
                height_ = h;
            }
            glBindTexture(GL_TEXTURE_2D, texture_);
            vglOverloadTexDataPointer(GL_TEXTURE_2D, frame.pData);
            hasFrame_ = true;
        }
    }

    // Keep within 150 ms of the gameplay clock; seeking costs a moment, so at most every 2 s.
    if (running && started_) {
        const double at = static_cast<double>(sceAvPlayerCurrentTime(handle_));
        if (std::fabs(at - videoTimeMs) > 150 && videoTimeMs - lastSeekMs_ > 2000) {
            sceAvPlayerJumpToTime(handle_, static_cast<uint64_t>(videoTimeMs));
            lastSeekMs_ = videoTimeMs;
        }
    }
}

gfx::TextureRegion VitaVideoPlayer::frame() const {
    if (ff_) return ff_->frame();
    gfx::TextureRegion r;
    if (!hasFrame_ || !texture_) return r;
    r.texture = texture_;
    r.width = width_;
    r.height = height_;
    return r;
}

} // namespace odv
