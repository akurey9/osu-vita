#pragma once
// Ports of com.osudroid.difficulty.skills.*.

#include <deque>
#include <utility>
#include <vector>

#include "difficulty/DifficultyHitObject.h"
#include "mods/ModSet.h"

namespace odv {

struct DifficultSlider {
    int index;
    double difficultyRating;
};

// --- Bases ------------------------------------------------------------------

class Skill {
public:
    explicit Skill(ModSet mods) : mods_(std::move(mods)) {}
    virtual ~Skill() = default;

    std::vector<double> objectDifficulties;

    void process(DifficultyHitObject& current) {
        if (current.index < 0) return;
        objectDifficulties.push_back(processInternal(current));
    }

    virtual double difficultyValue() = 0;

protected:
    ModSet mods_;
    virtual double processInternal(DifficultyHitObject& current) = 0;
};

// StrainSkill: fixed 400 ms sections. Only the flashlight skills use it, and
// both override difficultyValue(), so reduceHighestStrainPeaks is not needed.
class StrainSkill : public Skill {
public:
    using Skill::Skill;
    std::vector<double> currentStrainPeaks() const {
        auto peaks = strainPeaks_;
        peaks.push_back(currentSectionPeak_);
        return peaks;
    }

protected:
    double processInternal(DifficultyHitObject& current) override;
    virtual double calculateCurrentSectionStart(const DifficultyHitObject& current) const = 0;
    virtual double strainValueAt(const DifficultyHitObject& current) = 0;
    virtual double calculateInitialStrain(double time, const DifficultyHitObject& current) = 0;

private:
    static constexpr int SECTION_LENGTH = 400;
    std::vector<double> strainPeaks_;
    double currentSectionPeak_ = 0.0;
    double currentSectionEnd_ = 0.0;
};

struct StrainPeak {
    double value;
    double sectionLength;  // kotlin.math.round (half-even) of the given length
    StrainPeak(double v, double len);
};

class VariableLengthStrainSkill : public Skill {
public:
    using Skill::Skill;

    double difficultyValue() override;
    double countTopWeightedStrains(double difficultyValue) const;
    std::vector<StrainPeak> currentStrainPeaks() const;

    static double difficultyToPerformance(double difficulty);

protected:
    static constexpr double decayWeight = 0.9;
    static constexpr double maxSectionLength = 400.0;

    double processInternal(DifficultyHitObject& current) override;
    virtual double strainValueAt(const DifficultyHitObject& current) = 0;
    virtual double calculateInitialStrain(double time, const DifficultyHitObject& current) = 0;

private:
    double currentSectionPeak_ = 0.0;
    double currentSectionBegin_ = 0.0;
    double currentSectionEnd_ = 0.0;
    double totalLength_ = 0.0;
    std::deque<std::pair<double, double>> queuedStrains_;  // (strain, startTime)
    std::vector<StrainPeak> strainPeaks_;                  // sorted ascending by value

    void backfillPeaks(const DifficultyHitObject& current);
    void saveCurrentPeak(double sectionLength);
};

class HarmonicSkill : public Skill {
public:
    using Skill::Skill;

    double difficultyValue() override;
    virtual double countTopWeightedObjectDifficulties(double difficultyValue) const;

    static double difficultyToPerformance(double difficulty);

protected:
    double noteWeightSum_ = 0.0;
    virtual double harmonicScale() const { return 1.0; }
    virtual double decayExponent() const { return 0.9; }
    virtual void applyDifficultyTransformation(std::vector<double>&) {}

    double processInternal(DifficultyHitObject& current) override { return objectDifficultyOf(current); }
    virtual double objectDifficultyOf(DifficultyHitObject& current) = 0;
};

// --- Aim (both modes) ---------------------------------------------------------

class AimSkill : public VariableLengthStrainSkill {
public:
    AimSkill(GameMode mode, ModSet mods, bool withSliders)
        : VariableLengthStrainSkill(std::move(mods)), withSliders(withSliders), mode_(mode) {}

    const bool withSliders;
    std::vector<DifficultSlider> sliderVelocities;  // droid only

    double difficultyValue() override;
    double countDifficultSliders() const;
    double countTopWeightedSliders(double difficultyValue) const;

protected:
    double strainValueAt(const DifficultyHitObject& current) override;
    double calculateInitialStrain(double time, const DifficultyHitObject& current) override;

private:
    GameMode mode_;
    double currentStrain_ = 0.0;
    std::vector<double> sliderStrains_;
    double maxSliderStrain_ = 0.0;

    double calculateAdjustedDifficulty(const DifficultyHitObject& current) const;
    double calculateTotalValue(double snap, double agility, double flow) const;
    std::vector<StrainPeak> getReducedStrainPeaks() const;
};

// --- Speed / tap ------------------------------------------------------------

class StandardSpeed : public HarmonicSkill {
public:
    using HarmonicSkill::HarmonicSkill;
    double relevantNoteCount() const;
    double countTopWeightedSliders(double difficultyValue) const;

protected:
    double harmonicScale() const override { return 20.0; }
    double objectDifficultyOf(DifficultyHitObject& current) override;

private:
    double currentDifficulty_ = 0.0;
    double maxDifficulty_ = 0.0;
    std::vector<double> sliderDifficulties_;
};

class DroidTap : public HarmonicSkill {
public:
    DroidTap(ModSet mods, bool considerCheesability)
        : HarmonicSkill(std::move(mods)), considerCheesability(considerCheesability) {}
    const bool considerCheesability;
    double relevantNoteCount() const;
    double countTopWeightedSliders(double difficultyValue) const;

protected:
    double harmonicScale() const override { return 20.0; }
    double objectDifficultyOf(DifficultyHitObject& current) override;

private:
    double currentDifficulty_ = 0.0;
    double maxDifficulty_ = 0.0;
    std::vector<double> sliderDifficulties_;
};

class DroidRhythm : public HarmonicSkill {
public:
    explicit DroidRhythm(ModSet mods);

protected:
    double harmonicScale() const override { return 25.0; }
    double decayExponent() const override { return 0.8; }
    double objectDifficultyOf(DifficultyHitObject& current) override;

private:
    double currentDifficulty_ = 0.0;
    bool useSliderAccuracy_;
};

// --- Flashlight -------------------------------------------------------------

class FlashlightSkill : public StrainSkill {
public:
    FlashlightSkill(GameMode mode, ModSet mods, int totalObjects)
        : StrainSkill(std::move(mods)), mode_(mode), totalObjects_(totalObjects) {}

    double difficultyValue() override;
    static double difficultyToPerformance(double difficulty);

protected:
    double calculateCurrentSectionStart(const DifficultyHitObject& current) const override;
    double strainValueAt(const DifficultyHitObject& current) override;
    double calculateInitialStrain(double time, const DifficultyHitObject& current) override;

private:
    GameMode mode_;
    int totalObjects_;
    double currentStrain_ = 0.0;
    double calculateAdjustedDifficulty(const DifficultyHitObject& current) const;
};

// --- Reading ----------------------------------------------------------------

class ReadingSkill : public HarmonicSkill {
public:
    ReadingSkill(GameMode mode, ModSet mods, double clockRate, const std::vector<std::unique_ptr<HitObject>>& hitObjects)
        : HarmonicSkill(std::move(mods)), mode_(mode), clockRate_(clockRate), hitObjects_(hitObjects) {}

    double countTopWeightedObjectDifficulties(double difficultyValue) const override;

protected:
    void applyDifficultyTransformation(std::vector<double>& difficulties) override;
    double objectDifficultyOf(DifficultyHitObject& current) override;

private:
    GameMode mode_;
    double clockRate_;
    const std::vector<std::unique_ptr<HitObject>>& hitObjects_;
    double currentDifficulty_ = 0.0;

    int calculateReducedNoteCount() const;
};

} // namespace odv
