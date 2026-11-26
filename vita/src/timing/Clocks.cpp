#include "timing/Clocks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>

namespace odv {

// ---------------------------------------------------------------------------
// nanoTime
// ---------------------------------------------------------------------------

namespace {
int64_t steadyNanos() {
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
int64_t (*gNanoSource)() = steadyNanos;

// `as? IFrameBasedClock`. A free function, so MSVC does not flag casts made in constructors (C4436).
IFrameBasedClock* asFrameBased(IClock* c) { return dynamic_cast<IFrameBasedClock*>(c); }

// Kotlin's sign(Float): -1, 0 or 1 (NaN stays NaN).
float signF(float v) { return v > 0 ? 1.f : v < 0 ? -1.f : v; }
} // namespace

int64_t nanoTime() { return gNanoSource(); }
void setNanoTimeSource(int64_t (*source)()) { gNanoSource = source ? source : steadyNanos; }

float dampContinuously(float current, float target, float halfTime, float elapsedTime) {
    // damp(current, target, 0.5f, elapsed / halfTime) = linear(start, end, 1 - base.pow(exponent));
    // Float.pow goes through Math.pow(double, double).
    const float exponent = elapsedTime / halfTime;
    const float amount = 1 - static_cast<float>(std::pow(0.5, static_cast<double>(exponent)));
    return current + (target - current) * amount;
}

// ---------------------------------------------------------------------------
// Stopwatch / StopwatchClock
// ---------------------------------------------------------------------------

Stopwatch::Stopwatch(NanoSource source) : source_(std::move(source)) {}

void Stopwatch::startStopwatch() {
    if (!running_) {
        startTime_ = source_();
        running_ = true;
    }
}

void Stopwatch::stopStopwatch() {
    if (running_) {
        elapsedNanos_ += source_() - startTime_;
        running_ = false;
    }
}

void Stopwatch::resetStopwatch() {
    elapsedNanos_ = 0;
    running_ = false;
}

void Stopwatch::restart() {
    resetStopwatch();
    startStopwatch();
}

float Stopwatch::elapsedSeconds() const {
    const int64_t current = running_ ? elapsedNanos_ + (source_() - startTime_) : elapsedNanos_;
    return static_cast<float>(current) / 1e9f;
}

StopwatchClock::StopwatchClock(bool start, NanoSource source) : Stopwatch(std::move(source)) {
    if (start) startStopwatch();
}

void StopwatchClock::setRate(float value) {
    if (rate_ == value) return;
    const float seconds = elapsedSeconds();
    rateChangeAccumulated_ += (seconds - rateChangeUsed_) * rate_;
    rateChangeUsed_ = seconds;
    rate_ = value;
}

void StopwatchClock::reset() {
    rateChangeAccumulated_ = 0.f;
    rateChangeUsed_ = 0.f;
    seekOffset_ = 0.f;
    resetStopwatch();
}

void StopwatchClock::restart() {
    rateChangeAccumulated_ = 0.f;
    rateChangeUsed_ = 0.f;
    seekOffset_ = 0.f;
    Stopwatch::restart();
}

bool StopwatchClock::seek(float position) {
    seekOffset_ = position - stopwatchCurrentTime();
    return true;
}

// ---------------------------------------------------------------------------
// FramedClock and offset clocks
// ---------------------------------------------------------------------------

FramedClock::FramedClock(IClock* source, bool processSource) : processSource_(processSource) { changeSource(source); }

void FramedClock::changeSource(IClock* source) {
    if (source) {
        source_ = source;
        ownedSource_.reset();
    } else {
        ownedSource_ = std::make_unique<StopwatchClock>(true);
        source_ = ownedSource_.get();
    }
    currentTime_ = source_->currentTime();
    lastFrameTime_ = currentTime();
    totalFramesProcessed_ = 0;
    std::fill(std::begin(betweenFrameTimes_), std::end(betweenFrameTimes_), 0.f);
    timeUntilNextCalculation_ = kFpsCalculationInterval;
    timeSinceLastCalculation_ = 0.f;
    framesSinceLastCalculation_ = 0;
}

void FramedClock::processFrame() {
    updateTime();
    performBookkeeping(elapsedFrameTime());
}

void FramedClock::updateTime() {
    if (processSource_) {
        if (auto* framed = asFrameBased(source_)) framed->processFrame();
    }
    lastFrameTime_ = currentTime();
    currentTime_ = sourceTime();
}

void FramedClock::performBookkeeping(float delta) {
    betweenFrameTimes_[totalFramesProcessed_ % 128] = delta;
    ++totalFramesProcessed_;
    ++framesSinceLastCalculation_;
    timeUntilNextCalculation_ -= delta;
    timeSinceLastCalculation_ += delta;

    if (timeUntilNextCalculation_ <= 0) {
        timeUntilNextCalculation_ += kFpsCalculationInterval;

        if (framesSinceLastCalculation_ == 0 || timeSinceLastCalculation_ <= 0.f) {
            framesPerSecond_ = 0.f;
            jitter_ = 0.f;
        } else {
            framesPerSecond_ = std::ceil(static_cast<float>(framesSinceLastCalculation_) / timeSinceLastCalculation_);
            float sum = 0.f, sumOfSquares = 0.f;
            const int sampleCount = std::min(totalFramesProcessed_, 128);
            for (int i = 0; i < sampleCount; ++i) {
                const float v = betweenFrameTimes_[i];
                sum += v;
                sumOfSquares += v * v;
            }
            const float average = sum / static_cast<float>(sampleCount);
            const float variance = sumOfSquares / static_cast<float>(sampleCount) - average * average;
            jitter_ = static_cast<float>(std::sqrt(static_cast<double>(std::max(0.f, variance))));
        }

        timeSinceLastCalculation_ = 0.f;
        framesSinceLastCalculation_ = 0;
    }
}

void OffsetCorrectionClock::setOffset(float value) {
    if (rawOffset_ == value) return;
    rawOffset_ = value;
    updateOffset();
}

void OffsetCorrectionClock::processFrame() {
    FramedOffsetClock::processFrame();
    updateOffset();
}

// ---------------------------------------------------------------------------
// DecouplingFramedClock
// ---------------------------------------------------------------------------

DecouplingFramedClock::DecouplingFramedClock(IClock* source, IClock* realtimeReference) {
    if (realtimeReference) {
        realtimeReference_ = realtimeReference;
    } else {
        ownedReference_ = std::make_unique<StopwatchClock>(true);
        realtimeReference_ = ownedReference_.get();
    }
    changeSource(source);
}

void DecouplingFramedClock::processFrame() {
    const float lastTime = currentTime_;

    if (auto* framed = asFrameBased(source_)) framed->processFrame();
    if (auto* framed = asFrameBased(realtimeReference_)) framed->processFrame();

    const float referenceTime = realtimeReference_->currentTime();

    // Kotlin's try/finally: every path below ends here.
    auto finish = [&] {
        isRunning_ = shouldBeRunning_;
        lastReferenceTime_ = referenceTime;
        currentTime_ = internalTime_;
        elapsedFrameTime_ = currentTime_ - lastTime;
    };

    // If the source is running, there is never a need for any decoupling logic.
    if (source_->isRunning()) {
        internalTime_ = source_->currentTime();
        shouldBeRunning_ = true;
        return finish();
    }

    // Not allowed to decouple: pass the source time through.
    if (!allowDecoupling) {
        internalTime_ = source_->currentTime();
        shouldBeRunning_ = false;
        return finish();
    }

    if (!shouldBeRunning_) return finish();

    // Time can only be tracked from the second frame, which has an elapsed reference.
    if (!lastReferenceTime_) return finish();

    const float elapsedReferenceTime = (referenceTime - *lastReferenceTime_) * rate();
    internalTime_ += elapsedReferenceTime;

    // When crossing into positive time, try to start and use the source clock.
    if (pendingSourceRestartAfterNegativeSeek_ && internalTime_ >= 0) {
        pendingSourceRestartAfterNegativeSeek_ = false;
        lastSeekFailed_ = !adjustableSource_->seek(internalTime_);
        if (!lastSeekFailed_) adjustableSource_->start();
        // The source's time is used from the next frame; the decoupled time is likely more accurate now.
    }
    finish();
}

void DecouplingFramedClock::changeSource(IClock* source) {
    std::unique_ptr<IClock> created;
    if (!source) {
        created = std::make_unique<StopwatchClock>(true);
        source = created.get();
    }
    auto* adjustable = dynamic_cast<IAdjustableClock*>(source);
    if (!adjustable) throw std::invalid_argument("Clock must be of type IAdjustableClock");

    source_ = source;
    adjustableSource_ = adjustable;
    ownedSource_ = std::move(created);
    internalTime_ = adjustableSource_->currentTime();
    shouldBeRunning_ = adjustableSource_->isRunning();
    lastSeekFailed_ = false;
    pendingSourceRestartAfterNegativeSeek_ = false;
    lastReferenceTime_.reset();
}

void DecouplingFramedClock::reset() {
    adjustableSource_->reset();
    pendingSourceRestartAfterNegativeSeek_ = false;
    shouldBeRunning_ = false;
    lastSeekFailed_ = false;
    internalTime_ = 0.f;
    lastReferenceTime_.reset();
}

void DecouplingFramedClock::start() {
    if (shouldBeRunning_) return;

    // After a failed seek, starting the source could start it from the wrong place.
    if (lastSeekFailed_ && allowDecoupling) {
        shouldBeRunning_ = true;
        // Don't count wall time between the seek and this start on the next frame.
        lastReferenceTime_.reset();
        return;
    }

    adjustableSource_->start();
    shouldBeRunning_ = adjustableSource_->isRunning() || allowDecoupling;
}

void DecouplingFramedClock::stop() {
    adjustableSource_->stop();
    shouldBeRunning_ = false;
}

bool DecouplingFramedClock::seek(float position) {
    lastSeekFailed_ = !adjustableSource_->seek(position);

    if (!lastSeekFailed_) {
        // Transfer the decoupled running state to the source.
        if (shouldBeRunning_ && !source_->isRunning()) adjustableSource_->start();
    } else {
        if (!allowDecoupling) return false;
        // Stop the source as we enter decoupled mode.
        adjustableSource_->stop();
        pendingSourceRestartAfterNegativeSeek_ = position < 0;
    }

    internalTime_ = position;
    return true;
}

// ---------------------------------------------------------------------------
// InterpolatingFramedClock
// ---------------------------------------------------------------------------

InterpolatingFramedClock::InterpolatingFramedClock(IFrameBasedClock* source, IClock* realTimeSource) {
    if (!realTimeSource) {
        ownedRealTimeSource_ = std::make_unique<StopwatchClock>(true);
        realTimeSource = ownedRealTimeSource_.get();
    }
    if (auto* framed = asFrameBased(realTimeSource)) {
        realTimeClock_ = framed;
    } else {
        ownedRealTimeFramed_ = std::make_unique<FramedClock>(realTimeSource);
        realTimeClock_ = ownedRealTimeFramed_.get();
    }
    changeSource(source);
}

void InterpolatingFramedClock::changeSource(IClock* source) {
    if (source && source_ == source) return;

    std::unique_ptr<IClock> created;
    if (!source) {
        created = std::make_unique<StopwatchClock>(true);
        source = created.get();
    }
    source_ = source;

    // Interpolation needs a frame-based source; wrap the source if it isn't one.
    std::unique_ptr<IFrameBasedClock> wrapper;
    if (auto* framed = asFrameBased(source)) {
        framedSource_ = framed;
    } else {
        wrapper = std::make_unique<FramedClock>(source);
        framedSource_ = wrapper.get();
    }
    ownedFramedSource_ = std::move(wrapper);
    ownedSource_ = std::move(created);

    isInterpolating_ = false;
    internalTime_ = framedSource_->currentTime();
}

void InterpolatingFramedClock::processFrame() {
    const float lastTime = internalTime_;

    realTimeClock_->processFrame();
    framedSource_->processFrame();

    const bool sourceIsRunning = framedSource_->isRunning();
    const bool sourceHasElapsed = framedSource_->elapsedFrameTime() != 0.f;

    auto finish = [&] {
        isRunning_ = sourceIsRunning;
        currentTime_ = internalTime_;
        elapsedFrameTime_ = currentTime_ - lastTime;
    };

    if (!sourceIsRunning) {
        // Keep the current interpolation mode while stopped, unless the source seeked.
        if (sourceHasElapsed) {
            isInterpolating_ = false;
            internalTime_ = framedSource_->currentTime();
        }
        return finish();
    }

    if (isInterpolating_) {
        internalTime_ += realTimeClock_->elapsedFrameTime() * rate();

        // Approach the source time; the remaining error halves every half-life.
        internalTime_ = dampContinuously(internalTime_, framedSource_->currentTime(), driftRecoveryHalfLife,
                                         realTimeClock_->elapsedFrameTime());

        const bool withinAllowableError =
            std::fabs(framedSource_->currentTime() - internalTime_) <= allowableErrorSeconds * std::fabs(rate());
        if (!withinAllowableError) {
            isInterpolating_ = false;
            internalTime_ = framedSource_->currentTime();
        }
    } else {
        internalTime_ = framedSource_->currentTime();
        // Only start interpolating from the next frame: the first frame after a start may be off.
        if (sourceHasElapsed) isInterpolating_ = true;
    }

    // Going backwards is only allowed when the source itself does.
    const float sourceElapsed = framedSource_->elapsedFrameTime();
    const bool elapsedInOpposingDirection = sourceElapsed != 0.f && signF(sourceElapsed) != signF(rate());
    if (!elapsedInOpposingDirection) {
        internalTime_ = rate() >= 0 ? std::max(lastTime, internalTime_) : std::min(lastTime, internalTime_);
    }
    finish();
}

// ---------------------------------------------------------------------------
// ThrottledFrameClock
// ---------------------------------------------------------------------------

ThrottledFrameClock::ThrottledFrameClock(SleepFunction sleep) : FramedClock(nullptr, true), sleep_(std::move(sleep)) {
    if (!sleep_) sleep_ = [](int64_t nanos) { std::this_thread::sleep_for(std::chrono::nanoseconds(nanos)); };
}

void ThrottledFrameClock::processFrame() {
    updateTime();
    if (throttling && maximumUpdateHz > 0 && maximumUpdateHz < 3.4028235e38f) {
        throttle();
    } else {
        timeSlept_ = 0.f;
    }
    performBookkeeping(elapsedFrameTime());
}

void ThrottledFrameClock::throttle() {
    const float excessFrameTime = 1.f / maximumUpdateHz - elapsedFrameTime();
    timeSlept_ = sleepAndUpdateCurrent(std::max(0.f, excessFrameTime + accumulatedSleepError_));
    accumulatedSleepError_ += excessFrameTime - timeSlept_;
    // Never let the error become too negative and induce many catch-up frames.
    accumulatedSleepError_ = std::max(-1 / 30.f, accumulatedSleepError_);
}

float ThrottledFrameClock::sleepAndUpdateCurrent(float seconds) {
    if (seconds <= 0) return 0.f;
    const float before = currentTime();
    sleep_(static_cast<int64_t>(static_cast<double>(seconds) * 1e9));
    currentTime_ = sourceTime();
    return currentTime() - before;
}

} // namespace odv
