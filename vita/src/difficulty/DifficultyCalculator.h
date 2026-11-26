#pragma once
// Ports of com.osudroid.difficulty.calculator.{DifficultyCalculator,
// DroidDifficultyCalculator, StandardDifficultyCalculator} and the attribute
// classes, including calculateTimed (per-object attributes for live PP).

#include <cstdint>
#include <vector>

#include "beatmaps/Beatmap.h"
#include "difficulty/Skills.h"
#include "mods/ModSet.h"

namespace odv {

struct HighStrainSection {
    int firstObjectIndex;
    int lastObjectIndex;
    double sumStrain;
};

struct DifficultyAttributes {
    double clockRate = 1.0;
    ModSet mods;
    double starRating = 0.0;
    int maxCombo = 0;
    double aimDifficulty = 0.0;
    double flashlightDifficulty = 0.0;
    double readingDifficulty = 0.0;
    double speedNoteCount = 0.0;
    double aimSliderFactor = 0.0;
    double aimDifficultStrainCount = 0.0;
    double aimDifficultSliderCount = 0.0;
    double aimTopWeightedSliderFactor = 0.0;
    double readingDifficultNoteCount = 0.0;
    double overallDifficulty = 0.0;
    int hitCircleCount = 0;
    int sliderCount = 0;
    int spinnerCount = 0;
};

struct DroidDifficultyAttributes : DifficultyAttributes {
    double tapDifficulty = 0.0;
    double rhythmDifficulty = 0.0;
    double tapDifficultStrainCount = 0.0;
    double tapTopWeightedSliderFactor = 0.0;
    std::vector<HighStrainSection> possibleThreeFingeredSections;  // forReplay only
    std::vector<DifficultSlider> difficultSliders;                 // forReplay only
    int64_t maximumScore = 0;
};

struct StandardDifficultyAttributes : DifficultyAttributes {
    double speedDifficulty = 0.0;
    double speedDifficultStrainCount = 0.0;
    double speedTopWeightedSliderFactor = 0.0;
    double approachRate = 0.0;
};

// Attributes after a given object (for live PP during gameplay).
template <typename TAttributes>
struct TimedDifficultyAttributes {
    double time;  // end time of the object, in ms
    TAttributes attributes;
    int sliderCount = 0;
    int sliderTickCount = 0;
    int sliderRepeatCount = 0;
};

// Mods kept for difficulty purposes (DifficultyCalculator.retainDifficultyAdjustmentMods).
ModSet retainDifficultyAdjustmentMods(GameMode mode, const ModSet& mods);

class StandardDifficultyCalculator {
public:
    static constexpr int64_t VERSION = 1780707920000LL;
    // Throws std::invalid_argument for mods not yet supported (see ModSet).
    StandardDifficultyAttributes calculate(const Beatmap& beatmap, const ModSet& mods = {}) const;
    std::vector<TimedDifficultyAttributes<StandardDifficultyAttributes>> calculateTimed(const Beatmap& beatmap,
                                                                                      const ModSet& mods = {}) const;
    static double sumCognitionDifficulty(double reading, double flashlight);
};

class DroidDifficultyCalculator {
public:
    static constexpr int64_t VERSION = 1780707920000LL;
    DroidDifficultyAttributes calculate(const Beatmap& beatmap, const ModSet& mods = {}, bool forReplay = false) const;
    std::vector<TimedDifficultyAttributes<DroidDifficultyAttributes>> calculateTimed(const Beatmap& beatmap,
                                                                                    const ModSet& mods = {}) const;
    static double sumCognitionDifficulty(double reading, double flashlight);
};

} // namespace odv
