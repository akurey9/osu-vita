#pragma once
// Platform audio output. The platform-independent engine lives in
// src/audio/ (Mixer, MusicStream, SoundEffect); a backend only has to pull
// rendered frames from a callback and report how much audio it keeps queued.
//
// Vita backend: src/platform/vita/VitaAudioOutput.cpp (sceAudioOut, one
// high-priority thread, 48 kHz stereo S16 on the MAIN port).

#include <cstddef>
#include <cstdint>
#include <functional>

#include "odv/core/Types.h"

namespace odv {

class IAudioOutput {
public:
    using RenderCallback = std::function<void(int16_t* interleavedStereo, size_t frames)>;

    virtual ~IAudioOutput() = default;

    virtual Status start(int sampleRate, int grainFrames, RenderCallback render) = 0;
    virtual void stop() = 0;

    // Seconds between a frame being rendered and it being heard, as far as the
    // backend knows (queued buffers). Fed to Mixer::setOutputLatency; the
    // user offset covers whatever the hardware adds on top.
    virtual double latencySeconds() const = 0;
};

} // namespace odv
