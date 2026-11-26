// Ports of ControlPointManagerTest.kt and BeatmapHitObjectsTest.kt.
// Kotlin's remove(controlPoint) uses object identity; the C++ port only
// supports removal by index, so those assertions use removeAt.

#include "TestFramework.h"
#include "beatmaps/Beatmap.h"

using namespace odv;

namespace {

DifficultyControlPoint cp(double time = 1000.0, double speed = 0.5) { return {time, speed, true}; }

} // namespace

TEST_CASE("ControlPoints: add to empty manager") {
    DifficultyControlPointManager m;
    CHECK(!m.add(cp(1000.0, 1.0)));  // redundant with default
    CHECK(m.controlPoints.empty());

    CHECK(m.add(cp()));
    REQUIRE(m.controlPoints.size() == 1);
    CHECK_EQ(1000.0, m.controlPoints[0].time);
    CHECK_EQ(0.5, m.controlPoints[0].speedMultiplier);

    m.clear();
    CHECK(m.add(cp(0.0)));
    REQUIRE(m.controlPoints.size() == 1);
    CHECK_EQ(0.0, m.controlPoints[0].time);
    CHECK_EQ(0.5, m.controlPoints[0].speedMultiplier);
}

TEST_CASE("ControlPoints: add to manager with 1 point") {
    DifficultyControlPointManager m;
    m.add(cp());
    CHECK(!m.add(cp(1500.0)));
    CHECK_EQ(size_t(1), m.controlPoints.size());

    CHECK(m.add(cp(500.0)));
    REQUIRE(m.controlPoints.size() == 2);
    CHECK_EQ(500.0, m.controlPoints[0].time);
    CHECK_EQ(1000.0, m.controlPoints[1].time);
}

TEST_CASE("ControlPoints: add to manager with 2 points") {
    DifficultyControlPointManager m;
    m.add(cp());
    m.add(cp(1500.0, 0.75));

    CHECK(m.add(cp(500.0, 0.8)));
    REQUIRE(m.controlPoints.size() == 3);
    CHECK_EQ(500.0, m.controlPoints[0].time);
    CHECK_EQ(0.8, m.controlPoints[0].speedMultiplier);
    m.removeAt(0);

    CHECK(m.add(cp(1250.0, 1.0)));
    REQUIRE(m.controlPoints.size() == 3);
    CHECK_EQ(1250.0, m.controlPoints[1].time);
    m.removeAt(1);

    CHECK(m.add(cp(2000.0, 1.0)));
    REQUIRE(m.controlPoints.size() == 3);
    CHECK_EQ(2000.0, m.controlPoints[2].time);
}

TEST_CASE("ControlPoints: remove") {
    DifficultyControlPointManager m;
    CHECK(!m.removeAt(0));
    m.add(cp());
    m.add(cp(1500.0, 0.75));
    CHECK_EQ(size_t(2), m.controlPoints.size());
    CHECK(m.removeAt(1));
    CHECK_EQ(size_t(1), m.controlPoints.size());
}

TEST_CASE("ControlPoints: search") {
    DifficultyControlPointManager m;
    m.add(cp(1000.0, 0.9));

    auto test = [&](double time, double expTime, double expSpeed) {
        const auto& p = m.controlPointAt(time);
        CHECK_EQ(expTime, p.time);
        CHECK_EQ(expSpeed, p.speedMultiplier);
    };
    test(0.0, 0.0, 1.0);
    test(1000.0, 1000.0, 0.9);
    test(3000.0, 1000.0, 0.9);
    test(7000.0, 1000.0, 0.9);

    CHECK(m.add(cp(5000.0)));
    test(7000.0, 5000.0, 0.5);
}

TEST_CASE("ControlPoints: same-time timing point replaces previous") {
    TimingControlPointManager m;
    m.add({1000.0, 500.0, 4});
    m.add({1000.0, 400.0, 3});
    REQUIRE(m.controlPoints.size() == 1);
    CHECK_EQ(400.0, m.controlPoints[0].msPerBeat);
    // Timing falls back to the first point for earlier times.
    CHECK_EQ(1000.0, m.controlPointAt(0.0).time);
}

// --- BeatmapHitObjectsTest.kt ---------------------------------------------------

namespace {

BeatmapControlPoints g_cps;
BeatmapDifficulty g_diff;

std::unique_ptr<HitObject> circle(double t = 1000.0) {
    auto c = std::make_unique<HitCircle>(t, Vector2(0.f), true, 0);
    c->applyDefaults(g_cps, g_diff, GameMode::Standard);
    c->applySamples(g_cps);
    return c;
}

std::unique_ptr<HitObject> slider(double t = 1000.0) {
    SliderPath path(SliderPathType::Linear, {Vector2(0.f), Vector2(200, 0)},
                    static_cast<double>(Vector2(200, 0).getDistance(Vector2(100, 192))));
    auto s = std::make_unique<Slider>(t, Vector2(100, 192), 1, std::move(path), true, 0,
                                      std::vector<std::vector<HitSampleInfo>>{});
    s->applyDefaults(g_cps, g_diff, GameMode::Standard);
    s->applySamples(g_cps);
    return s;
}

std::unique_ptr<HitObject> spinner(double t = 1000.0) {
    auto s = std::make_unique<Spinner>(t, t + 100, true);
    s->applyDefaults(g_cps, g_diff, GameMode::Standard);
    s->applySamples(g_cps);
    return s;
}

} // namespace

TEST_CASE("HitObjects: insertion order") {
    BeatmapHitObjects h;
    h.add(circle());
    h.add(circle(1500.0));
    h.add(circle(500.0));
    REQUIRE(h.size() == 3);
    CHECK_EQ(500.0, h[0].startTime);

    BeatmapHitObjects h2;
    h2.add(circle(500.0));
    h2.add(circle(1500.0));
    h2.add(circle());
    CHECK_EQ(1000.0, h2[1].startTime);

    BeatmapHitObjects h3;
    h3.add(circle(500.0));
    h3.add(circle(1000.0));
    h3.add(circle(1500.0));
    CHECK_EQ(1500.0, h3[2].startTime);
}

TEST_CASE("HitObjects: counters") {
    BeatmapHitObjects h;
    h.add(circle());
    h.add(circle(1500.0));
    h.add(spinner(2000.0));
    CHECK_EQ(2, h.circleCount());
    CHECK_EQ(1, h.spinnerCount());

    BeatmapHitObjects s;
    s.add(slider());
    s.add(slider(1500.0));
    s.add(spinner(2000.0));
    CHECK_EQ(2, s.sliderCount());
}

TEST_CASE("HitObjects: remove") {
    BeatmapHitObjects h;
    CHECK(h.remove(0) == nullptr);

    h.add(circle());
    h.add(spinner(1500.0));
    auto removed = h.remove(0);
    REQUIRE(removed != nullptr);
    CHECK(removed->kind() == HitObjectKind::Circle);
    CHECK_EQ(0, h.circleCount());

    BeatmapHitObjects s;
    s.add(circle());
    s.add(slider(1500.0));
    auto r = s.remove(1);
    REQUIRE(r != nullptr);
    CHECK(r->kind() == HitObjectKind::Slider);
    CHECK_EQ(0, s.sliderCount());
}

TEST_CASE("Slider: nested objects are ordered head..tail") {
    auto s = slider();
    auto& sl = static_cast<Slider&>(*s);
    const auto& nested = sl.nestedHitObjects();
    REQUIRE(nested.size() >= 3);  // head, repeat, tail
    CHECK(nested.front()->kind() == HitObjectKind::SliderHead);
    CHECK(nested.back()->kind() == HitObjectKind::SliderTail);
    for (size_t i = 1; i < nested.size(); ++i) CHECK(nested[i - 1]->startTime <= nested[i]->startTime);
    CHECK_NEAR(sl.endTime(), nested.back()->startTime, 1e-9);
}
