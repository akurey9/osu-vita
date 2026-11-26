#pragma once
// Port of com.rian.andengine.timing: Stopwatch, StopwatchClock, FramedClock,
// OffsetClock, FramedOffsetClock, OffsetCorrectionClock, ManualClock,
// ManualFramedClock, DecouplingFramedClock, InterpolatingFramedClock and
// ThrottledFrameClock.
//
// Ownership: a clock's source is a non-owning pointer. When Kotlin would
// create a default source (`source ?: StopwatchClock(true)`) the clock owns it.

#include <functional>
#include <memory>
#include <optional>

#include "odv/platform/IClock.h"

namespace odv {

using NanoSource = std::function<int64_t()>;

class Stopwatch {
public:
    explicit Stopwatch(NanoSource source = nanoTime);
    virtual ~Stopwatch() = default;

    bool stopwatchRunning() const { return running_; }
    virtual void startStopwatch();
    virtual void stopStopwatch();
    virtual void resetStopwatch();
    virtual void restart();
    float elapsedSeconds() const;

private:
    NanoSource source_;
    bool running_ = false;
    int64_t elapsedNanos_ = 0;
    int64_t startTime_ = 0;
};

class StopwatchClock : public Stopwatch, public virtual IAdjustableClock {
public:
    explicit StopwatchClock(bool start = false, NanoSource source = nanoTime);

    float currentTime() const override { return stopwatchCurrentTime() + seekOffset_; }
    float rate() const override { return rate_; }
    bool isRunning() const override { return stopwatchRunning(); }

    void setRate(float value) override;
    void reset() override;
    void start() override { startStopwatch(); }
    void stop() override { stopStopwatch(); }
    void restart() override;
    void resetSpeedAdjustments() override { setRate(1.f); }
    bool seek(float position) override;

private:
    float seekOffset_ = 0.f;
    float rateChangeUsed_ = 0.f;
    float rateChangeAccumulated_ = 0.f;
    float rate_ = 1.f;

    float stopwatchCurrentTime() const { return (elapsedSeconds() - rateChangeUsed_) * rate_ + rateChangeAccumulated_; }
};

class FramedClock : public virtual IFrameBasedClock, public virtual ISourceChangeableClock {
public:
    explicit FramedClock(IClock* source = nullptr, bool processSource = true);

    IClock* source() const override { return source_; }
    void changeSource(IClock* source) override;

    float currentTime() const override { return currentTime_; }
    float rate() const override { return source_->rate(); }
    bool isRunning() const override { return source_->isRunning(); }
    float elapsedFrameTime() const override { return currentTime() - lastFrameTime_; }
    float framesPerSecond() const override { return framesPerSecond_; }
    float jitter() const { return jitter_; }
    void processFrame() override;

protected:
    float currentTime_ = 0.f;  // the raw value behind currentTime() (Kotlin's backing field)
    float lastFrameTime_ = 0.f;
    float sourceTime() const { return source_->currentTime(); }
    virtual void updateTime();
    void performBookkeeping(float delta);

private:
    IClock* source_ = nullptr;
    std::unique_ptr<IClock> ownedSource_;
    bool processSource_;
    float betweenFrameTimes_[128] = {};
    int totalFramesProcessed_ = 0;
    float framesPerSecond_ = 0.f;
    float jitter_ = 0.f;
    float timeUntilNextCalculation_ = 0.f;
    float timeSinceLastCalculation_ = 0.f;
    int framesSinceLastCalculation_ = 0;
    static constexpr float kFpsCalculationInterval = 0.25f;
};

class OffsetClock : public virtual IClock {
public:
    explicit OffsetClock(IClock* source) : source_(source) {}
    float offset = 0.f;
    float currentTime() const override { return source_->currentTime() + offset; }
    float rate() const override { return source_->rate(); }
    bool isRunning() const override { return source_->isRunning(); }

protected:
    IClock* source_;
};

class FramedOffsetClock : public FramedClock {
public:
    explicit FramedOffsetClock(IClock* source, bool processSource = true) : FramedClock(source, processSource) {}

    // Kotlin's open `offset` property; currentTime reads it virtually.
    virtual float offset() const { return offsetField_; }
    virtual void setOffset(float value) {
        lastFrameTime_ += value - offsetField_;
        offsetField_ = value;
    }
    float currentTime() const override { return currentTime_ + offset(); }

protected:
    float offsetField_ = 0.f;
};

// UPSTREAM QUIRK (kept for parity): FramedOffsetClock.currentTime reads the
// virtual `offset`, which OffsetCorrectionClock overrides with the *unscaled*
// offset, so the rate-adjusted value only affects lastFrameTime and
// rateAdjustedOffset (used when seeking). At rate 1 the two agree.
class OffsetCorrectionClock : public FramedOffsetClock {
public:
    explicit OffsetCorrectionClock(IClock* source) : FramedOffsetClock(source) {}

    float offset() const override { return rawOffset_; }
    void setOffset(float value) override;
    float rateAdjustedOffset() const { return offsetField_; }
    void processFrame() override;

private:
    float rawOffset_ = 0.f;
    void updateOffset() { FramedOffsetClock::setOffset(rawOffset_ * rate()); }
};

class ManualClock : public virtual IClock {
public:
    float time = 0.f;
    float clockRate = 1.f;
    bool running = false;
    float currentTime() const override { return time; }
    float rate() const override { return clockRate; }
    bool isRunning() const override { return running; }
};

class ManualFramedClock : public virtual IFrameBasedClock {
public:
    float time = 0.f;
    float clockRate = 1.f;
    float elapsed = 0.f;
    float fps = 0.f;
    bool running = false;
    float currentTime() const override { return time; }
    float rate() const override { return clockRate; }
    bool isRunning() const override { return running; }
    float elapsedFrameTime() const override { return elapsed; }
    float framesPerSecond() const override { return fps; }
    void processFrame() override {}
};

class DecouplingFramedClock : public virtual ISourceChangeableClock,
                              public virtual IAdjustableClock,
                              public virtual IFrameBasedClock {
public:
    explicit DecouplingFramedClock(IClock* source = nullptr, IClock* realtimeReference = nullptr);

    bool allowDecoupling = true;

    bool isRunning() const override { return isRunning_; }
    float currentTime() const override { return currentTime_; }
    float elapsedFrameTime() const override { return elapsedFrameTime_; }
    float framesPerSecond() const override { return 0.f; }
    void processFrame() override;

    IClock* source() const override { return source_; }
    void changeSource(IClock* source) override;  // throws std::invalid_argument if not adjustable

    void reset() override;
    void start() override;
    void stop() override;
    bool seek(float position) override;
    void resetSpeedAdjustments() override { adjustableSource_->resetSpeedAdjustments(); }
    float rate() const override { return adjustableSource_->rate(); }
    void setRate(float value) override { adjustableSource_->setRate(value); }

private:
    bool isRunning_ = false;
    float currentTime_ = 0.f;
    float elapsedFrameTime_ = 0.f;
    bool shouldBeRunning_ = false;
    float internalTime_ = 0.f;
    std::optional<float> lastReferenceTime_;
    bool lastSeekFailed_ = false;
    bool pendingSourceRestartAfterNegativeSeek_ = false;

    IClock* realtimeReference_;
    std::unique_ptr<IClock> ownedReference_;
    IClock* source_ = nullptr;
    IAdjustableClock* adjustableSource_ = nullptr;
    std::unique_ptr<IClock> ownedSource_;
};

class InterpolatingFramedClock : public virtual IFrameBasedClock, public virtual ISourceChangeableClock {
public:
    explicit InterpolatingFramedClock(IFrameBasedClock* source = nullptr, IClock* realTimeSource = nullptr);

    float allowableErrorSeconds = 2.f / 60;
    float driftRecoveryHalfLife = 0.05f;

    bool isInterpolating() const { return isInterpolating_; }
    float drift() const { return currentTime_ - framedSource_->currentTime(); }

    float rate() const override { return framedSource_->rate(); }
    bool isRunning() const override { return isRunning_; }
    float elapsedFrameTime() const override { return elapsedFrameTime_; }
    float currentTime() const override { return currentTime_; }
    float framesPerSecond() const override { return 0.f; }
    void processFrame() override;

    IClock* source() const override { return source_; }
    void changeSource(IClock* source) override;

private:
    bool isInterpolating_ = false;
    bool isRunning_ = false;
    float elapsedFrameTime_ = 0.f;
    float currentTime_ = 0.f;
    float internalTime_ = 0.f;

    IClock* source_ = nullptr;
    IFrameBasedClock* framedSource_ = nullptr;
    std::unique_ptr<IClock> ownedSource_;
    std::unique_ptr<IFrameBasedClock> ownedFramedSource_;

    IFrameBasedClock* realTimeClock_ = nullptr;
    std::unique_ptr<IClock> ownedRealTimeSource_;
    std::unique_ptr<IFrameBasedClock> ownedRealTimeFramed_;
};

class ThrottledFrameClock : public FramedClock {
public:
    using SleepFunction = std::function<void(int64_t nanos)>;
    explicit ThrottledFrameClock(SleepFunction sleep = nullptr);

    float maximumUpdateHz = 1000.f;
    bool throttling = true;
    float timeSlept() const { return timeSlept_; }
    void processFrame() override;

private:
    SleepFunction sleep_;
    float timeSlept_ = 0.f;
    float accumulatedSleepError_ = 0.f;
    void throttle();
    float sleepAndUpdateCurrent(float seconds);
};

// Interpolation.dampContinuously.
float dampContinuously(float current, float target, float halfTime, float elapsedTime);

} // namespace odv
