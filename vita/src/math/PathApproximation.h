#pragma once
// Port of com.osudroid.utils.PathApproximation.

#include <vector>
#include "math/Vector2.h"

namespace odv::path_approximation {

constexpr int CATMULL_DETAIL = 50;

std::vector<Vector2> approximateBezier(const std::vector<Vector2>& controlPoints);
std::vector<Vector2> approximateCatmull(const std::vector<Vector2>& controlPoints);
std::vector<Vector2> approximateCircularArc(const std::vector<Vector2>& controlPoints);
inline std::vector<Vector2> approximateLinear(const std::vector<Vector2>& controlPoints) { return controlPoints; }

} // namespace odv::path_approximation
