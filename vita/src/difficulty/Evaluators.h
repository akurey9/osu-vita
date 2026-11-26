#pragma once
// Ports of com.osudroid.difficulty.evaluators.*.

#include "difficulty/DifficultyHitObject.h"
#include "mods/ModSet.h"

namespace odv::evaluators {

double standardSnapAim(const DifficultyHitObject& current, bool withSliders);
double droidSnapAim(const DifficultyHitObject& current, bool withSliders);
double acuteAngleAcuteness(double angle);

// Identical in both modes.
double agility(const DifficultyHitObject& current);
double flowAim(const DifficultyHitObject& current, bool withSliders);

double standardSpeed(const DifficultyHitObject& current);
double droidTap(const DifficultyHitObject& current, bool considerCheesability);

double standardRhythm(const DifficultyHitObject& current);
double droidRhythm(const DifficultyHitObject& current, bool useSliderAccuracy);

double standardFlashlight(const DifficultyHitObject& current, const ModSet& mods);
double droidFlashlight(const DifficultyHitObject& current, const ModSet& mods);

double standardReading(const DifficultyHitObject& current, const ModSet& mods);
double droidReading(const DifficultyHitObject& current, const ModSet& mods);

} // namespace odv::evaluators
