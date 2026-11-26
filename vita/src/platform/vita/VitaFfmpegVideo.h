#pragma once
// Beatmap background video through ffmpeg (VitaSDK's libavformat/libavcodec): the AVI and Matroska files
// most beatmaps carry (MPEG-4 Part 2: Xvid/DivX; also H.263, Cinepak, SVQ1), which SceAvPlayer cannot play.
//
// A decoder thread (core 1, below the audio thread) reads and decodes ahead of the gameplay clock and
// converts each frame to NV12 in GPU-mapped buffers (sizes rounded to 16). The main thread picks the newest
// frame due at the clock and points an NV12 texture at it, as VitaVideoPlayer does with SceAvPlayer frames,
// so nothing is copied while drawing. Frames are chosen by time, so the video follows the song at any
// speed (rate mods), through pauses and seeks; a decoder that falls behind skips converting late frames.

#include <atomic>
#include <cstdint>
#include <string>

#include "gfx/DrawList.h"
#include "platform/Mutex.h"

namespace odv {

class FfmpegVideo {
public:
    ~FfmpegVideo();
    static bool supported(const std::string& path);  // .avi, .mkv, .wmv/.asf, .ogv by extension
    bool open(const std::string& path);
    void close();
    bool isOpen() const { return opened_; }
    void update(double videoTimeMs, bool running);
    gfx::TextureRegion frame() const;

    struct Impl;

private:
    Impl* impl_ = nullptr;
    bool opened_ = false;
    unsigned int texture_ = 0;
    void* ownData_ = nullptr;
    int shown_ = -1;      // the buffer the texture points at
    int retired_[2] = {-1, -1};  // buffers shown recently: the GPU may still read them
};

} // namespace odv
