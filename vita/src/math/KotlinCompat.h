#pragma once
// Helpers that reproduce JVM/Kotlin numeric semantics exactly, so ported
// gameplay/difficulty code produces the same results as the Android client.
//
// IMPORTANT: code using these must be compiled WITHOUT -ffast-math and with
// FP contraction disabled (-ffp-contract=off on GCC, /fp:strict or
// /fp:precise without /arch:AVX2 on MSVC). The JVM never fuses a*b+c.

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace odv::kt {

// Kotlin Double.toInt()/Float.toInt(): truncation toward zero, NaN -> 0,
// saturating at Int.MIN_VALUE/Int.MAX_VALUE (a plain C++ cast is UB there).
inline int32_t toInt(double v) {
    if (std::isnan(v)) return 0;
    if (v >= 2147483647.0) return std::numeric_limits<int32_t>::max();
    if (v <= -2147483648.0) return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(v);
}

// Kotlin Double.roundToInt(): Math.round semantics (half rounds up), throws on NaN.
inline int32_t roundToInt(double v) {
    if (std::isnan(v)) throw std::invalid_argument("Cannot round NaN value.");
    double r = std::floor(v);
    if (v - r >= 0.5) r += 1.0;
    return toInt(r);
}

// Kotlin data-class equality for Float properties uses Float.compare():
// NaN == NaN, and -0.0f != +0.0f.
inline bool floatEq(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) return std::isnan(a) && std::isnan(b);
    return a == b && std::signbit(a) == std::signbit(b);
}

// kotlin.math float overloads go through double and round back to float.
inline float hypotF(float x, float y) { return static_cast<float>(std::hypot(static_cast<double>(x), static_cast<double>(y))); }
inline float acosF(float x) { return static_cast<float>(std::acos(static_cast<double>(x))); }
inline float sqrtF(float x) { return static_cast<float>(std::sqrt(static_cast<double>(x))); }

template <typename T>
inline T coerceIn(T v, T lo, T hi) {
    // Kotlin coerceIn: NaN stays NaN because both comparisons are false.
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

} // namespace odv::kt
