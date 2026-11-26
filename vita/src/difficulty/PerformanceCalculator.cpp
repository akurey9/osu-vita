#include "difficulty/PerformanceCalculator.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "beatmaps/Sections.h"
#include "difficulty/DifficultyUtils.h"
#include "difficulty/Skills.h"

namespace odv {
namespace du = diff_utils;

namespace {
constexpr double INF = std::numeric_limits<double>::infinity();
const double SQRT2 = std::sqrt(2.0);

double inverseDifficultyRange(double value, double diff0, double diff5, double diff10) {
    auto sign = [](double x) { return x > 0 ? 1.0 : (x < 0 ? -1.0 : x); };  // Math.signum
    if (sign(value - diff5) == sign(diff10 - diff0)) return (value - diff5) / (diff10 - diff5) * 5 + 5;
    return (value - diff5) / (diff5 - diff0) * 5 + 5;
}

double rateAdjustedApproachRate(double approachRate, double clockRate) {
    const double preempt =
        BeatmapDifficulty::difficultyRange(approachRate, HitObject::PREEMPT_MAX, HitObject::PREEMPT_MID, HitObject::PREEMPT_MIN) /
        clockRate;
    return inverseDifficultyRange(preempt, HitObject::PREEMPT_MAX, HitObject::PREEMPT_MID, HitObject::PREEMPT_MIN);
}

// Shared "excess difficulty" nerf for speed (standard) and tap (droid).
double highDeviationNerf(double value, double deviation, double base, double scaleAt, double t0, double t1) {
    if (deviation == INF) return 0.0;
    const double cutoff = 100 + base * std::pow(scaleAt / deviation, 6.5);
    if (value <= cutoff) return 1.0;

    const int scale = 50;
    const double adjusted = scale * (std::log((value - cutoff) / scale + 1) + cutoff / scale);
    const double t = 1 - du::reverseLinear(deviation, t0, t1);
    return du::linear(adjusted, value, t) / value;
}
} // namespace

// ---------------------------------------------------------------------------
// Base
// ---------------------------------------------------------------------------

void PerformanceCalculatorBase::processBase(const PerformanceCalculationParameters& p) {
    scoreMaxCombo_ = p.maxCombo;
    countGreat_ = p.countGreat;
    countOk_ = p.countOk;
    countMeh_ = p.countMeh;
    countMiss_ = p.countMiss;
    // SUSPECTED UPSTREAM BUG, reproduced for parity with the Android client:
    // PerformanceCalculator.kt:126 sets "classic" when BOTH nested-miss counts are
    // present, but PerformanceCalculationParameters.usingClassicSliderCalculation
    // (and the KDoc on the nested-miss fields) define classic as EITHER missing.
    usingClassicSliderCalculation_ = p.comboBreakingSliderNestedMisses.has_value() &&
                                     p.nonComboBreakingSliderNestedMisses.has_value();
    nonComboBreakingSliderNestedMisses_ = p.nonComboBreakingSliderNestedMisses.value_or(0);
    comboBreakingSliderNestedMisses_ = p.comboBreakingSliderNestedMisses.value_or(0);
}

void PerformanceCalculatorBase::resetBase(const DifficultyAttributes& a) {
    scoreMaxCombo_ = a.maxCombo;
    countGreat_ = a.hitCircleCount + a.sliderCount + a.spinnerCount;
    countOk_ = countMeh_ = countMiss_ = 0;
    usingClassicSliderCalculation_ = false;
    nonComboBreakingSliderNestedMisses_ = comboBreakingSliderNestedMisses_ = 0;
}

double PerformanceCalculatorBase::calculateEstimatedSliderBreaks(double topWeightedSliderFactor, double effectiveMissCount,
                                                                 int maxCombo) const {
    const int nonMissMistakes = countOk_ + countMeh_;
    if (!usingClassicSliderCalculation_ || nonMissMistakes == 0) return 0.0;

    const double missedComboPercent = 1 - static_cast<double>(scoreMaxCombo_) / maxCombo;
    double estimated = std::min(static_cast<double>(nonMissMistakes), effectiveMissCount * topWeightedSliderFactor);
    const double nonMissMistakeAdjustment = (nonMissMistakes - estimated + 4.5) / (nonMissMistakes + 4);
    estimated *= du::smoothstep(effectiveMissCount, 1.0, 2.0);
    return estimated * nonMissMistakeAdjustment * du::logistic(missedComboPercent, 0.33, 15.0, 1.0);
}

double PerformanceCalculatorBase::calculateComboBasedEstimatedMissCount(const DifficultyAttributes& a) const {
    double missCount = countMiss_;
    if (a.sliderCount <= 0) return missCount;

    if (usingClassicSliderCalculation_) {
        const double likelyMissedSliderEndPortion = 0.04 + 0.06 * std::pow(std::min(1.0, a.aimTopWeightedSliderFactor), 2);
        const double fullComboThreshold =
            a.maxCombo - std::min(4 + likelyMissedSliderEndPortion * a.sliderCount, static_cast<double>(a.sliderCount));

        if (scoreMaxCombo_ < fullComboThreshold) missCount = fullComboThreshold / std::max(1, scoreMaxCombo_);

        missCount = std::min(missCount, static_cast<double>(totalImperfectHits()));

        const int maxPossibleSliderBreaks = std::min(a.sliderCount, (a.maxCombo - scoreMaxCombo_) / 2);  // int division
        const double sliderBreaks = missCount - countMiss_;
        if (sliderBreaks > maxPossibleSliderBreaks) missCount = static_cast<double>(countMiss_) + maxPossibleSliderBreaks;
    } else {
        const double fullComboThreshold = static_cast<double>(a.maxCombo) - nonComboBreakingSliderNestedMisses_;
        if (scoreMaxCombo_ < fullComboThreshold) missCount = fullComboThreshold / std::max(1, scoreMaxCombo_);
        missCount = std::min(missCount, comboBreakingSliderNestedMisses_ + static_cast<double>(countMiss_));
    }
    return missCount;
}

double PerformanceCalculatorBase::calculateDeviation(double great, double ok, double meh, const HitWindow& window,
                                                     double clockRate) const {
    if (great + ok + meh <= 0) return INF;

    const double greatWindow = window.greatWindow() / clockRate;
    const double okWindow = window.okWindow() / clockRate;
    const double mehWindow = window.mehWindow() / clockRate;

    const double n = std::max(1.0, great + ok);
    const double z = 2.32634787404;
    const double p = great / n;
    const double pLowerBound =
        std::min(p, (n * p + z * z / 2) / (n + z * z) - z / (n + z * z) * std::sqrt(n * p * (1 - p) + z * z / 4));

    double deviation;
    if (pLowerBound > 0.01) {
        deviation = greatWindow / (SQRT2 * du::erfInvFast(pLowerBound));
        const double okTail = std::sqrt(2 / du::PI) * okWindow * std::exp(-0.5 * std::pow(okWindow / deviation, 2)) /
                              (deviation * du::erfFast(okWindow / (SQRT2 * deviation)));
        deviation *= std::sqrt(1 - okTail);
    } else {
        deviation = okWindow / std::sqrt(3.0);
    }

    const double mehVariance = (std::pow(mehWindow, 2) + okWindow * mehWindow + std::pow(okWindow, 2)) / 3;
    return std::sqrt(((great + ok) * std::pow(deviation, 2) + meh * mehVariance) / (great + ok + meh));
}

double PerformanceCalculatorBase::strainBasedMissPenalty(double missCount, double difficultStrainCount) {
    if (missCount == 0.0) return 1.0;
    return 0.93 / (missCount / (4 * std::log(std::max(1.0, difficultStrainCount))) + 1);
}

// ---------------------------------------------------------------------------
// osu!standard
// ---------------------------------------------------------------------------

StandardPerformanceAttributes StandardPerformanceCalculator::calculate(const PerformanceCalculationParameters* params) {
    if (params) processBase(*params);
    else resetBase(attributes_);

    const auto& a = attributes_;
    StandardPerformanceAttributes out;
    double multiplier = FINAL_MULTIPLIER;

    effectiveMissCount_ = kt::coerceIn(calculateComboBasedEstimatedMissCount(a), static_cast<double>(countMiss_),
                                       static_cast<double>(totalHits()));

    const HitWindow window = HitWindow::make(HitWindow::Type::Standard, a.overallDifficulty);
    greatWindow_ = window.greatWindow() / a.clockRate;
    okWindow_ = window.okWindow() / a.clockRate;
    mehWindow_ = window.mehWindow() / a.clockRate;
    approachRate_ = rateAdjustedApproachRate(a.approachRate, a.clockRate);
    overallDifficulty_ = (79.5 - greatWindow_) / 6;

    if (a.mods.has(ModId::NoFail)) multiplier *= std::max(0.9, 1 - 0.02 * effectiveMissCount_);

    if (a.mods.has(ModId::Relax)) {
        const double okMul = 0.75 * std::max(0.0, overallDifficulty_ > 0 ? 1 - overallDifficulty_ / 13.33 : 1.0);
        const double mehMul = std::max(0.0, overallDifficulty_ > 0 ? 1 - std::pow(overallDifficulty_ / 13.33, 5) : 1.0);
        effectiveMissCount_ =
            std::min(effectiveMissCount_ + countOk_ * okMul + countMeh_ * mehMul, static_cast<double>(totalHits()));
    }

    aimEstimatedSliderBreaks_ = calculateEstimatedSliderBreaks(a.aimTopWeightedSliderFactor, effectiveMissCount_, a.maxCombo);
    speedDeviation_ = calculateSpeedDeviation();

    out.effectiveMissCount = effectiveMissCount_;
    out.aim = calculateAimValue();
    out.speed = calculateSpeedValue();
    out.accuracy = calculateAccuracyValue();
    out.flashlight = calculateFlashlightValue();
    out.reading = calculateReadingValue();

    const double cognition = StandardDifficultyCalculator::sumCognitionDifficulty(out.reading, out.flashlight);
    out.total = du::norm(NORM_EXPONENT, {out.aim, out.speed, out.accuracy, cognition}) * multiplier;
    return out;
}

double StandardPerformanceCalculator::calculateAimValue() const {
    const auto& a = attributes_;
    if (a.mods.has(ModId::Autopilot)) return 0.0;

    double aimDifficulty = a.aimDifficulty;
    if (a.aimDifficultSliderCount > 0) {
        const double improperlyFollowed =
            usingClassicSliderCalculation_
                ? kt::coerceIn(static_cast<double>(std::min(totalImperfectHits(), a.maxCombo - scoreMaxCombo_)), 0.0,
                               a.aimDifficultSliderCount)
                : kt::coerceIn(static_cast<double>(nonComboBreakingSliderNestedMisses_ + comboBreakingSliderNestedMisses_), 0.0,
                               a.aimDifficultSliderCount);
        aimDifficulty *= (1 - a.aimSliderFactor) * std::pow(1 - improperlyFollowed / a.aimDifficultSliderCount, 3) +
                         a.aimSliderFactor;
    }

    double aimValue = VariableLengthStrainSkill::difficultyToPerformance(aimDifficulty);

    const int th = totalHits();
    const double lengthBonus = 0.95 + 0.35 * std::min(1.0, th / 2000.0) + (th > 2000 ? std::log10(th / 2000.0) * 0.5 : 0.0);
    aimValue *= lengthBonus;

    if (effectiveMissCount_ > 0) {
        const double relevantMissCount =
            std::min(effectiveMissCount_ + aimEstimatedSliderBreaks_,
                     totalImperfectHits() + static_cast<double>(comboBreakingSliderNestedMisses_));
        aimValue *= strainBasedMissPenalty(relevantMissCount, a.aimDifficultStrainCount);
    }

    if (a.mods.has(ModId::Traceable)) aimValue *= 1 + calculateTraceableBonus(a.aimSliderFactor);

    aimValue *= accuracy();
    return aimValue;
}

double StandardPerformanceCalculator::calculateSpeedValue() const {
    const auto& a = attributes_;
    if (a.mods.has(ModId::Relax) || speedDeviation_ == INF) return 0.0;

    double speedValue = HarmonicSkill::difficultyToPerformance(a.speedDifficulty);

    if (effectiveMissCount_ > 0) {
        const double breaks = calculateEstimatedSliderBreaks(a.speedTopWeightedSliderFactor, effectiveMissCount_, a.maxCombo);
        const double relevantMissCount = std::min(effectiveMissCount_ + breaks,
                                                  totalImperfectHits() + static_cast<double>(comboBreakingSliderNestedMisses_));
        speedValue *= strainBasedMissPenalty(relevantMissCount, a.speedDifficultStrainCount);
    }

    if (a.mods.has(ModId::Traceable)) speedValue *= 1 + calculateTraceableBonus();

    speedValue *= calculateSpeedHighDeviationNerf();

    const double effectiveHitWindow = 20 * std::pow(4 / a.speedDifficulty, 0.35);
    const double effectiveAccuracy = du::erfFast(effectiveHitWindow / speedDeviation_);
    speedValue *= std::pow(effectiveAccuracy, 2);
    return speedValue;
}

double StandardPerformanceCalculator::calculateAccuracyValue() const {
    const auto& a = attributes_;
    if (a.mods.has(ModId::Relax)) return 0.0;

    const int withAccuracy = a.hitCircleCount + (a.mods.has(ModId::ScoreV2) ? a.sliderCount : 0);
    const double betterAccuracyPercentage =
        withAccuracy > 0 ? std::max(0.0, ((countGreat_ - (totalHits() - withAccuracy)) * 6.0 + countOk_ * 2 + countMeh_) /
                                             (withAccuracy * 6))
                         : 0.0;

    double value = std::pow(1.52163, overallDifficulty_) * std::pow(betterAccuracyPercentage, 24.0) * 2.83;
    value *= std::pow(withAccuracy / 1000.0, withAccuracy < 1000 ? 0.3 : 0.1);

    if (a.mods.has(ModId::Traceable)) value *= 1 + 0.08 * du::reverseLinear(approachRate_, 11.5, 10.0);
    return value;
}

double StandardPerformanceCalculator::calculateFlashlightValue() const {
    const auto& a = attributes_;
    if (!a.mods.has(ModId::Flashlight)) return 0.0;

    double value = FlashlightSkill::difficultyToPerformance(a.flashlightDifficulty);
    if (effectiveMissCount_ > 0) {
        value *= 0.97 * std::pow(1 - std::pow(effectiveMissCount_ / totalHits(), 0.775), std::pow(effectiveMissCount_, 0.875));
    }
    value *= comboScalingFactor();
    value *= 0.5 + accuracy() / 2;
    return value;
}

double StandardPerformanceCalculator::calculateReadingValue() const {
    const auto& a = attributes_;
    double value = HarmonicSkill::difficultyToPerformance(a.readingDifficulty);
    if (effectiveMissCount_ > 0) {
        value *= strainBasedMissPenalty(effectiveMissCount_ + aimEstimatedSliderBreaks_, a.readingDifficultNoteCount);
    }
    value *= std::pow(accuracy(), 3);
    return value;
}

double StandardPerformanceCalculator::calculateSpeedDeviation() const {
    if (totalSuccessfulHits() == 0) return INF;

    const auto& a = attributes_;
    const double speedNoteCount = a.speedNoteCount + (totalHits() - a.speedNoteCount) * 0.1;
    const double miss = std::min(static_cast<double>(countMiss_), speedNoteCount);
    const double meh = std::min(static_cast<double>(countMeh_), speedNoteCount - miss);
    const double ok = std::min(static_cast<double>(countOk_), speedNoteCount - miss - meh);
    const double great = std::max(0.0, speedNoteCount - miss - meh - ok);

    return calculateDeviation(great, ok, meh, HitWindow::make(HitWindow::Type::Standard, a.overallDifficulty), a.clockRate);
}

double StandardPerformanceCalculator::calculateSpeedHighDeviationNerf() const {
    return highDeviationNerf(HarmonicSkill::difficultyToPerformance(attributes_.speedDifficulty), speedDeviation_, 220, 22,
                             22.0, 27.0);
}

double StandardPerformanceCalculator::calculateTraceableBonus(double sliderFactor) const {
    const double highArVisibility = 0.5 + std::pow(sliderFactor, 6) / 2;
    const double lowArVisibility = std::pow(sliderFactor, 6);

    double bonus = 0.0275;
    bonus += 0.025 * (12.0 - std::max(approachRate_, 7.0)) * highArVisibility;
    if (approachRate_ < 7) bonus += 0.025 * (7 - std::max(approachRate_, 0.0)) * lowArVisibility;
    if (approachRate_ < 0) bonus += 0.025 * (1 - std::pow(1.5, approachRate_)) * lowArVisibility;
    return bonus;
}

double StandardPerformanceCalculator::comboScalingFactor() const {
    if (attributes_.maxCombo <= 0) return 0.0;
    return std::min(std::pow(static_cast<double>(scoreMaxCombo_) / attributes_.maxCombo, 0.8), 1.0);
}

// ---------------------------------------------------------------------------
// osu!droid
// ---------------------------------------------------------------------------

DroidPerformanceAttributes DroidPerformanceCalculator::calculate(const DroidPerformanceCalculationParameters* params) {
    if (params) {
        processBase(*params);
        aimSliderCheesePenalty_ = params->sliderCheeseAimPenalty;
        totalScore_ = params->totalScore;
        tapPenalty_ = params->tapPenalty;
    } else {
        resetBase(attributes_);
        effectiveMissCount_ = 0.0;
        aimSliderCheesePenalty_ = 1.0;
        totalScore_ = 0;
        tapPenalty_ = 1.0;
    }

    const auto& a = attributes_;
    hitWindow_ = HitWindow::make(a.mods.has(ModId::Precise) ? HitWindow::Type::PreciseDroid : HitWindow::Type::Droid,
                                 a.overallDifficulty);

    DroidPerformanceAttributes out;
    double multiplier = FINAL_MULTIPLIER;

    if (usingClassicSliderCalculation_) {
        const int64_t remainingScore = a.maximumScore - totalScore_;
        const double scoreBasedMissCount =
            std::max(1.0, static_cast<double>(totalScore_ - remainingScore) / static_cast<double>(totalScore_));
        effectiveMissCount_ = std::min(scoreBasedMissCount, calculateMaximumComboBasedMissCount());
    } else {
        effectiveMissCount_ = calculateComboBasedEstimatedMissCount(a);
    }

    effectiveMissCount_ = kt::coerceIn(effectiveMissCount_, static_cast<double>(countMiss_), static_cast<double>(totalHits()));

    if (a.mods.has(ModId::NoFail)) multiplier *= std::max(0.9, 1 - 0.02 * effectiveMissCount_);

    if (a.mods.has(ModId::Relax)) {
        const double greatWindow = hitWindow_.greatWindow() / a.clockRate;
        const double od = (79.5 - greatWindow) / 6;
        const double okMul = 0.75 * std::max(0.0, od > 0 ? 1 - od / 13.33 : 1.0);
        const double mehMul = std::max(0.0, od > 0 ? 1 - std::pow(od / 13.33, 5) : 1.0);
        effectiveMissCount_ =
            std::min(effectiveMissCount_ + countOk_ * okMul + countMeh_ * mehMul, static_cast<double>(totalHits()));
    }

    aimEstimatedSliderBreaks_ = calculateEstimatedSliderBreaks(a.aimTopWeightedSliderFactor, effectiveMissCount_, a.maxCombo);
    deviation_ = calculateDeviation(countGreat_, countOk_, countMeh_, hitWindow_, a.clockRate);
    tapDeviation_ = calculateTapDeviation();

    out.deviation = deviation_;
    out.tapDeviation = tapDeviation_;
    out.effectiveMissCount = effectiveMissCount_;
    out.aim = calculateAimValue();
    out.tap = calculateTapValue();
    out.accuracy = calculateAccuracyValue();
    out.flashlight = calculateFlashlightValue();
    out.reading = calculateReadingValue();

    const double cognition = DroidDifficultyCalculator::sumCognitionDifficulty(out.reading, out.flashlight);
    out.total = du::norm(NORM_EXPONENT, {out.aim, out.tap, out.accuracy, cognition}) * multiplier;
    return out;
}

double DroidPerformanceCalculator::calculateAimValue() const {
    const auto& a = attributes_;
    if (a.mods.has(ModId::Autopilot)) return 0.0;

    double aimDifficulty = a.aimDifficulty;
    if (a.aimDifficultSliderCount > 0) {
        const double improperlyFollowed =
            usingClassicSliderCalculation_
                ? kt::coerceIn(static_cast<double>(std::min(totalImperfectHits(), a.maxCombo - scoreMaxCombo_)), 0.0,
                               a.aimDifficultSliderCount)
                : kt::coerceIn(static_cast<double>(nonComboBreakingSliderNestedMisses_ + comboBreakingSliderNestedMisses_), 0.0,
                               a.aimDifficultSliderCount);
        aimDifficulty *= a.aimSliderFactor +
                         (1 - a.aimSliderFactor) * std::pow(1 - improperlyFollowed / a.aimDifficultSliderCount, 3);
    }

    double aimValue = VariableLengthStrainSkill::difficultyToPerformance(aimDifficulty);

    if (effectiveMissCount_ > 0) {
        const double relevantMissCount =
            std::min(effectiveMissCount_ + aimEstimatedSliderBreaks_,
                     totalImperfectHits() + static_cast<double>(comboBreakingSliderNestedMisses_));
        aimValue *= std::min(strainBasedMissPenalty(relevantMissCount, a.aimDifficultStrainCount), proportionalMissPenalty());
    }

    aimValue *= calculateDeviationBasedLengthScaling(static_cast<double>(totalHits()));
    aimValue *= aimSliderCheesePenalty_;
    aimValue *= 1.025 * std::pow(du::erfFast(25 / (SQRT2 * deviation_)), 0.475);
    return aimValue;
}

double DroidPerformanceCalculator::calculateTapValue() const {
    const auto& a = attributes_;
    double tapValue = HarmonicSkill::difficultyToPerformance(a.tapDifficulty);

    if (effectiveMissCount_ > 0) {
        const double breaks = calculateEstimatedSliderBreaks(a.tapTopWeightedSliderFactor, effectiveMissCount_, a.maxCombo);
        const double relevantMissCount = std::min(effectiveMissCount_ + breaks,
                                                  totalImperfectHits() + static_cast<double>(comboBreakingSliderNestedMisses_));
        tapValue *= strainBasedMissPenalty(relevantMissCount, a.tapDifficultStrainCount);
    }

    tapValue *= std::min(1.0, calculateDeviationBasedLengthScaling(std::min(a.speedNoteCount, totalHits() / 1.45)));

    const double effectiveHitWindow = 35 * std::pow(4 / a.tapDifficulty, 1.8);
    const double effectiveAccuracy = du::erfFast(effectiveHitWindow / tapDeviation_);
    tapValue *= std::pow(effectiveAccuracy, 2);
    tapValue *= calculateTapHighDeviationNerf();
    tapValue /= tapPenalty_;
    return tapValue;
}

double DroidPerformanceCalculator::calculateAccuracyValue() const {
    const auto& a = attributes_;
    if (a.mods.has(ModId::Relax) || totalSuccessfulHits() == 0) return 0.0;

    double value = 650 * std::exp(-0.1 * deviation_);

    const int objectCount = a.mods.has(ModId::ScoreV2) ? totalHits() - a.spinnerCount : a.hitCircleCount;
    value *= std::pow(std::log(1 + (du::E - 1) * objectCount / 1000), objectCount < 1000 ? 0.5 : 0.25);
    value *= du::logistic(a.rhythmDifficulty, 1.0, 0.5, 1.8);
    value *= std::pow(0.97, std::max(0.0, effectiveMissCount_ - 1));
    return value;
}

double DroidPerformanceCalculator::calculateFlashlightValue() const {
    const auto& a = attributes_;
    if (!a.mods.has(ModId::Flashlight)) return 0.0;

    double value = FlashlightSkill::difficultyToPerformance(a.flashlightDifficulty);
    if (effectiveMissCount_ > 0) {
        value *= 0.97 * std::pow(1 - std::pow(effectiveMissCount_ / totalHits(), 0.775), std::pow(effectiveMissCount_, 0.875));
    }
    value *= du::erfFast(50 / (SQRT2 * deviation_));
    return value;
}

double DroidPerformanceCalculator::calculateReadingValue() const {
    const auto& a = attributes_;
    double value = HarmonicSkill::difficultyToPerformance(a.readingDifficulty);

    if (effectiveMissCount_ > 0) {
        value *= std::min(strainBasedMissPenalty(effectiveMissCount_ + aimEstimatedSliderBreaks_, a.readingDifficultNoteCount),
                          proportionalMissPenalty());
    }

    value *= std::min(1.0, calculateDeviationBasedLengthScaling(static_cast<double>(totalHits()), true));
    value *= 1.025 * std::pow(du::erfFast(25 / (SQRT2 * deviation_)), 1.25);
    return value;
}

double DroidPerformanceCalculator::proportionalMissPenalty() const {
    if (effectiveMissCount_ == 0.0) return 1.0;

    const double relevantMissCount = std::min(effectiveMissCount_ + aimEstimatedSliderBreaks_,
                                              totalImperfectHits() + static_cast<double>(comboBreakingSliderNestedMisses_));
    if (relevantMissCount == 0.0) return 1.0;

    const int th = totalHits();
    const double missProportion = (th - relevantMissCount) / (th + 1);
    const double noMissProportion = th / (th + 1.0);
    return du::erfInvFast(missProportion) / du::erfInvFast(noMissProportion) * std::pow(missProportion, 8);
}

double DroidPerformanceCalculator::calculateDeviationBasedLengthScaling(double objectCount, bool punishForMemorization) const {
    if (objectCount == 0.0) return 0.0;

    auto proportion = [](double notes) { return (notes - 0.5) / notes; };
    const double benchmarkNotes = 700.0;
    auto retryProportion = [](double p, double notes, double tries) {
        return p + std::sqrt(2 * p * (1 - p) / notes) * du::erfInvFast(1 / tries - 1);
    };

    double multiplier = std::max(
        0.0, du::erfInvFast(retryProportion(proportion(objectCount), objectCount, std::max(1.0, benchmarkNotes / objectCount))) /
                 du::erfInvFast(proportion(benchmarkNotes)));

    if (punishForMemorization) multiplier *= std::min(1.0, std::sqrt(objectCount / benchmarkNotes));
    return multiplier;
}

double DroidPerformanceCalculator::calculateTapDeviation() const {
    if (totalSuccessfulHits() == 0) return INF;

    const auto& a = attributes_;
    const double speedNoteCount = a.speedNoteCount + (totalHits() - a.speedNoteCount) * 0.1;
    const double miss = std::min(static_cast<double>(countMiss_), speedNoteCount);
    const double meh = std::min(static_cast<double>(countMeh_), speedNoteCount - miss);
    const double ok = std::min(static_cast<double>(countOk_), speedNoteCount - miss - meh);
    const double great = std::max(0.0, speedNoteCount - miss - meh - ok);
    return calculateDeviation(great, ok, meh, hitWindow_, a.clockRate);
}

double DroidPerformanceCalculator::calculateTapHighDeviationNerf() const {
    return highDeviationNerf(HarmonicSkill::difficultyToPerformance(attributes_.tapDifficulty), tapDeviation_, 250, 25, 25.0,
                             30.0);
}

double DroidPerformanceCalculator::calculateMaximumComboBasedMissCount() const {
    const auto& a = attributes_;
    double missCount = countMiss_;
    if (a.sliderCount <= 0) return missCount;

    const double likelyMissedSliderEndPortion = 0.04 + 0.06 * std::pow(std::min(1.0, a.aimTopWeightedSliderFactor), 2);
    const double fullComboThreshold =
        a.maxCombo - std::min(4 + likelyMissedSliderEndPortion * a.sliderCount, static_cast<double>(a.sliderCount));

    if (scoreMaxCombo_ < fullComboThreshold) {
        missCount = std::pow(fullComboThreshold / std::max(1, scoreMaxCombo_), 2.5);
    }

    missCount = std::min(missCount, static_cast<double>(totalImperfectHits()));

    const int maxPossibleSliderBreaks = std::min(a.sliderCount, (a.maxCombo - scoreMaxCombo_) / 2);
    const double sliderBreaks = missCount - countMiss_;
    if (sliderBreaks > maxPossibleSliderBreaks) missCount = static_cast<double>(countMiss_) + maxPossibleSliderBreaks;
    return missCount;
}

} // namespace odv
