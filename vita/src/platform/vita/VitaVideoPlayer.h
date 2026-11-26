#pragma once
// Beatmap background video (GameScene's video sprite) with the Vita's hardware player, SceAvPlayer.
//
// SceAvPlayer decodes MP4 (H.264); AVI/MKV/WMV videos (MPEG-4 Part 2: Xvid/DivX, H.263, ...) go through
// ffmpeg instead (FfmpegVideo), which also follows rate mods. FLV cannot play (no demuxer in VitaSDK's ffmpeg):
// the beatmap background shows instead. Decoded frames are NV12 in GPU-mapped memory: the texture points at
// them (vglOverloadTexDataPointer) and the GPU converts YUV while sampling, so no frame is copied or
// converted on the CPU. The video's own sound is discarded. The player cannot change speed, so the host
// does not open one for rate-changing mods.

#include <cstdint>
#include <string>

#include <memory>

#include "gfx/DrawList.h"
#include "platform/vita/VitaFfmpegVideo.h"

namespace odv {

class VitaVideoPlayer {
public:
    VitaVideoPlayer() = default;
    ~VitaVideoPlayer();
    VitaVideoPlayer(const VitaVideoPlayer&) = delete;
    VitaVideoPlayer& operator=(const VitaVideoPlayer&) = delete;

    // Whether this file can play (by extension: .mp4/.m4v/.mov through SceAvPlayer, .avi/.mkv/.wmv/... through ffmpeg).
    static bool supported(const std::string& path);
    // Whether it plays at any speed (ffmpeg follows the clock; SceAvPlayer only plays at normal speed).
    static bool followsSpeed(const std::string& path) { return FfmpegVideo::supported(path); }

    bool open(const std::string& path);
    void close();
    bool isOpen() const { return handle_ >= 0 || (ff_ && ff_->isOpen()); }

    // Once per frame: `videoTimeMs` is where the video should be (gameplay time minus the video's start
    // time), `running` whether the gameplay clock runs. Starts, pauses, resumes and re-seeks the player
    // to follow it, and takes the newest decoded frame.
    void update(double videoTimeMs, bool running);

    // The newest frame (invalid before the first one).
    gfx::TextureRegion frame() const;

private:
    int handle_ = -1;
    bool started_ = false, paused_ = false, ended_ = false;
    unsigned int texture_ = 0;
    void* ownData_ = nullptr;  // the texture's own storage, restored before it is deleted
    int width_ = 0, height_ = 0;
    bool hasFrame_ = false;
    double lastSeekMs_ = -1e9;
    std::unique_ptr<FfmpegVideo> ff_;
};

} // namespace odv
