#include "game/OffsetCalibration.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace odv::game {

OffsetCalibration::OffsetCalibration(float bpm, double firstBeat, int requiredTaps)
    : bpm_(bpm > 0 ? bpm : 120.f), firstBeat_(firstBeat), required_(std::max(1, requiredTaps)) {}

double OffsetCalibration::nearestBeat(double time) const {
    const double k = std::round((time - firstBeat_) / beatInterval());
    return firstBeat_ + std::max(0.0, k) * beatInterval();
}

std::optional<double> OffsetCalibration::addTap(double time) {
    if (time < firstBeat_ - kMaxError) return std::nullopt;
    const double error = time - nearestBeat(time);
    if (std::fabs(error) > kMaxError || std::fabs(error) > beatInterval() / 3) return std::nullopt;
    errors_.push_back(error);
    return error;
}

double OffsetCalibration::medianError() const {
    if (errors_.empty()) return 0.0;
    std::vector<double> s = errors_;
    std::sort(s.begin(), s.end());
    const size_t n = s.size();
    return n % 2 ? s[n / 2] : (s[n / 2 - 1] + s[n / 2]) / 2;
}

double OffsetCalibration::standardDeviation() const {
    if (errors_.size() < 2) return 0.0;
    const double mean = std::accumulate(errors_.begin(), errors_.end(), 0.0) / errors_.size();
    double sq = 0;
    for (double e : errors_) sq += (e - mean) * (e - mean);
    return std::sqrt(sq / (errors_.size() - 1));
}

std::optional<int> OffsetCalibration::suggestedOffsetMs() const {
    if (!complete() || standardDeviation() > 0.040) return std::nullopt;
    const int ms = static_cast<int>(std::lround(-medianError() * 1000));
    return std::clamp(ms, -750, 750);
}

std::shared_ptr<const std::vector<uint8_t>> makeMetronomeWav(float bpm, double firstBeat, double seconds, int rate) {
    const size_t frames = static_cast<size_t>(seconds * rate);
    std::vector<int16_t> pcm(frames * 2, 0);
    const double interval = 60.0 / bpm;
    const size_t clickLen = static_cast<size_t>(0.03 * rate);
    int beat = 0;
    for (double t = firstBeat; t < seconds; t += interval, ++beat) {
        // Click onsets land exactly on the beat sample.
        const size_t start = static_cast<size_t>(std::llround(t * rate));
        const double freq = beat % 4 == 0 ? 1760.0 : 1320.0;
        for (size_t i = 0; i < clickLen && start + i < frames; ++i) {
            const double env = 1.0 - static_cast<double>(i) / clickLen;
            const double v = 0.6 * env * std::sin(2 * 3.14159265358979 * freq * i / rate);
            const int16_t s = static_cast<int16_t>(std::lround(v * 32767));
            pcm[(start + i) * 2] = pcm[(start + i) * 2 + 1] = s;
        }
    }

    std::vector<uint8_t> b;
    auto put16 = [&](uint32_t v) {
        b.push_back(static_cast<uint8_t>(v));
        b.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto put32 = [&](uint32_t v) {
        put16(v & 0xFFFF);
        put16(v >> 16);
    };
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * 2);
    b.insert(b.end(), {'R', 'I', 'F', 'F'});
    put32(36 + dataBytes);
    b.insert(b.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put32(16);
    put16(1);
    put16(2);
    put32(static_cast<uint32_t>(rate));
    put32(static_cast<uint32_t>(rate * 4));
    put16(4);
    put16(16);
    b.insert(b.end(), {'d', 'a', 't', 'a'});
    put32(dataBytes);
    for (int16_t s : pcm) put16(static_cast<uint16_t>(s));
    return std::make_shared<const std::vector<uint8_t>>(std::move(b));
}

namespace {

void ring(gfx::SpriteBatch& batch, float cx, float cy, float inner, float outer, gfx::Rgba8 color) {
    constexpr int kSegments = 64;
    std::vector<float> xy;
    xy.reserve(kSegments * 12);
    for (int i = 0; i < kSegments; ++i) {
        const float a0 = 6.2831853f * i / kSegments, a1 = 6.2831853f * (i + 1) / kSegments;
        const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
        const float pts[12] = {cx + c0 * inner, cy + s0 * inner, cx + c0 * outer, cy + s0 * outer, cx + c1 * outer, cy + s1 * outer,
                               cx + c0 * inner, cy + s0 * inner, cx + c1 * outer, cy + s1 * outer, cx + c1 * inner, cy + s1 * inner};
        xy.insert(xy.end(), pts, pts + 12);
    }
    batch.drawTriangles(xy.data(), xy.size() / 2, color);
}

void rect(gfx::SpriteBatch& batch, float x, float y, float w, float h, gfx::Rgba8 color) {
    const float pts[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
    batch.drawTriangles(pts, 6, color);
}

} // namespace

void drawCalibration(gfx::SpriteBatch& batch, const OffsetCalibration& cal, double time, int w, int h) {
    batch.setBlend(gfx::BlendMode::Alpha);
    const float cx = w / 2.f, cy = h * 0.4f;

    // Pulse: brightest on the beat, fading over half an interval.
    const double sinceBeat = time - cal.nearestBeat(time);
    const float pulse = sinceBeat >= 0 ? static_cast<float>(std::max(0.0, 1.0 - sinceBeat / (cal.beatInterval() / 2))) : 0.f;
    ring(batch, cx, cy, 80.f, 90.f + 20.f * pulse, gfx::Rgba8{255, 102, 170, static_cast<uint8_t>(120 + 135 * pulse)});

    // Error scale: centre line plus +/-150 ms, then the last 16 taps.
    const float scaleY = h * 0.75f, halfWidth = w * 0.35f;
    rect(batch, cx - halfWidth, scaleY - 1, halfWidth * 2, 2, gfx::Rgba8{255, 255, 255, 90});
    rect(batch, cx - 1, scaleY - 14, 2, 28, gfx::Rgba8{255, 255, 255, 200});
    const auto& errors = cal.errors();
    const size_t from = errors.size() > 16 ? errors.size() - 16 : 0;
    for (size_t i = from; i < errors.size(); ++i) {
        const float x = cx + static_cast<float>(errors[i] / OffsetCalibration::kMaxError) * halfWidth;
        const uint8_t a = static_cast<uint8_t>(80 + 175 * (i + 1 - from) / (errors.size() - from));
        rect(batch, x - 2, scaleY - 10, 4, 20, gfx::Rgba8{102, 204, 255, a});
    }

    // Progress bar.
    const float progress = std::min(1.f, static_cast<float>(cal.validTaps()) / cal.requiredTaps());
    rect(batch, cx - halfWidth, h * 0.88f, halfWidth * 2, 8, gfx::Rgba8{255, 255, 255, 50});
    rect(batch, cx - halfWidth, h * 0.88f, halfWidth * 2 * progress, 8, gfx::Rgba8{255, 255, 255, 220});
}

} // namespace odv::game
