#pragma once
// The software mixer that replaces BASS's output: one music stream plus any
// number of sound effects (BassSoundProvider), rendered into the buffers the
// platform output (sceAudioOut on Vita) asks for.

#include <memory>
#include <mutex>
#include "platform/Mutex.h"
#include <vector>

#include "audio/MusicStream.h"

namespace odv::audio {

class Mixer;

// Port of ru.nsu.ccfit.zuev.audio.BassSoundProvider: one sample with a single
// playback channel (BASS_SampleLoad max = 1). play() restarts it.
class SoundEffect {
public:
    explicit SoundEffect(Mixer& mixer);
    ~SoundEffect();
    SoundEffect(const SoundEffect&) = delete;
    SoundEffect& operator=(const SoundEffect&) = delete;

    bool prepare(std::shared_ptr<const std::vector<uint8_t>> file);
    bool prepare(std::shared_ptr<const DecodedSound> sound);
    void play(float volume = 1.f);
    void stop();
    void free();
    void setLooping(bool looping);
    void setFrequency(float frequency);  // playback rate; 1 = original
    void setVolume(float volume);
    bool isPlaying() const;

private:
    friend class Mixer;
    struct Voice;
    Mixer& mixer_;
    std::shared_ptr<Voice> voice_;
};

class Mixer {
public:
    explicit Mixer(int outputRate = 48000, NanoSource clock = nanoTime);
    ~Mixer();

    int outputRate() const { return outputRate_; }
    MusicStream& music() { return music_; }

    // Config.getSoundVolume(): applied to sound effects as BassSoundProvider does.
    void setSoundVolume(float v);
    float soundVolume() const;
    // Overall output gain (after music and effects).
    void setMasterVolume(float v);
    // Seconds of rendered audio still queued in the output when render() returns.
    void setOutputLatency(double seconds);

    // Audio thread.
    void render(float* out, size_t frames);
    void renderS16(int16_t* out, size_t frames);

private:
    friend class SoundEffect;
    const int outputRate_;
    MusicStream music_;
    mutable odv::Mutex m_;
    std::vector<std::shared_ptr<SoundEffect::Voice>> voices_;
    float soundVolume_ = 1.f;
    float masterVolume_ = 1.f;
    std::vector<float> floatScratch_;
};

} // namespace odv::audio
