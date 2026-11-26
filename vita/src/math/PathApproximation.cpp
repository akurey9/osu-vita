// Port of com.osudroid.utils.PathApproximation. Arithmetic is kept in the
// same order and precision (float vs double) as the Kotlin source.

#include "math/PathApproximation.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "math/Precision.h"

namespace odv::path_approximation {
namespace {

constexpr float BEZIER_TOLERANCE = 0.25f;
constexpr float CIRCULAR_ARC_TOLERANCE = 0.1f;
constexpr float BEZIER_TOLERANCE_THRESHOLD = BEZIER_TOLERANCE * BEZIER_TOLERANCE * 4;
constexpr double PI = 3.14159265358979323846;

using Buffer = std::vector<Vector2>;

bool bezierIsFlatEnough(const Buffer& cp) {
    for (size_t i = 1; i + 1 < cp.size(); ++i) {
        const Vector2& prev = cp[i - 1];
        const Vector2& current = cp[i];
        const Vector2& next = cp[i + 1];
        float dx = prev.x - current.x * 2 + next.x;
        float dy = prev.y - current.y * 2 + next.y;
        if (dx * dx + dy * dy > BEZIER_TOLERANCE_THRESHOLD) return false;
    }
    return true;
}

// `r` and `buf` may refer to the same buffer (mirrors the Kotlin call sites).
void bezierSubdivide(const Buffer& cp, Buffer& l, Buffer& r, Buffer& buf, int count) {
    for (int i = 0; i < count; ++i) buf[i] = cp[i];

    for (int i = 0; i < count; ++i) {
        l[i] = buf[0];
        r[count - i - 1] = buf[count - i - 1];

        for (int j = 0; j < count - i - 1; ++j) {
            const Vector2 left = buf[j];
            const Vector2 right = buf[j + 1];
            buf[j] = Vector2((left.x + right.x) * 0.5f, (left.y + right.y) * 0.5f);
        }
    }
}

void bezierApproximate(const Buffer& cp, Buffer& output, Buffer& sub1, Buffer& sub2, int count) {
    bezierSubdivide(cp, sub2, sub1, sub1, count);

    if (count > 1) {
        for (int k = 0; k < count - 1; ++k) sub2[count + k] = sub1[1 + k];
    }

    output.push_back(cp[0]);

    for (int i = 1; i < count - 1; ++i) {
        int index = 2 * i;
        const Vector2& prev = sub2[index - 1];
        const Vector2& current = sub2[index];
        const Vector2& next = sub2[index + 1];
        output.emplace_back(0.25f * (prev.x + current.x * 2 + next.x),
                            0.25f * (prev.y + current.y * 2 + next.y));
    }
}

Vector2 catmullFindPoint(const Vector2& v1, const Vector2& v2, const Vector2& v3, const Vector2& v4, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return Vector2(
        0.5f * (2 * v2.x + (-v1.x + v3.x) * t + (2 * v1.x - 5 * v2.x + 4 * v3.x - v4.x) * t2 +
                (-v1.x + 3 * v2.x - 3 * v3.x + v4.x) * t3),
        0.5f * (2 * v2.y + (-v1.y + v3.y) * t + (2 * v1.y - 5 * v2.y + 4 * v3.y - v4.y) * t2 +
                (-v1.y + 3 * v2.y - 3 * v3.y + v4.y) * t3));
}

} // namespace

std::vector<Vector2> approximateBezier(const std::vector<Vector2>& controlPoints) {
    Buffer output;
    const int count = static_cast<int>(controlPoints.size()) - 1;
    if (count < 0) return output;

    // Explicit stacks emulate the recursive subdivision (depth-first).
    std::vector<Buffer> toFlatten;
    std::vector<Buffer> freeBuffers;
    toFlatten.push_back(controlPoints);

    Buffer sub1(count + 1);
    Buffer sub2(count * 2 + 1);

    while (!toFlatten.empty()) {
        Buffer parent = std::move(toFlatten.back());
        toFlatten.pop_back();

        if (bezierIsFlatEnough(parent)) {
            bezierApproximate(parent, output, sub1, sub2, count + 1);
            freeBuffers.push_back(std::move(parent));
            continue;
        }

        Buffer rightChild;
        if (!freeBuffers.empty()) {
            rightChild = std::move(freeBuffers.back());
            freeBuffers.pop_back();
        } else {
            rightChild.resize(count + 1);
        }

        bezierSubdivide(parent, sub2, rightChild, sub1, count + 1);

        for (int i = 0; i <= count; ++i) parent[i] = sub2[i];

        toFlatten.push_back(std::move(rightChild));
        toFlatten.push_back(std::move(parent));
    }

    output.push_back(controlPoints[count]);
    return output;
}

std::vector<Vector2> approximateCatmull(const std::vector<Vector2>& cp) {
    Buffer result;
    const int size = static_cast<int>(cp.size());
    result.reserve(std::max(0, size - 1) * CATMULL_DETAIL * 2);
    const float inverseDetail = 1.f / CATMULL_DETAIL;

    for (int i = 0; i < size - 1; ++i) {
        const Vector2 v1 = i > 0 ? cp[i - 1] : cp[i];
        const Vector2 v2 = cp[i];
        // i < size - 1 always holds inside this loop.
        const Vector2 v3 = cp[i + 1];
        const Vector2 v4 = i < size - 2 ? cp[i + 2] : Vector2(2 * v3.x - v2.x, 2 * v3.y - v2.y);

        for (int c = 0; c < CATMULL_DETAIL; ++c) {
            result.push_back(catmullFindPoint(v1, v2, v3, v4, c * inverseDetail));
            result.push_back(catmullFindPoint(v1, v2, v3, v4, (c + 1) * inverseDetail));
        }
    }

    return result;
}

std::vector<Vector2> approximateCircularArc(const std::vector<Vector2>& cp) {
    if (cp.size() != 3) return approximateBezier(cp);

    const Vector2& a = cp[0];
    const Vector2& b = cp[1];
    const Vector2& c = cp[2];

    if (precision::almostEquals(0.f, (b.y - a.y) * (c.x - a.x) - (b.x - a.x) * (c.y - a.y))) {
        return approximateBezier(cp);
    }

    const float d = 2 * (a.x * (b.y - a.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
    const float aSq = a.lengthSquared();
    const float bSq = b.lengthSquared();
    const float cSq = c.lengthSquared();

    const float centerX = (aSq * (b.y - c.y) + bSq * (c.y - a.y) + cSq * (a.y - b.y)) / d;
    const float centerY = (aSq * (c.x - b.x) + bSq * (a.x - c.x) + cSq * (b.x - a.x)) / d;

    const float radius = kt::hypotF(a.x - centerX, a.y - centerY);

    const double thetaStart = std::atan2(static_cast<double>(a.y - centerY), static_cast<double>(a.x - centerX));
    double thetaEnd = std::atan2(static_cast<double>(c.y - centerY), static_cast<double>(c.x - centerX));

    while (thetaEnd < thetaStart) thetaEnd += 2 * PI;

    double direction = 1.0;
    double thetaRange = thetaEnd - thetaStart;

    const float orthoX = c.y - a.y;
    const float orthoY = -(c.x - a.x);

    if (orthoX * (b.x - a.x) + orthoY * (b.y - a.y) < 0) {
        direction = -direction;
        thetaRange = 2 * PI - thetaRange;
    }

    int amountPoints;
    if (2 * radius <= CIRCULAR_ARC_TOLERANCE) {
        amountPoints = 2;
    } else {
        // kotlin.math.acos(Float) rounds its result to float.
        const float angle = 2 * kt::acosF(1 - CIRCULAR_ARC_TOLERANCE / radius);
        amountPoints = std::max(2, kt::toInt(std::ceil(thetaRange / angle)));
    }

    Buffer output;
    output.reserve(amountPoints);

    for (int i = 0; i < amountPoints; ++i) {
        const double fraction = static_cast<double>(i) / (amountPoints - 1);
        const double theta = thetaStart + direction * fraction * thetaRange;
        output.emplace_back(centerX + static_cast<float>(std::cos(theta)) * radius,
                            centerY + static_cast<float>(std::sin(theta)) * radius);
    }

    return output;
}

} // namespace odv::path_approximation
