// sceAudioOut output thread (psp2/audioout.h, psp2/kernel/threadmgr.h).

#include "platform/vita/VitaAudioOutput.h"

#include <psp2/audioout.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <algorithm>
#include <vector>

namespace odv {

Status VitaAudioOutput::start(int sampleRate, int grainFrames, RenderCallback render) {
    if (running_) return Status::Ok;
    if (sampleRate != 48000 || grainFrames < 64 || grainFrames > 65472 || grainFrames % 64 != 0 || !render)
        return Status::InvalidArgument;

    port_ = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, grainFrames, sampleRate, SCE_AUDIO_OUT_MODE_STEREO);
    if (port_ < 0) return Status::Unsupported;

    int volume[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
    sceAudioOutSetVolume(port_, static_cast<SceAudioOutChannelFlag>(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH),
                         volume);

    sampleRate_ = sampleRate;
    grain_ = grainFrames;
    render_ = std::move(render);
    running_ = true;

    // High priority (lower number = higher), any core. 512 KiB of stack: music is decoded on this thread,
    // and stb_vorbis takes its scratch buffers with alloca while minimp3 keeps a ~16 KiB frame scratch on
    // the stack; the earlier 64 KiB could overflow on some songs and crash the app.
    // Pinned to the third user core (SCE_KERNEL_CPU_MASK_USER_2): the main thread renders on the first, so
    // a long frame there cannot delay a grain.
    thread_ = sceKernelCreateThread("odv_audio", reinterpret_cast<SceKernelThreadEntry>(&VitaAudioOutput::threadEntry),
                                    0x10000100 - 30, 0x80000, 0, 0x40000, nullptr);
    if (thread_ < 0) {
        running_ = false;
        sceAudioOutReleasePort(port_);
        port_ = -1;
        return Status::Unsupported;
    }
    VitaAudioOutput* self = this;
    sceKernelStartThread(thread_, sizeof(self), &self);
    return Status::Ok;
}

void VitaAudioOutput::stop() {
    if (!running_) return;
    running_ = false;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    if (port_ >= 0) {
        sceAudioOutReleasePort(port_);
        port_ = -1;
    }
}

double VitaAudioOutput::latencySeconds() const {
    // Measured on the audio thread when available; at least the two grains the double buffering
    // implies (sceAudioOutOutput returns once the previous grain has been handed over).
    const double minimum = 2.0 * grain_ / sampleRate_;
    return std::max(minimum, static_cast<double>(measuredLatency_.load()));
}

int VitaAudioOutput::threadEntry(unsigned int /*argSize*/, void* argp) {
    // sceKernelStartThread copies the argument block: it holds the `this` pointer.
    VitaAudioOutput* self = *static_cast<VitaAudioOutput**>(argp);
    self->run();
    return 0;  // stop() waits for the thread and deletes it
}

void VitaAudioOutput::run() {
    // Two buffers: one being played while the next is rendered.
    std::vector<int16_t> buffers[2] = {std::vector<int16_t>(grain_ * 2), std::vector<int16_t>(grain_ * 2)};
    int current = 0;
    while (running_) {
        // An exception escaping this thread would terminate the app (std::bad_alloc from a decoder
        // buffer when memory runs out, for example): play silence for that grain instead.
        try {
            render_(buffers[current].data(), static_cast<size_t>(grain_));
        } catch (...) {
            std::fill(buffers[current].begin(), buffers[current].end(), int16_t{0});
        }
        // MusicStream stamps a mix when it finishes (lastMixNanos_): measure from the same moment.
        const uint64_t mixedAt = sceKernelGetProcessTimeWide();
        sceAudioOutOutput(port_, buffers[current].data());  // blocks until the hardware can take it
        // The end of this grain is heard after the wait above plus everything still queued in the port
        // (this grain included). Measured every grain and smoothed, so the music clock reports what the
        // speaker plays rather than what was mixed.
        const int rest = sceAudioOutGetRestSample(port_);
        if (rest >= 0) {
            const double waited = static_cast<double>(sceKernelGetProcessTimeWide() - mixedAt) / 1e6;
            const double queued = static_cast<double>(std::max(rest, grain_)) / sampleRate_;
            const float sample = static_cast<float>(waited + queued);
            const float previous = measuredLatency_.load();
            measuredLatency_.store(previous <= 0 ? sample : previous + (sample - previous) * 0.05f);
        }
        current ^= 1;
    }
    sceAudioOutOutput(port_, nullptr);  // wait for the last buffer to finish
}

} // namespace odv
