#pragma once
// Port of com.osudroid.difficulty.{DifficultyHitObject, DroidDifficultyHitObject,
// StandardDifficultyHitObject}. One class with a mode flag replaces the Kotlin
// subclasses, which differ only in constants and in how previous()/next() index
// the array (the droid array also contains the first object, at index -1).

#include <memory>
#include <optional>
#include <vector>

#include "beatmaps/HitObject.h"
#include "mods/ModSet.h"

namespace odv {

class DifficultyHitObject;
using DifficultyHitObjectList = std::vector<std::unique_ptr<DifficultyHitObject>>;

class DifficultyHitObject {
public:
    static constexpr int MIN_DELTA_TIME = 25;

    DifficultyHitObject(GameMode mode, const HitObject& obj, const HitObject* lastObj, double clockRate,
                        const DifficultyHitObjectList& list, int index);

    const GameMode mode;
    const HitObject& obj;
    const int index;

    double jumpDistance = 0.0;
    double lazyJumpDistance = 0.0;
    double minimumJumpDistance = 0.0;
    double minimumJumpTime = MIN_DELTA_TIME;
    double travelDistance = 0.0;
    double travelTime = MIN_DELTA_TIME;
    std::optional<Vector2> lazyEndPosition;
    double lazyTravelDistance = 0.0;
    double lazyTravelTime = 0.0;
    std::optional<double> angleSigned;
    std::optional<double> normalizedVectorAngle;
    double rhythmMultiplier = 1.0;  // droid: written by DroidRhythm, read by DroidTap

    const double deltaTime;
    const double strainTime;
    const double lastObjectEndDeltaTime;
    const double startTime;
    const double endTime;
    const double fullGreatWindow;
    const double timePreempt;

    std::optional<double> angle() const {
        if (!angleSigned) return std::nullopt;
        return std::abs(*angleSigned);
    }

    float normalizedRadius() const { return 50.f; }
    float normalizedDiameter() const { return normalizedRadius() * 2; }
    double smallCircleBonus() const;
    double overallDifficulty() const;

    void computeProperties(double clockRate);

    const DifficultyHitObject* previous(int backwardsIndex) const;
    const DifficultyHitObject* next(int forwardsIndex) const;

    double opacityAt(double time, const ModSet* mods = nullptr) const;
    double getDoubletapness(const DifficultyHitObject* nextObj) const;

    // Droid only.
    bool isOverlapping(bool considerDistance) const;

private:
    const HitObject* lastObj_;
    const DifficultyHitObjectList& list_;

    const HitWindow& hitWindow() const;
    float maximumSliderRadius() const { return mode == GameMode::Droid ? normalizedRadius() * 2 : normalizedRadius() * 2.4f; }
    float assumedSliderRadius() const { return normalizedRadius() * 1.8f; }

    void computeSliderCursorPosition();
    void setDistances(double clockRate);
    double calculateSliderAngle(const DifficultyHitObject& lastDiff, Vector2 lastLastCursorPosition) const;
    static Vector2 getEndCursorPosition(const DifficultyHitObject& o);
};

} // namespace odv
