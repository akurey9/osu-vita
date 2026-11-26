// RIFF/WAVE decoder: PCM 8/16/24/32-bit, IEEE float 32/64-bit and
// WAVE_FORMAT_EXTENSIBLE, any channel count (the first two channels are used;
// mono is duplicated). Hit sounds in skins are almost always WAV.

#include <algorithm>
#include <cstring>

#include "audio/AudioSource.h"

namespace odv::audio {

namespace {

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

class WavDecoder final : public AudioDecoder {
public:
    static std::unique_ptr<WavDecoder> open(std::shared_ptr<const std::vector<uint8_t>> file) {
        const auto& b = *file;
        if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0)
            return nullptr;

        auto d = std::unique_ptr<WavDecoder>(new WavDecoder());
        bool haveFmt = false, haveData = false;
        size_t pos = 12;
        while (pos + 8 <= b.size()) {
            const uint32_t size = le32(&b[pos + 4]);
            const size_t body = pos + 8;
            const size_t available = std::min<size_t>(size, b.size() - body);  // tolerate truncated files
            if (std::memcmp(&b[pos], "fmt ", 4) == 0 && available >= 16) {
                d->format_ = le16(&b[body]);
                d->channels_ = le16(&b[body + 2]);
                d->rate_ = static_cast<int>(le32(&b[body + 4]));
                d->blockAlign_ = le16(&b[body + 12]);
                d->bits_ = le16(&b[body + 14]);
                if (d->format_ == 0xFFFE && available >= 26) d->format_ = le16(&b[body + 24]);  // extensible subformat
                haveFmt = true;
            } else if (std::memcmp(&b[pos], "data", 4) == 0) {
                d->dataOffset_ = body;
                d->dataSize_ = available;
                haveData = true;
            }
            pos = body + size + (size & 1);
            if (haveFmt && haveData) break;
        }

        if (!haveFmt || !haveData || d->channels_ == 0 || d->rate_ <= 0 || d->blockAlign_ == 0) return nullptr;
        const bool pcm = d->format_ == 1 && (d->bits_ == 8 || d->bits_ == 16 || d->bits_ == 24 || d->bits_ == 32);
        const bool flt = d->format_ == 3 && (d->bits_ == 32 || d->bits_ == 64);
        if (!pcm && !flt) return nullptr;
        if (d->blockAlign_ < d->channels_ * (d->bits_ / 8)) return nullptr;

        d->file_ = std::move(file);
        d->totalFrames_ = static_cast<int64_t>(d->dataSize_ / d->blockAlign_);
        return d;
    }

    int sampleRate() const override { return rate_; }
    int64_t lengthFrames() const override { return totalFrames_; }

    bool seek(int64_t frame) override {
        if (frame < 0 || frame > totalFrames_) return false;
        frame_ = frame;
        return true;
    }

    size_t read(float* out, size_t frames) override {
        const size_t n = static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(frames), totalFrames_ - frame_));
        const uint8_t* base = file_->data() + dataOffset_ + static_cast<size_t>(frame_) * blockAlign_;
        const int bytes = bits_ / 8;
        for (size_t i = 0; i < n; ++i) {
            const uint8_t* f = base + i * blockAlign_;
            const float l = sample(f);
            const float r = channels_ > 1 ? sample(f + bytes) : l;
            out[2 * i] = l;
            out[2 * i + 1] = r;
        }
        frame_ += static_cast<int64_t>(n);
        return n;
    }

private:
    std::shared_ptr<const std::vector<uint8_t>> file_;
    uint16_t format_ = 0, channels_ = 0, blockAlign_ = 0, bits_ = 0;
    int rate_ = 0;
    size_t dataOffset_ = 0, dataSize_ = 0;
    int64_t totalFrames_ = 0, frame_ = 0;

    float sample(const uint8_t* p) const {
        if (format_ == 3) {
            if (bits_ == 32) {
                float v;
                std::memcpy(&v, p, 4);
                return v;
            }
            double v;
            std::memcpy(&v, p, 8);
            return static_cast<float>(v);
        }
        switch (bits_) {
            case 8: return (static_cast<int>(p[0]) - 128) / 128.f;
            case 16: return static_cast<int16_t>(le16(p)) / 32768.f;
            case 24: {
                int32_t v = static_cast<int32_t>((static_cast<uint32_t>(p[0]) << 8) | (static_cast<uint32_t>(p[1]) << 16) |
                                                 (static_cast<uint32_t>(p[2]) << 24));
                return static_cast<float>(v >> 8) / 8388608.f;
            }
            default: return static_cast<float>(static_cast<int32_t>(le32(p)) / 2147483648.0);
        }
    }
};

} // namespace

std::unique_ptr<AudioDecoder> openWavDecoder(std::shared_ptr<const std::vector<uint8_t>> file) {
    return WavDecoder::open(std::move(file));
}

} // namespace odv::audio
