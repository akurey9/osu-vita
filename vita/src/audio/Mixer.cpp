#include "audio/Mixer.h"

#include <algorithm>
#include <cmath>

namespace odv::audio {

struct SoundEffect::Voice {
    std::shared_ptr<const DecodedSound> sound;
    double position = 0.0;  // in sound frames
    bool playing = false;
    bool looping = false;
    float volume = 1.f;     // BassSoundProvider.volume (before the sound volume setting)
    float frequency = 1.f;
};

// ---------------------------------------------------------------------------
// SoundEffect
// ---------------------------------------------------------------------------

SoundEffect::SoundEffect(Mixer& mixer) : mixer_(mixer), voice_(std::make_shared<Voice>()) {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    mixer_.voices_.push_back(voice_);
}

SoundEffect::~SoundEffect() {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    auto& v = mixer_.voices_;
    v.erase(std::remove(v.begin(), v.end(), voice_), v.end());
}

bool SoundEffect::prepare(std::shared_ptr<const std::vector<uint8_t>> file) {
    auto decoder = openDecoder(std::move(file));
    if (!decoder) {
        free();
        return false;
    }
    return prepare(decodeAll(*decoder));
}

bool SoundEffect::prepare(std::shared_ptr<const DecodedSound> sound) {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    voice_->playing = false;
    voice_->position = 0.0;
    voice_->sound = sound && sound->frameCount() > 0 && sound->sampleRate > 0 ? std::move(sound) : nullptr;
    return voice_->sound != nullptr;
}

void SoundEffect::play(float volume) {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    if (!voice_->sound) return;
    voice_->volume = volume;
    if (volume * mixer_.soundVolume_ == 0) {
        voice_->playing = false;
        return;
    }
    // Stop the current playback and restart from the beginning.
    voice_->position = 0.0;
    voice_->playing = true;
}

void SoundEffect::stop() {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    voice_->playing = false;
}

void SoundEffect::free() {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    voice_->playing = false;
    voice_->sound.reset();
}

void SoundEffect::setLooping(bool looping) {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    voice_->looping = looping;
}

void SoundEffect::setFrequency(float frequency) {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    voice_->frequency = frequency;
}

void SoundEffect::setVolume(float volume) {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    voice_->volume = volume;
}

bool SoundEffect::isPlaying() const {
    std::lock_guard<odv::Mutex> lock(mixer_.m_);
    return voice_->playing;
}

// ---------------------------------------------------------------------------
// Mixer
// ---------------------------------------------------------------------------

Mixer::Mixer(int outputRate, NanoSource clock) : outputRate_(outputRate), music_(outputRate, std::move(clock)) {}

Mixer::~Mixer() = default;

void Mixer::setSoundVolume(float v) {
    std::lock_guard<odv::Mutex> lock(m_);
    soundVolume_ = v;
}

float Mixer::soundVolume() const {
    std::lock_guard<odv::Mutex> lock(m_);
    return soundVolume_;
}

void Mixer::setMasterVolume(float v) {
    std::lock_guard<odv::Mutex> lock(m_);
    masterVolume_ = v;
}

void Mixer::setOutputLatency(double seconds) { music_.setOutputLatency(seconds); }

void Mixer::render(float* out, size_t frames) {
    std::fill(out, out + frames * 2, 0.f);
    music_.mix(out, frames);

    std::lock_guard<odv::Mutex> lock(m_);
    for (const auto& vp : voices_) {
        SoundEffect::Voice& v = *vp;
        if (!v.playing || !v.sound) continue;
        const DecodedSound& s = *v.sound;
        const double step = static_cast<double>(s.sampleRate) * v.frequency / outputRate_;
        const float gain = v.volume * soundVolume_;
        const size_t count = s.frameCount();
        for (size_t i = 0; i < frames; ++i) {
            if (v.position >= static_cast<double>(count)) {
                if (!v.looping) {
                    v.playing = false;
                    break;
                }
                v.position = std::fmod(v.position, static_cast<double>(count));
            }
            // Linear interpolation is plenty for hit sounds.
            const size_t i0 = static_cast<size_t>(v.position);
            const size_t i1 = i0 + 1 < count ? i0 + 1 : (v.looping ? 0 : i0);
            const float t = static_cast<float>(v.position - static_cast<double>(i0));
            out[2 * i] += (s.frames[2 * i0] + (s.frames[2 * i1] - s.frames[2 * i0]) * t) * gain;
            out[2 * i + 1] += (s.frames[2 * i0 + 1] + (s.frames[2 * i1 + 1] - s.frames[2 * i0 + 1]) * t) * gain;
            v.position += step;
        }
    }

    for (size_t i = 0; i < frames * 2; ++i) out[i] = std::clamp(out[i] * masterVolume_, -1.f, 1.f);
}

void Mixer::renderS16(int16_t* out, size_t frames) {
    floatScratch_.resize(frames * 2);
    render(floatScratch_.data(), frames);
    for (size_t i = 0; i < frames * 2; ++i) out[i] = static_cast<int16_t>(std::lround(floatScratch_[i] * 32767.f));
}

} // namespace odv::audio
