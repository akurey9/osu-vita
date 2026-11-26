// Ports of StopwatchClockTest.kt, DecouplingFramedClockTest.kt,
// InterpolatingFramedClockTest.kt and GameplayFrameStabilityClockTest.kt
// (parameterised Kotlin tests run their parameters in a loop).

#include <cmath>
#include <functional>
#include <memory>

#include "TestFramework.h"
#include "game/GameplayClocks.h"
#include "math/Precision.h"
#include "timing/Clocks.h"

using namespace odv;

namespace {

// TestClock.kt
class TestClock : public virtual IAdjustableClock {
public:
    float time = 0.f;
    float clockRate = 1.f;
    bool running = false;

    float currentTime() const override { return time; }
    float rate() const override { return clockRate; }
    bool isRunning() const override { return running; }
    void setRate(float r) override { clockRate = r; }
    void reset() override {
        time = 0.f;
        running = false;
    }
    void start() override { running = true; }
    void stop() override { running = false; }
    bool seek(float position) override {
        time = position;
        return true;
    }
    void resetSpeedAdjustments() override { clockRate = 1.f; }

    NanoSource nanos() {
        return [this] { return static_cast<int64_t>(static_cast<double>(time) * 1e9); };
    }
};

// TestNonAdjustableClock.kt
class TestNonAdjustableClock : public virtual IClock {
public:
    float time = 0.f;
    float currentTime() const override { return time; }
    float rate() const override { return 1.f; }
    bool isRunning() const override { return true; }
};

// DecouplingFramedClockTest.kt's TestClockWithRange
class TestClockWithRange : public TestClock {
public:
    float minTime = 0.f;
    float maxTime = INFINITY;
    bool seek(float position) override {
        if (std::min(std::max(position, minTime), maxTime) != position) return false;
        return TestClock::seek(position);
    }
};

// TestStopwatchClockWithRangeLimit.kt
class RangeLimitedStopwatchClock : public StopwatchClock {
public:
    explicit RangeLimitedStopwatchClock(NanoSource source) : StopwatchClock(true, std::move(source)) {}
    float minTime = 0.f;
    float maxTime = INFINITY;

    float currentTime() const override {
        const float t = StopwatchClock::currentTime();
        const float clamped = std::min(std::max(t, minTime), maxTime);
        if (clamped == t) return clamped;
        if ((rate() > 0 && clamped == maxTime) || (rate() < 0 && clamped == minTime)) {
            const_cast<RangeLimitedStopwatchClock*>(this)->stop();  // the Kotlin getter stops the clock
        }
        return clamped;
    }

    bool seek(float position) override {
        const float clamped = std::min(std::max(position, minTime), maxTime);
        if (clamped != position) {
            if (position >= maxTime) stop();  // what a BASS track does
            StopwatchClock::seek(clamped);
            return false;
        }
        return StopwatchClock::seek(position);
    }
};

struct DecouplingFixture {
    std::unique_ptr<IAdjustableClock> source = std::make_unique<TestClockWithRange>();
    TestClock realTime;
    std::unique_ptr<DecouplingFramedClock> clock;

    DecouplingFixture() {
        realTime.start();
        clock = std::make_unique<DecouplingFramedClock>(nullptr, &realTime);
        clock->changeSource(source.get());
    }

    void useRangeLimitedSource(float maxTime = INFINITY) {
        auto s = std::make_unique<RangeLimitedStopwatchClock>(realTime.nanos());
        s->maxTime = maxTime;
        source = std::move(s);
        clock->changeSource(source.get());
    }
};

} // namespace

// --- StopwatchClockTest.kt ---------------------------------------------------------------------

namespace {
struct MockTime {
    int64_t nanos = 0;
    void advance(float seconds) { nanos += static_cast<int64_t>(seconds * 1e9f); }
    NanoSource source() {
        return [this] { return nanos; };
    }
};
} // namespace

TEST_CASE("StopwatchClock: reset time") {
    MockTime t;
    StopwatchClock clock(true, t.source());
    t.advance(1.f);
    CHECK(clock.currentTime() > 0);
    clock.stop();
    clock.reset();
    CHECK_EQ(0.f, clock.currentTime());
}

TEST_CASE("StopwatchClock: rate up reset time") {
    MockTime t;
    StopwatchClock clock(true, t.source());
    t.advance(1.f);
    clock.stop();
    const float stopped = clock.currentTime();
    CHECK(stopped > 0);
    clock.setRate(2.f);
    CHECK_EQ(stopped, clock.currentTime());
    clock.reset();
    CHECK_EQ(0.f, clock.currentTime());
}

TEST_CASE("StopwatchClock: seeks and negative rate") {
    MockTime t;
    StopwatchClock a(false, t.source());
    a.seek(5.f);
    CHECK_EQ(5.f, a.currentTime());

    StopwatchClock b(true, t.source());
    t.advance(1.f);
    b.stop();
    const float stopped = b.currentTime();
    b.seek(stopped);
    CHECK_EQ(stopped, b.currentTime());

    StopwatchClock c(false, t.source());
    c.seek(-5.f);
    CHECK_EQ(-5.f, c.currentTime());
    c.setRate(2.f);
    c.start();
    t.advance(1.f);
    c.stop();
    const float cStopped = c.currentTime();
    CHECK(cStopped < 0);
    c.seek(cStopped);
    CHECK_EQ(cStopped, c.currentTime());

    StopwatchClock d(false, t.source());
    d.setRate(-2.f);
    d.start();
    t.advance(1.f);
    d.stop();
    CHECK(d.currentTime() < 0);
}

// --- DecouplingFramedClockTest.kt ---------------------------------------------------------------

TEST_CASE("Decoupling: start from decoupling / from source (both modes)") {
    for (bool allow : {true, false}) {
        DecouplingFixture f;
        f.clock->allowDecoupling = allow;
        CHECK(!f.source->isRunning());
        CHECK(!f.clock->isRunning());
        f.clock->start();
        f.clock->processFrame();
        CHECK(f.source->isRunning());
        CHECK(f.clock->isRunning());

        DecouplingFixture g;
        g.clock->allowDecoupling = allow;
        g.source->start();
        g.clock->processFrame();
        CHECK(g.source->isRunning());
        CHECK(g.clock->isRunning());
    }
}

TEST_CASE("Decoupling: seeking from decoupling without processFrame") {
    for (bool allow : {true, false}) {
        (void)allow;  // the Kotlin test forces allowDecoupling = true
        DecouplingFixture f;
        f.clock->allowDecoupling = true;
        f.clock->start();
        f.clock->seek(1.f);
        f.clock->processFrame();
        CHECK(f.source->isRunning());
        f.clock->seek(-1.f);
        CHECK(!f.source->isRunning());
        f.clock->seek(-0.001f);
        f.realTime.time += 0.5f;
        f.clock->processFrame();
        int guard = 0;
        while (f.clock->currentTime() < 0 && ++guard < 10000) {
            f.realTime.time += 0.01f;
            f.clock->processFrame();
        }
        CHECK(f.source->isRunning());
    }
}

TEST_CASE("Decoupling: seek from decoupling / from source, change source, reset (both modes)") {
    for (bool allow : {true, false}) {
        {
            DecouplingFixture f;
            f.clock->allowDecoupling = allow;
            f.clock->seek(1.f);
            CHECK_EQ(1.f, f.source->currentTime());
            CHECK_EQ(0.f, f.clock->currentTime());
            f.clock->processFrame();
            CHECK_EQ(1.f, f.clock->currentTime());
        }
        {
            DecouplingFixture f;
            f.clock->allowDecoupling = allow;
            f.source->start();
            f.source->seek(1.f);
            f.clock->processFrame();
            CHECK_EQ(1.f, f.clock->currentTime());
        }
        {
            DecouplingFixture f;
            f.clock->allowDecoupling = allow;
            f.source->seek(256.f);
            f.source->start();
            f.clock->processFrame();
            TestClock second;
            second.time = 128.f;
            CHECK_EQ(256.f, f.clock->currentTime());
            f.clock->changeSource(&second);
            f.clock->processFrame();
            CHECK_EQ(128.f, f.clock->currentTime());
        }
        {
            DecouplingFixture f;
            f.clock->allowDecoupling = allow;
            f.source->start();
            f.clock->processFrame();
            TestClock second;
            f.clock->changeSource(&second);
            f.clock->processFrame();
            CHECK(!f.clock->isRunning());
            f.clock->changeSource(f.source.get());
            f.clock->processFrame();
            CHECK(f.clock->isRunning());
        }
        {
            DecouplingFixture f;
            f.clock->allowDecoupling = allow;
            f.source->seek(2.f);
            f.source->start();
            f.clock->processFrame();
            CHECK(f.clock->isRunning());
            CHECK_EQ(2.f, f.clock->currentTime());
            f.clock->reset();
            f.clock->processFrame();
            CHECK(!f.clock->isRunning());
            CHECK(!f.source->isRunning());
            CHECK_EQ(0.f, f.clock->currentTime());
            CHECK_EQ(0.f, f.source->currentTime());
        }
    }
}

TEST_CASE("Decoupling: non-decoupling mode") {
    DecouplingFixture f;
    f.clock->allowDecoupling = false;
    f.clock->start();
    f.clock->processFrame();
    f.source->stop();
    f.clock->processFrame();
    CHECK(!f.clock->isRunning());

    DecouplingFixture g;
    g.clock->allowDecoupling = false;
    CHECK(!g.clock->seek(-1.f));
    CHECK_EQ(0.f, g.clock->currentTime());
    CHECK(g.clock->seek(1.f));
    g.clock->processFrame();
    CHECK_EQ(1.f, g.clock->currentTime());
}

TEST_CASE("Decoupling: decoupled mode keeps running and seeks past the source range") {
    {
        DecouplingFixture f;
        f.clock->start();
        f.clock->processFrame();
        f.source->stop();
        CHECK(f.clock->isRunning());
    }
    {
        DecouplingFixture f;
        CHECK(f.clock->seek(-1.f));
        f.clock->processFrame();
        CHECK_EQ(0.f, f.source->currentTime());
        CHECK_EQ(-1.f, f.clock->currentTime());
    }
    {
        DecouplingFixture f;
        f.useRangeLimitedSource(0.5f);
        CHECK(f.clock->seek(1.f));
        f.clock->processFrame();
        CHECK_EQ(0.5f, f.source->currentTime());
        CHECK_EQ(1.f, f.clock->currentTime());
    }
    {
        DecouplingFixture f;
        f.useRangeLimitedSource(0.5f);
        f.clock->start();
        CHECK(f.clock->seek(-1.f));
        f.clock->processFrame();
        CHECK_NEAR(0.f, f.source->currentTime(), 0.03f);
        CHECK(!f.source->isRunning());
        CHECK_EQ(-1.f, f.clock->currentTime());
        CHECK(f.clock->isRunning());
        CHECK(f.clock->seek(1.f));
        f.clock->processFrame();
        CHECK_EQ(0.5f, f.source->currentTime());
        CHECK(!f.source->isRunning());
        CHECK_NEAR(1.f, f.clock->currentTime(), 0.03f);
        CHECK(f.clock->isRunning());
    }
    {
        DecouplingFixture f;
        f.source->seek(1.f);
        CHECK(f.clock->currentTime() != 1.f);
        f.clock->seek(1.f);
        f.clock->processFrame();
        CHECK_EQ(1.f, f.clock->currentTime());
    }
}

TEST_CASE("Decoupling: backward playback over zero boundary") {
    DecouplingFixture f;
    f.useRangeLimitedSource();
    f.clock->seek(-0.3f);
    f.clock->setRate(-1.f);
    f.clock->start();
    f.clock->processFrame();
    int guard = 0;
    while (f.source->isRunning() && ++guard < 10000) {
        f.realTime.time += 0.01f;
        f.clock->processFrame();
        CHECK_NEAR(f.source->currentTime(), f.clock->currentTime(), 0.03f);
    }
    CHECK(!f.source->isRunning());
    float time = f.clock->currentTime();
    guard = 0;
    while (f.clock->currentTime() > -0.5f && ++guard < 10000) {
        f.realTime.time += 0.01f;
        CHECK(!f.source->isRunning());
        CHECK(f.clock->currentTime() <= time);
        time = f.clock->currentTime();
        f.clock->processFrame();
    }
    CHECK(guard < 10000);
}

TEST_CASE("Decoupling: forward playback over zero boundary, then stop/start") {
    DecouplingFixture f;
    f.useRangeLimitedSource();
    f.clock->seek(-0.3f);
    f.clock->start();
    f.clock->processFrame();
    float time = f.clock->currentTime();
    int guard = 0;
    while (f.clock->currentTime() < 0 && ++guard < 10000) {
        f.realTime.time += 0.01f;
        CHECK(!f.source->isRunning());
        CHECK(f.clock->currentTime() >= time);
        time = f.clock->currentTime();
        f.clock->processFrame();
    }
    CHECK_NEAR(f.clock->currentTime(), f.source->currentTime(), 0.03f);
    CHECK(f.source->isRunning());
    f.clock->stop();
    f.clock->processFrame();
    CHECK(!f.clock->isRunning());
    CHECK(!f.source->isRunning());
    f.clock->start();
    f.clock->processFrame();
    CHECK(f.clock->isRunning());
    CHECK(f.source->isRunning());
}

TEST_CASE("Decoupling: forward playback over length boundary") {
    DecouplingFixture f;
    f.useRangeLimitedSource(10.f);
    f.clock->seek(9.8f);
    f.clock->start();
    f.clock->processFrame();
    float time = f.clock->currentTime();
    const float tolerance = 0.03f;
    int guard = 0;
    while (f.clock->currentTime() < 10.f - tolerance && ++guard < 10000) {
        f.realTime.time += 0.01f;
        CHECK(f.source->isRunning());
        CHECK_NEAR(f.clock->currentTime(), f.source->currentTime(), tolerance);
        CHECK(f.clock->currentTime() >= time);
        time = f.clock->currentTime();
        f.clock->processFrame();
    }
    guard = 0;
    while (f.source->isRunning() && ++guard < 10000) {
        f.realTime.time += 0.01f;
        f.clock->processFrame();
    }
    CHECK(!f.source->isRunning());
    CHECK(f.clock->currentTime() <= 10.1f);
    guard = 0;
    while (f.clock->currentTime() < 10.2f && ++guard < 10000) {
        f.realTime.time += 0.01f;
        CHECK(f.clock->isRunning());
        CHECK(f.clock->currentTime() >= time);
        time = f.clock->currentTime();
        f.clock->processFrame();
    }
    CHECK(!f.source->isRunning());
}

TEST_CASE("Decoupling: source changes after seek failure / pending restart") {
    {
        DecouplingFixture f;
        dynamic_cast<TestClockWithRange*>(f.source.get())->maxTime = 0.1f;
        f.clock->seek(1.f);
        CHECK(!f.source->isRunning());
        TestClockWithRange second;
        f.clock->changeSource(&second);
        f.clock->start();
        CHECK(second.isRunning());
    }
    {
        DecouplingFixture f;
        f.clock->seek(-10.f);
        f.clock->processFrame();
        TestClock second;
        f.clock->changeSource(&second);
        f.clock->processFrame();
        CHECK(!second.isRunning());
    }
}

TEST_CASE("Decoupling: start from negative time increments correctly") {
    for (bool seekBeforeStart : {true, false}) {
        DecouplingFixture f;
        f.realTime.time += 0.5f;
        if (seekBeforeStart) {
            f.clock->seek(-0.3f);
            f.clock->start();
        } else {
            f.clock->start();
            f.clock->seek(-0.3f);
        }
        f.clock->processFrame();
        CHECK(!f.source->isRunning());
        CHECK_EQ(0.f, f.source->currentTime());
        const float time = f.clock->currentTime();
        CHECK(f.clock->isRunning());
        CHECK(f.clock->currentTime() < 0);
        f.realTime.time += 0.1f;
        f.clock->processFrame();
        CHECK(f.clock->currentTime() < 0);
        CHECK(f.clock->currentTime() > time);
    }
}

TEST_CASE("Decoupling: no decoupled drift") {
    for (float rate : {0.0001f, 0.001f, 0.01f, 0.05f}) {
        DecouplingFixture f;
        StopwatchClock stopwatch(false, f.realTime.nanos());
        f.clock->start();
        stopwatch.start();
        f.clock->seek(-0.1f);
        stopwatch.seek(-0.1f);
        f.clock->processFrame();
        int guard = 0;
        while (f.clock->currentTime() < 0 && ++guard < 100000) {
            f.realTime.time += rate;
            f.clock->processFrame();
            CHECK_NEAR(stopwatch.currentTime(), f.clock->currentTime(), 1e-3f);
        }
    }
}

// --- InterpolatingFramedClockTest.kt -------------------------------------------------------------

namespace {
struct InterpolatingFixture {
    TestClock source;
    TestClock realTime;
    std::unique_ptr<InterpolatingFramedClock> clock;
    InterpolatingFixture() {
        realTime.start();
        clock = std::make_unique<InterpolatingFramedClock>(nullptr, &realTime);
        clock->changeSource(&source);
    }
};
} // namespace

TEST_CASE("Interpolating: never interpolates backwards") {
    InterpolatingFixture f;
    auto& c = *f.clock;
    CHECK_EQ(f.source.currentTime(), c.currentTime());
    f.source.start();
    c.processFrame();

    float lastValue = c.currentTime();
    for (int i = 0; i <= 100; ++i) {
        c.processFrame();
        CHECK(c.currentTime() >= lastValue);
        CHECK(c.currentTime() >= f.source.currentTime());
        f.realTime.time += c.allowableErrorSeconds / 2;
        lastValue = c.currentTime();
    }

    int interpolatedCount = 0;
    lastValue = c.currentTime();
    for (int i = 0; i <= 100; ++i) {
        const float elapsed = c.allowableErrorSeconds / 2 + 0.005f;
        f.source.time += elapsed;
        f.realTime.time += elapsed;
        c.processFrame();
        CHECK(c.currentTime() >= lastValue);
        CHECK(std::fabs(c.currentTime() - f.source.currentTime()) <= c.allowableErrorSeconds);
        if (c.isInterpolating()) ++interpolatedCount;
        lastValue = c.currentTime();
    }
    CHECK(interpolatedCount > 10);
}

TEST_CASE("Interpolating: source change transfers value (adjustable and not)") {
    {
        InterpolatingFixture f;
        f.source.seek(256.f);
        TestClock second;
        second.time = 128.f;
        f.clock->processFrame();
        CHECK_EQ(256.f, f.clock->currentTime());
        f.clock->changeSource(&second);
        f.clock->processFrame();
        CHECK_EQ(128.f, f.clock->currentTime());
    }
    {
        InterpolatingFixture f;
        f.source.seek(256.f);
        TestNonAdjustableClock second;
        second.time = 128.f;
        f.clock->processFrame();
        f.clock->changeSource(&second);
        f.clock->processFrame();
        CHECK_EQ(128.f, f.clock->currentTime());
    }
}

TEST_CASE("Interpolating: never backwards on failure, can seek forwards") {
    for (int variant = 0; variant < 2; ++variant) {
        InterpolatingFixture f;
        auto& c = *f.clock;
        const float sleep = 0.02f;
        float lastValue = c.currentTime();
        f.source.start();
        int interpolatedCount = 0;
        for (int i = 0; i < 200; ++i) {
            f.source.clockRate += static_cast<float>(i * 10);
            if (variant == 1 && i == 100) {
                f.source.time += c.allowableErrorSeconds * 10 * f.source.clockRate;
                f.realTime.time += sleep;
                c.processFrame();
                CHECK(!c.isInterpolating());
                CHECK_EQ(f.source.currentTime(), c.currentTime());
            } else {
                if (variant == 1 || i < 100) f.source.time += sleep * f.source.clockRate;
                f.realTime.time += sleep;
                c.processFrame();
            }
            if (c.isInterpolating()) ++interpolatedCount;
            CHECK(c.currentTime() >= lastValue);
            CHECK(std::fabs(c.currentTime() - f.source.currentTime()) <= c.allowableErrorSeconds * f.source.clockRate);
            lastValue = c.currentTime();
        }
        CHECK(interpolatedCount > 10);
    }
}

TEST_CASE("Interpolating: can seek backwards; stopped-then-seeked") {
    {
        InterpolatingFixture f;
        f.source.start();
        f.clock->processFrame();
        f.source.seek(10.f);
        f.clock->processFrame();
        CHECK_EQ(10.f, f.clock->currentTime());
        f.source.seek(0.f);
        f.clock->processFrame();
        CHECK_EQ(0.f, f.clock->currentTime());
    }
    {
        InterpolatingFixture f;
        auto& c = *f.clock;
        c.allowableErrorSeconds = 100.f;
        f.source.start();
        int guard = 0;
        while (!c.isInterpolating() && ++guard < 1000) {
            f.source.time += 0.01f;
            f.realTime.time += 0.01f;
            c.processFrame();
        }
        f.source.stop();
        f.source.seek(-10.f);
        c.processFrame();
        CHECK(!c.isInterpolating());
        CHECK_NEAR(-10.f, c.currentTime(), 0.1f);
        CHECK_NEAR(-10.f, c.elapsedFrameTime(), 0.1f);
        f.source.start();
        c.processFrame();
        CHECK_NEAR(-10.f, c.currentTime(), 0.1f);
        CHECK_NEAR(0.f, c.elapsedFrameTime(), 0.1f);
    }
}

TEST_CASE("Interpolating: stays within bounds") {
    InterpolatingFixture f;
    auto& c = *f.clock;
    f.source.start();
    for (int i = 0; i <= 100; ++i) {
        f.source.time += 0.02f;
        f.realTime.time += 0.02f;
        c.processFrame();
        c.changeSource(&f.source);  // no-op
        CHECK(precision::almostEquals(c.currentTime(), f.source.currentTime(), c.allowableErrorSeconds));
    }
    f.source.stop();
    c.processFrame();
    CHECK(!c.isRunning());
    CHECK_NEAR(c.currentTime(), f.source.currentTime(), c.allowableErrorSeconds);
}

TEST_CASE("Interpolating: no interpolation drift") {
    for (float rate : {0.0001f, 0.001f, 0.01f, 0.05f}) {
        InterpolatingFixture f;
        StopwatchClock stopwatch(false, f.realTime.nanos());
        f.clock->changeSource(&stopwatch);
        f.source.start();
        stopwatch.start();
        int guard = 0;
        while (f.clock->currentTime() <= 1.f && ++guard < 100000) {
            f.realTime.time += rate;
            f.clock->processFrame();
            CHECK_NEAR(stopwatch.currentTime(), f.clock->currentTime(), 1e-3f);
        }
    }
}

// --- GameplayFrameStabilityClockTest.kt ------------------------------------------------------------

namespace {

class FakeReferenceClock final : public IGameplayClock {
public:
    float time = 0.f;
    float clockRate = 1.f;
    bool running = true;
    float currentTime() const override { return time; }
    float rate() const override { return clockRate; }
    void setRate(float r) override { clockRate = r; }
    bool isRunning() const override { return running; }
    float elapsedFrameTime() const override { return 0.f; }
    float framesPerSecond() const override { return 0.f; }
    float userGlobalOffset() const override { return 0.f; }
    void setUserGlobalOffset(float) override {}
    float userBeatmapOffset() const override { return 0.f; }
    void setUserBeatmapOffset(float) override {}
    float totalAppliedOffset() const override { return 0.f; }
    IClock* source() const override { return const_cast<FakeReferenceClock*>(this); }
    void processFrame() override {}
    void reset() override { time = 0.f; }
    void start() override { running = true; }
    void stop() override { running = false; }
    bool seek(float position) override {
        time = position;
        return true;
    }
    void resetSpeedAdjustments() override { clockRate = 1.f; }
    void changeSource(IClock*) override {}
};

constexpr float FRAME = 1.f / 60;
constexpr float RATE_FRAME = 1.5f / 60;
constexpr int MAX_FROZEN_FRAMES = 5;

struct StabilityFixture {
    int64_t wallNanos = 1000000000LL;
    float bassTime = 0.f;
    FakeReferenceClock reference;
    std::unique_ptr<GameplayFrameStabilityClock> clock;

    StabilityFixture() {
        clock = std::make_unique<GameplayFrameStabilityClock>(reference, [this] { return wallNanos; });
        clock->processFrame();
    }
    void frame(float elapsed) {
        wallNanos += static_cast<int64_t>(elapsed * 1e9f);
        bassTime += elapsed;
        reference.time = bassTime;
        clock->processFrame();
    }
    void frameAtRate(float elapsed) {
        wallNanos += static_cast<int64_t>(elapsed * 1e9f);
        bassTime += elapsed * reference.clockRate;
        reference.time = bassTime;
        clock->processFrame();
    }
    bool tracksBass(float frameTime = FRAME) const { return std::fabs(clock->currentTime() - bassTime) <= frameTime + 1e-4f; }
};

} // namespace

TEST_CASE("FrameStability: 800 ms stall recovers within a few frames") {
    StabilityFixture f;
    for (int i = 0; i < 60; ++i) f.frame(FRAME);
    CHECK(f.tracksBass());
    f.frame(0.8f);
    for (int i = 0; i < 5; ++i) f.frame(FRAME);
    CHECK(f.tracksBass());
    float previous = f.clock->currentTime();
    for (int i = 0; i < 30; ++i) {
        f.frame(FRAME);
        CHECK(f.clock->currentTime() > previous);
        CHECK(f.tracksBass());
        previous = f.clock->currentTime();
    }
}

TEST_CASE("FrameStability: persistent BASS lead re-syncs within bounded frames") {
    StabilityFixture f;
    for (int i = 0; i < 60; ++i) f.frame(FRAME);
    f.bassTime += 0.77f;
    f.frame(FRAME);
    int frozen = 0;
    for (int i = 0; i < MAX_FROZEN_FRAMES + 1; ++i) {
        const float before = f.clock->currentTime();
        f.frame(FRAME);
        if (f.clock->currentTime() == before) frozen++;
    }
    CHECK(frozen <= MAX_FROZEN_FRAMES);
    CHECK(f.tracksBass());
    for (int i = 0; i < 30; ++i) {
        const float before = f.clock->currentTime();
        f.frame(FRAME);
        CHECK(f.clock->currentTime() > before);
        CHECK(f.tracksBass());
    }
}

TEST_CASE("FrameStability: single bogus BASS value is ignored") {
    StabilityFixture f;
    for (int i = 0; i < 60; ++i) f.frame(FRAME);
    f.bassTime += FRAME;
    f.wallNanos += static_cast<int64_t>(FRAME * 1e9f);
    f.reference.time = f.bassTime + 2.f;
    float previous = f.clock->currentTime();
    f.clock->processFrame();
    CHECK(f.clock->currentTime() - previous < 0.1f);
    previous = f.clock->currentTime();
    for (int i = 0; i < 30; ++i) {
        f.frame(FRAME);
        const float step = f.clock->currentTime() - previous;
        CHECK(step < 0.1f);
        if (i == 0) CHECK(step >= 0.f);
        else CHECK(step > 0.f);
        previous = f.clock->currentTime();
    }
    CHECK(f.tracksBass());
}

TEST_CASE("FrameStability: persistent BASS lag never jumps backward") {
    StabilityFixture f;
    for (int i = 0; i < 60; ++i) f.frame(FRAME);
    f.bassTime -= 0.8f;
    float previous = f.clock->currentTime();
    for (int i = 0; i < 60; ++i) {
        f.frame(FRAME);
        const float step = f.clock->currentTime() - previous;
        CHECK(step >= -FRAME - 1e-4f);
        previous = f.clock->currentTime();
    }
    CHECK(f.tracksBass());
}

TEST_CASE("FrameStability: stall during lead-in stops at gameplay start") {
    StabilityFixture f;
    f.clock->gameplayStartTime = 5.f;
    for (int i = 0; i < 240; ++i) f.frame(FRAME);
    CHECK(f.clock->currentTime() < 5.f);
    f.frame(2.f);
    CHECK_NEAR(5.f, f.clock->currentTime(), 1e-4f);
    f.frame(FRAME);
    f.frame(FRAME);
    CHECK(f.tracksBass());
}

TEST_CASE("FrameStability: stale BASS after a stall at high rate re-syncs via consistent reference") {
    StabilityFixture f;
    f.reference.clockRate = 1.5f;
    for (int i = 0; i < 60; ++i) f.frameAtRate(FRAME);
    CHECK(f.tracksBass(RATE_FRAME));
    f.wallNanos += static_cast<int64_t>(0.4f * 1e9f);
    const float stale = f.bassTime;
    f.bassTime += 0.4f * 1.5f;
    f.reference.time = stale;
    f.clock->processFrame();
    f.frameAtRate(FRAME);
    CHECK(f.tracksBass(RATE_FRAME));
    float previous = f.clock->currentTime();
    for (int i = 0; i < 30; ++i) {
        f.frameAtRate(FRAME);
        CHECK(f.clock->currentTime() > previous);
        CHECK(f.tracksBass(RATE_FRAME));
        previous = f.clock->currentTime();
    }
}

TEST_CASE("FrameStability: normal playback unchanged") {
    StabilityFixture f;
    float previous = f.clock->currentTime();
    for (int i = 0; i < 300; ++i) {
        f.frame(FRAME);
        CHECK(f.clock->currentTime() > previous);
        CHECK(f.tracksBass());
        CHECK(!f.clock->requiresCatchUp());
        previous = f.clock->currentTime();
    }
}

TEST_CASE("FrameStability (Vita): at 30 fps the playfield keeps up with the music") {
    // Upstream's one-60-fps-frame step made the clock advance half as fast as the music at 30 fps.
    StabilityFixture f;
    f.clock->gameplayStartTime = 0.f;
    float worst = 0;
    for (int i = 0; i < 300; ++i) {
        f.frame(1.f / 30);
        if (i > 2) worst = std::max(worst, std::fabs(f.clock->currentTime() - f.bassTime));
    }
    CHECK(worst < 1e-3f);
    // Uneven frames (20-40 fps) too.
    for (int i = 0; i < 300; ++i) {
        f.frame(i % 2 ? 0.025f : 0.05f);
        CHECK(std::fabs(f.clock->currentTime() - f.bassTime) < 1e-3f);
    }
}

// --- Composite (no Kotlin test) -------------------------------------------------------------------

TEST_CASE("FramedBeatmapClock: offsets and seeking in beatmap time") {
    TestClock realTime;
    TestClock track;
    FramedBeatmapClock clock(true, true, &track);
    clock.setUserBeatmapOffset(0.05f);
    clock.processFrame();
    CHECK_NEAR(0.05, clock.currentTime(), 1e-6);
    CHECK_NEAR(0.05, clock.totalAppliedOffset(), 1e-6);

    // Seeking to beatmap time 2 s puts the track at 1.95 s.
    clock.seek(2.f);
    CHECK_NEAR(1.95, track.currentTime(), 1e-6);
    CHECK_NEAR(2.0, clock.currentTime(), 1e-6);

    // Upstream quirk: the global offset is applied unscaled to currentTime, but rate-scaled for seeks.
    clock.setRate(1.5f);
    clock.setUserGlobalOffset(0.02f);
    clock.processFrame();
    CHECK_NEAR(0.02 * 1.5 + 0.05, clock.totalAppliedOffset(), 1e-6);
    CHECK_NEAR(1.95 + 0.02 + 0.05, clock.currentTime(), 1e-5);
}
