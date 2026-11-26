#pragma once
// Port of ru.nsu.ccfit.zuev.audio.serviceAudio.BassAudioFunc (the BASS +
// BASS_FX tempo stream behind SongService) on top of the DSP chain
//   decoder -> [TimeStretcher when tempo != 1] -> Resampler -> volume.
//
// Threading: control calls come from the game thread, mix() from the audio
// thread; one mutex guards the state (held only briefly by either side).
//
// Position: getPosition() is the *audible* position, like
// BASS_ChannelGetPosition: the source time at the end of the last mixed
// buffer, minus what is still queued in the output (outputLatency), advanced
// smoothly with the wall clock between mixer callbacks.
//
// Differences from BassAudioFunc:
//  - jump(0) seeks to the start. BassAudioFunc only seeks for ms > 0, so
//    SongService.seekTo(0) silently did nothing while SongServiceClock.seek(0)
//    reported success (upstream bug).
//  - play() on a stopped (never played or ended) stream starts from the
//    current position, or from 0 after the end was reached.
//  - getSpectrum() is an approximation of BASS_DATA_FFT1024 (Hann window,
//    magnitudes near 1 for a full-scale sine).

#include <memory>
#include <mutex>
#include "platform/Mutex.h"
#include <vector>

#include "audio/Dsp.h"
#include "timing/Clocks.h"

namespace odv::audio {

enum class PlaybackStatus { Stopped, Paused, Playing, Stalled };  // ru.nsu.ccfit.zuev.audio.Status

class MusicStream {
public:
    explicit MusicStream(int outputRate, NanoSource clock = nanoTime);
    ~MusicStream();

    // BassAudioFunc.preLoad. The caller reads the file (keeps file I/O off the audio thread).
    bool preLoad(std::shared_ptr<const std::vector<uint8_t>> file, float speed = 1.f, bool adjustPitch = false,
                 bool loop = false);
    bool play();
    bool pause();
    bool resume();
    bool stop();  // also frees the stream, as BASS_StreamFree
    bool jump(int ms);

    PlaybackStatus getStatus() const;
    double getPosition() const;  // milliseconds
    int getLength() const;       // milliseconds

    float getSpeed() const;
    void setSpeed(float speed);
    void setAdjustPitch(bool adjustPitch);
    void setPitchRate(float pitchRate);
    void setFrequencyForcefully(float frequency);
    float getFrequency() const;
    float getVolume() const;
    void setVolume(float volume);
    void setLoop(bool loop);
    void setGaming(bool gaming);
    std::vector<float> getSpectrum() const;  // 512 bins; empty when not playing

    // Config.getBgmVolume(), applied by play()/resume() as BassAudioFunc does.
    void setConfigVolume(float v);
    void setOutputLatency(double seconds);

    // Audio thread: adds `frames` stereo frames into `out`.
    void mix(float* out, size_t frames);

private:
    class DecoderSource;

    mutable odv::Mutex m_;
    const int outputRate_;
    NanoSource clock_;

    std::shared_ptr<const std::vector<uint8_t>> file_;
    std::unique_ptr<AudioDecoder> decoder_;
    std::unique_ptr<DecoderSource> decoderSource_;
    std::unique_ptr<TimeStretcher> stretcher_;
    std::unique_ptr<Resampler> resampler_;

    PlaybackStatus status_ = PlaybackStatus::Stopped;
    bool ended_ = false;
    bool loop_ = false;
    bool gaming_ = false;
    float speed_ = 1.f;
    float pitchRate_ = 1.f;
    bool adjustPitch_ = false;
    float frequency_ = 0.f;  // BASS_ATTRIB_TEMPO_FREQ
    float tempo_ = 1.f;      // BASS_ATTRIB_TEMPO as a factor
    float volume_ = 0.f;
    bool volumeApplied_ = false;
    float configVolume_ = 1.f;
    double outputLatency_ = 0.0;

    double timeline_ = 0.0;      // source seconds at the end of the last mixed buffer
    int64_t lastMixNanos_ = 0;
    double floor_ = 0.0;         // audible position cannot be reported below this while playing
    double frozenPosition_ = 0.0;

    std::vector<float> scratch_;
    std::vector<float> spectrumRing_;
    size_t spectrumPos_ = 0;

    // released_: the audio thread ended a gaming stream (BassAudioFunc frees it). The memory is released later
    // on a caller thread (freeLocked), because shared_ptr reference counts are not atomic in the Vita build
    // and the file buffer is shared with the gameplay code.
    bool released_ = false;
    bool hasChannel() const { return decoder_ != nullptr && !released_; }
    double lengthSeconds() const;
    double positionSecondsLocked() const;
    double sourceSecondsPerOutputFrame() const;
    void onAudioEffectChange();
    void rebuildChain(double atSeconds);
    void freeLocked();
    void applyVolume(float v);
};

} // namespace odv::audio
