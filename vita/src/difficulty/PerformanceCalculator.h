#pragma once
// Ports of com.osudroid.difficulty.calculator.{PerformanceCalculator,
// StandardPerformanceCalculator, DroidPerformanceCalculator}, their parameter
// classes and the performance attribute classes.
//
// PerformanceCalculationParameters.populate(StatisticV2) and
// populateNestedSliderObjectParameters(replay data) depend on gameplay scoring
// and replay types and arrive with them; callers fill the fields directly.

#include <cstdint>
#include <optional>

#include "beatmaps/HitWindow.h"
#include "difficulty/DifficultyCalculator.h"

namespace odv {

struct PerformanceCalculationParameters {
    int maxCombo = 0;
    int countGreat = 0;
    int countOk = 0;
    int countMeh = 0;
    int countMiss = 0;
    // NOTE: the Kotlin calculator treats "both set" as classic slider
    // calculation; see the upstream-bug note in PerformanceCalculator.cpp.
    std::optional<int> nonComboBreakingSliderNestedMisses;
    std::optional<int> comboBreakingSliderNestedMisses;
};

struct DroidPerformanceCalculationParameters : PerformanceCalculationParameters {
    double tapPenalty = 1.0;
    double sliderCheeseAimPenalty = 1.0;  // SliderCheesePenalty.aim
    int64_t totalScore = 0;
};

struct PerformanceAttributes {
    double total = 0.0;
    double aim = 0.0;
    double accuracy = 0.0;
    double flashlight = 0.0;
    double reading = 0.0;
    double effectiveMissCount = 0.0;
};

struct StandardPerformanceAttributes : PerformanceAttributes {
    double speed = 0.0;
};

struct DroidPerformanceAttributes : PerformanceAttributes {
    double tap = 0.0;
    double tapPenalty = 1.0;
    double deviation = 0.0;
    double tapDeviation = 0.0;
    double aimSliderCheesePenalty = 1.0;
    double flashlightSliderCheesePenalty = 1.0;
};

// Shared score state (PerformanceCalculator base class).
class PerformanceCalculatorBase {
protected:
    int scoreMaxCombo_ = 0;
    int countGreat_ = 0;
    int countOk_ = 0;
    int countMeh_ = 0;
    int countMiss_ = 0;
    int nonComboBreakingSliderNestedMisses_ = 0;
    int comboBreakingSliderNestedMisses_ = 0;
    bool usingClassicSliderCalculation_ = false;

    int totalHits() const { return countGreat_ + countOk_ + countMeh_ + countMiss_; }
    int totalImperfectHits() const { return countOk_ + countMeh_ + countMiss_; }
    int totalSuccessfulHits() const { return countGreat_ + countOk_ + countMeh_; }
    double accuracy() const {
        return totalHits() > 0 ? (countGreat_ * 6.0 + countOk_ * 2 + countMeh_) / (totalHits() * 6) : 1.0;
    }

    void processBase(const PerformanceCalculationParameters& p);
    void resetBase(const DifficultyAttributes& a);

    double calculateEstimatedSliderBreaks(double topWeightedSliderFactor, double effectiveMissCount, int maxCombo) const;
    double calculateComboBasedEstimatedMissCount(const DifficultyAttributes& a) const;
    double calculateDeviation(double great, double ok, double meh, const HitWindow& window, double clockRate) const;
    static double strainBasedMissPenalty(double missCount, double difficultStrainCount);
};

class StandardPerformanceCalculator : PerformanceCalculatorBase {
public:
    static constexpr double FINAL_MULTIPLIER = 1.12;
    static constexpr double NORM_EXPONENT = 1.1;

    explicit StandardPerformanceCalculator(StandardDifficultyAttributes attributes) : attributes_(std::move(attributes)) {}

    // nullptr = SS with the beatmap's max combo (Kotlin: parameters == null).
    StandardPerformanceAttributes calculate(const PerformanceCalculationParameters* parameters = nullptr);

private:
    StandardDifficultyAttributes attributes_;
    double greatWindow_ = 0, okWindow_ = 0, mehWindow_ = 0;
    double approachRate_ = 0, overallDifficulty_ = 0;
    double aimEstimatedSliderBreaks_ = 0, effectiveMissCount_ = 0, speedDeviation_ = 0;

    double calculateAimValue() const;
    double calculateSpeedValue() const;
    double calculateAccuracyValue() const;
    double calculateFlashlightValue() const;
    double calculateReadingValue() const;
    double calculateSpeedDeviation() const;
    double calculateSpeedHighDeviationNerf() const;
    double calculateTraceableBonus(double sliderFactor = 1.0) const;
    double comboScalingFactor() const;
};

class DroidPerformanceCalculator : PerformanceCalculatorBase {
public:
    static constexpr double FINAL_MULTIPLIER = 1.24;
    static constexpr double NORM_EXPONENT = 1.1;

    explicit DroidPerformanceCalculator(DroidDifficultyAttributes attributes) : attributes_(std::move(attributes)) {}

    // nullptr = SS with the beatmap's max combo. The "classic" (score-based)
    // path uses attributes.maximumScore and parameters->totalScore.
    DroidPerformanceAttributes calculate(const DroidPerformanceCalculationParameters* parameters = nullptr);

private:
    DroidDifficultyAttributes attributes_;
    HitWindow hitWindow_ = HitWindow::make(HitWindow::Type::Droid, 0.0);
    double effectiveMissCount_ = 0, aimSliderCheesePenalty_ = 1, tapPenalty_ = 1;
    int64_t totalScore_ = 0;
    double aimEstimatedSliderBreaks_ = 0, deviation_ = 0, tapDeviation_ = 0;

    double calculateAimValue() const;
    double calculateTapValue() const;
    double calculateAccuracyValue() const;
    double calculateFlashlightValue() const;
    double calculateReadingValue() const;
    double proportionalMissPenalty() const;
    double calculateDeviationBasedLengthScaling(double objectCount, bool punishForMemorization = false) const;
    double calculateTapDeviation() const;
    double calculateTapHighDeviationNerf() const;
    double calculateMaximumComboBasedMissCount() const;
};

} // namespace odv
