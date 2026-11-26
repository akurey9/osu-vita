#include "beatmaps/SliderPath.h"

#include "math/PathApproximation.h"
#include "math/Precision.h"

namespace odv {

SliderPath::SliderPath(SliderPathType type, std::vector<Vector2> cps, double expected)
    : pathType(type), controlPoints(std::move(cps)), expectedDistance(expected) {
    calculatePath();
    calculateCumulativeLength();
}

Vector2 SliderPath::positionAt(double progress) const {
    double d = progressToDistance(progress);
    return interpolateVertices(indexOfDistance(d), d);
}

std::vector<Vector2> SliderPath::getPathToProgress(double p0, double p1) const {
    double d0 = progressToDistance(p0);
    double d1 = progressToDistance(p1);

    std::vector<Vector2> path;
    int i = 0;
    const int n = static_cast<int>(calculatedPath_.size());

    while (i < n && cumulativeLength_[i] < d0) ++i;
    path.push_back(interpolateVertices(i, d0));

    while (i < n && cumulativeLength_[i] <= d1) path.push_back(calculatedPath_[i++]);
    path.push_back(interpolateVertices(i, d1));

    return path;
}

void SliderPath::calculatePath() {
    calculatedPath_.clear();
    if (controlPoints.empty()) return;

    calculatedPath_.push_back(controlPoints[0]);
    size_t spanStart = 0;

    for (size_t i = 0; i < controlPoints.size(); ++i) {
        if (i == controlPoints.size() - 1 || controlPoints[i] == controlPoints[i + 1]) {
            size_t spanEnd = i + 1;
            std::vector<Vector2> cpSpan(controlPoints.begin() + spanStart, controlPoints.begin() + spanEnd);

            for (const Vector2& t : calculateSubPath(cpSpan)) {
                if (calculatedPath_.empty() || calculatedPath_.back() != t) calculatedPath_.push_back(t);
            }

            spanStart = spanEnd;
        }
    }
}

void SliderPath::calculateCumulativeLength() {
    cumulativeLength_.clear();
    cumulativeLength_.push_back(0.0);

    double calculatedLength = 0.0;
    for (size_t i = 0; i + 1 < calculatedPath_.size(); ++i) {
        calculatedLength += static_cast<double>(calculatedPath_[i + 1].getDistance(calculatedPath_[i]));
        cumulativeLength_.push_back(calculatedLength);
    }

    if (calculatedLength == expectedDistance) return;

    // In osu!stable, if the last two control points of a slider are equal, extension is not performed.
    const size_t cpn = controlPoints.size();
    if (cpn >= 2 && controlPoints[cpn - 1] == controlPoints[cpn - 2] && expectedDistance > calculatedLength) return;

    // The last length is always incorrect.
    cumulativeLength_.pop_back();
    int pathEndIndex = static_cast<int>(calculatedPath_.size()) - 1;

    if (calculatedLength > expectedDistance) {
        while (!cumulativeLength_.empty() && cumulativeLength_.back() >= expectedDistance) {
            cumulativeLength_.pop_back();
            calculatedPath_.erase(calculatedPath_.begin() + pathEndIndex--);
        }
    }

    if (pathEndIndex <= 0) {
        // The expected distance is negative or zero.
        cumulativeLength_.push_back(0.0);
        return;
    }

    const Vector2 previousPoint = calculatedPath_[pathEndIndex - 1];
    const Vector2 endPoint = calculatedPath_[pathEndIndex];
    const float lengthSquared = endPoint.getDistanceSquared(previousPoint);
    const float inverseLength = lengthSquared == 0.f ? 0.f : 1.f / kt::sqrtF(lengthSquared);
    const float extension = static_cast<float>(expectedDistance - cumulativeLength_.back());

    calculatedPath_[pathEndIndex] = Vector2(previousPoint.x + (endPoint.x - previousPoint.x) * inverseLength * extension,
                                            previousPoint.y + (endPoint.y - previousPoint.y) * inverseLength * extension);
    cumulativeLength_.push_back(expectedDistance);
}

std::vector<Vector2> SliderPath::calculateSubPath(const std::vector<Vector2>& sub) const {
    namespace pa = path_approximation;
    switch (pathType) {
        case SliderPathType::Linear: return pa::approximateLinear(sub);
        case SliderPathType::PerfectCurve:
            return sub.size() == 3 ? pa::approximateCircularArc(sub) : pa::approximateBezier(sub);
        case SliderPathType::Catmull: return pa::approximateCatmull(sub);
        default: return pa::approximateBezier(sub);
    }
}

double SliderPath::progressToDistance(double progress) const {
    return kt::coerceIn(progress, 0.0, 1.0) * expectedDistance;
}

Vector2 SliderPath::interpolateVertices(int i, double d) const {
    if (calculatedPath_.empty()) return Vector2(0.f);
    if (i <= 0) return calculatedPath_[0];
    if (i >= static_cast<int>(calculatedPath_.size())) return calculatedPath_.back();

    const Vector2& p0 = calculatedPath_[i - 1];
    const Vector2& p1 = calculatedPath_[i];
    double d0 = cumulativeLength_[i - 1];
    double d1 = cumulativeLength_[i];

    // Avoid division by an almost-zero number when two points are extremely close.
    if (precision::almostEquals(d0, d1)) return p0;

    double w = (d - d0) / (d1 - d0);
    float t = static_cast<float>(w);
    return Vector2(p0.x + (p1.x - p0.x) * t, p0.y + (p1.y - p0.y) * t);
}

int SliderPath::indexOfDistance(double d) const {
    if (cumulativeLength_.empty() || d < cumulativeLength_[0]) return 0;

    int size = static_cast<int>(cumulativeLength_.size());
    if (d >= cumulativeLength_[size - 1]) return size;

    int l = 0;
    int r = size - 2;
    while (l <= r) {
        int pivot = l + ((r - l) >> 1);
        double len = cumulativeLength_[pivot];
        if (len < d) l = pivot + 1;
        else if (len > d) r = pivot - 1;
        else return pivot;
    }
    return l;
}

} // namespace odv
