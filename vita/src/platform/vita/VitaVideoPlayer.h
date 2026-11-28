#pragma once
// Beatmap background video (GameScene's video sprite).
//
// Videos go through FFmpeg (FfmpegVideo: H.264 on the hardware decoder, everything else in software), which
// follows the song at any speed. MP4 files FFmpeg cannot open fall back to the system player, SceAvPlayer,
// which only plays at normal speed. Decoded frames sit in GPU-mapped memory and the texture's GPU descriptor
// points at them with their own format (NV12 from SceAvPlayer), so the GPU converts YUV while sampling and no
// frame is copied. The video's own sound is discarded.
//
// Every wait on a video thread is bounded: a stuck decoder is left behind rather than waited for. The first
// frames are checked: when the decoder writes nothing into the frame memory, the video opens again with the
// other kind of memory, then gives up so the beatmap's background shows.

#include <cstdint>
#include <memory>
#include <string>

#include "gfx/DrawList.h"
#include "platform/vita/VitaFfmpegVideo.h"

namespace odv {

class VitaVideoPlayer {
public:
    VitaVideoPlayer() = default;
    ~VitaVideoPlayer();
    VitaVideoPlayer(const VitaVideoPlayer&) = delete;
    VitaVideoPlayer& operator=(const VitaVideoPlayer&) = delete;

    // Whether this file can play (by extension).
    static bool supported(const std::string& path);
    // Whether it plays at any speed (FFmpeg follows the clock; SceAvPlayer only plays at normal speed).
    static bool followsSpeed(const std::string& path) { return FfmpegVideo::supported(path); }

    // Opens the file; false when it cannot play (the beatmap background shows).
    bool open(const std::string& path);
    void close();

    // Once per frame: `videoTimeMs` is where the video should be (gameplay time minus the video's start
    // time), `running` whether the gameplay clock runs. Starts, pauses, resumes and re-seeks the player
    // to follow it, and takes the newest decoded frame.
    void update(double videoTimeMs, bool running);

    // The newest frame (invalid before the first one).
    gfx::TextureRegion frame() const;

private:
    std::string path_;
    bool failed_ = false;
    void startOpen();
    bool openNow();
    void releasePlayer();
    void retryOrGiveUp(const char* why);

    int handle_ = 0;  // the SceAvPlayer (0: none)
    bool started_ = false, paused_ = false, ended_ = false;
    unsigned int texture_ = 0;
    void* ownData_ = nullptr;  // the texture's own storage, restored before it is deleted
    int width_ = 0, height_ = 0;
    bool hasFrame_ = false;
    int checkedFrames_ = 0;
    double lastSeekMs_ = -1e9;
    double startedAtMs_ = 0;  // video time when playback started (for the end check)
    double inactiveSinceMs_ = -1e9;  // video time the player has reported "not active" since
    std::unique_ptr<FfmpegVideo> ff_;
};

} // namespace odv
