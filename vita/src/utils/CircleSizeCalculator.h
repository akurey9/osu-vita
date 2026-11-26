#pragma once
// Port of com.osudroid.utils.CircleSizeCalculator.
//
// The "old droid gameplay" functions depend on the device screen height
// (Config.getRES_HEIGHT() on Android). They only matter for the ReplayV6 mod
// (old replays) and only affect gameplay scale, never difficulty. On Vita the
// height defaults to the native 544 px; set it with setScreenHeight().

#include <algorithm>

namespace odv::circle_size {

constexpr float OBJECT_RADIUS = 64.f;  // HitObject.OBJECT_RADIUS
constexpr float OLD_ASSUMED_DROID_HEIGHT = 681.f;
constexpr float OLD_DROID_SCALE_MULTIPLIER = static_cast<float>(0.5 * (11 - 5.2450170716245195) / 5);
constexpr float BROKEN_GAMEFIELD_ROUNDING_ALLOWANCE = 1.00041f;
constexpr float DROID_STANDARD_CS_OFFSET = 6.855634f;

inline int& screenHeightRef() {
    static int h = 544;
    return h;
}
inline void setScreenHeight(int h) { screenHeightRef() = h; }
inline int screenHeight() { return std::max(1, screenHeightRef()); }

inline float standardCSToStandardScale(float cs, bool applyFudge = false) {
    return (1 - 0.7f * (cs - 5) / 5) / 2 * (applyFudge ? BROKEN_GAMEFIELD_ROUNDING_ALLOWANCE : 1.f);
}

inline float standardScaleToStandardCS(float scale, bool applyFudge = false) {
    return 5 + 5 * (1 - 2 * scale / (applyFudge ? BROKEN_GAMEFIELD_ROUNDING_ALLOWANCE : 1.f)) / 0.7f;
}

inline float droidCSToDroidScale(float cs) {
    return std::max(1e-3f, standardCSToStandardScale(cs - DROID_STANDARD_CS_OFFSET, true));
}

inline float droidScaleToDroidCS(float scale) {
    return standardScaleToStandardCS(std::max(1e-3f, scale), true) + DROID_STANDARD_CS_OFFSET;
}

inline float droidCSToOldDroidDifficultyScale(float cs) {
    return std::max(1e-3f, OLD_ASSUMED_DROID_HEIGHT / 480 * (54.42f - cs * 4.48f) / OBJECT_RADIUS + OLD_DROID_SCALE_MULTIPLIER);
}

inline float droidCSToOldDroidGameplayScale(float cs) {
    return std::max(1e-3f, (54.42f - cs * 4.48f) / OBJECT_RADIUS + OLD_DROID_SCALE_MULTIPLIER * 480 / screenHeight());
}

inline float droidOldDifficultyScaleToDroidCS(float scale) {
    return (54.42f - (std::max(1e-3f, scale) - OLD_DROID_SCALE_MULTIPLIER) * OBJECT_RADIUS * 480 / OLD_ASSUMED_DROID_HEIGHT) /
           4.48f;
}

inline float droidOldGameplayScaleToDroidCS(float scale) {
    return (54.42f - (std::max(1e-3f, scale) - OLD_DROID_SCALE_MULTIPLIER * 480 / screenHeight()) * OBJECT_RADIUS) / 4.48f;
}

inline float droidOldDifficultyScaleScreenPixelsToOsuPixels(float scale) { return scale * 480 / OLD_ASSUMED_DROID_HEIGHT; }
inline float droidOldGameplayScaleScreenPixelsToOsuPixels(float scale) { return scale * 480 / screenHeight(); }

// Kotlin: OBJECT_RADIUS * max(1e-3f, scale) / (OLD_ASSUMED_DROID_HEIGHT * 0.85 / 384) -> Double
inline double droidScaleToStandardRadius(float scale) {
    return OBJECT_RADIUS * std::max(1e-3f, scale) / (OLD_ASSUMED_DROID_HEIGHT * 0.85 / 384);
}

inline float standardRadiusToOldDroidDifficultyScale(double radius) {
    return static_cast<float>(std::max(1e-3, radius * OLD_ASSUMED_DROID_HEIGHT * 0.85 / 384 / OBJECT_RADIUS));
}

inline float standardRadiusToStandardCS(double radius, bool applyFudge = false) {
    return 5 + (1 - static_cast<float>(radius) / (OBJECT_RADIUS / 2) / (applyFudge ? BROKEN_GAMEFIELD_ROUNDING_ALLOWANCE : 1.f)) *
                   5 / 0.7f;
}

inline float standardScaleToOldDroidDifficultyScale(float scale, bool applyFudge = false) {
    return standardRadiusToOldDroidDifficultyScale(static_cast<double>(OBJECT_RADIUS) * scale /
                                                   (applyFudge ? BROKEN_GAMEFIELD_ROUNDING_ALLOWANCE : 1.f));
}

} // namespace odv::circle_size
