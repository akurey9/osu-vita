#pragma once
// Ports of com.osudroid.beatmaps.{HitWindow, DroidHitWindow, PreciseDroidHitWindow,
// StandardHitWindow, EmptyHitWindow} as one value type.

#include <cmath>

namespace odv {

struct HitWindow {
    enum class Type { None, Empty, Droid, PreciseDroid, Standard };

    static constexpr double MISS_WINDOW = 400.0;

    Type type = Type::None;  // None = not assigned yet (Kotlin: null)
    double overallDifficulty = 5.0;

    static HitWindow make(Type t, double od = 5.0) { return HitWindow{t, od}; }

    bool isSet() const { return type != Type::None; }

    double greatWindow() const {
        switch (type) {
            case Type::Droid: return 75 + 5 * (5 - overallDifficulty);
            case Type::PreciseDroid: return 55 + 6 * (5 - overallDifficulty);
            case Type::Standard: return std::floor(80 - 6 * overallDifficulty) - 0.5;
            default: return 0.0;
        }
    }

    double okWindow() const {
        switch (type) {
            case Type::Droid: return 150 + 10 * (5 - overallDifficulty);
            case Type::PreciseDroid: return 120 + 8 * (5 - overallDifficulty);
            case Type::Standard: return std::floor(140 - 8 * overallDifficulty) - 0.5;
            default: return 0.0;
        }
    }

    double mehWindow() const {
        switch (type) {
            case Type::Droid: return 250 + 10 * (5 - overallDifficulty);
            case Type::PreciseDroid: return 180 + 10 * (5 - overallDifficulty);
            case Type::Standard: return std::floor(200 - 10 * overallDifficulty) - 0.5;
            default: return 0.0;
        }
    }

    static double droidGreatWindowToOD(double v) { return 5 - (v - 75) / 5; }
    static double droidOkWindowToOD(double v) { return 5 - (v - 150) / 10; }
    static double droidMehWindowToOD(double v) { return 5 - (v - 250) / 10; }
    static double preciseGreatWindowToOD(double v) { return 5 - (v - 55) / 6; }
    static double preciseOkWindowToOD(double v) { return 5 - (v - 120) / 8; }
    static double preciseMehWindowToOD(double v) { return 5 - (v - 180) / 10; }
};

} // namespace odv
