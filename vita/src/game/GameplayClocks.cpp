#include "game/GameplayClocks.h"

#include <algorithm>

namespace odv {

// ---------------------------------------------------------------------------
// FramedBeatmapClock
// ---------------------------------------------------------------------------

FramedBeatmapClock::FramedBeatmapClock(bool applyOffsets, bool requireDecoupling, IClock* source)
    : decoupled_(source), interpolated_(&decoupled_) {
    decoupled_.allowDecoupling = requireDecoupling;
    interpolated_.driftRecoveryHalfLife = 0.08f;

    if (applyOffsets) {
        global_ = std::make_unique<OffsetCorrectionClock>(&interpolated_);
        beatmap_ = std::make_unique<FramedOffsetClock>(global_.get());
        final_ = beatmap_.get();
    } else {
        final_ = &interpolated_;
    }
}

void FramedBeatmapClock::reset() {
    decoupled_.reset();
    final_->processFrame();
}

void FramedBeatmapClock::start() {
    decoupled_.start();
    final_->processFrame();
}

void FramedBeatmapClock::stop() {
    decoupled_.stop();
    final_->processFrame();
}

bool FramedBeatmapClock::seek(float position) {
    const bool success = decoupled_.seek(position - totalAppliedOffset());
    final_->processFrame();
    return success;
}

// ---------------------------------------------------------------------------
// GameplayFrameStabilityClock
// ---------------------------------------------------------------------------

GameplayFrameStabilityClock::GameplayFrameStabilityClock(IGameplayClock& reference, NanoSource wallTimeSource)
    : reference_(reference), framed_(&manual_, false), wallClock_(std::move(wallTimeSource)) {
    wallClock_.startStopwatch();
}

bool GameplayFrameStabilityClock::seek(float position) {
    resetState();
    return reference_.seek(position);
}

void GameplayFrameStabilityClock::reset() {
    resetState();
    reference_.reset();
}

void GameplayFrameStabilityClock::processFrame() {
    wallElapsedSeconds_ = wallClock_.elapsedSeconds();
    wallClock_.restart();
    reference_.processFrame();
    updateClock();
}

void GameplayFrameStabilityClock::resetState() {
    firstConsumption_ = true;
    invalidBassTimeLogCount_ = 0;
    resyncLogCount_ = 0;
    ignoredFrameCount_ = 0;
    wallClock_.restart();
    wallElapsedSeconds_ = 0.f;
}

void GameplayFrameStabilityClock::updateClock() {
    // First consumption comes first, so a seek while paused shows on the next frame.
    if (firstConsumption_) {
        const float referenceTime = reference_.currentTime();
        manual_.time = referenceTime;
        // From a zero baseline this gives a large elapsedFrameTime...
        framed_.processFrame();
        firstConsumption_ = false;
        lastReferenceTime_ = referenceTime;
        manual_.time = referenceTime;
        manual_.clockRate = reference_.rate();
        manual_.running = reference_.isRunning();
        // ...which the second call resets to 0.
        framed_.processFrame();
        return;
    }

    if (!reference_.isRunning()) {
        requiresCatchUp_ = false;
        ignoredFrameCount_ = 0;
        lastReferenceTime_ = reference_.currentTime();
        // Freeze time, but process the framed clock so elapsedFrameTime is 0.
        manual_.time = framed_.currentTime();
        manual_.running = false;
        framed_.processFrame();
        return;
    }

    const float referenceTime = reference_.currentTime();

    if (!frameStablePlayback) {
        ignoredFrameCount_ = 0;
        invalidBassTimeLogCount_ = 0;
        lastReferenceTime_ = referenceTime;
        applyTime(referenceTime, false);
        return;
    }

    const float previousTime = framed_.currentTime();
    const float wallAdvance = wallElapsedSeconds_ * reference_.rate();

    // BASS can report a single bogus position followed by normal values
    // (https://www.un4seen.com/forum/?topic=20482.msg145474#msg145474).
    const float expectedTime = previousTime + wallAdvance;
    if (wallElapsedSeconds_ <= MAX_PLAUSIBLE_JUMP && std::fabs(referenceTime - expectedTime) > MAX_PLAUSIBLE_JUMP) {
        // Consistent with BASS's last trusted reading plus real time: this clock is the one behind.
        const bool referenceIsConsistent =
            std::fabs(referenceTime - (lastReferenceTime_ + wallAdvance)) <= MAX_PLAUSIBLE_JUMP;
        if (!referenceIsConsistent && ignoredFrameCount_ < MAX_IGNORED_FRAMES) {
            ignoredFrameCount_++;
            if (invalidBassTimeLogCount_ < 10) invalidBassTimeLogCount_++;
            // Project the last trusted reading forward by real time.
            lastReferenceTime_ += wallAdvance;
            applyTime(previousTime, false);
            return;
        }

        if (referenceTime > previousTime) resync(referenceTime, previousTime);
        else followBackward(referenceTime);
        return;
    }

    ignoredFrameCount_ = 0;
    invalidBassTimeLogCount_ = 0;
    lastReferenceTime_ = referenceTime;

    if (referenceTime - previousTime > MAX_PLAUSIBLE_JUMP) {
        // A legitimate long frame left this clock too far behind to catch up frame by frame.
        resync(referenceTime, previousTime);
        return;
    }

    if (previousTime - referenceTime > MAX_PLAUSIBLE_JUMP) {
        followBackward(referenceTime);
        return;
    }

    const float proposedTime = applyFrameStability(referenceTime);
    applyTime(proposedTime, std::fabs(proposedTime - referenceTime) > 0.f);
}

void GameplayFrameStabilityClock::resync(float referenceTime, float previousTime) {
    ignoredFrameCount_ = 0;
    lastReferenceTime_ = referenceTime;
    const float target = previousTime < gameplayStartTime ? std::min(gameplayStartTime, referenceTime) : referenceTime;
    if (resyncLogCount_ < 10) resyncLogCount_++;
    applyTime(target, false);
}

void GameplayFrameStabilityClock::followBackward(float referenceTime) {
    ignoredFrameCount_ = 0;
    lastReferenceTime_ = referenceTime;
    const float frameTime = std::fabs(reference_.rate()) / 60.f;
    applyTime(std::max(referenceTime, framed_.currentTime() - frameTime), false);
}

void GameplayFrameStabilityClock::applyTime(float time, bool catchUp) {
    requiresCatchUp_ = catchUp;
    manual_.time = time;
    manual_.clockRate = reference_.rate();
    manual_.running = reference_.isRunning();
    framed_.processFrame();
}

float GameplayFrameStabilityClock::applyFrameStability(float proposedTime) {
    // Scaled by rate so a normal frame at any speed never triggers the clamp. Upstream uses one 60 fps
    // frame, which assumes the game draws at 60 fps: at 30 fps the playfield advanced half as fast as the
    // music until it was 0.5 s behind and resynced, over and over. The step is the real time this frame
    // took (at least 1/60 s, at most MAX_PLAUSIBLE_JUMP), so slow frames keep up and bogus readings are
    // still bounded.
    const float frameSeconds = std::clamp(wallElapsedSeconds_, 1.f / 60.f, MAX_PLAUSIBLE_JUMP);
    const float frameTime = std::fabs(reference_.rate()) * frameSeconds;

    if (manual_.time < gameplayStartTime) {
        // Before the first approach circle, advance freely up to gameplayStartTime.
        const float clamped = std::min(gameplayStartTime, proposedTime);
        manual_.time = clamped;
        return clamped;
    }

    if (std::fabs(manual_.time - proposedTime) > frameTime * 1.2f) {
        return proposedTime > manual_.time ? std::min(proposedTime, manual_.time + frameTime)
                                           : std::max(proposedTime, manual_.time - frameTime);
    }
    return proposedTime;
}

} // namespace odv
