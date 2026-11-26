#pragma once
// sceAudioOut backend for IAudioOutput. Vita-only (not part of the host tests).

#include <atomic>

#include "odv/platform/IAudio.h"

namespace odv {

class VitaAudioOutput final : public IAudioOutput {
public:
    ~VitaAudioOutput() override { stop(); }

    // MAIN port: sampleRate must be 48000; grainFrames a multiple of 64 (64..65472).
    Status start(int sampleRate, int grainFrames, RenderCallback render) override;
    void stop() override;
    double latencySeconds() const override;

private:
    int port_ = -1;
    int thread_ = -1;
    int sampleRate_ = 48000;
    int grain_ = 256;
    RenderCallback render_;
    std::atomic<bool> running_{false};
    // The measured delay from mixing a buffer to the end of it being heard (seconds, smoothed), from the
    // time sceAudioOutOutput took plus the samples still queued in the port afterwards.
    std::atomic<float> measuredLatency_{0.f};

    static int threadEntry(unsigned int argSize, void* argp);
    void run();
};

} // namespace odv
