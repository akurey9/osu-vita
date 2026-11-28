#include "beatmaps/Beatmap.h"

#include <cmath>
#include <stdexcept>
#include <string>

#include "beatmaps/BeatmapProcessor.h"
#include "math/KotlinCompat.h"
#include "mods/ModEffects.h"
#include "mods/ModRandom.h"

namespace odv {

std::unique_ptr<Beatmap> Beatmap::convert(GameMode targetMode, const ModSet& mods) const {
    auto out = std::make_unique<Beatmap>(targetMode);
    out->formatVersion = formatVersion;
    out->general = general;
    out->metadata = metadata;
    out->difficulty = difficulty;
    out->events = events;
    out->colors = colors;
    out->controlPoints = controlPoints;
    out->filePath = filePath;
    out->md5 = md5;

    // BeatmapConverter.convertHitObject
    for (const auto& src : hitObjects.objects) {
        std::unique_ptr<HitObject> obj;
        switch (src->kind()) {
            case HitObjectKind::Circle:
                obj = std::make_unique<HitCircle>(src->startTime, src->position(), src->isNewCombo, src->comboOffset);
                break;
            case HitObjectKind::Slider: {
                const auto& s = static_cast<const Slider&>(*src);
                auto slider = std::make_unique<Slider>(s.startTime, s.position(), s.repeatCount(), s.path(),
                                                       s.isNewCombo, s.comboOffset, s.nodeSamples);
                // Before v8, speed multipliers don't adjust how many ticks are generated.
                slider->tickDistanceMultiplier =
                    formatVersion < 8 ? 1.0 / controlPoints.difficulty.controlPointAt(slider->startTime).speedMultiplier
                                      : 1.0;
                slider->generateTicks = s.generateTicks;
                obj = std::move(slider);
                break;
            }
            case HitObjectKind::Spinner:
                obj = std::make_unique<Spinner>(src->startTime, src->endTime(), src->isNewCombo);
                break;
            default: throw std::invalid_argument("Invalid type of hit object");
        }
        obj->samples = src->samples;
        obj->auxiliarySamples = src->auxiliarySamples;
        out->hitObjects.add(std::move(obj));
    }

    // Same order as Kotlin Beatmap.convert.
    ModSet adjustmentMods;  // IModFacilitatesAdjustment: only ReplayV6
    if (const Mod* rv6 = mods.find(ModId::ReplayV6)) adjustmentMods.add(*rv6);

    // 1. IModApplicableToDifficulty, then 2. IModApplicableToDifficultyWithMods.
    for (const auto& m : mods.all()) {
        if (m.id == ModId::Easy || m.id == ModId::HardRock || m.id == ModId::SmallCircle) {
            mod_effects::applyToDifficulty(m, targetMode, out->difficulty, adjustmentMods);
        }
    }
    for (const auto& m : mods.all()) {
        if (m.id == ModId::ReallyEasy || m.id == ModId::DifficultyAdjust) {
            mod_effects::applyToDifficulty(m, targetMode, out->difficulty, mods);
        }
    }

    BeatmapProcessor processor(*out);
    processor.preProcess();

    // 3. Defaults, including nested objects.
    for (auto& obj : out->hitObjects.objects) obj->applyDefaults(out->controlPoints, out->difficulty, targetMode);

    // 4. IModApplicableToHitObject (HR, MR, PR), then 5. ...WithMods (DA).
    for (const auto& m : mods.all()) {
        if (m.id == ModId::HardRock || m.id == ModId::Mirror || m.id == ModId::Precise) {
            for (auto& obj : out->hitObjects.objects) mod_effects::applyToHitObject(m, targetMode, *obj, adjustmentMods);
        }
    }
    for (const auto& m : mods.all()) {
        if (m.id == ModId::DifficultyAdjust) {
            for (auto& obj : out->hitObjects.objects) mod_effects::applyToHitObject(m, targetMode, *obj, mods);
        }
    }

    processor.postProcess();

    // 6. IModApplicableToBeatmap (RV6, HD, TC, FR, WU, WD).
    for (const auto& m : mods.all()) {
        if (m.id == ModId::Random) applyRandom(m, *out, newRandomSeed());  // a seed is set before a play
        else mod_effects::applyToBeatmap(m, *out);
    }

    return out;
}

int64_t Beatmap::calculateMaximumScore(const ModSet& mods) const {
    const double scoreMultiplier = mod_effects::scoreMultiplier(mods, &difficulty);
    if (mods.has(ModId::ScoreV2)) return static_cast<int64_t>(1e6 * scoreMultiplier);

    // Spinners use the non-rate-adjusted, mod-applied difficulty for required spins.
    BeatmapDifficulty nonRateAdjusted = difficulty;
    mod_effects::applyMods(nonRateAdjusted, mode, mods);

    // Float arithmetic, as in Kotlin (od/hp/CS are Float).
    const float difficultyMultiplier = 1 + difficulty.od / 10 + difficulty.hp / 10 + (difficulty.difficultyCS - 3) / 4;
    int combo = 0;
    int64_t score = 0;

    for (const auto& obj : hitObjects.objects) {
        if (obj->kind() == HitObjectKind::Slider) {
            const auto& s = static_cast<const Slider&>(*obj);
            score += 30;
            ++combo;
            score += 30 * s.repeatCount();
            combo += s.repeatCount();
            score += 10 * s.tickCount();
            combo += s.tickCount();
            // In osu!standard the slider end awards 30; osu!droid does not.
            if (mode == GameMode::Standard) score += 30;
        } else if (obj->kind() == HitObjectKind::Spinner) {
            const double minRps =
                mode == GameMode::Droid
                    ? 2 + 2 * nonRateAdjusted.od / 10.0
                    : BeatmapDifficulty::difficultyRange(static_cast<double>(nonRateAdjusted.od), 90.0, 150.0, 225.0) / 60.0;
            const int requiredRotations = kt::toInt(minRps * obj->duration() / 1000);
            for (int i = 0; i < requiredRotations; ++i) score += 100;
        }

        score += static_cast<int64_t>(300 + 300 * combo * difficultyMultiplier / 25);  // Float.toLong()
        ++combo;
    }

    // (score * scoreMultiplier).roundToLong(): Math.round, half up.
    return static_cast<int64_t>(std::floor(static_cast<double>(score) * scoreMultiplier + 0.5));
}

HitObject& BeatmapHitObjects::add(std::unique_ptr<HitObject> obj) {
    switch (obj->kind()) {
        case HitObjectKind::Circle: ++circleCount_; break;
        case HitObjectKind::Slider:
            ++sliderCount_;
            // Matches Kotlin: before applyDefaults this is negative; postProcess recounts it.
            sliderTickCount += static_cast<Slider&>(*obj).tickCount();
            break;
        default: ++spinnerCount_; break;
    }

    int index = findInsertionIndex(obj->startTime);
    auto it = objects.insert(objects.begin() + index, std::move(obj));
    return **it;
}

std::unique_ptr<HitObject> BeatmapHitObjects::remove(int index) {
    if (index < 0 || index >= static_cast<int>(objects.size())) return nullptr;

    std::unique_ptr<HitObject> obj = std::move(objects[index]);
    objects.erase(objects.begin() + index);

    switch (obj->kind()) {
        case HitObjectKind::Circle: --circleCount_; break;
        case HitObjectKind::Slider: --sliderCount_; break;
        default: --spinnerCount_; break;
    }
    return obj;
}

void BeatmapHitObjects::clear() {
    objects.clear();
    circleCount_ = sliderCount_ = spinnerCount_ = 0;
}

int BeatmapHitObjects::findInsertionIndex(double startTime) const {
    if (objects.empty() || startTime < objects[0]->startTime) return 0;

    int size = static_cast<int>(objects.size());
    if (startTime >= objects[size - 1]->startTime) return size;

    int l = 0;
    int r = size - 2;
    while (l <= r) {
        int pivot = l + ((r - l) >> 1);
        double t = objects[pivot]->startTime;
        if (t < startTime) l = pivot + 1;
        else if (t > startTime) r = pivot - 1;
        else return pivot;
    }
    return l;
}

int Beatmap::maxCombo() const {
    int combo = 0;
    for (const auto& obj : hitObjects.objects) {
        combo += obj->kind() == HitObjectKind::Slider
                     ? static_cast<int>(static_cast<const Slider&>(*obj).nestedHitObjects().size())
                     : 1;
    }
    return combo;
}

int Beatmap::duration() const {
    return hitObjects.empty() ? 0 : kt::toInt(hitObjects.objects.back()->endTime());
}

} // namespace odv
