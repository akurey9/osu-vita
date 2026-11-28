// SceAvPlayer (psp2/avplayer.h) over vitaGL.

#include "platform/vita/VitaVideoPlayer.h"

#include <psp2/avplayer.h>
#include <psp2/gxm.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <vitaGL.h>

#include <malloc.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "platform/Mutex.h"

namespace odv {

namespace {

void reportVideo(const std::string& text) { videoLog(text); }

// Allocations the player asks for (it calls these from its own threads).
odv::Mutex& allocMutex() {
    static odv::Mutex m;
    return m;
}

void* allocGeneric(void*, uint32_t alignment, uint32_t size) {
    if (alignment < 16) alignment = 16;
    return memalign(alignment, size);
}
void freeGeneric(void*, void* ptr) { std::free(ptr); }

// Video frames: the player's hardware decoder writes them, and the GPU samples them in place.
void* allocFrame(void*, uint32_t, uint32_t size) {
    std::lock_guard<odv::Mutex> lock(allocMutex());
    return allocVideoFrameMemory(size);
}
void freeFrame(void*, void* ptr) {
    std::lock_guard<odv::Mutex> lock(allocMutex());
    freeVideoFrameMemory(ptr);
}

int align16(int v) { return (v + 15) / 16 * 16; }

// Stops and closes a player on a thread of its own, waiting a moment for it: a player that hangs while
// closing is left behind instead of freezing the game.
int closeEntry(unsigned int, void* argp) {
    const SceAvPlayerHandle handle = *static_cast<SceAvPlayerHandle*>(argp);
    sceAvPlayerStop(handle);
    sceAvPlayerClose(handle);
    return 0;
}
void closePlayer(SceAvPlayerHandle handle) {
    const SceUID thread = sceKernelCreateThread("odv_video_close", &closeEntry, 0x10000100 + 20, 0x10000, 0, 0x40000, nullptr);
    if (thread < 0) {
        closeEntry(0, &handle);
        return;
    }
    sceKernelStartThread(thread, sizeof(handle), &handle);
    joinVideoThread(thread, 2000);
}

} // namespace

// Opens the file: FFmpeg for what it supports, else (or for an MP4 FFmpeg cannot open) the system player.
bool VitaVideoPlayer::openNow() {
    std::string ext = path_.substr(path_.find_last_of('.') + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool mp4 = ext == "mp4" || ext == "m4v" || ext == "mov";
    if (FfmpegVideo::supported(path_)) {
        auto video = std::make_unique<FfmpegVideo>();
        if (video->open(path_)) {
            ff_ = std::move(video);
            return true;
        }
        if (!mp4) return false;
        reportVideo("video: trying the system player instead");
    }
    // SceAvPlayer is a system module that must be loaded first: without it every sceAvPlayer* import is
    // unresolved and the first call jumps to address 0.
    static int moduleState = 0;  // 0 not tried, 1 loaded, -1 unavailable
    if (moduleState == 0) moduleState = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER) >= 0 ? 1 : -1;
    if (moduleState != 1) {
        reportVideo("video: the AV player module could not load");
        return false;
    }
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
    SceAvPlayerHandle h = sceAvPlayerInit(&init);
    // The handle is the player's address (often above 0x80000000, so negative as an int): only 0 or an
    // SCE error code (0x80xxxxxx) means failure.
    if (h == 0 || (static_cast<uint32_t>(h) >> 24) == 0x80) {
        char code[16];
        std::snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(h));
        reportVideo(std::string("video: sceAvPlayerInit failed (") + code + ")");
        return false;
    }
    if (const int added = sceAvPlayerAddSource(h, path_.c_str()); added < 0) {
        char code[16];
        std::snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(added));
        reportVideo("video: " + path_ + ": the AV player cannot open it (" + code + ")");
        closeEntry(0, &h);
        return false;
    }
    reportVideo("video: " + path_ + ": MP4 (hardware player, " +
                (videoFrameMemory() == VideoMemory::Cdram ? "video memory" : "contiguous memory") + " first)");
    handle_ = h;
    return true;
}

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
    path_ = path;
    failed_ = false;
    startOpen();
    return !failed_;
}

// Opened during the map's loading screen; with little probing of the file it is quick.
void VitaVideoPlayer::startOpen() {
    started_ = paused_ = ended_ = hasFrame_ = false;
    checkedFrames_ = 0;
    lastSeekMs_ = -1e9;
    inactiveSinceMs_ = -1e9;
    failed_ = !openNow();
}

void VitaVideoPlayer::releasePlayer() {
    if (texture_) glFinish();  // the GPU may still be reading a frame the player frees
    ff_.reset();
    if (handle_ != 0) {
        closePlayer(handle_);
        handle_ = 0;
    }
    if (texture_) {
        // The texture's descriptor points at a player frame: give it back its own storage before deleting
        // it, so vitaGL frees what it allocated.
        GLuint t = texture_;
        glBindTexture(GL_TEXTURE_2D, t);
        if (ownData_) vglOverloadTexDataPointer(GL_TEXTURE_2D, ownData_);
        glDeleteTextures(1, &t);
        texture_ = 0;
        ownData_ = nullptr;
    }
    width_ = height_ = 0;
    hasFrame_ = false;
    checkedFrames_ = 0;
    started_ = paused_ = ended_ = false;
}

void VitaVideoPlayer::close() { releasePlayer(); }

// The decoder wrote nothing into the frames: the other kind of memory once, then the beatmap background.
void VitaVideoPlayer::retryOrGiveUp(const char* why) {
    releasePlayer();
    if (videoFrameMemory() == VideoMemory::Cdram) {
        reportVideo(std::string("video: ") + why + "; trying contiguous memory");
        setVideoFrameMemory(VideoMemory::Phycont);
        startOpen();
        return;
    }
    reportVideo(std::string("video: ") + why + "; the background image shows instead");
    failed_ = true;
}

void VitaVideoPlayer::update(double videoTimeMs, bool running) {
    if (failed_) return;
    if (ff_) {
        ff_->update(videoTimeMs, running);
        if (ff_->outputEmpty()) retryOrGiveUp("the decoded frames are empty");
        return;
    }
    if (handle_ == 0 || ended_) return;
    if (videoTimeMs < 0) return;  // before the video's start time
    if (!started_) {
        if (!running) return;
        sceAvPlayerStart(handle_);
        if (videoTimeMs > 100) sceAvPlayerJumpToTime(handle_, static_cast<uint64_t>(videoTimeMs));
        started_ = true;
        paused_ = false;
        lastSeekMs_ = videoTimeMs;
        startedAtMs_ = videoTimeMs;
    }
    if (!running && !paused_) {
        sceAvPlayerPause(handle_);
        paused_ = true;
    } else if (running && paused_) {
        sceAvPlayerResume(handle_);
        paused_ = false;
    }
    if (!sceAvPlayerIsActive(handle_)) {
        // The player reports inactive while it opens the file and for a moment after each jump: only a
        // second of it (two seconds after a jump, five before any frame) is the end.
        if (inactiveSinceMs_ < -1e8) inactiveSinceMs_ = videoTimeMs;
        const double limit = !hasFrame_ ? 5000 : std::fabs(videoTimeMs - lastSeekMs_) < 2000 ? 2000 : 1000;
        if (videoTimeMs - inactiveSinceMs_ > limit) {
            if (!hasFrame_) reportVideo("video: the player gave no frame");
            ended_ = true;
        }
        return;
    }
    inactiveSinceMs_ = -1e9;

    // The video's own sound is not used, but its frames are consumed so the decoder keeps going.
    SceAvPlayerFrameInfo audio;
    while (sceAvPlayerGetAudioData(handle_, &audio)) {
    }

    SceAvPlayerFrameInfo frame;
    std::memset(&frame, 0, sizeof(frame));
    if (sceAvPlayerGetVideoData(handle_, &frame) && frame.pData) {
        const int w = static_cast<int>(frame.details.video.width), h = static_cast<int>(frame.details.video.height);
        if (w > 0 && h > 0) {
            // The first frames must have content (NV12 is never all zeros): else the decoder is not writing
            // into this memory, and showing it would be a black screen.
            if (!hasFrame_) {
                const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(align16(h)) * 3 / 2;
                if (frameLooksEmpty(static_cast<const uint8_t*>(frame.pData), bytes)) {
                    if (++checkedFrames_ >= 12) retryOrGiveUp("the player's frames are empty");
                    return;
                }
                reportVideo("video: first frame " + std::to_string(w) + "x" + std::to_string(h));
            }
            if (!texture_) {
                GLuint t = 0;
                glGenTextures(1, &t);
                glBindTexture(GL_TEXTURE_2D, t);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);  // its own storage
                ownData_ = vglGetTexDataPointer(GL_TEXTURE_2D);
                texture_ = t;
            }
            width_ = w;
            height_ = h;
            glBindTexture(GL_TEXTURE_2D, texture_);
            // SceAvPlayer frames are NV12 (GXM's "YVU" order), planes laid out for heights rounded up to
            // 16; HD video is BT.709 (CSC1), SD BT.601 (CSC0).
            showVideoFrame(frame.pData, h >= 720 ? SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1 : SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC0, w,
                           align16(h));
            hasFrame_ = true;
        }
    }

    // Keep within 100 ms of the song; seeking costs a moment (it lands on a keyframe), so at most once a second.
    if (running && started_) {
        const double at = static_cast<double>(sceAvPlayerCurrentTime(handle_));
        if (std::fabs(at - videoTimeMs) > 100 && std::fabs(videoTimeMs - lastSeekMs_) > 1000) {
            sceAvPlayerJumpToTime(handle_, static_cast<uint64_t>(videoTimeMs));
            lastSeekMs_ = videoTimeMs;
        }
    }
}

gfx::TextureRegion VitaVideoPlayer::frame() const {
    if (failed_) return {};
    if (ff_) return ff_->frame();
    gfx::TextureRegion r;
    if (!hasFrame_ || !texture_) return r;
    r.texture = texture_;
    r.width = width_;
    r.height = height_;
    r.v1 = static_cast<float>(height_) / static_cast<float>(align16(height_));  // the picture, not the padding
    return r;
}

} // namespace odv
