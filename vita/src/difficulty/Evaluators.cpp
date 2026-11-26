// Ports of com.osudroid.difficulty.evaluators.*. Where the Kotlin standard and
// droid evaluators differ only by a few branches they are merged here behind
// `current.mode`; each difference is commented.

#include "difficulty/Evaluators.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>
#include <vector>

#include "beatmaps/Sections.h"
#include "difficulty/DifficultyUtils.h"

namespace odv::evaluators {
namespace du = diff_utils;

namespace {

bool isSpinner(const HitObject& o) { return o.kind() == HitObjectKind::Spinner; }
bool isSlider(const HitObject& o) { return o.kind() == HitObjectKind::Slider; }
bool isDroid(const DifficultyHitObject& d) { return d.mode == GameMode::Droid; }

double wideAngleAcuteness(double angle) { return du::smoothstep(angle, du::toRadians(40.0), du::toRadians(140.0)); }

double snapHighBpmBonus(double ms) { return 1 / (1 - std::pow(0.03, std::pow(ms / 1000, 0.65))); }

double vectorAngleRepetition(const DifficultyHitObject& current, const DifficultyHitObject& prev) {
    auto currentAngle = current.angle();
    auto prevAngle = prev.angle();
    if (!currentAngle || !prevAngle) return 1.0;

    constexpr int ANGLE_REPETITION_NOTE_LIMIT = 6;
    constexpr double MAXIMUM_REPETITION_NERF = 0.15;
    constexpr double MAXIMUM_VECTOR_INFLUENCE = 0.5;

    const auto normalizedVectorAngle = current.normalizedVectorAngle;
    double constantAngleCount = 0.0;

    for (int i = 0; i < ANGLE_REPETITION_NOTE_LIMIT; ++i) {
        const DifficultyHitObject* loopObj = current.previous(i);
        if (!loopObj) break;
        if (std::max(current.strainTime, loopObj->strainTime) > 1.1 * std::min(current.strainTime, loopObj->strainTime)) break;

        if (normalizedVectorAngle && loopObj->normalizedVectorAngle) {
            double angleDifference = std::abs(*normalizedVectorAngle - *loopObj->normalizedVectorAngle);
            constantAngleCount += std::cos(8 * std::min(du::toRadians(11.25), angleDifference));
        }
    }

    const double vectorRepetition = std::pow(std::min(0.5 / constantAngleCount, 1.0), 2);
    const double stackFactor =
        du::smootherstep(current.lazyJumpDistance, 0.0, static_cast<double>(current.normalizedDiameter()));
    const double angleDifferenceAdjusted =
        std::cos(2 * std::min(du::toRadians(45.0), std::abs(*currentAngle - *prevAngle) * stackFactor));
    const double baseNerf = 1 - MAXIMUM_REPETITION_NERF * acuteAngleAcuteness(*prevAngle) * angleDifferenceAdjusted;

    return std::pow(baseNerf + (1 - baseNerf) * vectorRepetition * MAXIMUM_VECTOR_INFLUENCE * stackFactor, 2);
}

double snapAim(const DifficultyHitObject& current, bool withSliders) {
    constexpr double WIDE_ANGLE_MULTIPLIER = 9.67;
    constexpr double ACUTE_ANGLE_MULTIPLIER = 2.41;
    constexpr double SLIDER_MULTIPLIER = 1.5;
    constexpr double VELOCITY_CHANGE_MULTIPLIER = 0.9;
    constexpr double WIGGLE_MULTIPLIER = 1.02;

    const bool droid = isDroid(current);
    const DifficultyHitObject* last = current.previous(0);

    // Droid additionally ignores overlapping objects.
    if (isSpinner(current.obj) || (droid && current.isOverlapping(true)) || current.index <= 1 || !last ||
        isSpinner(last->obj)) {
        return 0.0;
    }

    const DifficultyHitObject* last2 = current.previous(2);
    const float radius = current.normalizedRadius();
    const float diameter = current.normalizedDiameter();

    const double currentDistance = withSliders ? current.lazyJumpDistance : current.jumpDistance;
    double currentVelocity = currentDistance / current.strainTime;

    if (isSlider(last->obj) && withSliders) {
        double sliderDistance = last->lazyTravelDistance + current.lazyJumpDistance;
        currentVelocity = std::max(currentVelocity, sliderDistance / current.strainTime);
    }

    const double prevDistance = withSliders ? last->lazyJumpDistance : last->jumpDistance;
    const double prevVelocity = prevDistance / last->strainTime;

    double strain = currentVelocity;
    strain *= vectorAngleRepetition(current, *last);

    const auto currentAngle = current.angle();
    const auto lastAngle = last->angle();

    if (currentAngle && lastAngle) {
        const double velocityInfluence = std::min(currentVelocity, prevVelocity);
        double acuteAngleBonus = 0.0;

        if (std::max(current.strainTime, last->strainTime) < 1.25 * std::min(current.strainTime, last->strainTime)) {
            acuteAngleBonus = acuteAngleAcuteness(*currentAngle);
            acuteAngleBonus *= 0.08 + 0.92 * (1 - std::min(acuteAngleBonus, std::pow(acuteAngleAcuteness(*lastAngle), 3)));
            // Droid: BPM range ends at 450 (standard 400) and uses lazyJumpDistance.
            acuteAngleBonus *= velocityInfluence *
                               du::smootherstep(du::millisecondsToBPM(current.strainTime, 2), 300.0, droid ? 450.0 : 400.0) *
                               du::smootherstep(droid ? current.lazyJumpDistance : currentDistance, 0.0, diameter * 2.0);
        }

        double wideAngleBonus = wideAngleAcuteness(*currentAngle);
        wideAngleBonus *= 0.25 + 0.75 * (1 - std::min(wideAngleBonus, std::pow(wideAngleAcuteness(*lastAngle), 3)));

        const double wideAngleTimeScale = 1.45;
        double wideAngleCurrentVelocity = currentDistance / std::pow(current.strainTime, wideAngleTimeScale);
        const double wideAnglePrevVelocity = prevDistance / std::pow(last->strainTime, wideAngleTimeScale);

        if (isSlider(last->obj) && withSliders) {
            double sliderDistance = last->lazyTravelDistance + current.lazyJumpDistance;
            wideAngleCurrentVelocity =
                std::max(wideAngleCurrentVelocity, sliderDistance / std::pow(current.strainTime, wideAngleTimeScale));
        }

        wideAngleBonus *= std::min(wideAngleCurrentVelocity, wideAnglePrevVelocity);

        if (last2) {
            float distanceSquared =
                last2->obj.difficultyStackedPosition().getDistanceSquared(last->obj.difficultyStackedPosition());
            if (distanceSquared < 1.f) wideAngleBonus *= 1 - 0.55 * (1 - std::sqrt(static_cast<double>(distanceSquared)));
        }

        strain += std::max(acuteAngleBonus * ACUTE_ANGLE_MULTIPLIER, wideAngleBonus * WIDE_ANGLE_MULTIPLIER);

        strain += velocityInfluence *
                  du::smootherstep(currentDistance, static_cast<double>(radius), static_cast<double>(diameter)) *
                  std::pow(du::reverseLinear(currentDistance, diameter * 3.0, static_cast<double>(diameter)), 1.8) *
                  du::smootherstep(*currentAngle, du::toRadians(110.0), du::toRadians(60.0)) *
                  du::smootherstep(prevDistance, static_cast<double>(radius), static_cast<double>(diameter)) *
                  std::pow(du::reverseLinear(prevDistance, diameter * 3.0, static_cast<double>(diameter)), 1.8) *
                  du::smootherstep(*lastAngle, du::toRadians(110.0), du::toRadians(60.0)) * WIGGLE_MULTIPLIER;
    }

    if (std::max(prevVelocity, currentVelocity) != 0.0) {
        if (withSliders) currentVelocity = currentDistance / current.strainTime;

        const double distanceRatio =
            du::smoothstep(std::abs(prevVelocity - currentVelocity) / std::max(prevVelocity, currentVelocity), 0.0, 1.0);
        const double overlapVelocityBuff = std::min(diameter * 1.25 / std::min(current.strainTime, last->strainTime),
                                                    std::abs(prevVelocity - currentVelocity));

        double velocityChangeBonus = overlapVelocityBuff * distanceRatio;
        velocityChangeBonus *=
            std::pow(std::min(current.strainTime, last->strainTime) / std::max(current.strainTime, last->strainTime), 2);
        strain += velocityChangeBonus * VELOCITY_CHANGE_MULTIPLIER;
    }

    if (isSlider(current.obj) && withSliders) {
        double sliderBonus = current.travelDistance / current.travelTime;
        sliderBonus = sliderBonus < 1 ? sliderBonus : std::pow(sliderBonus, 0.75);
        // Droid scales the slider bonus differently.
        if (droid) strain += std::pow(1 + sliderBonus * SLIDER_MULTIPLIER, 1.25) - 1;
        else strain += sliderBonus * SLIDER_MULTIPLIER;
    }

    strain *= current.smallCircleBonus();
    strain *= snapHighBpmBonus(current.strainTime);
    return strain;
}

double overlapFactor(const HitObject& o1, const HitObject& o2) {
    const float distance = o1.difficultyStackedPosition().getDistance(o2.difficultyStackedPosition());
    const double radius = o1.difficultyRadius();
    return kt::coerceIn(1 - std::pow(std::max(0.0, distance - radius) / radius, 2), 0.0, 1.0);
}

// --- Rhythm ------------------------------------------------------------------

struct Island {
    double deltaDifferenceEpsilon;
    int delta = INT_MAX;
    int deltaCount = 0;

    explicit Island(double eps) : deltaDifferenceEpsilon(eps) {}
    Island(int d, double eps) : deltaDifferenceEpsilon(eps) { addDelta(d); }

    void addDelta(int d) {
        if (delta == INT_MAX) delta = std::max(d, DifficultyHitObject::MIN_DELTA_TIME);
        ++deltaCount;
    }

    bool isSimilarPolarity(const Island& other) const {
        if (deltaCount == 1 || other.deltaCount == 1) return false;
        return std::abs(delta - other.delta) < deltaDifferenceEpsilon && deltaCount % 2 == other.deltaCount % 2;
    }

    bool equals(const Island& other) const {
        return std::abs(delta - other.delta) < deltaDifferenceEpsilon && deltaCount == other.deltaCount;
    }
};

struct IslandCounter {
    std::shared_ptr<Island> island;  // Kotlin keeps a reference
    int count;
};

double effectiveRatio(double deltaDifference) {
    constexpr double RHYTHM_RATIO_MULTIPLIER = 26.0;
    const double fraction = deltaDifference - std::trunc(deltaDifference);
    return 1 + RHYTHM_RATIO_MULTIPLIER * std::min(0.5, du::smoothstepBellCurve(fraction));
}

// Shared body of StandardRhythmEvaluator and DroidRhythmEvaluator. `history`
// holds previous objects (most recent first): all of them for standard, the
// non-overlapping ones for droid.
double rhythmFromHistory(const DifficultyHitObject& current, const std::vector<const DifficultyHitObject*>& history,
                         bool halveSliderRatio) {
    constexpr int HISTORY_TIME_MAX = 5 * 1000;
    constexpr double RHYTHM_OVERALL_MULTIPLIER = 0.95;

    double rhythmComplexitySum = 0.0;
    const double eps = current.fullGreatWindow * 0.3;

    auto island = std::make_shared<Island>(eps);
    auto previousIsland = std::make_shared<Island>(eps);
    std::vector<IslandCounter> islandCounts;

    double startRatio = 0.0;
    bool firstDeltaSwitch = false;
    int rhythmStart = 0;
    const int historySize = static_cast<int>(history.size());

    while (rhythmStart < historySize - 2 && current.startTime - history[rhythmStart]->startTime < HISTORY_TIME_MAX) {
        ++rhythmStart;
    }

    const DifficultyHitObject* prevObject = history[rhythmStart];
    const DifficultyHitObject* lastObject = history[rhythmStart + 1];

    for (int i = rhythmStart; i >= 1; --i) {
        const DifficultyHitObject* currentObject = history[i - 1];
        if (isSpinner(currentObject->obj)) continue;

        const double timeDecay = (HISTORY_TIME_MAX - (current.startTime - currentObject->startTime)) / HISTORY_TIME_MAX;
        const double noteDecay = static_cast<double>(historySize - i) / historySize;
        const double currentHistoricalDecay = std::min(noteDecay, timeDecay);

        const double currentDelta = std::max(currentObject->deltaTime, 1e-7);
        const double prevDelta = std::max(prevObject->deltaTime, 1e-7);
        const double lastDelta = std::max(lastObject->deltaTime, 1e-7);

        if (island->delta == INT_MAX) island = std::make_shared<Island>(kt::toInt(currentDelta), eps);

        const double deltaDifference = std::max(prevDelta, currentDelta) / std::min(prevDelta, currentDelta);
        const double differenceMultiplier = kt::coerceIn(2 - deltaDifference / 8, 0.0, 1.0);
        const double windowPenalty = kt::coerceIn((std::abs(prevDelta - currentDelta) - eps) / eps, 0.0, 1.0);

        double ratio = windowPenalty * effectiveRatio(deltaDifference) * differenceMultiplier;

        if (isSlider(prevObject->obj)) {
            const double lazyEnd = currentObject->minimumJumpTime;
            const double lazyEndDiff = std::max(lazyEnd, currentDelta) / std::min(lazyEnd, currentDelta);
            const double realEnd = currentObject->lastObjectEndDeltaTime;
            const double realEndDiff = std::max(realEnd, currentDelta) / std::min(realEnd, currentDelta);
            ratio = std::min(std::min(effectiveRatio(lazyEndDiff), effectiveRatio(realEndDiff)), ratio);
        }

        const bool isSpeedingUp = prevDelta > currentDelta + eps;

        if (std::abs(prevDelta - currentDelta) < eps) island->addDelta(kt::toInt(currentDelta));

        if (firstDeltaSwitch) {
            if (std::abs(prevDelta - currentDelta) > eps) {
                if (halveSliderRatio && isSlider(currentObject->obj)) ratio /= 2;
                if (island->isSimilarPolarity(*previousIsland)) ratio /= 2;
                if (lastDelta > prevDelta + eps && prevDelta > currentDelta + eps) ratio /= 8;
                if (previousIsland->deltaCount == island->deltaCount) ratio /= 2;
                if (isSpeedingUp) ratio *= 0.65;

                IslandCounter* islandCount = nullptr;
                for (auto& ic : islandCounts) {
                    if (ic.island->equals(*island)) {
                        islandCount = &ic;
                        break;
                    }
                }

                if (islandCount) {
                    if (previousIsland->equals(*island)) ++islandCount->count;
                    ratio *= std::min(3.0 / islandCount->count,
                                      std::pow(1.0 / islandCount->count,
                                               du::logistic(static_cast<double>(island->delta), 58.33, 0.24, 2.75)));
                } else if (island->deltaCount > 0) {
                    islandCounts.push_back({island, 1});
                }

                ratio *= 1 - prevObject->getDoubletapness(currentObject) * 0.75;

                rhythmComplexitySum += island->deltaCount > 1 ? std::sqrt(ratio * startRatio) * currentHistoricalDecay
                                                              : 0.7 * currentHistoricalDecay;

                startRatio = ratio;
                previousIsland = island;

                if (prevDelta + eps < currentDelta) firstDeltaSwitch = false;

                island = std::make_shared<Island>(kt::toInt(currentDelta), eps);
            }
        } else if (isSpeedingUp) {
            firstDeltaSwitch = true;
            if (isSlider(currentObject->obj)) ratio *= 0.6;
            if (isSlider(prevObject->obj)) ratio *= 0.6;
            startRatio = ratio;
            island = std::make_shared<Island>(kt::toInt(currentDelta), eps);
        }

        lastObject = prevObject;
        prevObject = currentObject;
    }

    rhythmComplexitySum *= du::reverseLinear(static_cast<double>(island->deltaCount), 22.0, 3.0);
    return std::sqrt(4 + rhythmComplexitySum * RHYTHM_OVERALL_MULTIPLIER) / 2;
}

// --- Reading -----------------------------------------------------------------

constexpr double READING_WINDOW_SIZE = 3000.0;

double timeNerfFactor(double deltaTime) { return kt::coerceIn(2 - deltaTime / (READING_WINDOW_SIZE / 2), 0.0, 1.0); }

double currentVisibleObjectDensity(const DifficultyHitObject& current) {
    double visibleObjectCount = 0.0;
    const DifficultyHitObject* h = current.next(0);

    while (h) {
        if (h->startTime - current.startTime > READING_WINDOW_SIZE || current.startTime < h->startTime - h->timePreempt) break;

        // Droid skips overlapping objects.
        if (isDroid(current) && h->isOverlapping(true)) {
            h = h->next(0);
            continue;
        }

        visibleObjectCount += h->opacityAt(current.obj.startTime) * timeNerfFactor(h->startTime - current.startTime);
        h = h->next(0);
    }
    return visibleObjectCount;
}

double pastObjectDifficultyInfluence(const DifficultyHitObject& current, double distanceInfluenceThreshold) {
    double influence = 0.0;

    for (int i = 0; i < current.index; ++i) {
        const DifficultyHitObject* h = current.previous(i);
        if (!h) break;
        if (current.startTime - h->startTime > READING_WINDOW_SIZE || h->startTime < current.startTime - current.timePreempt) break;
        if (isDroid(current) && h->isOverlapping(true)) continue;

        double loopDifficulty = current.opacityAt(h->obj.startTime);
        loopDifficulty *= du::smootherstep(h->lazyJumpDistance, 15.0, distanceInfluenceThreshold);
        loopDifficulty *= timeNerfFactor(current.startTime - h->startTime);
        influence += loopDifficulty;
    }
    return influence;
}

double constantAngleNerfFactor(const DifficultyHitObject& current) {
    constexpr double MINIMUM_ANGLE_RELEVANCY_TIME = 2000.0;
    constexpr double MAXIMUM_ANGLE_RELEVANCY_TIME = 200.0;

    double constantAngleCount = 0.0;
    int index = 0;
    double currentTimeGap = 0.0;
    const auto currentAngle = current.angle();

    const DifficultyHitObject* prev0 = &current;
    const DifficultyHitObject* prev1 = nullptr;
    const DifficultyHitObject* prev2 = nullptr;

    while (currentTimeGap < MINIMUM_ANGLE_RELEVANCY_TIME) {
        const DifficultyHitObject* loopObj = current.previous(index);
        if (!loopObj) break;

        const auto loopAngle = loopObj->angle();
        const double longIntervalFactor =
            1 - du::reverseLinear(loopObj->strainTime, MAXIMUM_ANGLE_RELEVANCY_TIME, MINIMUM_ANGLE_RELEVANCY_TIME);

        if (loopAngle && currentAngle) {
            const double angleDifference = std::abs(*currentAngle - *loopAngle);
            double angleDifferenceAlternating = du::PI;

            const auto prev0Angle = prev0->angle();
            const auto prev1Angle = prev1 ? prev1->angle() : std::nullopt;
            const auto prev2Angle = prev2 ? prev2->angle() : std::nullopt;

            if (prev0Angle && prev1Angle && prev2Angle) {
                angleDifferenceAlternating = std::abs(*prev1Angle - *loopAngle);
                angleDifferenceAlternating += std::abs(*prev2Angle - *prev0Angle);

                const double weight =
                    du::reverseLinear(du::toDegrees(std::min(*loopAngle, *prev0Angle)), 20.0, 5.0) *
                    du::reverseLinear(du::toDegrees(std::max(*loopAngle, *prev0Angle)), 60.0, 120.0);
                angleDifferenceAlternating = du::linear(du::PI, 0.1 * angleDifferenceAlternating, weight);
            }

            const double stackFactor =
                du::smootherstep(loopObj->lazyJumpDistance, 0.0, static_cast<double>(current.normalizedRadius()));

            constantAngleCount +=
                std::cos(3 * std::min(du::toRadians(30.0), std::min(angleDifference, angleDifferenceAlternating) * stackFactor)) *
                longIntervalFactor;
        }

        currentTimeGap = current.startTime - loopObj->startTime;
        ++index;
        prev2 = prev1;
        prev1 = prev0;
        prev0 = loopObj;
    }

    return kt::coerceIn(2 / constantAngleCount, 0.2, 1.0);
}

double reading(const DifficultyHitObject& current, const ModSet& mods) {
    const bool droid = isDroid(current);
    constexpr double HIDDEN_MULTIPLIER = 0.28;
    constexpr double TRACEABLE_MULTIPLIER = 0.26;
    constexpr double DENSITY_MULTIPLIER = 2.4;
    constexpr double DENSITY_DIFFICULTY_BASE = 2.5;
    constexpr int PREEMPT_STARTING_POINT = 500;
    const double preemptBalancingFactor = droid ? 150000.0 : 140000.0;

    if (isSpinner(current.obj) || (droid && current.isOverlapping(true)) || current.index <= 0) return 0.0;

    const DifficultyHitObject* next = current.next(0);
    const double distanceInfluenceThreshold = current.normalizedDiameter() * (droid ? 1.25 : 1.5);
    const double velocity = std::max(1.0, current.lazyJumpDistance / current.strainTime);

    const double visibleDensity = currentVisibleObjectDensity(current);
    const double pastInfluence = pastObjectDifficultyInfluence(current, distanceInfluenceThreshold);
    const double angleNerf = constantAngleNerfFactor(current);

    // Note density.
    double futureInfluence = std::sqrt(visibleDensity);
    if (next) futureInfluence *= du::smootherstep(next->lazyJumpDistance, 15.0, distanceInfluenceThreshold);

    double densityDifficulty = std::pow(pastInfluence + futureInfluence, 1.7) * 0.4 * angleNerf * velocity;
    densityDifficulty = std::max(0.0, densityDifficulty - DENSITY_DIFFICULTY_BASE);
    densityDifficulty = std::pow(densityDifficulty, 0.45) * DENSITY_MULTIPLIER;

    // Hidden (only when Hidden fades the whole object).
    double hiddenDifficulty = 0.0;
    const Mod* hidden = mods.find(ModId::Hidden);
    if (hidden && !hidden->onlyFadeApproachCircles) {
        const double preemptFactor = std::pow(current.timePreempt, 2.2) * 0.01;
        const double densityFactor = std::pow(visibleDensity + pastInfluence, 3.3) * 3;
        hiddenDifficulty = (preemptFactor + densityFactor) * angleNerf * velocity * 0.01;
        hiddenDifficulty = std::pow(hiddenDifficulty, 0.4) * HIDDEN_MULTIPLIER;

        const DifficultyHitObject* prev = current.previous(0);
        if (current.lazyJumpDistance == 0.0 && current.opacityAt(prev->obj.startTime, &mods) == 0.0 &&
            prev->startTime > current.startTime - current.timePreempt) {
            hiddenDifficulty += HIDDEN_MULTIPLIER * 2500 / std::pow(current.strainTime, 1.5);
        }
    }

    // Traceable (droid only). Contributes 0 to the norm otherwise, which leaves it unchanged.
    double traceableDifficulty = 0.0;
    if (droid && mods.has(ModId::Traceable)) {
        const double approachRate = BeatmapDifficulty::difficultyRange(current.timePreempt, HitObject::PREEMPT_MAX,
                                                                       HitObject::PREEMPT_MID, HitObject::PREEMPT_MIN);
        double lowArSliderVisibility = 1.0;
        double highArSliderVisibility = 1.0;

        if (isSlider(current.obj)) {
            const double distanceFactor = du::smootherstep(current.travelDistance, distanceInfluenceThreshold, 15.0);
            highArSliderVisibility = 0.5 + distanceFactor / 2;
            lowArSliderVisibility = distanceFactor;
        }

        double preemptFactor = 0.1 + 0.05 * (12.0 - std::max(approachRate, 7.0)) * highArSliderVisibility;
        if (approachRate < 7) preemptFactor += 0.05 * (7.0 - std::max(approachRate, 0.0)) * lowArSliderVisibility;
        if (approachRate < 0) preemptFactor += 0.05 * (1 - std::pow(1.5, approachRate)) * lowArSliderVisibility;

        const double densityFactor = std::pow(visibleDensity + pastInfluence, 2);
        traceableDifficulty = (preemptFactor + densityFactor) * angleNerf * velocity;
        traceableDifficulty = std::pow(traceableDifficulty, 0.45) * TRACEABLE_MULTIPLIER;
    }

    // Preempt.
    const double preempt = current.timePreempt;
    double preemptDifficulty =
        std::pow((PREEMPT_STARTING_POINT - preempt + std::abs(preempt - PREEMPT_STARTING_POINT)) / 2, 2.5) /
        preemptBalancingFactor;
    preemptDifficulty *= angleNerf * velocity;

    double difficulty = droid ? du::norm(1.5, {preemptDifficulty, hiddenDifficulty, traceableDifficulty, densityDifficulty})
                              : du::norm(1.5, {preemptDifficulty, hiddenDifficulty, densityDifficulty});

    difficulty *= 1 / (1 - std::pow(0.8, current.strainTime / 1000));
    return difficulty;
}

double flashlight(const DifficultyHitObject& current, const ModSet& mods) {
    const bool droid = isDroid(current);
    constexpr double MAX_OPACITY_BONUS = 0.4;
    constexpr double HIDDEN_BONUS = 0.2;
    constexpr double TRACEABLE_CIRCLE_BONUS = 0.15;
    constexpr double TRACEABLE_OBJECT_BONUS = 0.1;
    constexpr double MIN_VELOCITY = 0.5;
    constexpr double SLIDER_MULTIPLIER = 1.3;
    constexpr double MIN_ANGLE_MULTIPLIER = 0.2;

    if (isSpinner(current.obj) || (droid && current.isOverlapping(true))) return 0.0;

    const double scalingFactor = 52 / current.obj.difficultyRadius();
    double smallDistNerf = 1.0;
    double cumulativeStrainTime = 0.0;
    double result = 0.0;
    const DifficultyHitObject* last = &current;
    double angleRepeatCount = 0.0;

    for (int i = 0; i < std::min(current.index, 10); ++i) {
        const DifficultyHitObject* obj = current.previous(i);
        cumulativeStrainTime += last->strainTime;

        if (!isSpinner(obj->obj) && !(droid && obj->isOverlapping(false))) {
            const float jumpDistance =
                current.obj.difficultyStackedPosition().getDistance(obj->obj.difficultyStackedEndPosition());

            if (i == 0) smallDistNerf = std::min(1.0, jumpDistance / 75.0);

            const double stackNerf = std::min(1.0, obj->lazyJumpDistance / scalingFactor / 25);
            const double opacityBonus = 1 + MAX_OPACITY_BONUS * (1 - current.opacityAt(obj->obj.startTime, &mods));

            result += stackNerf * opacityBonus * scalingFactor * jumpDistance / cumulativeStrainTime;

            if (obj->angle() && current.angle() && std::abs(*obj->angle() - *current.angle()) < 0.02) {
                angleRepeatCount += std::max(0.0, 1 - 0.1 * i);
            }
        }
        last = obj;
    }

    result = std::pow(smallDistNerf * result, 2.0);

    if (mods.has(ModId::Hidden)) {
        result *= 1 + HIDDEN_BONUS;
    } else if (droid && mods.has(ModId::Traceable)) {
        result *= 1 + (current.obj.kind() == HitObjectKind::Circle ? TRACEABLE_CIRCLE_BONUS : TRACEABLE_OBJECT_BONUS);
    }

    result *= MIN_ANGLE_MULTIPLIER + (1 - MIN_ANGLE_MULTIPLIER) / (angleRepeatCount + 1);

    double sliderBonus = 0.0;
    if (isSlider(current.obj)) {
        const auto& s = static_cast<const Slider&>(current.obj);
        const double pixelTravelDistance = current.lazyTravelDistance / scalingFactor;
        sliderBonus = std::pow(std::max(0.0, pixelTravelDistance / current.travelTime - MIN_VELOCITY), 0.5);
        sliderBonus *= pixelTravelDistance;
        // Standard always divides; droid only with repeats. Dividing by 1 is exact, so equivalent.
        sliderBonus /= s.repeatCount() + 1;
    }

    result += sliderBonus * SLIDER_MULTIPLIER;
    return result;
}

} // namespace

// ---------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------

double acuteAngleAcuteness(double angle) { return du::smoothstep(angle, du::toRadians(140.0), du::toRadians(40.0)); }

double standardSnapAim(const DifficultyHitObject& current, bool withSliders) { return snapAim(current, withSliders); }
double droidSnapAim(const DifficultyHitObject& current, bool withSliders) { return snapAim(current, withSliders); }

double agility(const DifficultyHitObject& current) {
    if (isSpinner(current.obj)) return 0.0;

    const DifficultyHitObject* prev = current.previous(0);
    const double travelDistance = prev ? prev->lazyTravelDistance : 0.0;
    const double distance = travelDistance + current.lazyJumpDistance;
    const double distanceCap = current.normalizedDiameter() * 1.2;
    const double distanceScaled = std::min(distance, distanceCap) / distanceCap;

    double strain = distanceScaled * 1000 / current.strainTime;
    strain *= std::pow(current.smallCircleBonus(), 1.5);
    strain *= 1 / (1 - std::pow(0.2, current.strainTime / 1000));
    return strain;
}

double flowAim(const DifficultyHitObject& current, bool withSliders) {
    constexpr double VELOCITY_CHANGE_MULTIPLIER = 0.52;

    const DifficultyHitObject* last = current.previous(0);
    if (isSpinner(current.obj) || current.index <= 1 || (last && isSpinner(last->obj))) return 0.0;

    const DifficultyHitObject* lastLast = current.previous(1);

    const double currentDistance = withSliders ? current.lazyJumpDistance : current.jumpDistance;
    const double prevDistance = withSliders ? last->lazyJumpDistance : last->jumpDistance;

    double currentVelocity = currentDistance / current.strainTime;
    if (isSlider(last->obj) && withSliders) {
        double sliderDistance = last->lazyTravelDistance + current.lazyJumpDistance;
        currentVelocity = std::max(currentVelocity, sliderDistance / current.strainTime);
    }
    const double prevVelocity = prevDistance / last->strainTime;

    double difficulty = currentVelocity;
    difficulty *= std::sqrt(current.smallCircleBonus());
    difficulty *= 1 + std::min(0.25, std::pow((std::max(current.strainTime, last->strainTime) -
                                                std::min(current.strainTime, last->strainTime)) / 50,
                                               4));

    const auto currentAngle = current.angle();
    const auto lastAngle = last->angle();

    if (currentAngle && lastAngle) {
        const double angleDifference = std::abs(*currentAngle - *lastAngle);
        const double angleDifferenceAdjusted = std::sin(angleDifference / 2) * 180;
        const double angularVelocity = angleDifferenceAdjusted / (current.strainTime * 0.1);
        difficulty *= 0.8 + std::sqrt(angularVelocity / 270);
    }

    double overlappedNotesWeight = 1.0;
    if (current.index > 2) {
        const double o1 = overlapFactor(current.obj, last->obj);
        const double o2 = overlapFactor(current.obj, lastLast->obj);
        const double o3 = overlapFactor(last->obj, lastLast->obj);
        overlappedNotesWeight = 1 - o1 * o2 * o3;
    }

    if (currentAngle) difficulty += currentVelocity * acuteAngleAcuteness(*currentAngle) * overlappedNotesWeight;

    if (std::max(currentVelocity, prevVelocity) > 0) {
        if (withSliders) currentVelocity = currentDistance / current.strainTime;

        const double distanceRatio =
            du::smoothstep(std::abs(prevVelocity - currentVelocity) / std::max(prevVelocity, currentVelocity), 0.0, 1.0);
        const double overlapVelocityBuff =
            std::min(current.normalizedDiameter() * 1.25 / std::min(current.strainTime, last->strainTime),
                     std::abs(prevVelocity - currentVelocity));
        difficulty += overlapVelocityBuff * distanceRatio * overlappedNotesWeight * VELOCITY_CHANGE_MULTIPLIER;
    }

    if (isSlider(current.obj) && withSliders) difficulty += current.travelDistance / current.travelTime;

    difficulty = std::pow(difficulty, 1.45);
    return difficulty * du::smootherstep(currentDistance, 0.0, static_cast<double>(current.normalizedRadius()));
}

double standardSpeed(const DifficultyHitObject& current) {
    constexpr double MIN_SPEED_BONUS = 200.0;
    if (isSpinner(current.obj)) return 0.0;

    double strainTime = current.strainTime;
    const double doubletapness = 1 - current.getDoubletapness(current.next(0));

    strainTime /= kt::coerceIn(strainTime / current.fullGreatWindow / 0.93, 0.92, 1.0);

    double speedBonus = 0.0;
    if (du::millisecondsToBPM(strainTime) > MIN_SPEED_BONUS) {
        speedBonus = 0.75 * std::pow((du::bpmToMilliseconds(MIN_SPEED_BONUS) - strainTime) / 40, 2);
    }

    double difficulty = (1 + speedBonus) * 1000 / strainTime;
    difficulty *= 1 / (1 - std::pow(0.3, current.strainTime / 1000));
    return difficulty * doubletapness;
}

double droidTap(const DifficultyHitObject& current, bool considerCheesability) {
    constexpr double MIN_SPEED_BONUS = 200.0;
    if (current.index < 0 || isSpinner(current.obj) || current.isOverlapping(false)) return 0.0;

    const double doubletapness = considerCheesability ? 1 - current.getDoubletapness(current.next(0)) : 1.0;

    double speedBonus = 1.0;
    if (du::millisecondsToBPM(current.strainTime) > MIN_SPEED_BONUS) {
        speedBonus += 0.75 * std::pow(du::erfFast((du::bpmToMilliseconds(MIN_SPEED_BONUS) - current.strainTime) / 40), 2);
    }

    double strain = speedBonus * 1000 / current.strainTime;
    strain *= 1 / (1 - std::pow(0.3, current.strainTime / 1000));
    return strain * std::pow(doubletapness, 1.5);
}

double standardRhythm(const DifficultyHitObject& current) {
    if (isSpinner(current.obj)) return 0.0;
    if (current.index <= 1) return 1.0;

    const int historicalNoteCount = std::min(current.index, 32);
    std::vector<const DifficultyHitObject*> history;
    history.reserve(historicalNoteCount);
    for (int i = 0; i < historicalNoteCount; ++i) history.push_back(current.previous(i));

    return rhythmFromHistory(current, history, true);
}

double droidRhythm(const DifficultyHitObject& current, bool useSliderAccuracy) {
    if (isSpinner(current.obj)) return 1.0;
    if (current.index <= 1) return 1.0;

    const int historicalNoteCount = std::min(current.index, 32);
    std::vector<const DifficultyHitObject*> valid;
    for (int i = 0; i < historicalNoteCount; ++i) {
        const DifficultyHitObject* prev = current.previous(i);
        if (!prev) break;
        if (!prev->isOverlapping(false)) valid.push_back(prev);
    }
    if (valid.size() < 3) return 1.0;

    // With ScoreV2 (slider accuracy) sliders are not halved.
    return rhythmFromHistory(current, valid, !useSliderAccuracy);
}

double standardFlashlight(const DifficultyHitObject& current, const ModSet& mods) { return flashlight(current, mods); }
double droidFlashlight(const DifficultyHitObject& current, const ModSet& mods) { return flashlight(current, mods); }
double standardReading(const DifficultyHitObject& current, const ModSet& mods) { return reading(current, mods); }
double droidReading(const DifficultyHitObject& current, const ModSet& mods) { return reading(current, mods); }

} // namespace odv::evaluators
