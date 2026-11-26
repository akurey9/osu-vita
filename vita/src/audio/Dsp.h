#pragma once
// Streaming DSP stages that replace BASS_FX's tempo stream:
//  - Resampler: cubic Hermite rate conversion (source rate -> output rate,
//    with the BASS_ATTRIB_TEMPO_FREQ "frequency" factor folded in, which is
//    how Night Core / adjust-pitch raise the pitch).
//  - TimeStretcher: WSOLA tempo change without a pitch change (BASS_ATTRIB_TEMPO,
//    used for DT/HT/custom speed when pitch is not adjusted).
//
// Timing: output frame k corresponds to input frame k * ratio (resampler) or,
// on average, k * tempo (stretcher). WSOLA copies 40 ms segments at normal
// speed, each starting within +/- 7.5 ms of its nominal position, so a sound
// can land up to 40 ms * |1 - 1/tempo| + 7.5 ms from its ideal time (about
// 21 ms at 1.5x, 21 ms at 0.75x). The error does not accumulate. BASS_FX
// (SoundTouch) uses longer sequences by default, so it wanders at least as much.

#include <vector>

#include "audio/AudioSource.h"

namespace odv::audio {

class Resampler final : public StereoSource {
public:
    explicit Resampler(StereoSource& input) : input_(input) {}

    // Input frames consumed per output frame (> 0).
    void setRatio(double ratio) { ratio_ = ratio > 0 ? ratio : 1.0; }
    double ratio() const { return ratio_; }
    void reset();
    size_t read(float* out, size_t frames) override;

private:
    StereoSource& input_;
    double ratio_ = 1.0;
    std::vector<float> buf_;  // interleaved; frame 0 is the "previous" sample x[-1]
    double pos_ = 1.0;        // fractional read position in buf_ frames
    bool inputEnded_ = false;
    size_t realFrames_ = 0;   // frames in buf_ that came from the input (the rest is zero padding)

    bool ensure(size_t lastIndex);
};

class TimeStretcher final : public StereoSource {
public:
    TimeStretcher(StereoSource& input, int sampleRate);

    void setTempo(float tempo);  // 1 = unchanged (pass-through)
    float tempo() const { return tempo_; }
    void reset();
    size_t read(float* out, size_t frames) override;

private:
    StereoSource& input_;
    float tempo_ = 1.f;
    int sequence_, overlap_, seekWindow_;

    std::vector<float> in_;     // buffered input, interleaved
    size_t inStart_ = 0;        // absolute input frame of in_[0]
    bool inputEnded_ = false;
    double inputPos_ = 0.0;     // nominal absolute input frame of the next segment
    std::vector<float> mid_;    // tail of the previous segment (overlap_ frames)
    std::vector<float> pending_;  // produced but not yet read output
    size_t pendingPos_ = 0;
    bool primed_ = false;
    bool finished_ = false;

    size_t available() const { return in_.size() / 2; }
    bool fill(size_t absoluteEnd);
    void produce();
    size_t bestOffset(size_t base, size_t range) const;
};

// Radix-2 FFT magnitudes for the spectrum visualiser (BASS_DATA_FFT1024
// stand-in): Hann window, `n` real samples -> n/2 magnitudes scaled so a
// full-scale sine peaks near 1. `n` must be a power of two.
std::vector<float> fftMagnitudes(const float* samples, size_t n);

} // namespace odv::audio
