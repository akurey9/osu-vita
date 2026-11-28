// Slider body geometry. No Kotlin tests exist for DrawLinePath/SliderBody, so
// these check geometric properties: coverage (area), extent, cut lengths,
// layer widths, and the point thinning of GameHelper.convertSliderPath.

#include <cmath>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"
#include "gfx/SliderGeometry.h"

using namespace odv;
using namespace odv::gfx;

namespace {

constexpr double kPi = 3.14159265358979323846;

LinePath makePath(std::initializer_list<Vec2f> pts) {
    LinePath p;
    for (auto v : pts) p.add(v);
    p.measure();
    return p;
}

double area(const TriangleList& t) {
    double a = 0;
    for (size_t i = 0; i + 2 < t.vertices.size(); i += 3) {
        const auto& p = t.vertices[i];
        const auto& q = t.vertices[i + 1];
        const auto& r = t.vertices[i + 2];
        a += std::fabs((static_cast<double>(q.x) - p.x) * (r.y - p.y) - (static_cast<double>(r.x) - p.x) * (q.y - p.y)) / 2;
    }
    return a;
}

double distanceToSegment(Vec2f p, Vec2f a, Vec2f b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0;
    t = std::max(0.0, std::min(1.0, t));
    const double cx = a.x + t * dx - p.x, cy = a.y + t * dy - p.y;
    return std::sqrt(cx * cx + cy * cy);
}

double maxDistanceFromPath(const TriangleList& t, const LinePath& path) {
    double worst = 0;
    for (const auto& v : t.vertices) {
        double best = 1e9;
        for (size_t i = 0; i + 1 < path.size(); ++i) best = std::min(best, distanceToSegment(v, path[i], path[i + 1]));
        if (path.size() == 1) best = std::hypot(v.x - path[0].x, v.y - path[0].y);
        worst = std::max(worst, best);
    }
    return worst;
}

} // namespace

TEST_CASE("LinePath: lengths, atLength, extrapolation and binary search") {
    const LinePath p = makePath({{0, 0}, {30, 40}, {30, 100}});
    CHECK_NEAR(110.0, p.maxLength(), 1e-4);
    const Vec2f mid = p.atLength(25);
    CHECK_NEAR(15.0, mid.x, 1e-4);
    CHECK_NEAR(20.0, mid.y, 1e-4);
    const Vec2f past = p.atLength(120);  // continues along the last segment
    CHECK_NEAR(30.0, past.x, 1e-4);
    CHECK_NEAR(110.0, past.y, 1e-4);
    CHECK_EQ(0, p.binarySearch(10));
    CHECK_EQ(1, p.binarySearch(50));
    CHECK_EQ(2, p.binarySearch(200));
}

TEST_CASE("LinePath: cutPath keeps the requested span") {
    const LinePath p = makePath({{0, 0}, {100, 0}, {100, 100}, {0, 100}});
    const LinePath c = p.cutPath(50, 250);
    CHECK_NEAR(200.0, c.maxLength(), 1e-3);
    CHECK_NEAR(50.0, c[0].x, 1e-4);
    CHECK_NEAR(50.0, c[c.size() - 1].x, 1e-4);
    CHECK_NEAR(100.0, c[c.size() - 1].y, 1e-4);
    CHECK_EQ(size_t(4), c.size());  // start, two corners, end

    const LinePath same = p.cutPath(10, 20);  // within one segment
    CHECK_EQ(size_t(2), same.size());
    CHECK_NEAR(10.0, same.maxLength(), 1e-4);
}

TEST_CASE("DrawLinePath triangles cover a capsule of the right size") {
    const LinePath line = makePath({{0, 0}, {100, 0}});
    TriangleList t;
    buildLineTriangles(line, 10, t);
    // Two half-disc caps (24-25 slices each) plus 4 quad triangles.
    CHECK(t.triangleCount() >= 52 && t.triangleCount() <= 54);
    // Area = rectangle 100 x 20 + one full disc of radius 10 (polygonal, slightly smaller).
    const double expected = 100 * 20 + kPi * 100;
    CHECK_NEAR(expected, area(t), expected * 0.01);
    CHECK(maxDistanceFromPath(t, line) <= 10.0 + 1e-3);

    TriangleList dot;
    buildLineTriangles(makePath({{5, 5}}), 4, dot);  // one point: a full disc
    CHECK_NEAR(kPi * 16, area(dot), kPi * 16 * 0.02);
}

TEST_CASE("DrawLinePath joins round a corner without gaps beyond the width") {
    const LinePath corner = makePath({{0, 0}, {100, 0}, {100, 100}});
    TriangleList t;
    buildLineTriangles(corner, 8, t);
    CHECK(maxDistanceFromPath(t, corner) <= 8.0 + 1e-3);
    // Union area of a bent capsule = 2 * 100 * 16 + pi * 64 (overlaps add the join quarter twice at most).
    const double union_ = 2 * 100 * 16 + kPi * 64;
    CHECK(area(t) >= union_ * 0.99);
    CHECK(area(t) <= union_ + 16 * 16 + kPi * 64 / 4 + 1);
}

TEST_CASE("Slider body layers: widths, hint, and snaking cuts") {
    const LinePath path = makePath({{0, 0}, {200, 0}});
    SliderBodyStyle style;
    style.bodyWidth = 61;
    style.borderWidth = 5.2f;
    style.hintWidth = 100;  // clamped to the playable width
    style.hintVisible = true;

    const SliderBodyLayers full = buildSliderBody(path, style, 0, path.maxLength());
    CHECK(maxDistanceFromPath(full.border, path) <= 61 + 1e-3);
    CHECK(maxDistanceFromPath(full.body, path) <= 61 - 5.2 + 1e-3);
    CHECK(maxDistanceFromPath(full.body, path) >= 61 - 5.2 - 1e-3);
    CHECK(maxDistanceFromPath(full.hint, path) <= 61 - 5.2 + 1e-3);  // hint clamped to the body

    style.hintVisible = false;
    const SliderBodyLayers half = buildSliderBody(path, style, 0, 100);
    CHECK(half.hint.vertices.empty());
    float maxX = -1e9f;
    for (const auto& v : half.border.vertices) maxX = std::max(maxX, v.x);
    CHECK_NEAR(100 + 61, maxX, 1e-3);  // snaked to half: ends at x = 100 plus the cap

    const SliderBodyLayers tail = buildSliderBody(path, style, 150, 400);  // end clamps to the length
    float minX = 1e9f;
    for (const auto& v : tail.border.vertices) minX = std::min(minX, v.x);
    CHECK_NEAR(150 - 61, minX, 1e-3);
}

TEST_CASE("Render path: screen scaling and osu!stable point thinning") {
    auto beatmap = BeatmapParser(odvtest::beatmapPath("YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]"))
                       .parse(true, GameMode::Droid);
    const Slider* slider = nullptr;
    for (const auto& o : beatmap->hitObjects.objects)
        if (o->kind() == HitObjectKind::Slider) {
            slider = static_cast<const Slider*>(o.get());
            break;
        }
    REQUIRE(slider != nullptr);

    // 960x544 screen: MAP_ACTUAL_HEIGHT = 435, MAP_ACTUAL_WIDTH = 580.
    const LinePath thin = toRenderPath(slider->path(), 580, 435, false);
    const LinePath all = toRenderPath(slider->path(), 580, 435, true);
    const auto& calc = slider->path().calculatedPath();
    CHECK_EQ(calc.size(), all.size());  // snaking out keeps every point
    CHECK(thin.size() <= all.size());
    CHECK(thin.size() >= 2);
    CHECK_NEAR(calc.front().x * (580.f / 512), all[0].x, 1e-4);
    CHECK_NEAR(calc.back().y * (435.f / 384), all[all.size() - 1].y, 1e-4);
    // The last point is always kept; the thinned path length stays close to the full one.
    CHECK_NEAR(all[all.size() - 1].x, thin[thin.size() - 1].x, 1e-6);
    CHECK(thin.maxLength() <= all.maxLength() + 1e-3);
    CHECK(thin.maxLength() >= all.maxLength() * 0.95);
}

TEST_CASE("Slider body mesh: snaking ranges match a full rebuild, triangle for triangle") {
    // A curvy path with many points, like a bezier slider with snaking out on (no thinning).
    LinePath path;
    for (int i = 0; i <= 160; ++i) {
        const float t = static_cast<float>(i) / 160.f;
        path.add({100.f + 400.f * t, 200.f + 80.f * std::sin(t * 9.f)});
    }
    path.measure();
    SliderBodyStyle style;
    style.bodyWidth = 50;
    style.borderWidth = 6;
    style.hintWidth = 20;
    style.hintVisible = true;
    SliderBodyMesh mesh;
    buildSliderBodyMesh(path, style, mesh);
    REQUIRE(mesh.valid);

    auto same = [](const TriangleList& a, const TriangleList& b) {
        if (a.vertices.size() != b.vertices.size()) return false;
        for (size_t i = 0; i < a.vertices.size(); ++i)
            if (std::fabs(a.vertices[i].x - b.vertices[i].x) > 1e-3f || std::fabs(a.vertices[i].y - b.vertices[i].y) > 1e-3f) return false;
        return true;
    };
    const float max = path.maxLength();
    const SliderBodyLayers whole = buildSliderBody(path, style, 0, max);
    SliderBodyLayers scratch;
    CHECK(&sliderBodyRange(path, mesh, 0, max, scratch) == &mesh.full);
    CHECK(same(whole.body, mesh.full.body));
    CHECK(same(whole.border, mesh.full.border));

    // Snaking in (end grows) and out (start grows), and a middle range, at many lengths.
    int compared = 0;
    for (int i = 1; i < 60; ++i) {
        const float f = static_cast<float>(i) / 60.f;
        const std::pair<float, float> ranges[3] = {{0, max * f}, {max * f, max}, {max * f * 0.5f, max * (0.5f + f * 0.5f)}};
        for (const auto& r : ranges) {
            const SliderBodyLayers expected = buildSliderBody(path, style, r.first, r.second);
            const SliderBodyLayers& got = sliderBodyRange(path, mesh, r.first, r.second, scratch);
            CHECK(same(expected.hint, got.hint));
            CHECK(same(expected.body, got.body));
            CHECK(same(expected.border, got.border));
            ++compared;
        }
    }
    CHECK(compared > 150);
}
