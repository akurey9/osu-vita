#include "beatmaps/BeatmapProcessor.h"

#include "beatmaps/Beatmap.h"
#include "math/KotlinCompat.h"

namespace odv {
namespace {

constexpr int STACK_DISTANCE = 3;
constexpr float STACK_DISTANCE_SQUARED = STACK_DISTANCE * static_cast<float>(STACK_DISTANCE);

// Int * Float -> Float, exactly as in Kotlin.
float stackThreshold(const Beatmap& b, const HitObject& h) {
    return kt::toInt(h.timePreempt) * b.general.stackLeniency;
}

bool isSpinner(const HitObject& h) { return h.kind() == HitObjectKind::Spinner; }
bool isSlider(const HitObject& h) { return h.kind() == HitObjectKind::Slider; }

} // namespace

void BeatmapProcessor::preProcess() {
    HitObject* last = nullptr;
    for (auto& obj : beatmap_.hitObjects.objects) {
        obj->updateComboInformation(last);
        last = obj.get();
    }
    // Mark the last object in the beatmap as last in combo.
    if (last) last->isLastInCombo = true;
}

void BeatmapProcessor::postProcess() {
    auto& hitObjects = beatmap_.hitObjects;
    if (hitObjects.empty()) return;

    // Recount nested object counts; they only exist after applyDefaults.
    hitObjects.sliderRepeatCount = 0;
    hitObjects.sliderTickCount = 0;

    for (auto& obj : hitObjects.objects) {
        if (isSlider(*obj)) {
            auto& s = static_cast<Slider&>(*obj);
            hitObjects.sliderRepeatCount += s.repeatCount();
            hitObjects.sliderTickCount += s.tickCount();
        }
        obj->setDifficultyStackHeight(0);
        obj->setGameplayStackHeight(0);
    }

    if (beatmap_.formatVersion >= 6) applyStacking();
    else applyStackingOld();
}

void BeatmapProcessor::applyStacking() {
    auto& objects = beatmap_.hitObjects.objects;
    const int startIndex = 0;
    const int endIndex = static_cast<int>(objects.size()) - 1;
    int extendedEndIndex = endIndex;

    // NOTE: the Kotlin source has an "extend end index" pass guarded by
    // `endIndex < objects.size - 1`, which is never true because the whole
    // beatmap is processed. It is intentionally omitted here.

    // Reverse pass for stack calculation.
    int extendedStartIndex = startIndex;

    for (int i = extendedEndIndex; i >= startIndex + 1; --i) {
        int n = i;
        HitObject* objectI = objects[i].get();

        if (objectI->difficultyStackHeight() != 0 || isSpinner(*objectI)) continue;

        const float threshold = stackThreshold(beatmap_, *objectI);

        if (objectI->kind() == HitObjectKind::Circle) {
            while (--n >= 0) {
                HitObject* objectN = objects[n].get();
                if (isSpinner(*objectN)) continue;

                // Truncation to integer matches osu!stable (both quantities are integers there).
                if (kt::toInt(objectI->startTime) - kt::toInt(objectN->endTime()) > threshold) break;

                if (n < extendedStartIndex) {
                    objectN->setDifficultyStackHeight(0);
                    objectN->setGameplayStackHeight(0);
                    extendedStartIndex = n;
                }

                // Circles under the *last* slider in a stack are moved down-right (negative stacking).
                if (isSlider(*objectN) && objectN->endPosition().getDistanceSquared(objectI->position()) < STACK_DISTANCE_SQUARED) {
                    const int offset = objectI->difficultyStackHeight() - objectN->difficultyStackHeight() + 1;

                    for (int j = n + 1; j <= i; ++j) {
                        HitObject* objectJ = objects[j].get();
                        if (objectN->endPosition().getDistanceSquared(objectJ->position()) < STACK_DISTANCE_SQUARED) {
                            objectJ->setDifficultyStackHeight(objectJ->difficultyStackHeight() - offset);
                            objectJ->setGameplayStackHeight(objectJ->gameplayStackHeight() - offset);
                        }
                    }
                    // Restart with the slider as the new base (handled by the outer loop).
                    break;
                }

                if (objectN->position().getDistanceSquared(objectI->position()) < STACK_DISTANCE_SQUARED) {
                    objectN->setDifficultyStackHeight(objectI->difficultyStackHeight() + 1);
                    objectN->setGameplayStackHeight(objectI->gameplayStackHeight() + 1);
                    objectI = objectN;
                }
            }
        } else if (isSlider(*objectI)) {
            // First slider in a possible stack: always stack positive from here.
            while (--n >= startIndex) {
                HitObject* objectN = objects[n].get();
                if (isSpinner(*objectN)) continue;

                if (objectI->startTime - objectN->startTime > threshold) break;

                if (objectN->endPosition().getDistanceSquared(objectI->position()) < STACK_DISTANCE_SQUARED) {
                    objectN->setDifficultyStackHeight(objectI->difficultyStackHeight() + 1);
                    objectN->setGameplayStackHeight(objectI->gameplayStackHeight() + 1);
                    objectI = objectN;
                }
            }
        }
    }
}

void BeatmapProcessor::applyStackingOld() {
    auto& objects = beatmap_.hitObjects.objects;
    const int size = static_cast<int>(objects.size());

    for (int i = 0; i < size; ++i) {
        HitObject& current = *objects[i];
        if (current.difficultyStackHeight() != 0 && !isSlider(current)) continue;

        int sliderStack = 0;
        double startTime = current.endTime();
        const float threshold = stackThreshold(beatmap_, current);

        for (int j = i + 1; j < size; ++j) {
            HitObject& other = *objects[j];
            if (other.startTime - threshold > startTime) break;

            // `startTime` (not endTime) of the inner object matches osu!stable; see ppy/osu#24188.
            if (other.position().getDistanceSquared(current.position()) < STACK_DISTANCE_SQUARED) {
                current.setDifficultyStackHeight(current.difficultyStackHeight() + 1);
                current.setGameplayStackHeight(current.gameplayStackHeight() + 1);
                startTime = other.startTime;
            } else if (other.position().getDistanceSquared(current.endPosition()) < STACK_DISTANCE_SQUARED) {
                // Sliders bump notes down-right rather than up-left.
                ++sliderStack;
                other.setDifficultyStackHeight(other.difficultyStackHeight() - sliderStack);
                other.setGameplayStackHeight(other.gameplayStackHeight() - sliderStack);
                startTime = other.startTime;
            }
        }
    }
}

} // namespace odv
