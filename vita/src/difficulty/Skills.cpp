#include "difficulty/Skills.h"

#include <algorithm>
#include <cmath>

#include "difficulty/DifficultyUtils.h"
#include "difficulty/Evaluators.h"

namespace odv {
namespace du = diff_utils;

namespace {

bool isSlider(const HitObject& o) { return o.kind() == HitObjectKind::Slider; }

// Double.compareTo for the non-NaN values used here.
int compareDouble(double a, double b) { return a < b ? -1 : (a > b ? 1 : 0); }

// kotlin.collections binarySearch + addInPlace (List<T: Comparable>).
void addInPlace(std::vector<StrainPeak>& list, const StrainPeak& item) {
    int low = 0;
    int high = static_cast<int>(list.size()) - 1;
    int index = -1;
    while (low <= high) {
        int mid = static_cast<int>(static_cast<unsigned>(low + high) >> 1);
        int cmp = compareDouble(list[mid].value, item.value);
        if (cmp < 0) low = mid + 1;
        else if (cmp > 0) high = mid - 1;
        else {
            index = mid;
            break;
        }
    }
    if (index < 0) index = low;
    list.insert(list.begin() + index, item);
}

void sortByValueDescending(std::vector<StrainPeak>& v) {
    std::stable_sort(v.begin(), v.end(), [](const StrainPeak& a, const StrainPeak& b) { return a.value > b.value; });
}

} // namespace

// --- StrainSkill ----------------------------------------------------------------

double StrainSkill::processInternal(DifficultyHitObject& current) {
    // The first object doesn't generate a strain, so begin with an incremented section end.
    if (current.index == 0) currentSectionEnd_ = calculateCurrentSectionStart(current);

    while (current.startTime > currentSectionEnd_) {
        strainPeaks_.push_back(currentSectionPeak_);
        currentSectionPeak_ = calculateInitialStrain(currentSectionEnd_, current);
        currentSectionEnd_ += SECTION_LENGTH;
    }

    const double strain = strainValueAt(current);
    currentSectionPeak_ = std::max(strain, currentSectionPeak_);
    return strain;
}

// --- VariableLengthStrainSkill ------------------------------------------------------

StrainPeak::StrainPeak(double v, double len) : value(v), sectionLength(std::nearbyint(len)) {}

std::vector<StrainPeak> VariableLengthStrainSkill::currentStrainPeaks() const {
    auto peaks = strainPeaks_;
    peaks.emplace_back(currentSectionPeak_, currentSectionEnd_ - currentSectionBegin_);
    return peaks;
}

double VariableLengthStrainSkill::difficultyValue() {
    std::vector<StrainPeak> strains;
    for (const auto& p : currentStrainPeaks())
        if (p.value > 0) strains.push_back(p);

    std::stable_sort(strains.begin(), strains.end(), [](const StrainPeak& a, const StrainPeak& b) {
        if (a.value == b.value) return a.sectionLength > b.sectionLength;
        return a.value > b.value;
    });

    double time = 0.0;
    double difficulty = 0.0;
    for (const auto& s : strains) {
        const double start = time;
        const double end = time + s.sectionLength;
        difficulty += s.value * (std::pow(decayWeight, start) - std::pow(decayWeight, end));
        time = end;
    }
    return difficulty / (1 - decayWeight);
}

double VariableLengthStrainSkill::countTopWeightedStrains(double difficultyValue) const {
    if (objectDifficulties.empty()) return 0.0;

    const double consistentTopStrain = difficultyValue * (1 - decayWeight);
    if (consistentTopStrain == 0.0) return static_cast<double>(objectDifficulties.size());

    double sum = 0.0;
    for (double d : objectDifficulties) sum += 1.1 / (1 + std::exp(-10 * (d / consistentTopStrain - 0.88)));
    return sum;
}

double VariableLengthStrainSkill::difficultyToPerformance(double difficulty) { return 4 * std::pow(difficulty, 3); }

double VariableLengthStrainSkill::processInternal(DifficultyHitObject& current) {
    if (current.index == 0) {
        currentSectionBegin_ = current.startTime;
        currentSectionEnd_ = currentSectionBegin_ + maxSectionLength;
        currentSectionPeak_ = strainValueAt(current);
        return currentSectionPeak_;
    }

    backfillPeaks(current);
    const double strain = strainValueAt(current);

    if (strain > currentSectionPeak_) {
        // None of the queued strains can contribute any more.
        queuedStrains_.clear();
        saveCurrentPeak(current.startTime - currentSectionBegin_);
        currentSectionBegin_ = current.startTime;
        currentSectionEnd_ = currentSectionBegin_ + maxSectionLength;
        currentSectionPeak_ = strain;
    } else {
        while (!queuedStrains_.empty() && queuedStrains_.back().first < strain) queuedStrains_.pop_back();
        queuedStrains_.emplace_back(strain, current.startTime);
    }
    return strain;
}

void VariableLengthStrainSkill::backfillPeaks(const DifficultyHitObject& current) {
    while (current.startTime > currentSectionEnd_) {
        saveCurrentPeak(currentSectionEnd_ - currentSectionBegin_);
        currentSectionBegin_ = currentSectionEnd_;

        if (!queuedStrains_.empty()) {
            const auto [strainValue, startTime] = queuedStrains_.front();
            queuedStrains_.pop_front();
            // End the section maxSectionLength after the influencing strain.
            currentSectionEnd_ = startTime + maxSectionLength;
            currentSectionPeak_ = calculateInitialStrain(currentSectionBegin_, current);
            currentSectionPeak_ = std::max(currentSectionPeak_, strainValue);
        } else {
            currentSectionEnd_ = currentSectionBegin_ + maxSectionLength;
            currentSectionPeak_ = calculateInitialStrain(currentSectionBegin_, current);
        }
    }
}

void VariableLengthStrainSkill::saveCurrentPeak(double sectionLength) {
    addInPlace(strainPeaks_, StrainPeak(currentSectionPeak_, sectionLength));
    totalLength_ += sectionLength;

    // Drop sections too deep to contribute (keeps >= 99.999% of difficulty).
    const double maxStoredSections = 11 / (1 - decayWeight);
    const double maxTotalLength = maxStoredSections * maxSectionLength;
    while (totalLength_ > maxTotalLength) {
        totalLength_ -= strainPeaks_.front().sectionLength;
        strainPeaks_.erase(strainPeaks_.begin());
    }
}

// --- HarmonicSkill ---------------------------------------------------------------

double HarmonicSkill::difficultyValue() {
    if (objectDifficulties.empty()) return 0.0;

    std::vector<double> difficulties;
    difficulties.reserve(objectDifficulties.size());
    for (double d : objectDifficulties)
        if (d > 0) difficulties.push_back(d);
    if (difficulties.empty()) return 0.0;

    applyDifficultyTransformation(difficulties);

    double difficulty = 0.0;
    noteWeightSum_ = 0.0;
    std::sort(difficulties.begin(), difficulties.end(), [](double a, double b) { return a > b; });

    for (size_t index = 0; index < difficulties.size(); ++index) {
        const double base = 1 + harmonicScale() / (1 + static_cast<double>(index));
        const double weight = base / (std::pow(static_cast<double>(index), decayExponent()) + base);
        noteWeightSum_ += weight;
        difficulty += difficulties[index] * weight;
    }
    return difficulty;
}

double HarmonicSkill::countTopWeightedObjectDifficulties(double difficultyValue) const {
    if (difficultyValue == 0.0 || noteWeightSum_ == 0.0) return 0.0;
    const double consistentTopNote = difficultyValue / noteWeightSum_;
    if (consistentTopNote == 0.0) return 0.0;

    double sum = 0.0;
    for (double d : objectDifficulties) sum += du::logistic(d / consistentTopNote, 0.88, 10.0, 1.1);
    return sum;
}

double HarmonicSkill::difficultyToPerformance(double difficulty) { return 4 * std::pow(difficulty, 3); }

// --- Aim ----------------------------------------------------------------------

namespace {
constexpr double SKILL_MULTIPLIER_SNAP = 70.9;
constexpr double SKILL_MULTIPLIER_AGILITY = 2.35;
constexpr double SKILL_MULTIPLIER_FLOW = 242.0;
constexpr double SKILL_MULTIPLIER_TOTAL = 1.12;
constexpr double COMBINED_SNAP_NORM_EXPONENT = 1.2;
constexpr double REDUCED_SECTION_TIME = 4000.0;
constexpr double REDUCED_STRAIN_BASELINE = 0.727;

double aimStrainDecay(double ms) { return std::pow(0.2, ms / 1000); }

double snapFlowProbability(double ratio) {
    if (ratio == 0.0) return 0.0;
    if (std::isnan(ratio)) return 1.0;
    return du::logistic(-7.27 * std::log(ratio));
}
} // namespace

double AimSkill::countDifficultSliders() const {
    if (sliderStrains_.empty() || maxSliderStrain_ == 0.0) return 0.0;
    double sum = 0.0;
    for (double s : sliderStrains_) sum += 1 / (1 + std::exp(-(s / maxSliderStrain_ * 12 - 6)));
    return sum;
}

double AimSkill::countTopWeightedSliders(double difficultyValue) const {
    if (sliderStrains_.empty()) return 0.0;
    const double consistentTopStrain = difficultyValue * (1 - decayWeight);
    if (consistentTopStrain == 0.0) return 0.0;

    double sum = 0.0;
    for (double s : sliderStrains_) sum += du::logistic(s / consistentTopStrain, 0.88, 10.0, 1.1);
    return sum;
}

double AimSkill::strainValueAt(const DifficultyHitObject& current) {
    if (mods_.has(ModId::Autopilot)) return 0.0;

    const double decay = aimStrainDecay(current.strainTime);
    currentStrain_ *= decay;
    currentStrain_ += calculateAdjustedDifficulty(current) * (1 - decay);

    if (isSlider(current.obj)) {
        sliderStrains_.push_back(currentStrain_);
        maxSliderStrain_ = std::max(maxSliderStrain_, currentStrain_);

        if (mode_ == GameMode::Droid) {
            const double velocity = current.travelDistance / current.travelTime;
            if (velocity > 0) sliderVelocities.push_back({current.index + 1, velocity});
        }
    }
    return currentStrain_;
}

double AimSkill::calculateInitialStrain(double time, const DifficultyHitObject& current) {
    const DifficultyHitObject* prev = current.previous(0);
    return currentStrain_ * aimStrainDecay(time - (prev ? prev->startTime : 0.0));
}

double AimSkill::calculateAdjustedDifficulty(const DifficultyHitObject& current) const {
    const double snap = (mode_ == GameMode::Droid ? evaluators::droidSnapAim(current, withSliders)
                                                  : evaluators::standardSnapAim(current, withSliders)) *
                        SKILL_MULTIPLIER_SNAP;
    const double agility = evaluators::agility(current) * SKILL_MULTIPLIER_AGILITY;
    const double flow = evaluators::flowAim(current, withSliders) * SKILL_MULTIPLIER_FLOW;

    double total = calculateTotalValue(snap, agility, flow);

    // Standard only: OD scaling.
    if (mode_ == GameMode::Standard) total *= 0.985 + std::pow(std::max(0.0, current.overallDifficulty()), 2) / 4000;
    return total;
}

double AimSkill::calculateTotalValue(double snap, double agility, double flow) const {
    // Flow is compared to snap+agility: snapping every note of a stream needs so
    // much agility that flowing becomes easier.
    double combinedSnap = du::norm(COMBINED_SNAP_NORM_EXPONENT, {snap, agility});
    const double pSnap = snapFlowProbability(flow / combinedSnap);
    const double pFlow = 1 - pSnap;

    if (mode_ == GameMode::Droid) {
        // Invert rating summation for a more accurate TD adjustment.
        const double currentSnap = std::pow(0.02275 * std::pow(10.0, 0.63), (0.8 - 1) / 0.63) * std::pow(snap, 0.8);
        combinedSnap = du::norm(COMBINED_SNAP_NORM_EXPONENT, {currentSnap, agility});
    }

    if (mods_.has(ModId::Relax)) {
        combinedSnap *= 0.75;
        flow *= 0.6;
    }

    return (combinedSnap * pSnap + flow * pFlow) * SKILL_MULTIPLIER_TOTAL;
}

double AimSkill::difficultyValue() {
    double time = 0.0;
    double difficulty = 0.0;
    for (const auto& s : getReducedStrainPeaks()) {
        const double start = time;
        const double end = time + s.sectionLength / maxSectionLength;
        difficulty += s.value * (std::pow(decayWeight, start) - std::pow(decayWeight, end));
        time = end;
    }
    return difficulty / (1 - decayWeight);
}

std::vector<StrainPeak> AimSkill::getReducedStrainPeaks() const {
    std::vector<StrainPeak> strains;
    for (const auto& p : currentStrainPeaks())
        if (p.value > 0) strains.push_back(p);
    sortByValueDescending(strains);

    double time = 0.0;
    size_t strainsToRemove = 0;
    // Reduce the highest strains in 20 ms chunks to soften extreme spikes.
    const double chunkSize = 20.0;

    while (strains.size() > strainsToRemove && time < REDUCED_SECTION_TIME) {
        const StrainPeak strain = strains[strainsToRemove];
        double addedTime = 0.0;

        while (addedTime < strain.sectionLength) {
            const double scale =
                std::log10(du::linear(1.0, 10.0, kt::coerceIn((time + addedTime) / REDUCED_SECTION_TIME, 0.0, 1.0)));
            strains.emplace_back(strain.value * du::linear(REDUCED_STRAIN_BASELINE, 1.0, scale),
                                 std::min(chunkSize, strain.sectionLength - addedTime));
            addedTime += chunkSize;
        }

        time += strain.sectionLength;
        ++strainsToRemove;
    }

    strains.erase(strains.begin(), strains.begin() + strainsToRemove);
    sortByValueDescending(strains);
    return strains;
}

// --- Speed / tap / rhythm ---------------------------------------------------------

double StandardSpeed::relevantNoteCount() const {
    if (objectDifficulties.empty() || maxDifficulty_ == 0.0) return 0.0;
    double sum = 0.0;
    for (double d : objectDifficulties) sum += 1 / (1 + std::exp(-(d / maxDifficulty_ * 12 - 6)));
    return sum;
}

double StandardSpeed::countTopWeightedSliders(double difficultyValue) const {
    if (sliderDifficulties_.empty() || noteWeightSum_ == 0.0) return 0.0;
    const double consistentTopNote = difficultyValue / noteWeightSum_;
    if (consistentTopNote == 0.0) return 0.0;
    double sum = 0.0;
    for (double d : sliderDifficulties_) sum += du::logistic(d / consistentTopNote, 0.88, 10.0, 1.1);
    return sum;
}

double StandardSpeed::objectDifficultyOf(DifficultyHitObject& current) {
    const double decay = std::pow(0.3, current.strainTime / 1000);
    currentDifficulty_ *= decay;

    double adjusted = evaluators::standardSpeed(current);
    if (mods_.has(ModId::Autopilot)) adjusted *= 0.5;
    currentDifficulty_ += adjusted * (1 - decay) * 1.16;

    const double difficulty = currentDifficulty_ * evaluators::standardRhythm(current);
    maxDifficulty_ = std::max(maxDifficulty_, difficulty);
    if (isSlider(current.obj)) sliderDifficulties_.push_back(difficulty);
    return difficulty;
}

double DroidTap::relevantNoteCount() const {
    if (objectDifficulties.empty() || maxDifficulty_ == 0.0) return 0.0;
    double sum = 0.0;
    for (double d : objectDifficulties) sum += 1 / (1 + std::exp(-(d / maxDifficulty_ * 12 - 6)));
    return sum;
}

double DroidTap::countTopWeightedSliders(double difficultyValue) const {
    if (sliderDifficulties_.empty() || noteWeightSum_ == 0.0) return 0.0;
    const double consistentTopNote = difficultyValue / noteWeightSum_;
    if (consistentTopNote == 0.0) return 0.0;
    double sum = 0.0;
    for (double d : sliderDifficulties_) sum += du::logistic(d / consistentTopNote, 0.88, 10.0, 1.1);
    return sum;
}

double DroidTap::objectDifficultyOf(DifficultyHitObject& current) {
    if (mods_.has(ModId::Relax)) return 0.0;

    const double decay = std::pow(0.3, current.strainTime / 1000);
    currentDifficulty_ *= decay;
    currentDifficulty_ += evaluators::droidTap(current, considerCheesability) * (1 - decay) * 1.16;

    const double difficulty = currentDifficulty_ * current.rhythmMultiplier;
    maxDifficulty_ = std::max(maxDifficulty_, difficulty);
    if (isSlider(current.obj)) sliderDifficulties_.push_back(difficulty);
    return difficulty;
}

DroidRhythm::DroidRhythm(ModSet mods) : HarmonicSkill(std::move(mods)), useSliderAccuracy_(mods_.has(ModId::ScoreV2)) {}

double DroidRhythm::objectDifficultyOf(DifficultyHitObject& current) {
    const double rhythmMultiplier = evaluators::droidRhythm(current, useSliderAccuracy_);
    current.rhythmMultiplier = rhythmMultiplier;
    currentDifficulty_ *= std::pow(0.3, current.deltaTime / 1000);
    currentDifficulty_ += (rhythmMultiplier - 1) * 7.5;
    return currentDifficulty_;
}

// --- Flashlight -------------------------------------------------------------------

double FlashlightSkill::difficultyValue() {
    double sum = 0.0;
    for (double p : currentStrainPeaks()) sum += p;
    if (mode_ == GameMode::Droid) sum *= 1.0;  // starsPerDouble

    // Shorter maps have a higher ratio of 0/100-combo flashlight radius. Integer division as in Kotlin.
    sum *= 0.7 + 0.1 * std::min(1, totalObjects_ / 200) +
           (totalObjects_ > 200 ? 0.2 * std::min(1, (totalObjects_ - 200) / 200) : 0.0);
    return sum;
}

double FlashlightSkill::difficultyToPerformance(double difficulty) { return std::pow(difficulty, 2) * 25; }

double FlashlightSkill::calculateCurrentSectionStart(const DifficultyHitObject& current) const {
    if (mode_ == GameMode::Droid) return current.startTime;
    return std::ceil(current.startTime / 400) * 400;
}

double FlashlightSkill::strainValueAt(const DifficultyHitObject& current) {
    // StandardFlashlight returns 0 without the mod; the skill is only created with it anyway.
    if (mode_ == GameMode::Standard && !mods_.has(ModId::Flashlight)) return 0.0;

    currentStrain_ *= std::pow(0.15, current.deltaTime / 1000);
    currentStrain_ += calculateAdjustedDifficulty(current) * 0.058;
    return currentStrain_;
}

double FlashlightSkill::calculateInitialStrain(double time, const DifficultyHitObject& current) {
    return currentStrain_ * std::pow(0.15, (time - current.previous(0)->startTime) / 1000);
}

double FlashlightSkill::calculateAdjustedDifficulty(const DifficultyHitObject& current) const {
    double difficulty = mode_ == GameMode::Droid ? std::pow(evaluators::droidFlashlight(current, mods_), 0.9)
                                                 : evaluators::standardFlashlight(current, mods_);

    if (mods_.has(ModId::Relax)) difficulty *= 0.7;
    else if (mods_.has(ModId::Autopilot)) difficulty *= 0.4;

    if (mode_ == GameMode::Standard) difficulty *= 0.985 + std::pow(std::max(0.0, current.overallDifficulty()), 2) / 4000;
    return difficulty;
}

// --- Reading -------------------------------------------------------------------------

double ReadingSkill::countTopWeightedObjectDifficulties(double difficultyValue) const {
    if (difficultyValue == 0.0 || noteWeightSum_ == 0.0) return 0.0;
    const double consistentTopNote = difficultyValue / noteWeightSum_;
    if (consistentTopNote == 0.0) return 0.0;
    double sum = 0.0;
    for (double d : objectDifficulties) sum += du::logistic(d / consistentTopNote, 1.15, 5.0, 1.1);
    return sum;
}

void ReadingSkill::applyDifficultyTransformation(std::vector<double>& difficulties) {
    // Assume the first minute is memorised.
    const int reducedNoteCount = calculateReducedNoteCount();
    const int n = std::min(reducedNoteCount, static_cast<int>(difficulties.size()));
    for (int i = 0; i < n; ++i) {
        difficulties[i] *=
            std::log10(du::linear(1.0, 10.0, kt::coerceIn(static_cast<double>(i) / reducedNoteCount, 0.0, 1.0)));
    }
}

double ReadingSkill::objectDifficultyOf(DifficultyHitObject& current) {
    const double decay = std::pow(0.8, current.deltaTime / 1000);
    currentDifficulty_ *= decay;

    double difficulty = mode_ == GameMode::Droid ? evaluators::droidReading(current, mods_)
                                                 : evaluators::standardReading(current, mods_);
    if (mods_.has(ModId::Relax)) difficulty *= 0.4;
    else if (mods_.has(ModId::Autopilot)) difficulty *= 0.1;

    if (mode_ == GameMode::Standard) difficulty *= 0.825 + std::pow(std::max(0.0, current.overallDifficulty()), 2.2) / 1125;

    currentDifficulty_ += difficulty * (1 - decay) * 2.5;
    return currentDifficulty_;
}

int ReadingSkill::calculateReducedNoteCount() const {
    if (hitObjects_.size() < 2) return 0;

    const int reducedDifficultyDuration = 60 * 1000;
    // The second note, to match createDifficultyHitObjects.
    const double reducedDuration = hitObjects_[1]->startTime / clockRate_ + reducedDifficultyDuration;

    int count = 0;
    for (size_t i = 1; i < hitObjects_.size(); ++i) {
        if (hitObjects_[i]->startTime / clockRate_ > reducedDuration) break;
        ++count;
    }
    return count;
}

} // namespace odv
