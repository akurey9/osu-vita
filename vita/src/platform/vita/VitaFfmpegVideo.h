#pragma once
// Beatmap background video through ffmpeg (VitaSDK's libavformat/libavcodec): the AVI and Matroska files
// most beatmaps carry, which SceAvPlayer cannot play. MPEG-4 Part 2 (Xvid/DivX), H.263, Cinepak and SVQ1 are
// decoded by ffmpeg; H.264 (which VitaSDK's ffmpeg cannot decode) by the Vita's hardware decoder
// (SceAvcdec), which writes RGBA pictures straight into GPU memory, so it costs almost no CPU.
//
// A decoder thread (core 1, below the audio thread) reads and decodes ahead of the gameplay clock and
// converts each frame to NV12 in GPU-mapped buffers (sizes rounded to 16). The main thread picks the newest
// frame due at the clock and points an NV12 texture at it, as VitaVideoPlayer does with SceAvPlayer frames,
// so nothing is copied while drawing. Frames are chosen by time, so the video follows the song at any
// speed (rate mods), through pauses and seeks; a decoder that falls behind skips converting late frames.

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "gfx/DrawList.h"
#include "platform/Mutex.h"

namespace odv {

// Where the video players report what they opened or why they could not (the game's log).
void setVideoLogger(std::function<void(const std::string&)> log);
void videoLog(const std::string& text);

// Memory the video decoders write pictures into and the GPU samples, mapped for the GPU: CDRAM (video memory)
// in 256 KB blocks, or physically contiguous RAM in 1 MB blocks (both kept out of vitaGL's pools for this,
// see VitaGLRenderer). The preferred kind is tried first, then the other; which one the hardware decoders
// really write into is checked on the first frames (see frameLooksEmpty).
enum class VideoMemory { Cdram, Phycont };
void setVideoFrameMemory(VideoMemory kind);
VideoMemory videoFrameMemory();
void* allocVideoFrameMemory(size_t size);
// Ordinary cached RAM mapped for the GPU, for frames the CPU writes (ffmpeg's converter): GPU memory is
// uncached, where the converter's unaligned NEON writes fault. Flushed after each write.
void* allocCpuFrameMemory(size_t size);
void freeVideoFrameMemory(void* ptr);  // either kind
// A decoded picture is never all zero bytes (NV12 black has its colour bytes at 128, the RGBA output an
// opaque alpha): all zeros at sampled points means the decoder wrote nothing into that memory.
bool frameLooksEmpty(const uint8_t* data, size_t bytes);
// Points the bound GL texture's GPU descriptor at a frame, with the frame's own format (as SceAvPlayer
// players on the Vita do); the texture keeps its own storage, restored before it is deleted.
void showVideoFrame(const void* data, unsigned int gxmFormat, int width, int height);
// Waits up to `timeoutMs` for a thread to end; true when it did (and it is deleted), false when it is stuck
// (it is left alone: whatever it uses must then not be freed).
bool joinVideoThread(int thread, unsigned int timeoutMs);

class FfmpegVideo {
public:
    ~FfmpegVideo();
    static bool supported(const std::string& path);  // .avi, .mkv, .wmv/.asf, .ogv by extension
    bool open(const std::string& path);
    void close();
    bool isOpen() const { return opened_; }
    void update(double videoTimeMs, bool running);
    gfx::TextureRegion frame() const;
    // The hardware decoder's first frames came out empty (it does not write into this kind of memory).
    bool outputEmpty() const;

    struct Impl;

private:
    Impl* impl_ = nullptr;
    bool opened_ = false;
    unsigned int texture_ = 0;
    void* ownData_ = nullptr;
    int shown_ = -1;      // the buffer the texture points at
    int retired_[2] = {-1, -1};  // buffers shown recently: the GPU may still read them
    bool loggedFrame_ = false;
};

} // namespace odv
