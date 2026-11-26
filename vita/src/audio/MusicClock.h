#pragma once
// Port of com.osudroid.audio.SongServiceClock: exposes the music stream as an
// IAdjustableClock, the source of FramedBeatmapClock in gameplay.

#include <cmath>

#include "audio/MusicStream.h"

namespace odv::audio {

class MusicClock final : public IAdjustableClock {
public:
    explicit MusicClock(MusicStream& stream) : stream_(stream) {}

    float currentTime() const override { return static_cast<float>(stream_.getPosition() / 1000.0); }
    float rate() const override { return stream_.getSpeed(); }
    void setRate(float r) override { stream_.setSpeed(r); }
    bool isRunning() const override { return stream_.getStatus() == PlaybackStatus::Playing; }

    void reset() override {
        stream_.jump(0);
        stream_.stop();
    }
    void start() override { stream_.play(); }
    void stop() override { stream_.pause(); }

    bool seek(float position) override {
        // Valid range is [0, track length].
        const float trackLength = static_cast<float>(stream_.getLength()) / 1000.f;
        if (position < 0.f || position > trackLength) return false;
        stream_.jump(static_cast<int>(position * 1000));  // Kotlin (position * 1000).toInt(): truncation
        return true;
    }

    void resetSpeedAdjustments() override { setRate(1.f); }

private:
    MusicStream& stream_;
};

} // namespace odv::audio
