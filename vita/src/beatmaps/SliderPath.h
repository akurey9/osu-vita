#pragma once
// Port of com.osudroid.beatmaps.hitobjects.SliderPath.

#include <vector>

#include "beatmaps/Constants.h"
#include "math/Vector2.h"

namespace odv {

class SliderPath {
public:
    SliderPath(SliderPathType type, std::vector<Vector2> controlPoints, double expectedDistance);

    SliderPathType pathType;
    std::vector<Vector2> controlPoints;
    double expectedDistance;

    const std::vector<Vector2>& calculatedPath() const { return calculatedPath_; }
    const std::vector<double>& cumulativeLength() const { return cumulativeLength_; }

    // Position along the path at [0, 1] progress, relative to the slider head.
    Vector2 positionAt(double progress) const;
    std::vector<Vector2> getPathToProgress(double p0, double p1) const;

private:
    std::vector<Vector2> calculatedPath_;
    std::vector<double> cumulativeLength_;

    void calculatePath();
    void calculateCumulativeLength();
    std::vector<Vector2> calculateSubPath(const std::vector<Vector2>& sub) const;
    double progressToDistance(double progress) const;
    Vector2 interpolateVertices(int i, double d) const;
    int indexOfDistance(double d) const;
};

} // namespace odv
