#pragma once
// Ports of DifficultyCalculationUtils, Interpolation (double overloads),
// AngleConversions and ErrorFunction.erfFast.

#include <cmath>
#include <initializer_list>
#include <limits>

#include "math/KotlinCompat.h"

namespace odv::diff_utils {

constexpr double PI = 3.141592653589793;  // Math.PI
constexpr double LN2 = 0.6931471805599453;  // kotlin.math.LN2

inline double toRadians(double deg) { return deg * PI / 180; }
inline double toDegrees(double rad) { return rad * 180 / PI; }
// kotlin.math.log2 on the JVM is ln(x) / LN2.
inline double log2(double x) { return std::log(x) / LN2; }

inline double linear(double start, double end, double amount) { return start + (end - start) * amount; }
inline double reverseLinear(double x, double start, double end) {
    return kt::coerceIn((x - start) / (end - start), 0.0, 1.0);
}

inline double bpmToMilliseconds(double bpm, int delimiter = 4) { return 60000 / bpm / delimiter; }
inline double millisecondsToBPM(double ms, int delimiter = 4) { return 60000 / (ms * delimiter); }

inline double logistic(double exponent, double maxValue = 1.0) { return maxValue / (1 + std::exp(exponent)); }
inline double logistic(double x, double midpointOffset, double multiplier, double maxValue) {
    return maxValue / (1 + std::exp(-multiplier * (x - midpointOffset)));
}

inline double smoothstep(double x, double start, double end) {
    double t = reverseLinear(x, start, end);
    return t * t * (3 - 2 * t);
}

inline double smootherstep(double x, double start, double end) {
    double t = reverseLinear(x, start, end);
    return t * t * t * (t * (t * 6 - 15) + 10);
}

inline double smoothstepBellCurve(double x, double mean = 0.5, double width = 0.5) {
    double xAdj = x - mean;
    xAdj = xAdj > 0 ? width - xAdj : width + xAdj;
    return smoothstep(xAdj, 0.0, width);
}

// sumOf { it.pow(p) }.pow(1 / p)
inline double norm(double p, std::initializer_list<double> coefficients) {
    double sum = 0.0;
    for (double c : coefficients) sum += std::pow(c, p);
    return std::pow(sum, 1 / p);
}

// Abramowitz and Stegun 7.1.26.
inline double erfFast(double x) {
    if (x == 0.0) return 0.0;
    if (x == std::numeric_limits<double>::infinity()) return 1.0;
    if (x == -std::numeric_limits<double>::infinity()) return -1.0;
    if (std::isnan(x)) return x;

    double t = 1 / (1 + 0.3275911 * std::abs(x));
    double tau = t * (0.254829592 + t * (-0.284496736 + t * (1.421413741 + t * (-1.453152027 + t * 1.061405429))));
    double erf = 1 - tau * std::exp(-x * x);
    return x >= 0 ? erf : -erf;
}

// ErrorFunction.erfInvFast: Winitzki approximation with a tail correction.
inline double erfInvFast(double z) {
    if (z == 0.0) return 0.0;
    if (z >= 1) return std::numeric_limits<double>::infinity();
    if (z <= -1) return -std::numeric_limits<double>::infinity();
    if (std::isnan(z)) return z;

    const double a = 0.147;
    const double sign = z > 0 ? 1.0 : -1.0;  // Math.signum (z != 0 here)
    const double absZ = std::abs(z);

    const double ln = std::log(1 - absZ * absZ);
    const double t1 = 2 / (PI * a) + ln / 2;
    const double t2 = ln / a;
    const double baseApprox = std::sqrt(t1 * t1 - t2) - t1;

    // Correction reduces max error from -0.005 to -0.00045.
    const double c = absZ >= 0.85 ? std::pow((absZ - 0.85) / 0.293, 8) : 0.0;
    return sign * (std::sqrt(baseApprox) + c);
}

constexpr double E = 2.718281828459045;  // Math.E

} // namespace odv::diff_utils
