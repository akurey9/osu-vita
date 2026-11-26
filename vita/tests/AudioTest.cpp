// Audio engine: WAV decoding, resampling, WSOLA tempo, the music stream
// (BassAudioFunc behaviour and audible-position tracking), sound effects, and
// the music clock driving FramedBeatmapClock. There are no Kotlin audio tests
// (BASS is native), so these check behaviour and signal properties.

#include <cmath>
#include <cstring>
#include <memory>

#include "TestFramework.h"
#include "audio/Dsp.h"
#include "audio/Mixer.h"
#include "audio/MusicClock.h"
#include "game/GameplayClocks.h"

using namespace odv;
using namespace odv::audio;

namespace {

constexpr double kPi = 3.14159265358979323846;

void put16(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}
void put32(std::vector<uint8_t>& b, uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}

// A WAV file holding `samples` (per channel, interleaved) in the given format.
std::shared_ptr<const std::vector<uint8_t>> makeWav(const std::vector<float>& interleaved, int channels, int rate,
                                                    int bits, bool isFloat = false) {
    std::vector<uint8_t> data;
    for (float s : interleaved) {
        if (isFloat) {
            uint32_t u;
            std::memcpy(&u, &s, 4);
            put32(data, u);
        } else if (bits == 8) {
            data.push_back(static_cast<uint8_t>(std::lround(s * 127.f) + 128));
        } else if (bits == 16) {
            put16(data, static_cast<uint16_t>(static_cast<int16_t>(std::lround(s * 32767.f))));
        } else {  // 24
            const int32_t v = static_cast<int32_t>(std::lround(s * 8388607.f));
            data.push_back(static_cast<uint8_t>(v));
            data.push_back(static_cast<uint8_t>(v >> 8));
            data.push_back(static_cast<uint8_t>(v >> 16));
        }
    }
    const int block = channels * bits / 8;
    std::vector<uint8_t> b = {'R', 'I', 'F', 'F'};
    put32(b, static_cast<uint32_t>(36 + data.size()));
    b.insert(b.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put32(b, 16);
    put16(b, isFloat ? 3 : 1);
    put16(b, static_cast<uint32_t>(channels));
    put32(b, static_cast<uint32_t>(rate));
    put32(b, static_cast<uint32_t>(rate * block));
    put16(b, static_cast<uint32_t>(block));
    put16(b, static_cast<uint32_t>(bits));
    b.insert(b.end(), {'d', 'a', 't', 'a'});
    put32(b, static_cast<uint32_t>(data.size()));
    b.insert(b.end(), data.begin(), data.end());
    return std::make_shared<const std::vector<uint8_t>>(std::move(b));
}

std::vector<float> sineStereo(double freq, int rate, double seconds, float amp = 0.5f) {
    const size_t n = static_cast<size_t>(seconds * rate);
    std::vector<float> v(n * 2);
    for (size_t i = 0; i < n; ++i) {
        const float s = amp * static_cast<float>(std::sin(2 * kPi * freq * static_cast<double>(i) / rate));
        v[2 * i] = v[2 * i + 1] = s;
    }
    return v;
}

class VectorSource final : public StereoSource {
public:
    explicit VectorSource(std::vector<float> d) : data(std::move(d)) {}
    std::vector<float> data;
    size_t pos = 0;
    size_t read(float* out, size_t frames) override {
        const size_t n = std::min(frames, data.size() / 2 - pos);
        std::copy(data.begin() + static_cast<std::ptrdiff_t>(pos * 2),
                  data.begin() + static_cast<std::ptrdiff_t>((pos + n) * 2), out);
        pos += n;
        return n;
    }
};

std::vector<float> readAll(StereoSource& s) {
    std::vector<float> out;
    float buf[2 * 333];
    for (;;) {
        const size_t n = s.read(buf, 333);
        out.insert(out.end(), buf, buf + 2 * n);
        if (n < 333) return out;
    }
}

// Frequency from upward zero crossings of the left channel.
double estimateFrequency(const std::vector<float>& v, int rate, size_t skip = 0) {
    size_t crossings = 0, first = 0, last = 0;
    for (size_t i = skip + 1; i < v.size() / 2; ++i) {
        if (v[2 * (i - 1)] < 0 && v[2 * i] >= 0) {
            if (crossings == 0) first = i;
            last = i;
            ++crossings;
        }
    }
    if (crossings < 2) return 0;
    return (crossings - 1) * static_cast<double>(rate) / static_cast<double>(last - first);
}

struct ManualNanos {
    int64_t now = 1000000000LL;
    NanoSource source() {
        return [this] { return now; };
    }
    void advanceSeconds(double s) { now += static_cast<int64_t>(s * 1e9); }
};

} // namespace

// --- Decoding -------------------------------------------------------------------------------------

TEST_CASE("WAV: 16-bit stereo, 8-bit and 24-bit mono, float") {
    const std::vector<float> stereo = {0.5f, -0.5f, 0.25f, 1.0f, -1.0f, 0.f};
    auto d16 = openDecoder(makeWav(stereo, 2, 44100, 16));
    REQUIRE(d16 != nullptr);
    CHECK_EQ(44100, d16->sampleRate());
    CHECK_EQ(int64_t(3), d16->lengthFrames());
    float out[8] = {};
    CHECK_EQ(size_t(3), d16->read(out, 4));
    CHECK_NEAR(0.5, out[0], 1e-4);
    CHECK_NEAR(-0.5, out[1], 1e-4);
    CHECK_NEAR(-1.0, out[4], 1e-4);

    const std::vector<float> mono = {0.5f, -0.25f};
    for (int bits : {8, 24}) {
        auto d = openDecoder(makeWav(mono, 1, 22050, bits));
        REQUIRE(d != nullptr);
        float o[4] = {};
        CHECK_EQ(size_t(2), d->read(o, 2));
        CHECK_NEAR(0.5, o[0], 0.01);
        CHECK_NEAR(0.5, o[1], 0.01);  // mono duplicated
        CHECK_NEAR(-0.25, o[2], 0.01);
    }

    auto df = openDecoder(makeWav(mono, 1, 48000, 32, true));
    REQUIRE(df != nullptr);
    float o[4] = {};
    df->read(o, 2);
    CHECK_EQ(-0.25f, o[2]);

    auto seekable = openDecoder(makeWav(stereo, 2, 44100, 16));
    CHECK(seekable->seek(2));
    seekable->read(o, 1);
    CHECK_NEAR(-1.0, o[0], 1e-4);
    CHECK(!seekable->seek(4));

    CHECK(openDecoder(std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{'R', 'I', 'F', 'F'})) == nullptr);
    std::printf("    decoders: MP3 %s, Ogg Vorbis %s\n", hasMp3Support() ? "yes" : "no (dr_mp3.h not vendored)",
                hasVorbisSupport() ? "yes" : "no (stb_vorbis.c not vendored)");
}

// --- DSP ------------------------------------------------------------------------------------------

TEST_CASE("Resampler: ratio 1 is the identity; up/down sampling keeps the pitch and length") {
    const auto sine = sineStereo(440, 44100, 0.5);
    VectorSource s1(sine);
    Resampler r1(s1);
    const auto same = readAll(r1);
    REQUIRE(same.size() == sine.size());
    for (size_t i = 0; i < sine.size(); ++i) CHECK_EQ(sine[i], same[i]);

    VectorSource s2(sine);
    Resampler r2(s2);
    r2.setRatio(44100.0 / 48000.0);
    const auto up = readAll(r2);
    CHECK_NEAR(0.5 * 48000, up.size() / 2.0, 3);
    CHECK_NEAR(440.0, estimateFrequency(up, 48000), 1.0);
    // Cubic interpolation of a smooth sine stays very close to the true signal.
    double maxErr = 0;
    for (size_t i = 0; i < up.size() / 2 - 4; ++i) {
        const double expected = 0.5 * std::sin(2 * kPi * 440 * (static_cast<double>(i) * 44100.0 / 48000.0) / 44100);
        maxErr = std::max(maxErr, std::fabs(expected - up[2 * i]));
    }
    CHECK(maxErr < 2e-3);

    // Frequency factor 1.5 (Night Core style): 1.5x pitch, 1/1.5 length.
    VectorSource s3(sine);
    Resampler r3(s3);
    r3.setRatio(1.5);
    const auto nc = readAll(r3);
    CHECK_NEAR(0.5 * 44100 / 1.5, nc.size() / 2.0, 3);
    CHECK_NEAR(660.0, estimateFrequency(nc, 44100), 1.5);
}

TEST_CASE("TimeStretcher: tempo changes length but not pitch") {
    const int rate = 44100;
    const auto sine = sineStereo(440, rate, 3.0);
    for (float tempo : {1.5f, 0.75f, 1.25f}) {
        VectorSource src(sine);
        TimeStretcher ts(src, rate);
        ts.setTempo(tempo);
        const auto out = readAll(ts);
        const double expectedFrames = 3.0 * rate / tempo;
        CHECK_NEAR(expectedFrames, out.size() / 2.0, 0.06 * rate);
        CHECK_NEAR(440.0, estimateFrequency(out, rate, 4096), 4.0);
    }
}

TEST_CASE("TimeStretcher: an impulse lands where the tempo puts it") {
    const int rate = 44100;
    for (float tempo : {1.5f, 0.75f}) {
        std::vector<float> v(static_cast<size_t>(4 * rate) * 2, 0.f);
        // A short tone burst at 2.0 s against silence.
        const size_t at = static_cast<size_t>(2.0 * rate);
        for (size_t i = 0; i < 441; ++i) v[2 * (at + i)] = v[2 * (at + i) + 1] = 0.8f * static_cast<float>(std::sin(2 * kPi * 1000 * i / rate));
        VectorSource src(v);
        TimeStretcher ts(src, rate);
        ts.setTempo(tempo);
        const auto out = readAll(ts);
        size_t firstLoud = 0;
        for (size_t i = 0; i < out.size() / 2; ++i) {
            if (std::fabs(out[2 * i]) > 0.1f) {
                firstLoud = i;
                break;
            }
        }
        const double expected = 2.0 / tempo;
        // WSOLA error bound: sequence * |1 - 1/tempo| + seekWindow / 2 = 40 * 1/3 + 7.5 ms at 1.5x.
        const double bound = 0.040 * std::fabs(1 - 1 / tempo) + 0.0075 + 0.001;
        CHECK_NEAR(expected, static_cast<double>(firstLoud) / rate, bound);
    }
}

TEST_CASE("FFT magnitudes peak at the sine's bin") {
    std::vector<float> s(1024);
    for (size_t i = 0; i < s.size(); ++i) s[i] = static_cast<float>(std::sin(2 * kPi * 64 * i / 1024.0));
    const auto mags = fftMagnitudes(s.data(), s.size());
    REQUIRE(mags.size() == size_t(512));
    size_t peak = 0;
    for (size_t i = 1; i < mags.size(); ++i)
        if (mags[i] > mags[peak]) peak = i;
    CHECK_EQ(size_t(64), peak);
    CHECK_NEAR(1.0, mags[64], 0.05);
}

// --- MusicStream ------------------------------------------------------------------------------------

TEST_CASE("MusicStream: load, play, position, pause, jump, end") {
    ManualNanos t;
    MusicStream m(48000, t.source());
    CHECK(m.getStatus() == PlaybackStatus::Stopped);
    CHECK_EQ(0.0, m.getPosition());
    CHECK(!m.play());

    const auto wav = makeWav(sineStereo(440, 48000, 2.0), 2, 48000, 16);
    REQUIRE(m.preLoad(wav));
    CHECK_EQ(2000, m.getLength());
    CHECK(m.play());
    CHECK(m.getStatus() == PlaybackStatus::Playing);

    std::vector<float> buf(512 * 2);
    for (int i = 0; i < 100; ++i) {  // 100 grains of 512 frames, no output latency
        std::fill(buf.begin(), buf.end(), 0.f);
        m.mix(buf.data(), 512);
    }
    CHECK_NEAR(100 * 512 / 48.0, m.getPosition(), 1e-6);
    CHECK(std::fabs(buf[100]) > 0.f);  // audio flows

    CHECK(m.pause());
    const double paused = m.getPosition();
    std::fill(buf.begin(), buf.end(), 0.f);
    m.mix(buf.data(), 512);
    CHECK_EQ(0.f, buf[0]);  // paused: silent
    CHECK_EQ(paused, m.getPosition());
    CHECK(m.play());          // resumes
    CHECK_EQ(paused, m.getPosition());

    CHECK(m.jump(1500));
    CHECK_NEAR(1500.0, m.getPosition(), 1e-9);
    CHECK(!m.jump(5000));  // beyond the end
    CHECK(m.jump(0));      // upstream silently ignored jump(0)

    CHECK(m.jump(1990));
    for (int i = 0; i < 10; ++i) m.mix(buf.data(), 512);
    CHECK(m.getStatus() == PlaybackStatus::Stopped);  // reached the end
    CHECK_NEAR(2000.0, m.getPosition(), 1e-6);
    CHECK(m.play());  // plays again from the start
    CHECK_NEAR(0.0, m.getPosition(), 1e-9);

    CHECK(m.stop());
    CHECK(m.getStatus() == PlaybackStatus::Stopped);
    CHECK_EQ(0, m.getLength());
}

TEST_CASE("MusicStream: audible position accounts for output latency, interpolated by wall time") {
    ManualNanos t;
    MusicStream m(48000, t.source());
    m.setOutputLatency(0.02);  // 20 ms queued
    REQUIRE(m.preLoad(makeWav(sineStereo(440, 48000, 5.0), 2, 48000, 16)));
    m.jump(1000);
    m.play();
    std::vector<float> buf(480 * 2);
    // Steady state: each 10 ms grain is mixed and then 10 ms of wall time pass.
    for (int i = 0; i < 50; ++i) {
        m.mix(buf.data(), 480);
        t.advanceSeconds(0.010);
    }
    // 500 ms mixed; 10 ms since the last mix, so 10 ms of the queue remains.
    CHECK_NEAR(1000 + 500 - 10, m.getPosition(), 1e-6);
    t.advanceSeconds(0.005);
    CHECK_NEAR(1000 + 500 - 5, m.getPosition(), 1e-6);
    t.advanceSeconds(0.050);  // late callback: position holds at the mixed end
    CHECK_NEAR(1500.0, m.getPosition(), 1e-6);

    // Right after a seek the position starts at the target, not before it.
    m.jump(3000);
    CHECK_NEAR(3000.0, m.getPosition(), 1e-6);
    m.mix(buf.data(), 480);
    CHECK_NEAR(3000.0, m.getPosition(), 1e-6);
}

TEST_CASE("MusicStream: speed with and without pitch adjustment") {
    ManualNanos t;
    const auto wav = makeWav(sineStereo(440, 44100, 4.0), 2, 44100, 16);
    std::vector<float> buf(4800 * 2);

    for (bool adjustPitch : {false, true}) {
        MusicStream m(48000, t.source());
        REQUIRE(m.preLoad(wav, 1.5f, adjustPitch));
        CHECK_NEAR(adjustPitch ? 44100 * 1.5 : 44100.0, m.getFrequency(), 1e-3);
        m.play();
        std::vector<float> all;
        for (int i = 0; i < 10; ++i) {  // 1 s of output
            std::fill(buf.begin(), buf.end(), 0.f);
            m.mix(buf.data(), 4800);
            all.insert(all.end(), buf.begin(), buf.end());
        }
        CHECK_NEAR(1500.0, m.getPosition(), 1e-3);  // 1.5 s of track per second either way
        const double f = estimateFrequency(all, 48000, 4096);
        CHECK_NEAR(adjustPitch ? 660.0 : 440.0, f, 5.0);
    }

    // Changing the speed while playing.
    MusicStream m(48000, t.source());
    REQUIRE(m.preLoad(wav));
    m.play();
    m.mix(buf.data(), 4800);
    m.setSpeed(0.75f);
    m.mix(buf.data(), 4800);
    CHECK_NEAR(100.0 + 75.0, m.getPosition(), 1e-3);
}

TEST_CASE("MusicStream: looping, volume, gaming end and spectrum") {
    ManualNanos t;
    MusicStream m(48000, t.source());
    const auto wav = makeWav(sineStereo(1000, 48000, 0.1), 2, 48000, 16);
    REQUIRE(m.preLoad(wav, 1.f, false, true));
    m.setConfigVolume(0.5f);
    m.play();
    CHECK_EQ(0.5f, m.getVolume());
    std::vector<float> buf(4800 * 2);
    for (int i = 0; i < 3; ++i) {  // 300 ms of a 100 ms loop
        std::fill(buf.begin(), buf.end(), 0.f);
        m.mix(buf.data(), 4800);
    }
    CHECK(m.getStatus() == PlaybackStatus::Playing);
    CHECK(m.getPosition() < 100.0);
    float peak = 0;
    for (float s : buf) peak = std::max(peak, std::fabs(s));
    CHECK_NEAR(0.25, peak, 0.01);  // 0.5 amplitude at volume 0.5
    CHECK(m.getSpectrum().size() == size_t(512));

    MusicStream g(48000, t.source());
    REQUIRE(g.preLoad(wav));
    g.setGaming(true);
    g.play();
    for (int i = 0; i < 2; ++i) g.mix(buf.data(), 4800);
    CHECK(g.getStatus() == PlaybackStatus::Stopped);
    CHECK_EQ(0, g.getLength());  // freed by the end sync in gameplay
}

// --- Sound effects ------------------------------------------------------------------------------------

TEST_CASE("SoundEffect: one channel per sample, restart, volume and frequency") {
    Mixer mixer(48000);
    SoundEffect hit(mixer);
    std::vector<float> click(100 * 2, 0.f);
    for (size_t i = 0; i < 100; ++i) click[2 * i] = click[2 * i + 1] = 0.5f;
    REQUIRE(hit.prepare(makeWav(click, 2, 48000, 16)));

    std::vector<float> out(64 * 2);
    mixer.render(out.data(), 64);
    CHECK_EQ(0.f, out[0]);

    hit.play(0.8f);
    mixer.render(out.data(), 64);
    CHECK_NEAR(0.4, out[0], 1e-3);
    CHECK(hit.isPlaying());
    mixer.render(out.data(), 64);  // 128 frames > 100: finished
    CHECK(!hit.isPlaying());

    mixer.setSoundVolume(0.f);
    hit.play();
    CHECK(!hit.isPlaying());  // zero final volume stops instead of playing
    mixer.setSoundVolume(1.f);

    hit.setFrequency(2.f);
    hit.play();
    mixer.render(out.data(), 64);  // 64 frames at 2x consume 128 > 100
    CHECK(!hit.isPlaying());

    hit.setFrequency(1.f);
    hit.setLooping(true);
    hit.play();
    for (int i = 0; i < 10; ++i) mixer.render(out.data(), 64);
    CHECK(hit.isPlaying());
    hit.stop();
    CHECK(!hit.isPlaying());

    std::vector<int16_t> s16(64 * 2);
    hit.play(2.f);
    mixer.setMasterVolume(1.f);
    mixer.renderS16(s16.data(), 64);
    CHECK_EQ(int16_t(32767), s16[0]);  // 0.5 * 2 clips at full scale
}

// --- Music clock + gameplay clocks ---------------------------------------------------------------------

TEST_CASE("MusicClock drives FramedBeatmapClock through negative lead-in and playback") {
    ManualNanos t;
    MusicStream music(48000, t.source());
    REQUIRE(music.preLoad(makeWav(sineStereo(440, 48000, 3.0), 2, 48000, 16)));
    MusicClock track(music);
    CHECK(!track.seek(-1.f));
    CHECK(!track.seek(10.f));

    // Real time for the decoupling/interpolation reference: the same manual clock.
    StopwatchClock realTime(true, t.source());
    DecouplingFramedClock decoupled(&track, &realTime);
    decoupled.allowDecoupling = true;

    decoupled.seek(-0.5f);  // lead-in before the track starts
    decoupled.start();
    decoupled.processFrame();
    CHECK(!track.isRunning());

    std::vector<float> buf(800 * 2);  // 1/60 s per frame at 48 kHz
    float last = decoupled.currentTime();
    for (int frame = 0; frame < 120; ++frame) {
        t.advanceSeconds(1.0 / 60);
        if (track.isRunning()) music.mix(buf.data(), 800);
        decoupled.processFrame();
        CHECK(decoupled.currentTime() >= last);
        last = decoupled.currentTime();
    }
    CHECK(track.isRunning());  // the track took over after crossing zero
    CHECK_NEAR(1.5, decoupled.currentTime(), 0.03);
    CHECK_NEAR(decoupled.currentTime(), track.currentTime(), 0.03);
}

// --- MP3 / Ogg (dr_mp3, stb_vorbis) -----------------------------------------------------------------
// Fixtures in tests/fixtures/audio were made with ffmpeg (libmp3lame, libvorbis) from pure sines:
//   sine440_stereo_44k.mp3 / .ogg: 440 Hz, 44.1 kHz, stereo, 2.0 s
//   sine1000_mono_48k.mp3:         1000 Hz, 48 kHz, mono, 1.5 s

namespace {

std::string fixtureDir() {
    std::string f = __FILE__;
    const size_t slash = f.find_last_of("/\\");
    return (slash == std::string::npos ? std::string(".") : f.substr(0, slash)) + "/fixtures/audio/";
}

std::shared_ptr<const std::vector<uint8_t>> readFile(const std::string& path) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return nullptr;
    auto data = std::make_shared<std::vector<uint8_t>>();
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0) data->insert(data->end(), buf, buf + n);
    std::fclose(fp);
    return data;
}

std::vector<float> decodeEverything(AudioDecoder& d) {
    std::vector<float> all;
    float buf[2 * 1000];
    for (;;) {
        const size_t n = d.read(buf, 1000);
        all.insert(all.end(), buf, buf + 2 * n);
        if (n < 1000) return all;
    }
}

// Seeks to `frame` and checks that the next frames match a full decode (sample-accurate seeking).
double seekError(AudioDecoder& d, const std::vector<float>& full, int64_t frame) {
    if (!d.seek(frame)) return 1e9;
    float buf[2 * 512];
    const size_t n = d.read(buf, 512);
    double maxErr = 0;
    for (size_t i = 0; i < n * 2; ++i) maxErr = std::max(maxErr, std::fabs(static_cast<double>(buf[i]) - full[frame * 2 + i]));
    return n == 512 ? maxErr : 1e9;
}

} // namespace

TEST_CASE("MP3: stereo 44.1 kHz decodes with the right length, pitch and exact seeks") {
    REQUIRE(hasMp3Support());
    auto file = readFile(fixtureDir() + "sine440_stereo_44k.mp3");
    REQUIRE(file != nullptr);
    auto d = openDecoder(file);
    REQUIRE(d != nullptr);
    CHECK_EQ(44100, d->sampleRate());
    // LAME's gapless header lets dr_mp3 drop encoder delay/padding; allow one frame either way.
    CHECK_NEAR(88200.0, static_cast<double>(d->lengthFrames()), 1152);
    const auto full = decodeEverything(*d);
    CHECK_EQ(static_cast<size_t>(d->lengthFrames()), full.size() / 2);
    CHECK_NEAR(440.0, estimateFrequency(full, 44100, 2048), 1.0);
    // Reference decode by ffmpeg (independent MP3 decoder): 88200 frames, RMS 0.059362, and these
    // left-channel samples. MP3 decoders agree to within rounding of the synthesis filter.
    CHECK_EQ(size_t(88200), full.size() / 2);
    double sumSq = 0;
    for (float s : full) sumSq += static_cast<double>(s) * s;
    CHECK_NEAR(0.059362, std::sqrt(sumSq / full.size()), 1e-4);
    const std::pair<size_t, double> reference[] = {{1000, -0.011934}, {22050, -0.000002}, {50000, -0.062527}, {88000, 0.002384}};
    for (const auto& r : reference) CHECK_NEAR(r.second, full[2 * r.first], 1e-4);

    CHECK(seekError(*d, full, 44100) < 1e-6);
    CHECK(seekError(*d, full, 1234) < 1e-6);
    CHECK(seekError(*d, full, 0) < 1e-6);
}

TEST_CASE("MP3: mono 48 kHz is duplicated to stereo") {
    REQUIRE(hasMp3Support());
    auto d = openDecoder(readFile(fixtureDir() + "sine1000_mono_48k.mp3"));
    REQUIRE(d != nullptr);
    CHECK_EQ(48000, d->sampleRate());
    CHECK_NEAR(72000.0, static_cast<double>(d->lengthFrames()), 1152);
    const auto full = decodeEverything(*d);
    for (size_t i = 0; i < full.size(); i += 2) CHECK_EQ(full[i], full[i + 1]);
    CHECK_NEAR(1000.0, estimateFrequency(full, 48000, 2048), 2.0);
}

TEST_CASE("Ogg Vorbis: decode, length, pitch, exact seeks, and a real skin sound") {
    REQUIRE(hasVorbisSupport());
    auto d = openDecoder(readFile(fixtureDir() + "sine440_stereo_44k.ogg"));
    REQUIRE(d != nullptr);
    CHECK_EQ(44100, d->sampleRate());
    CHECK_EQ(int64_t(88200), d->lengthFrames());
    const auto full = decodeEverything(*d);
    CHECK_EQ(size_t(88200), full.size() / 2);
    CHECK_NEAR(440.0, estimateFrequency(full, 44100, 2048), 1.0);
    CHECK(seekError(*d, full, 30000) < 1e-6);

    // The default skin's hit clap (assets/sfx in the Android repo).
    auto clap = readFile(odvtest::resourceDir() + "/../../../assets/sfx/drum-hitclap.ogg");
    REQUIRE(clap != nullptr);
    auto c = openDecoder(clap);
    REQUIRE(c != nullptr);
    auto sound = decodeAll(*c);
    CHECK(sound->frameCount() > 100);
    float peak = 0;
    for (float s : sound->frames) peak = std::max(peak, std::fabs(s));
    CHECK(peak > 0.05f);
    std::printf("    drum-hitclap.ogg: %d Hz, %zu frames, peak %.3f\n", sound->sampleRate, sound->frameCount(), peak);
}

TEST_CASE("MusicStream plays an MP3 at 1.5x with and without pitch change") {
    REQUIRE(hasMp3Support());
    auto file = readFile(fixtureDir() + "sine440_stereo_44k.mp3");
    ManualNanos t;
    std::vector<float> buf(4800 * 2);
    for (bool adjustPitch : {false, true}) {
        MusicStream m(48000, t.source());
        REQUIRE(m.preLoad(file, 1.5f, adjustPitch));
        CHECK_NEAR(2000.0, m.getLength(), 30);
        m.play();
        std::vector<float> all;
        for (int i = 0; i < 10; ++i) {
            std::fill(buf.begin(), buf.end(), 0.f);
            m.mix(buf.data(), 4800);
            all.insert(all.end(), buf.begin(), buf.end());
        }
        CHECK_NEAR(1500.0, m.getPosition(), 1e-3);
        CHECK_NEAR(adjustPitch ? 660.0 : 440.0, estimateFrequency(all, 48000, 4096), 5.0);
        // The rest of the 2 s track (0.33 s of output at 1.5x) then ends the stream.
        for (int i = 0; i < 5; ++i) m.mix(buf.data(), 4800);
        CHECK(m.getStatus() == PlaybackStatus::Stopped);
    }
}
