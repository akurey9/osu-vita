#pragma once
// Audio offset calibration (new on the Vita; osu!droid only has a manual
// offset slider). The player taps along to a generated metronome; each tap's
// error against the nearest beat gives the audio latency the clocks don't
// already account for, and the suggested offset feeds Config's "offset"
// (milliseconds, -750..750), which GameScene applies as
// gameplayClock.setUserGlobalOffset(offset / 1000), i.e. added to the clock.
//
// Taps heard late (positive error) mean the clock runs ahead of what the
// player hears, so the suggestion is the negated median error.

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "gfx/DrawList.h"

namespace odv::game {

class OffsetCalibration {
public:
    explicit OffsetCalibration(float bpm = 120.f, double firstBeat = 1.0, int requiredTaps = 16);

    double beatInterval() const { return 60.0 / bpm_; }
    double firstBeat() const { return firstBeat_; }
    // Nearest beat to `time` (seconds on the metronome track's clock, offsets not applied).
    double nearestBeat(double time) const;

    // Records a tap; returns its error in seconds (positive = late), or nothing
    // if it was rejected (too far from any beat, or before the first beat).
    std::optional<double> addTap(double time);
    void reset() { errors_.clear(); }

    int validTaps() const { return static_cast<int>(errors_.size()); }
    int requiredTaps() const { return required_; }
    bool complete() const { return validTaps() >= required_; }
    const std::vector<double>& errors() const { return errors_; }

    double medianError() const;  // seconds
    double standardDeviation() const;
    // Config offset in ms once complete; nothing before that or when taps are too inconsistent (sd > 40 ms).
    std::optional<int> suggestedOffsetMs() const;

    // Rejection window: a tap further than this from the nearest beat is ignored.
    static constexpr double kMaxError = 0.15;

private:
    float bpm_;
    double firstBeat_;
    int required_;
    std::vector<double> errors_;
};

// A metronome track as a 16-bit stereo WAV: a click every beat (accent every
// fourth) starting at `firstBeat`, for `seconds`.
std::shared_ptr<const std::vector<uint8_t>> makeMetronomeWav(float bpm, double firstBeat, double seconds, int sampleRate = 48000);

// The calibration screen: a ring that pulses on each beat, the latest tap
// errors as marks on a +/-150 ms scale, and a progress bar.
void drawCalibration(gfx::SpriteBatch& batch, const OffsetCalibration& calibration, double time, int screenWidth = 960,
                     int screenHeight = 544);

} // namespace odv::game
