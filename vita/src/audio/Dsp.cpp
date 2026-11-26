#include "audio/Dsp.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace odv::audio {

// ---------------------------------------------------------------------------
// Resampler
// ---------------------------------------------------------------------------

void Resampler::reset() {
    buf_.clear();
    pos_ = 1.0;
    inputEnded_ = false;
    realFrames_ = 0;
}

bool Resampler::ensure(size_t lastIndex) {
    if (buf_.empty()) {
        buf_.assign(2, 0.f);  // x[-1] before the first input frame
        realFrames_ = 1;
    }
    while (buf_.size() / 2 <= lastIndex) {
        if (!inputEnded_) {
            const size_t chunk = 1024;
            const size_t old = buf_.size();
            buf_.resize(old + chunk * 2);
            const size_t n = input_.read(buf_.data() + old, chunk);
            buf_.resize(old + n * 2);
            realFrames_ += n;
            if (n < chunk) inputEnded_ = true;
        } else {
            buf_.push_back(0.f);
            buf_.push_back(0.f);
        }
    }
    return true;
}

size_t Resampler::read(float* out, size_t frames) {
    size_t k = 0;
    for (; k < frames; ++k) {
        const size_t i = static_cast<size_t>(pos_);
        ensure(i + 2);
        if (inputEnded_ && i >= realFrames_) break;

        const float t = static_cast<float>(pos_ - static_cast<double>(i));
        for (int c = 0; c < 2; ++c) {
            const float xm1 = buf_[(i - 1) * 2 + c];
            const float x0 = buf_[i * 2 + c];
            const float x1 = buf_[(i + 1) * 2 + c];
            const float x2 = buf_[(i + 2) * 2 + c];
            const float c1 = 0.5f * (x1 - xm1);
            const float c2 = xm1 - 2.5f * x0 + 2.f * x1 - 0.5f * x2;
            const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
            out[2 * k + c] = ((c3 * t + c2) * t + c1) * t + x0;
        }
        pos_ += ratio_;
    }

    // Drop frames that can no longer be referenced (keep x[-1]).
    const size_t keepFrom = static_cast<size_t>(pos_) > 0 ? static_cast<size_t>(pos_) - 1 : 0;
    if (keepFrom > 4096 && keepFrom * 2 <= buf_.size()) {
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(keepFrom * 2));
        pos_ -= static_cast<double>(keepFrom);
        realFrames_ = realFrames_ > keepFrom ? realFrames_ - keepFrom : 0;
    }
    return k;
}

// ---------------------------------------------------------------------------
// TimeStretcher (WSOLA)
// ---------------------------------------------------------------------------

TimeStretcher::TimeStretcher(StereoSource& input, int sampleRate)
    : input_(input),
      sequence_(std::max(64, sampleRate * 40 / 1000)),
      overlap_(std::max(16, sampleRate * 8 / 1000)),
      seekWindow_(std::max(16, sampleRate * 15 / 1000)) {}

void TimeStretcher::setTempo(float tempo) { tempo_ = tempo > 0.05f ? tempo : 0.05f; }

void TimeStretcher::reset() {
    in_.clear();
    inStart_ = 0;
    inputEnded_ = false;
    inputPos_ = 0.0;
    mid_.clear();
    pending_.clear();
    pendingPos_ = 0;
    primed_ = false;
    finished_ = false;
}

bool TimeStretcher::fill(size_t absoluteEnd) {
    while (inStart_ + available() < absoluteEnd && !inputEnded_) {
        const size_t chunk = 2048;
        const size_t old = in_.size();
        in_.resize(old + chunk * 2);
        const size_t n = input_.read(in_.data() + old, chunk);
        in_.resize(old + n * 2);
        if (n < chunk) inputEnded_ = true;
    }
    return inStart_ + available() >= absoluteEnd;
}

size_t TimeStretcher::bestOffset(size_t base, size_t range) const {
    // Normalised cross-correlation of the previous tail with each candidate
    // (mono mix, every other frame to halve the cost).
    size_t best = 0;
    double bestScore = -1e300;
    for (size_t off = 0; off < range; ++off) {
        const float* seg = &in_[(base + off - inStart_) * 2];
        double corr = 0.0, energy = 1e-9;
        for (int j = 0; j < overlap_; j += 2) {
            const float s = seg[2 * j] + seg[2 * j + 1];
            const float m = mid_[2 * j] + mid_[2 * j + 1];
            corr += static_cast<double>(s) * m;
            energy += static_cast<double>(s) * s;
        }
        const double score = corr / std::sqrt(energy);
        if (score > bestScore) {
            bestScore = score;
            best = off;
        }
    }
    return best;
}

void TimeStretcher::produce() {
    pending_.clear();
    pendingPos_ = 0;
    const size_t S = static_cast<size_t>(sequence_), O = static_cast<size_t>(overlap_), W = static_cast<size_t>(seekWindow_);

    if (!primed_) {
        const size_t p = static_cast<size_t>(inputPos_);
        fill(p + S);
        const size_t have = inStart_ + available() > p ? inStart_ + available() - p : 0;
        if (have < S) {
            // Shorter than one sequence: pass what there is through.
            pending_.assign(in_.begin() + static_cast<std::ptrdiff_t>((p - inStart_) * 2), in_.end());
            finished_ = true;
            return;
        }
        const float* seg = &in_[(p - inStart_) * 2];
        pending_.assign(seg, seg + (S - O) * 2);
        mid_.assign(seg + (S - O) * 2, seg + S * 2);
        inputPos_ = static_cast<double>(p) + tempo_ * static_cast<double>(S - O);
        primed_ = true;
        return;
    }

    const size_t nominal = static_cast<size_t>(std::llround(inputPos_));
    const size_t searchStart = std::max(inStart_, nominal > W / 2 ? nominal - W / 2 : size_t(0));
    fill(searchStart + W + S);
    const size_t end = inStart_ + available();
    if (end < searchStart + S) {
        // End of input: emit the held tail and whatever input remains after it.
        pending_ = mid_;
        const size_t from = std::max(searchStart, nominal) + O;
        if (from < end) pending_.insert(pending_.end(), in_.begin() + static_cast<std::ptrdiff_t>((from - inStart_) * 2), in_.end());
        finished_ = true;
        return;
    }

    const size_t range = std::min(W, end - searchStart - S + 1);
    const size_t start = searchStart + bestOffset(searchStart, range);
    const float* seg = &in_[(start - inStart_) * 2];

    pending_.resize((S - O) * 2);
    for (size_t j = 0; j < O; ++j) {
        const float a = static_cast<float>(j) / static_cast<float>(O);
        pending_[2 * j] = mid_[2 * j] * (1 - a) + seg[2 * j] * a;
        pending_[2 * j + 1] = mid_[2 * j + 1] * (1 - a) + seg[2 * j + 1] * a;
    }
    std::copy(seg + O * 2, seg + (S - O) * 2, pending_.begin() + static_cast<std::ptrdiff_t>(O * 2));
    mid_.assign(seg + (S - O) * 2, seg + S * 2);
    inputPos_ += tempo_ * static_cast<double>(S - O);

    // Discard input that no later search can reach.
    const double nextSearch = inputPos_ - static_cast<double>(W) / 2 - 1;
    if (nextSearch > static_cast<double>(inStart_) + 8192) {
        const size_t drop = std::min(available(), static_cast<size_t>(nextSearch) - inStart_);
        in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(drop * 2));
        inStart_ += drop;
    }
}

size_t TimeStretcher::read(float* out, size_t frames) {
    size_t written = 0;
    while (written < frames) {
        if (pendingPos_ * 2 >= pending_.size()) {
            if (finished_) break;
            produce();
            if (pending_.empty()) {
                if (finished_) break;
                continue;
            }
        }
        const size_t n = std::min(frames - written, pending_.size() / 2 - pendingPos_);
        std::copy(pending_.begin() + static_cast<std::ptrdiff_t>(pendingPos_ * 2),
                  pending_.begin() + static_cast<std::ptrdiff_t>((pendingPos_ + n) * 2), out + written * 2);
        pendingPos_ += n;
        written += n;
    }
    return written;
}

// ---------------------------------------------------------------------------
// FFT
// ---------------------------------------------------------------------------

std::vector<float> fftMagnitudes(const float* samples, size_t n) {
    std::vector<std::complex<float>> x(n);
    const float pi = 3.14159265358979f;
    for (size_t i = 0; i < n; ++i) {
        const float w = 0.5f - 0.5f * std::cos(2 * pi * static_cast<float>(i) / static_cast<float>(n - 1));
        x[i] = {samples[i] * w, 0.f};
    }
    // Bit reversal
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = -2 * pi / static_cast<float>(len);
        const std::complex<float> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.f, 0.f);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = x[i + k];
                const auto v = x[i + k + len / 2] * w;
                x[i + k] = u + v;
                x[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
    std::vector<float> mags(n / 2);
    const float scale = 4.f / static_cast<float>(n);  // Hann window: coherent gain 0.5
    for (size_t i = 0; i < n / 2; ++i) mags[i] = std::abs(x[i]) * scale;
    return mags;
}

} // namespace odv::audio
