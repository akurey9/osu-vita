// Port of tests/test/kotlin/com/osudroid/beatmaps/hitobject/SliderPathTest.kt

#include <algorithm>
#include <cmath>
#include <string>

#include "TestFramework.h"
#include "beatmaps/KotlinParse.h"
#include "beatmaps/SliderPath.h"

using namespace odv;

namespace {

SliderPath parsePath(const std::string& str) {
    auto parts = kt::split(str, ',');
    Vector2 position(kt::toFloat(parts[0]), kt::toFloat(parts[1]));
    auto anchors = kt::split(parts[5], '|');

    SliderPathType type = SliderPathType::Bezier;
    if (anchors[0] == "L") type = SliderPathType::Linear;
    else if (anchors[0] == "P") type = SliderPathType::PerfectCurve;
    else if (anchors[0] == "C") type = SliderPathType::Catmull;

    std::vector<Vector2> cps{Vector2(0.f)};
    for (size_t i = 1; i < anchors.size(); ++i) {
        auto c = kt::split(anchors[i], ':');
        cps.push_back(Vector2(kt::toFloat(c[0]), kt::toFloat(c[1])) - position);
    }
    if (cps.size() >= 2 && cps[0] == cps[1]) cps.erase(cps.begin());

    return SliderPath(type, cps, std::max(0.0, kt::toDouble(parts[7])));
}

void checkValidity(const SliderPath& p) {
    CHECK_EQ(p.cumulativeLength().size(), p.calculatedPath().size());
    CHECK(!std::isnan(p.expectedDistance));
    for (size_t i = 0; i < p.calculatedPath().size(); ++i) {
        CHECK(std::isfinite(p.calculatedPath()[i].x));
        CHECK(std::isfinite(p.calculatedPath()[i].y));
        CHECK(!std::isnan(p.cumulativeLength()[i]));
    }
}

} // namespace

TEST_CASE("SliderPath: bezier without stopping points") {
    auto p = parsePath("387,350,73381,6,0,B|262:394|299:299|153:344,1,215.999993408203,10|0,2:0|3:0,2:0:0:0:");
    CHECK_NEAR(p.expectedDistance, p.cumulativeLength().back(), 1e-2);
    checkValidity(p);
}

TEST_CASE("SliderPath: bezier with stopping points") {
    auto p = parsePath("45,352,22787,6,0,B|-27:363|-27:363|3:269,1,170.999994781494,4|10,1:2|2:0,2:0:0:0:");
    CHECK_NEAR(p.expectedDistance, p.cumulativeLength().back(), 1e-2);
    const auto& path = p.calculatedPath();
    CHECK(std::find(path.begin(), path.end(), Vector2(-72, 11)) != path.end());
    checkValidity(p);
}

TEST_CASE("SliderPath: linear") {
    auto p = parsePath("36,53,24587,2,0,L|102:42,1,56.9999982604981,10|0,1:2|2:0,2:0:0:0:");
    CHECK_NEAR(p.expectedDistance, p.cumulativeLength().back(), 1e-2);
    checkValidity(p);
}

TEST_CASE("SliderPath: perfect curve with 3 anchor points") {
    auto p = parsePath("117,124,25187,6,0,P|167:148|196:196,1,113.999996520996,4|2,1:2|2:0,2:0:0:0:");
    CHECK_NEAR(p.expectedDistance, p.cumulativeLength().back(), 1e-2);
    checkValidity(p);
}

TEST_CASE("SliderPath: perfect curve with more than 3 anchor points") {
    auto p = parsePath("117,124,25187,6,0,P|167:148|196:196|225:225,1,113.999996520996,4|2,1:2|2:0,2:0:0:0:");
    CHECK_NEAR(p.expectedDistance, p.cumulativeLength().back(), 1e-2);
    checkValidity(p);
}

TEST_CASE("SliderPath: catmull") {
    auto p = parsePath("416,320,11119,6,0,C|416:320|128:320,1,280");
    CHECK_NEAR(p.expectedDistance, p.cumulativeLength().back(), 1e-2);
    checkValidity(p);
}

TEST_CASE("SliderPath: catmull with two equal last anchor points") {
    auto p = parsePath("416,320,11119,6,0,C|416:320|128:320|128:320,1,300");
    CHECK_NEAR(288.0, p.cumulativeLength().back(), 1e-2);
    checkValidity(p);
}

TEST_CASE("SliderPath: negative length") {
    SliderPath p(SliderPathType::Linear, {Vector2(0.f), Vector2(0.f)}, -1.0);
    CHECK_EQ(size_t(1), p.calculatedPath().size());
    checkValidity(p);
}

TEST_CASE("SliderPath: positionAt without control points") {
    SliderPath p(SliderPathType::Linear, {}, 0.0);
    CHECK(p.positionAt(0.0) == Vector2(0.f));
}

TEST_CASE("SliderPath: positionAt with control points") {
    SliderPath p(SliderPathType::Linear, {Vector2(0.f), Vector2(100, 0)}, 100.0);
    CHECK_NEAR(0.f, p.positionAt(0.0).x, 1e-2);
    CHECK_NEAR(10.f, p.positionAt(0.1).x, 1e-2);
    CHECK_NEAR(20.f, p.positionAt(0.2).x, 1e-2);
    CHECK_NEAR(25.f, p.positionAt(0.25).x, 1e-2);
    CHECK_NEAR(50.f, p.positionAt(0.5).x, 1e-2);
    CHECK_NEAR(75.f, p.positionAt(0.75).x, 1e-2);
    CHECK_NEAR(100.f, p.positionAt(1.0).x, 1e-2);
}

TEST_CASE("SliderPath: positionAt with extremely close control points") {
    SliderPath p(SliderPathType::Linear, {Vector2(0.f), Vector2(1e-3f, 0.f)}, 1e-3);
    CHECK_NEAR(0.f, p.positionAt(0.0).x, 1e-2);
    CHECK_NEAR(0.0005f, p.positionAt(0.5).x, 1e-2);
    CHECK_NEAR(0.001f, p.positionAt(1.0).x, 1e-2);
}
