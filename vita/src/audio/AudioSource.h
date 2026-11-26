#pragma once
// Pull-based audio building blocks. Everything is interleaved stereo float
// (L, R) in [-1, 1]; decoders down/up-mix to stereo.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace odv::audio {

// A stream of stereo frames pulled by the consumer.
class StereoSource {
public:
    virtual ~StereoSource() = default;
    // Writes up to `frames` frames to `out`; fewer only at the end of the stream.
    virtual size_t read(float* out, size_t frames) = 0;
};

class AudioDecoder : public StereoSource {
public:
    virtual int sampleRate() const = 0;
    virtual int64_t lengthFrames() const = 0;  // -1 when unknown
    virtual bool seek(int64_t frame) = 0;
};

// Picks a decoder from the file's contents: WAV always; MP3 and Ogg Vorbis
// when the third-party decoders are compiled in (see ThirdPartyDecoders.cpp).
// Returns nullptr for unsupported or malformed data.
std::unique_ptr<AudioDecoder> openDecoder(std::shared_ptr<const std::vector<uint8_t>> fileData);

bool hasMp3Support();
bool hasVorbisSupport();

// A fully decoded sound (hit sounds, UI sounds).
struct DecodedSound {
    int sampleRate = 0;
    std::vector<float> frames;  // interleaved stereo
    size_t frameCount() const { return frames.size() / 2; }
};
std::shared_ptr<const DecodedSound> decodeAll(AudioDecoder& decoder);

} // namespace odv::audio
