#include "audio/MusicStream.h"

#include <algorithm>
#include <cmath>

namespace odv::audio {

// Decoder adapter that loops when asked (BASS_SAMPLE_LOOP on the decode stream).
class MusicStream::DecoderSource final : public StereoSource {
public:
    explicit DecoderSource(AudioDecoder& d) : d_(d) {}
    bool loop = false;
    size_t read(float* out, size_t frames) override {
        size_t total = 0;
        int emptyReads = 0;
        while (total < frames) {
            const size_t n = d_.read(out + total * 2, frames - total);
            total += n;
            if (total < frames) {
                if (!loop || ++emptyReads > 2 || !d_.seek(0)) break;
                if (n > 0) emptyReads = 0;
            }
        }
        return total;
    }

private:
    AudioDecoder& d_;
};

MusicStream::MusicStream(int outputRate, NanoSource clock)
    : outputRate_(outputRate), clock_(std::move(clock)), spectrumRing_(1024, 0.f) {}

MusicStream::~MusicStream() = default;

double MusicStream::lengthSeconds() const {
    if (!hasChannel() || decoder_->lengthFrames() < 0) return 0.0;
    return static_cast<double>(decoder_->lengthFrames()) / decoder_->sampleRate();
}

double MusicStream::sourceSecondsPerOutputFrame() const {
    if (!decoder_) return 0.0;
    return static_cast<double>(tempo_) * (static_cast<double>(frequency_) / decoder_->sampleRate()) / outputRate_;
}

double MusicStream::positionSecondsLocked() const {
    if (!hasChannel()) return 0.0;
    if (status_ != PlaybackStatus::Playing) return frozenPosition_;
    const double elapsed = static_cast<double>(clock_() - lastMixNanos_) / 1e9;
    const double behind = std::max(0.0, outputLatency_ - elapsed);
    double pos = timeline_ - behind * sourceSecondsPerOutputFrame() * outputRate_;
    pos = std::max(pos, floor_);
    return std::min(pos, timeline_);
}

void MusicStream::rebuildChain(double atSeconds) {
    if (!decoder_) return;
    const int64_t frame = static_cast<int64_t>(std::llround(std::max(0.0, atSeconds) * decoder_->sampleRate()));
    decoder_->seek(std::min<int64_t>(frame, std::max<int64_t>(0, decoder_->lengthFrames())));
    resampler_.reset();
    stretcher_.reset();
    if (tempo_ != 1.f) {
        stretcher_ = std::make_unique<TimeStretcher>(*decoderSource_, decoder_->sampleRate());
        stretcher_->setTempo(tempo_);
        resampler_ = std::make_unique<Resampler>(*stretcher_);
    } else {
        resampler_ = std::make_unique<Resampler>(*decoderSource_);
    }
    resampler_->setRatio(static_cast<double>(frequency_) / outputRate_);
}

void MusicStream::onAudioEffectChange() {
    if (!hasChannel()) return;
    // BassAudioFunc.onAudioEffectChange: adjust-pitch folds speed into the frequency instead of the tempo.
    frequency_ = static_cast<float>(decoder_->sampleRate()) * pitchRate_;
    if (adjustPitch_) frequency_ *= speed_;
    const float newTempo = adjustPitch_ ? 1.f : speed_;

    if (newTempo != tempo_) {
        const bool needsStretcher = newTempo != 1.f;
        const bool hasStretcher = stretcher_ != nullptr;
        tempo_ = newTempo;
        if (needsStretcher && hasStretcher) stretcher_->setTempo(tempo_);
        else rebuildChain(timeline_);
    }
    if (resampler_) resampler_->setRatio(static_cast<double>(frequency_) / outputRate_);
}

void MusicStream::freeLocked() {
    resampler_.reset();
    stretcher_.reset();
    decoderSource_.reset();
    decoder_.reset();
    file_.reset();
    released_ = false;
    status_ = PlaybackStatus::Stopped;
    ended_ = false;
    timeline_ = floor_ = frozenPosition_ = 0.0;
    volumeApplied_ = false;
}

void MusicStream::applyVolume(float v) {
    // Some callers set the volume every frame; skip unchanged values.
    if (hasChannel() && (!volumeApplied_ || v != volume_)) {
        volume_ = v;
        volumeApplied_ = true;
    }
}

bool MusicStream::preLoad(std::shared_ptr<const std::vector<uint8_t>> file, float speed, bool adjustPitch, bool loop) {
    // Open (and for MP3, prescan) the file before taking the lock: the audio thread mixes under the same
    // lock, so opening inside it stalled the output for the length of the scan.
    std::unique_ptr<AudioDecoder> opened = openDecoder(file);

    std::lock_guard<odv::Mutex> lock(m_);
    freeLocked();
    // Intended BassAudioFunc.setLoop semantics. Upstream toggles the flag with XOR
    // on setLoop(false), so every second preLoad there loops (upstream bug).
    loop_ = loop;

    decoder_ = std::move(opened);
    if (!decoder_) {
        speed_ = 1.f;
        adjustPitch_ = false;
        return false;
    }
    file_ = std::move(file);
    decoderSource_ = std::make_unique<DecoderSource>(*decoder_);
    decoderSource_->loop = loop_;

    pitchRate_ = 1.f;
    speed_ = speed;
    adjustPitch_ = adjustPitch;
    tempo_ = adjustPitch ? 1.f : speed;
    frequency_ = static_cast<float>(decoder_->sampleRate()) * pitchRate_ * (adjustPitch ? speed : 1.f);
    rebuildChain(0.0);
    lastMixNanos_ = clock_();
    return true;
}

bool MusicStream::play() {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel()) return false;
    if (status_ == PlaybackStatus::Playing) {
        applyVolume(configVolume_);
        return true;
    }
    if (status_ != PlaybackStatus::Paused && ended_) {
        rebuildChain(0.0);
        timeline_ = frozenPosition_ = 0.0;
        ended_ = false;
    }
    floor_ = status_ == PlaybackStatus::Paused ? frozenPosition_ : timeline_;
    status_ = PlaybackStatus::Playing;
    lastMixNanos_ = clock_();
    applyVolume(configVolume_);
    return true;
}

bool MusicStream::resume() {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel()) return false;
    if (ended_) {
        rebuildChain(0.0);
        timeline_ = frozenPosition_ = 0.0;
        ended_ = false;
    }
    floor_ = frozenPosition_;
    status_ = PlaybackStatus::Playing;
    lastMixNanos_ = clock_();
    applyVolume(configVolume_);
    return true;
}

bool MusicStream::pause() {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel() || status_ != PlaybackStatus::Playing) return false;
    frozenPosition_ = positionSecondsLocked();
    status_ = PlaybackStatus::Paused;
    return true;
}

bool MusicStream::stop() {
    std::lock_guard<odv::Mutex> lock(m_);
    if (released_) freeLocked();  // ended by the audio thread: release its memory here
    if (!hasChannel()) return false;
    freeLocked();
    return true;
}

bool MusicStream::jump(int ms) {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel() || ms < 0) return false;
    const double target = ms / 1000.0;
    if (decoder_->lengthFrames() >= 0 && target > lengthSeconds()) return false;
    rebuildChain(target);
    timeline_ = floor_ = frozenPosition_ = target;
    lastMixNanos_ = clock_();
    ended_ = false;
    return true;
}

PlaybackStatus MusicStream::getStatus() const {
    std::lock_guard<odv::Mutex> lock(m_);
    return hasChannel() ? status_ : PlaybackStatus::Stopped;
}

double MusicStream::getPosition() const {
    std::lock_guard<odv::Mutex> lock(m_);
    return positionSecondsLocked() * 1000.0;
}

int MusicStream::getLength() const {
    std::lock_guard<odv::Mutex> lock(m_);
    return static_cast<int>(lengthSeconds() * 1000.0);
}

float MusicStream::getSpeed() const {
    std::lock_guard<odv::Mutex> lock(m_);
    return speed_;
}

void MusicStream::setSpeed(float speed) {
    std::lock_guard<odv::Mutex> lock(m_);
    speed_ = speed;
    onAudioEffectChange();
}

void MusicStream::setAdjustPitch(bool adjustPitch) {
    std::lock_guard<odv::Mutex> lock(m_);
    adjustPitch_ = adjustPitch;
    onAudioEffectChange();
}

void MusicStream::setPitchRate(float pitchRate) {
    std::lock_guard<odv::Mutex> lock(m_);
    pitchRate_ = pitchRate;
    onAudioEffectChange();
}

void MusicStream::setFrequencyForcefully(float frequency) {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel()) return;
    frequency_ = frequency;
    if (tempo_ != 1.f) {
        tempo_ = 1.f;
        rebuildChain(timeline_);
    }
    resampler_->setRatio(static_cast<double>(frequency_) / outputRate_);
}

float MusicStream::getFrequency() const {
    std::lock_guard<odv::Mutex> lock(m_);
    return frequency_;
}

float MusicStream::getVolume() const {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel()) return 0.f;
    return volumeApplied_ ? volume_ : 1.f;  // a new BASS channel has volume 1
}

void MusicStream::setVolume(float volume) {
    std::lock_guard<odv::Mutex> lock(m_);
    applyVolume(volume);
}

void MusicStream::setLoop(bool loop) {
    std::lock_guard<odv::Mutex> lock(m_);
    loop_ = loop;
    if (decoderSource_) decoderSource_->loop = loop;
}

void MusicStream::setGaming(bool gaming) {
    std::lock_guard<odv::Mutex> lock(m_);
    gaming_ = gaming;
}

void MusicStream::setConfigVolume(float v) {
    std::lock_guard<odv::Mutex> lock(m_);
    configVolume_ = v;
}

void MusicStream::setOutputLatency(double seconds) {
    std::lock_guard<odv::Mutex> lock(m_);
    outputLatency_ = std::max(0.0, seconds);
}

std::vector<float> MusicStream::getSpectrum() const {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel() || status_ != PlaybackStatus::Playing) return {};
    std::vector<float> ordered(spectrumRing_.size());
    for (size_t i = 0; i < ordered.size(); ++i) ordered[i] = spectrumRing_[(spectrumPos_ + i) % spectrumRing_.size()];
    return fftMagnitudes(ordered.data(), ordered.size());
}

void MusicStream::mix(float* out, size_t frames) {
    std::lock_guard<odv::Mutex> lock(m_);
    if (!hasChannel() || status_ != PlaybackStatus::Playing) return;

    scratch_.resize(frames * 2);
    const size_t n = resampler_->read(scratch_.data(), frames);
    const float vol = volumeApplied_ ? volume_ : 1.f;
    for (size_t i = 0; i < n; ++i) {
        out[2 * i] += scratch_[2 * i] * vol;
        out[2 * i + 1] += scratch_[2 * i + 1] * vol;
        spectrumRing_[spectrumPos_] = 0.5f * (scratch_[2 * i] + scratch_[2 * i + 1]);
        spectrumPos_ = (spectrumPos_ + 1) % spectrumRing_.size();
    }

    timeline_ += static_cast<double>(n) * sourceSecondsPerOutputFrame();
    lastMixNanos_ = clock_();
    const double length = lengthSeconds();
    if (loop_ && length > 0 && timeline_ >= length) {
        timeline_ = std::fmod(timeline_, length);
        floor_ = 0.0;
    }

    if (n < frames && !loop_) {
        // End of stream: BASS_ACTIVE_STOPPED; BassAudioFunc's end sync frees the stream in gameplay.
        ended_ = true;
        status_ = PlaybackStatus::Stopped;
        frozenPosition_ = length > 0 ? length : timeline_;
        if (gaming_) {
            // The stream is gone for callers; its memory is freed on the next stop()/preLoad() (see released_).
            released_ = true;
            timeline_ = floor_ = frozenPosition_ = 0.0;
            ended_ = false;
            volumeApplied_ = false;
        }
    }
}

} // namespace odv::audio
