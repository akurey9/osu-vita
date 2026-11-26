#include "difficulty/DifficultyHitObject.h"

#include <algorithm>
#include <cmath>

#include "difficulty/DifficultyUtils.h"
#include "math/Precision.h"

namespace odv {
namespace {

constexpr double HIDDEN_FADE_OUT_DURATION_MULTIPLIER = 0.3;  // ModHidden.FADE_OUT_DURATION_MULTIPLIER

const HitObject& hitWindowOwner(const HitObject& o) {
    if (o.kind() == HitObjectKind::Slider) return *static_cast<const Slider&>(o).head();
    return o;
}

double calculateAngle(Vector2 current, Vector2 last, Vector2 lastLast) {
    Vector2 v1 = lastLast - last;
    Vector2 v2 = current - last;
    float dot = v1.dot(v2);
    float det = v1.x * v2.y - v1.y * v2.x;
    return std::atan2(static_cast<double>(det), static_cast<double>(dot));
}

} // namespace

DifficultyHitObject::DifficultyHitObject(GameMode m, const HitObject& o, const HitObject* last, double clockRate,
                                         const DifficultyHitObjectList& list, int idx)
    : mode(m), obj(o), index(idx),
      deltaTime(last ? (o.startTime - last->startTime) / clockRate : 0.0),
      strainTime(last ? std::max(deltaTime, static_cast<double>(MIN_DELTA_TIME)) : 0.0),
      lastObjectEndDeltaTime(last ? std::max((o.startTime - last->endTime()) / clockRate, static_cast<double>(MIN_DELTA_TIME))
                                  : 0.0),
      startTime(o.startTime / clockRate), endTime(o.endTime() / clockRate),
      fullGreatWindow((hitWindowOwner(o).hitWindow.isSet() ? hitWindowOwner(o).hitWindow.greatWindow() : 1200.0) * 2 /
                      clockRate),
      timePreempt(o.timePreempt / clockRate), lastObj_(last), list_(list) {}

const HitWindow& DifficultyHitObject::hitWindow() const { return hitWindowOwner(obj).hitWindow; }

double DifficultyHitObject::smallCircleBonus() const {
    if (mode == GameMode::Droid) return 1 + std::pow(std::max(0.0, (65 - obj.difficultyRadius()) / 40), 2);
    return std::max(1.0, 1 + (30 - obj.difficultyRadius()) / 70);
}

double DifficultyHitObject::overallDifficulty() const {
    if (mode == GameMode::Droid) {
        double great = fullGreatWindow / 2;
        return hitWindow().type == HitWindow::Type::PreciseDroid ? HitWindow::preciseGreatWindowToOD(great)
                                                                 : HitWindow::droidGreatWindowToOD(great);
    }
    return (79.5 - fullGreatWindow / 2) / 6;
}

const DifficultyHitObject* DifficultyHitObject::previous(int b) const {
    const int n = static_cast<int>(list_.size());
    int pos = mode == GameMode::Droid ? index - b : index - (b + 1);
    return (pos >= 0 && pos < n) ? list_[pos].get() : nullptr;
}

const DifficultyHitObject* DifficultyHitObject::next(int f) const {
    const int n = static_cast<int>(list_.size());
    int pos = mode == GameMode::Droid ? index + f + 2 : index + f + 1;
    return (pos >= 0 && pos < n) ? list_[pos].get() : nullptr;
}

double DifficultyHitObject::opacityAt(double time, const ModSet* mods) const {
    // Traceable hides the body of hit circles (droid only).
    if (mode == GameMode::Droid && obj.kind() == HitObjectKind::Circle && mods && mods->has(ModId::Traceable)) {
        return 0.0;
    }

    // Objects are considered invisible once their start time has passed.
    if (time > obj.startTime) return 0.0;

    const double fadeInStartTime = obj.startTime - obj.timePreempt;
    // HitObject.timeFadeIn without Hidden's adjustment.
    const double fadeInDuration = 400 * std::min(1.0, obj.timePreempt / HitObject::PREEMPT_MIN);
    const double nonHiddenOpacity = kt::coerceIn((time - fadeInStartTime) / fadeInDuration, 0.0, 1.0);

    if (mods && mods->has(ModId::Hidden)) {
        const double fadeOutStartTime = fadeInStartTime + fadeInDuration;
        const double fadeOutDuration = obj.timePreempt * HIDDEN_FADE_OUT_DURATION_MULTIPLIER;
        return std::min(nonHiddenOpacity, 1 - kt::coerceIn((time - fadeOutStartTime) / fadeOutDuration, 0.0, 1.0));
    }
    return nonHiddenOpacity;
}

double DifficultyHitObject::getDoubletapness(const DifficultyHitObject* nextObj) const {
    if (!nextObj) return 0.0;

    const double currentDeltaTime = std::max(1.0, deltaTime);
    const double nextDeltaTime = std::max(1.0, nextObj->deltaTime);
    const double deltaDifference = std::abs(nextDeltaTime - currentDeltaTime);
    const double speedRatio = currentDeltaTime / std::max(currentDeltaTime, deltaDifference);
    const double windowRatio = std::pow(std::min(1.0, currentDeltaTime / fullGreatWindow), 5);

    // Doubletapping is impossible if objects do not intersect.
    const double distanceFactor = std::pow(
        diff_utils::reverseLinear(lazyJumpDistance, static_cast<double>(normalizedDiameter()),
                                  static_cast<double>(normalizedRadius())),
        2);

    return 1 - std::pow(speedRatio, distanceFactor * (1 - windowRatio));
}

bool DifficultyHitObject::isOverlapping(bool considerDistance) const {
    if (obj.kind() == HitObjectKind::Spinner) return false;

    const DifficultyHitObject* prev = previous(0);
    if (!prev || prev->obj.kind() == HitObjectKind::Spinner) return false;
    if (obj.startTime != prev->obj.startTime) return false;

    if (considerDistance) {
        const Vector2 position = obj.difficultyStackedPosition();
        float distanceSquared = prev->obj.difficultyStackedEndPosition().getDistanceSquared(position);
        if (prev->lazyEndPosition) distanceSquared = std::min(distanceSquared, prev->lazyEndPosition->getDistanceSquared(position));

        const float threshold = static_cast<float>(2 * obj.difficultyRadius());
        return distanceSquared <= threshold * threshold;
    }
    return true;
}

void DifficultyHitObject::computeProperties(double clockRate) {
    computeSliderCursorPosition();
    setDistances(clockRate);
}

Vector2 DifficultyHitObject::getEndCursorPosition(const DifficultyHitObject& o) {
    return o.lazyEndPosition ? *o.lazyEndPosition : o.obj.difficultyStackedPosition();
}

void DifficultyHitObject::setDistances(double clockRate) {
    const DifficultyHitObject* lastDiff = previous(0);
    const DifficultyHitObject* lastLastDiff = previous(1);

    if (obj.kind() == HitObjectKind::Slider) {
        const auto& s = static_cast<const Slider&>(obj);
        // Bonus for repeat sliders until a better per-nested-object strain system exists.
        travelDistance = lazyTravelDistance * std::max(1.0, std::pow(static_cast<double>(s.repeatCount()), 0.3));
        travelTime = std::max(lazyTravelTime / clockRate, static_cast<double>(MIN_DELTA_TIME));
    }

    minimumJumpTime = strainTime;

    // No angle or distance when there is no previous object or a spinner is involved.
    if (!lastObj_ || obj.kind() == HitObjectKind::Spinner || lastObj_->kind() == HitObjectKind::Spinner) return;

    // Scale distances so a uniform circle size can be assumed across beatmaps.
    const float scalingFactor = normalizedRadius() / static_cast<float>(obj.difficultyRadius());

    Vector2 lastCursorPosition = lastDiff ? getEndCursorPosition(*lastDiff) : lastObj_->difficultyStackedPosition();

    jumpDistance = obj.difficultyStackedPosition().getDistance(lastObj_->difficultyStackedPosition()) *
                   static_cast<double>(scalingFactor);
    lazyJumpDistance = obj.difficultyStackedPosition().getDistance(lastCursorPosition) * static_cast<double>(scalingFactor);
    minimumJumpDistance = lazyJumpDistance;

    if (lastObj_->kind() == HitObjectKind::Slider && lastDiff) {
        const auto& lastSlider = static_cast<const Slider&>(*lastObj_);
        const double lastTravelTime = std::max(lastDiff->lazyTravelTime / clockRate, static_cast<double>(MIN_DELTA_TIME));
        minimumJumpTime = std::max(strainTime - lastTravelTime, static_cast<double>(MIN_DELTA_TIME));

        // Players either cut the slider short (lazy jump) or follow through to its tail;
        // assume the shorter of the two movements.
        const float tailJumpDistance =
            (lastSlider.tail()->difficultyStackedPosition() - obj.difficultyStackedPosition()).length() * scalingFactor;

        minimumJumpDistance = std::max(
            0.0, std::min(lazyJumpDistance - (maximumSliderRadius() - assumedSliderRadius()),
                          static_cast<double>(tailJumpDistance - maximumSliderRadius())));
    }

    if (lastLastDiff && lastLastDiff->obj.kind() != HitObjectKind::Spinner) {
        if (lastDiff && lastDiff->obj.kind() == HitObjectKind::Slider && lastDiff->travelDistance > 0) {
            lastCursorPosition = lastDiff->obj.difficultyStackedPosition();
        }

        const Vector2 lastLastCursorPosition = getEndCursorPosition(*lastLastDiff);
        const double a = calculateAngle(obj.difficultyStackedPosition(), lastCursorPosition, lastLastCursorPosition);
        const double sliderAngle = calculateSliderAngle(*lastDiff, lastLastCursorPosition);

        const Vector2 v = obj.difficultyStackedPosition() - lastCursorPosition;
        normalizedVectorAngle = std::atan2(std::abs(static_cast<double>(v.y)), std::abs(static_cast<double>(v.x)));
        angleSigned = std::abs(a) <= std::abs(sliderAngle) ? a : sliderAngle;
    }
}

double DifficultyHitObject::calculateSliderAngle(const DifficultyHitObject& lastDiff, Vector2 lastLastCursorPosition) const {
    const Vector2 lastCursorPosition = getEndCursorPosition(lastDiff);

    if (lastDiff.obj.kind() == HitObjectKind::Slider && lastDiff.travelDistance > 0) {
        const auto& nested = static_cast<const Slider&>(lastDiff.obj).nestedHitObjects();
        lastLastCursorPosition = nested[nested.size() - 2]->difficultyStackedPosition();
    }

    return calculateAngle(obj.difficultyStackedPosition(), lastCursorPosition, lastLastCursorPosition);
}

void DifficultyHitObject::computeSliderCursorPosition() {
    if (obj.kind() != HitObjectKind::Slider || lazyEndPosition) return;

    const auto& slider = static_cast<const Slider&>(obj);
    double trackingEndTime = slider.endTime();

    std::vector<const HitObject*> nestedObjects;
    nestedObjects.reserve(slider.nestedHitObjects().size());
    for (const auto& n : slider.nestedHitObjects()) nestedObjects.push_back(n.get());

    if (mode == GameMode::Standard) {
        trackingEndTime = std::max(slider.endTime() - Slider::LEGACY_LAST_TICK_OFFSET,
                                   slider.startTime + slider.duration() / 2);

        const HitObject* lastRealTick = nullptr;
        for (int i = static_cast<int>(nestedObjects.size()) - 2; i >= 1; --i) {
            const HitObject* cur = nestedObjects[i];
            if (cur->kind() == HitObjectKind::SliderTick) {
                lastRealTick = cur;
                break;
            }
            // A repeat means the slider does not have a slider tick.
            if (cur->kind() == HitObjectKind::SliderRepeat) break;
        }

        if (lastRealTick && lastRealTick->startTime > trackingEndTime) {
            trackingEndTime = lastRealTick->startTime;
            // Move the last tick to the end. Not correct difficulty-wise, but matches
            // known difficulty output (see the Kotlin source).
            nestedObjects.erase(std::find(nestedObjects.begin(), nestedObjects.end(), lastRealTick));
            nestedObjects.push_back(lastRealTick);
        }
    }

    if (mode == GameMode::Droid) {
        lazyEndPosition = slider.difficultyStackedPosition();
        // Very short sliders can be completed without movement.
        if (precision::almostEquals(slider.startTime, slider.endTime())) return;
    }

    lazyTravelTime = trackingEndTime - slider.startTime;

    double endTimeMin = lazyTravelTime / slider.spanDuration();
    if (std::fmod(endTimeMin, 2) >= 1) endTimeMin = 1 - std::fmod(endTimeMin, 1);
    else endTimeMin = std::fmod(endTimeMin, 1.0);

    lazyEndPosition = slider.difficultyStackedPosition() + slider.path().positionAt(endTimeMin);

    Vector2 currentCursorPosition = slider.difficultyStackedPosition();
    const double scalingFactor = normalizedRadius() / slider.difficultyRadius();

    const size_t count = nestedObjects.size();
    for (size_t i = 1; i < count; ++i) {
        const HitObject* movementObject = nestedObjects[i];
        Vector2 currentMovement = movementObject->difficultyStackedPosition() - currentCursorPosition;
        double currentMovementLength = scalingFactor * currentMovement.length();

        // Movement required before the cursor position needs to be updated.
        double requiredMovement = static_cast<double>(assumedSliderRadius());

        if (i == count - 1) {
            // Assume the player takes the simpler of the lazy end and the real end.
            const Vector2 lazyMovement = *lazyEndPosition - currentCursorPosition;
            if (lazyMovement.length() < currentMovement.length()) currentMovement = lazyMovement;
            currentMovementLength = scalingFactor * currentMovement.length();
        } else if (movementObject->kind() == HitObjectKind::SliderRepeat) {
            // Tighter threshold for repeats.
            requiredMovement = static_cast<double>(normalizedRadius());
        }

        if (currentMovementLength > requiredMovement) {
            // Vector2 * Double converts the factor to Float (Kotlin Vector2.times(Double)).
            const float factor = static_cast<float>((currentMovementLength - requiredMovement) / currentMovementLength);
            currentCursorPosition = currentCursorPosition + currentMovement * factor;
            currentMovementLength *= (currentMovementLength - requiredMovement) / currentMovementLength;
            lazyTravelDistance += currentMovementLength;
        }

        if (i == count - 1) lazyEndPosition = currentCursorPosition;
    }
}

} // namespace odv
