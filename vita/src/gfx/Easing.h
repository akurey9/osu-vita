#pragma once
// Port of the easings in com.reco1l.framework.Easing (Easing.interpolate) that
// gameplay presentation uses, with the same float formulas.

#include <cmath>

namespace odv::gfx {

enum class Easing {
    None, In, Out, InCubic, OutCubic, InOutCubic, InQuint, OutQuint, InOutQuint,
    InBack, OutElasticHalf, InBounce, OutBounce, InOutBounce,
    OutExpo, OutElastic,
};

inline float interpolate(Easing e, float n) {
    constexpr float pi = 3.14159265358979f;
    switch (e) {
        case Easing::None: return n;
        case Easing::In: return n * n;
        case Easing::Out: return n * (2.f - n);
        case Easing::InCubic: return n * n * n;
        case Easing::OutCubic: n -= 1.f; return n * n * n + 1.f;
        case Easing::InOutCubic:
            if (n < 0.5f) return n * n * n * 4.f;
            n -= 1.f;
            return n * n * n * 4.f + 1.f;
        case Easing::InQuint: return n * n * n * n * n;
        case Easing::OutQuint: n -= 1.f; return n * n * n * n * n + 1.f;
        case Easing::InOutQuint:
            if (n < 0.5f) return n * n * n * n * n * 16.f;
            n -= 1.f;
            return n * n * n * n * n * 16.f + 1.f;
        case Easing::InBack: return n * n * ((1.70158f + 1.f) * n - 1.70158f);
        case Easing::OutElasticHalf: {
            const float c = 2.f * pi / 0.3f, c2 = 0.3f / 4.f;
            const float offset = std::pow(2.f, -10.f) * std::sin((0.5f - c2) * c);
            return std::pow(2.f, -10.f * n) * std::sin((0.5f * n - c2) * c) + 1.f - offset * n;
        }
        case Easing::OutExpo: return -std::pow(2.f, -10.f * n) + 1.f + std::pow(2.f, -10.f) * n;
        case Easing::OutElastic: {
            const float c = 2.f * pi / 0.3f, c2 = 0.3f / 4.f;
            return std::pow(2.f, -10.f * n) * std::sin((n - c2) * c) + 1.f - std::pow(2.f, -11.f) * n;
        }
        case Easing::OutBounce:
            if (n < 1.f / 2.75f) return 7.5625f * n * n;
            if (n < 2.f * (1.f / 2.75f)) {
                n -= 1.5f * (1.f / 2.75f);
                return 7.5625f * n * n + 0.75f;
            }
            if (n < 2.5f * (1.f / 2.75f)) {
                n -= 2.25f * (1.f / 2.75f);
                return 7.5625f * n * n + 0.9375f;
            }
            n -= 2.625f * (1.f / 2.75f);
            return 7.5625f * n * n + 0.984375f;
        case Easing::InBounce: return 1.f - interpolate(Easing::OutBounce, 1.f - n);
        case Easing::InOutBounce:
            if (n < 0.5f) return 0.5f - 0.5f * interpolate(Easing::OutBounce, 1.f - n * 2.f);
            return interpolate(Easing::OutBounce, (n - 0.5f) * 2.f) * 0.5f + 0.5f;
    }
    return n;
}

// ModApproachDifferent.easing for an AnimationStyle ordinal.
inline Easing approachDifferentEasing(int style) {
    switch (style) {
        case 0: return Easing::None;       // Linear
        case 1: return Easing::InBack;     // Gravity
        case 2: return Easing::InOutCubic; // InOut1
        case 3: return Easing::InOutQuint; // InOut2
        case 4: return Easing::In;         // Accelerate1
        case 5: return Easing::InCubic;    // Accelerate2
        case 6: return Easing::InQuint;    // Accelerate3
        case 7: return Easing::Out;        // Decelerate1
        case 8: return Easing::OutCubic;   // Decelerate2
        case 9: return Easing::OutQuint;   // Decelerate3
        case 10: return Easing::InBounce;  // BounceIn
        case 11: return Easing::OutBounce; // BounceOut
        case 12: return Easing::InOutBounce;
        default: return Easing::None;
    }
}

} // namespace odv::gfx
