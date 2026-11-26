#pragma once
// Ports of com.osudroid.game.{IGameplayClock, FramedBeatmapClock,
// GameplayFrameStabilityClock}. GameScene builds
// GameplayFrameStabilityClock(FramedBeatmapClock(applyOffsets = true, requireDecoupling = true)).

#include <cmath>
#include <limits>

#include "timing/Clocks.h"

namespace odv {

class IGameplayClock : public virtual IFrameBasedClock,
                       public virtual IAdjustableClock,
                       public virtual ISourceChangeableClock {
public:
    virtual float userGlobalOffset() const = 0;
    virtual void setUserGlobalOffset(float v) = 0;
    virtual float userBeatmapOffset() const = 0;
    virtual void setUserBeatmapOffset(float v) = 0;
    virtual float totalAppliedOffset() const = 0;
};

// Single source of truth for beatmap time in gameplay: decoupling (negative
// time and past-the-end), interpolation, and the user offsets.
class FramedBeatmapClock final : public IGameplayClock {
public:
    explicit FramedBeatmapClock(bool applyOffsets, bool requireDecoupling = false, IClock* source = nullptr);

    float userGlobalOffset() const override { return global_ ? global_->offset() : 0.f; }
    void setUserGlobalOffset(float v) override {
        if (global_) global_->setOffset(v);
    }
    float userBeatmapOffset() const override { return beatmap_ ? beatmap_->offset() : 0.f; }
    void setUserBeatmapOffset(float v) override {
        if (beatmap_) beatmap_->setOffset(v);
    }
    float totalAppliedOffset() const override {
        return (global_ ? global_->rateAdjustedOffset() : 0.f) + (beatmap_ ? beatmap_->offset() : 0.f);
    }

    FrameTimeInfo timeInfo() const override { return final_->timeInfo(); }
    float currentTime() const override { return final_->currentTime(); }
    float elapsedFrameTime() const override { return final_->elapsedFrameTime(); }
    float framesPerSecond() const override { return final_->framesPerSecond(); }
    bool isRunning() const override { return final_->isRunning(); }
    void processFrame() override { final_->processFrame(); }

    void reset() override;
    void start() override;
    void stop() override;
    bool seek(float position) override;
    void resetSpeedAdjustments() override { decoupled_.resetSpeedAdjustments(); }
    float rate() const override { return decoupled_.rate(); }
    void setRate(float v) override { decoupled_.setRate(v); }
    IClock* source() const override { return decoupled_.source(); }
    void changeSource(IClock* s) override { decoupled_.changeSource(s); }

private:
    DecouplingFramedClock decoupled_;
    InterpolatingFramedClock interpolated_;
    std::unique_ptr<OffsetCorrectionClock> global_;
    std::unique_ptr<FramedOffsetClock> beatmap_;
    IFrameBasedClock* final_;
};

// Frame-stable wrapper: advances at most one 60 fps frame per update (scaled
// by rate), ignores implausible BASS readings for a bounded number of frames,
// re-syncs forward after stalls, and never jumps backwards.
class GameplayFrameStabilityClock final : public IGameplayClock {
public:
    explicit GameplayFrameStabilityClock(IGameplayClock& reference, NanoSource wallTimeSource = nanoTime);

    bool frameStablePlayback = true;
    float gameplayStartTime = -std::numeric_limits<float>::infinity();
    bool requiresCatchUp() const { return requiresCatchUp_; }

    float currentTime() const override {
        return firstConsumption_ ? reference_.currentTime() : framed_.currentTime();
    }
    float elapsedFrameTime() const override { return framed_.elapsedFrameTime(); }
    float framesPerSecond() const override { return framed_.framesPerSecond(); }
    FrameTimeInfo timeInfo() const override { return framed_.timeInfo(); }
    float rate() const override { return reference_.rate(); }
    void setRate(float v) override { reference_.setRate(v); }
    bool isRunning() const override { return reference_.isRunning(); }
    float userGlobalOffset() const override { return reference_.userGlobalOffset(); }
    void setUserGlobalOffset(float v) override { reference_.setUserGlobalOffset(v); }
    float userBeatmapOffset() const override { return reference_.userBeatmapOffset(); }
    void setUserBeatmapOffset(float v) override { reference_.setUserBeatmapOffset(v); }
    float totalAppliedOffset() const override { return reference_.totalAppliedOffset(); }
    IClock* source() const override { return reference_.source(); }

    bool seek(float position) override;
    void reset() override;
    void start() override { reference_.start(); }
    void stop() override { reference_.stop(); }
    void resetSpeedAdjustments() override { reference_.resetSpeedAdjustments(); }
    void changeSource(IClock* s) override { reference_.changeSource(s); }
    void processFrame() override;

    // Diagnostics (Kotlin logs these; the first 10 of each are counted here).
    int invalidReadingsLogged() const { return invalidBassTimeLogCount_; }
    int resyncsLogged() const { return resyncLogCount_; }

private:
    static constexpr float MAX_PLAUSIBLE_JUMP = 0.5f;
    static constexpr int MAX_IGNORED_FRAMES = 5;

    IGameplayClock& reference_;
    ManualClock manual_;
    FramedClock framed_;
    bool firstConsumption_ = true;
    int invalidBassTimeLogCount_ = 0;
    int resyncLogCount_ = 0;
    float lastReferenceTime_ = 0.f;
    int ignoredFrameCount_ = 0;
    Stopwatch wallClock_;
    float wallElapsedSeconds_ = 0.f;
    bool requiresCatchUp_ = false;

    void resetState();
    void updateClock();
    void resync(float referenceTime, float previousTime);
    void followBackward(float referenceTime);
    void applyTime(float time, bool catchUp);
    float applyFrameStability(float proposedTime);
};

} // namespace odv
