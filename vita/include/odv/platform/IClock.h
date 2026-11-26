#pragma once
// Clock interfaces, mirroring com.rian.andengine.timing (IClock,
// IFrameBasedClock, IAdjustableClock, ISourceChangeableClock).
//
// Times are SECONDS as float, exactly as in Kotlin. planned doubles
// here; switched to float because gameplay reads these values and the
// clock logic (frame-stability thresholds, drift damping) must round the same
// way as on Android.

#include <cstdint>

namespace odv {

struct FrameTimeInfo {
    float elapsed = 0.f;  // elapsed time during the last frame
    float current = 0.f;  // begin time of this frame
};

class IClock {
public:
    virtual ~IClock() = default;
    virtual float currentTime() const = 0;
    virtual float rate() const = 0;
    virtual bool isRunning() const = 0;
};

class IFrameBasedClock : public virtual IClock {
public:
    virtual float elapsedFrameTime() const = 0;
    virtual float framesPerSecond() const = 0;
    virtual void processFrame() = 0;
    virtual FrameTimeInfo timeInfo() const { return {elapsedFrameTime(), currentTime()}; }
};

class IAdjustableClock : public virtual IClock {
public:
    virtual void reset() = 0;
    virtual void start() = 0;
    virtual void stop() = 0;
    virtual bool seek(float position) = 0;
    virtual void setRate(float rate) = 0;
    virtual void resetSpeedAdjustments() = 0;
};

class ISourceChangeableClock : public virtual IClock {
public:
    virtual IClock* source() const = 0;
    // nullptr: use a fresh, running StopwatchClock (as Kotlin's `source ?: StopwatchClock(true)`).
    virtual void changeSource(IClock* source) = 0;
};

// Monotonic time in nanoseconds (System.nanoTime). Defaults to
// std::chrono::steady_clock; the Vita entry point installs
// sceKernelGetProcessTimeWide.
int64_t nanoTime();
void setNanoTimeSource(int64_t (*source)());

} // namespace odv
