// Decoder selection, plus the MP3 (dr_mp3) and Ogg Vorbis (stb_vorbis)
// adapters. Both libraries are vendored in vita/third_party/ (versions,
// sources and licences in third_party/README.md) and are detected with
// __has_include, so removing a file disables that format and
// hasMp3Support()/hasVorbisSupport() report it.

#include <algorithm>
#include <cstring>

#include "audio/AudioSource.h"

// Third-party code is compiled as-is; keep its warnings out of ours.
#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-value"
#endif

#if defined(__has_include)
#if __has_include("dr_mp3.h")
#define ODV_HAVE_DR_MP3 1
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#endif
#if __has_include("stb_vorbis.c")
#define ODV_HAVE_STB_VORBIS 1
#define STB_VORBIS_NO_STDIO
#include "stb_vorbis.c"
#endif
#endif

#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace odv::audio {

std::unique_ptr<AudioDecoder> openWavDecoder(std::shared_ptr<const std::vector<uint8_t>> file);

namespace {

#ifdef ODV_HAVE_DR_MP3
class Mp3Decoder final : public AudioDecoder {
public:
    static std::unique_ptr<Mp3Decoder> open(std::shared_ptr<const std::vector<uint8_t>> file) {
        auto d = std::unique_ptr<Mp3Decoder>(new Mp3Decoder());
        d->file_ = std::move(file);
        if (!drmp3_init_memory(&d->mp3_, d->file_->data(), d->file_->size(), nullptr)) return nullptr;
        d->initialised_ = true;
        if (d->mp3_.channels == 0 || d->mp3_.sampleRate == 0) return nullptr;

        // BASS_STREAM_PRESCAN parity: scan once for the exact length and a seek table.
        d->length_ = static_cast<int64_t>(drmp3_get_pcm_frame_count(&d->mp3_));
        drmp3_uint32 count = static_cast<drmp3_uint32>(std::max<int64_t>(1, d->length_ / d->mp3_.sampleRate));
        d->seekPoints_.resize(count);
        if (drmp3_calculate_seek_points(&d->mp3_, &count, d->seekPoints_.data())) {
            d->seekPoints_.resize(count);
            drmp3_bind_seek_table(&d->mp3_, count, d->seekPoints_.data());
        }
        drmp3_seek_to_pcm_frame(&d->mp3_, 0);
        return d;
    }
    ~Mp3Decoder() override {
        if (initialised_) drmp3_uninit(&mp3_);
    }

    int sampleRate() const override { return static_cast<int>(mp3_.sampleRate); }
    int64_t lengthFrames() const override { return length_; }
    bool seek(int64_t frame) override {
        return frame >= 0 && drmp3_seek_to_pcm_frame(&mp3_, static_cast<drmp3_uint64>(frame));
    }
    size_t read(float* out, size_t frames) override {
        const unsigned ch = mp3_.channels;
        if (ch == 2) return static_cast<size_t>(drmp3_read_pcm_frames_f32(&mp3_, frames, out));
        scratch_.resize(frames * ch);
        const size_t n = static_cast<size_t>(drmp3_read_pcm_frames_f32(&mp3_, frames, scratch_.data()));
        for (size_t i = 0; i < n; ++i) {
            out[2 * i] = scratch_[i * ch];
            out[2 * i + 1] = scratch_[i * ch + (ch > 1 ? 1 : 0)];
        }
        return n;
    }

private:
    std::shared_ptr<const std::vector<uint8_t>> file_;
    drmp3 mp3_{};
    bool initialised_ = false;
    int64_t length_ = -1;
    std::vector<drmp3_seek_point> seekPoints_;
    std::vector<float> scratch_;
};
#endif

#ifdef ODV_HAVE_STB_VORBIS
class VorbisDecoder final : public AudioDecoder {
public:
    static std::unique_ptr<VorbisDecoder> open(std::shared_ptr<const std::vector<uint8_t>> file) {
        auto d = std::unique_ptr<VorbisDecoder>(new VorbisDecoder());
        d->file_ = std::move(file);
        int error = 0;
        d->v_ = stb_vorbis_open_memory(d->file_->data(), static_cast<int>(d->file_->size()), &error, nullptr);
        if (!d->v_) return nullptr;
        const stb_vorbis_info info = stb_vorbis_get_info(d->v_);
        d->rate_ = static_cast<int>(info.sample_rate);
        d->channels_ = info.channels;
        d->length_ = static_cast<int64_t>(stb_vorbis_stream_length_in_samples(d->v_));
        if (d->rate_ <= 0 || d->channels_ <= 0) return nullptr;
        return d;
    }
    ~VorbisDecoder() override {
        if (v_) stb_vorbis_close(v_);
    }

    int sampleRate() const override { return rate_; }
    int64_t lengthFrames() const override { return length_; }
    bool seek(int64_t frame) override { return frame >= 0 && stb_vorbis_seek(v_, static_cast<unsigned>(frame)) != 0; }
    size_t read(float* out, size_t frames) override {
        // Asking for 2 channels makes stb_vorbis mix down/duplicate to stereo.
        size_t total = 0;
        while (total < frames) {
            const int n = stb_vorbis_get_samples_float_interleaved(v_, 2, out + 2 * total,
                                                                   static_cast<int>((frames - total) * 2));
            if (n <= 0) break;
            total += static_cast<size_t>(n);
        }
        return total;
    }

private:
    std::shared_ptr<const std::vector<uint8_t>> file_;
    stb_vorbis* v_ = nullptr;
    int rate_ = 0, channels_ = 0;
    int64_t length_ = -1;
};
#endif

bool startsWith(const std::vector<uint8_t>& b, const char* magic, size_t at = 0) {
    const size_t n = std::strlen(magic);
    return b.size() >= at + n && std::memcmp(b.data() + at, magic, n) == 0;
}

} // namespace

bool hasMp3Support() {
#ifdef ODV_HAVE_DR_MP3
    return true;
#else
    return false;
#endif
}

bool hasVorbisSupport() {
#ifdef ODV_HAVE_STB_VORBIS
    return true;
#else
    return false;
#endif
}

std::unique_ptr<AudioDecoder> openDecoder(std::shared_ptr<const std::vector<uint8_t>> fileData) {
    if (!fileData || fileData->empty()) return nullptr;
    const auto& b = *fileData;

    if (startsWith(b, "RIFF") && startsWith(b, "WAVE", 8)) return openWavDecoder(std::move(fileData));
    if (startsWith(b, "OggS")) {
#ifdef ODV_HAVE_STB_VORBIS
        return VorbisDecoder::open(std::move(fileData));
#else
        return nullptr;
#endif
    }
    // Anything else is tried as MP3 (ID3 tag or a bare frame sync).
#ifdef ODV_HAVE_DR_MP3
    return Mp3Decoder::open(std::move(fileData));
#else
    return nullptr;
#endif
}

std::shared_ptr<const DecodedSound> decodeAll(AudioDecoder& decoder) {
    auto sound = std::make_shared<DecodedSound>();
    sound->sampleRate = decoder.sampleRate();
    if (decoder.lengthFrames() > 0) sound->frames.reserve(static_cast<size_t>(decoder.lengthFrames()) * 2);
    float chunk[2 * 1024];
    for (;;) {
        const size_t n = decoder.read(chunk, 1024);
        sound->frames.insert(sound->frames.end(), chunk, chunk + 2 * n);
        if (n < 1024) break;
    }
    return sound;
}

} // namespace odv::audio
