#pragma once
// Port of com.osudroid.math.Precision.

#include <cmath>

namespace odv::precision {

constexpr float FLOAT_EPSILON = 1e-3f;
constexpr double DOUBLE_EPSILON = 1e-7;

inline bool definitelyBigger(float a, float b, float eps = FLOAT_EPSILON) { return a - eps > b; }
inline bool definitelyBigger(double a, double b, double eps = DOUBLE_EPSILON) { return a - eps > b; }
inline bool almostEquals(float a, float b, float eps = FLOAT_EPSILON) { return std::fabs(a - b) <= eps; }
inline bool almostEquals(double a, double b, double eps = DOUBLE_EPSILON) { return std::fabs(a - b) <= eps; }

} // namespace odv::precision
