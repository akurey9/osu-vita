#include "difficulty/DifficultyCalculator.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "difficulty/DifficultyHitObject.h"
#include "difficulty/DifficultyUtils.h"
#include "mods/ModEffects.h"

namespace odv {
namespace du = diff_utils;

namespace {

// From StandardPerformanceCalculator.kt:477-478 and DroidPerformanceCalculator.kt:608-609.
constexpr double STANDARD_NORM_EXPONENT = 1.1;
constexpr double DROID_NORM_EXPONENT = 1.1;
constexpr double STANDARD_FINAL_MULTIPLIER = 1.12;
constexpr double DROID_FINAL_MULTIPLIER = 1.24;

double aimDifficultyRating(double v) { return std::pow(v, 0.63) * 0.02275; }
double difficultyRating(double v) { return std::sqrt(v) * 0.0675; }

double sumCognition(double reading, double flashlight) {
    if (reading <= 0) return flashlight;
    if (flashlight <= 0) return reading;
    // Both Kotlin calculators use StandardPerformanceCalculator.NORM_EXPONENT here.
    return du::norm(STANDARD_NORM_EXPONENT, {reading, flashlight * kt::coerceIn(flashlight / reading, 0.25, 1.0)});
}

// Beatmap.convert returns the beatmap itself when the mode matches and there are no mods.
struct Playable {
    const Beatmap* beatmap;
    std::unique_ptr<Beatmap> owned;
};

Playable makePlayable(const Beatmap& beatmap, GameMode mode, const ModSet& mods) {
    if (beatmap.mode == mode && mods.empty()) return {&beatmap, nullptr};
    auto converted = beatmap.convert(mode, mods);
    const Beatmap* ptr = converted.get();
    return {ptr, std::move(converted)};
}

// Fills a caller-owned list: every object keeps a reference to it, so it must
// never be moved or copied after creation.
void createDifficultyObjects(GameMode mode, const Beatmap& b, double clockRate, DifficultyHitObjectList& list) {
    const auto& objects = b.hitObjects.objects;
    if (objects.empty()) return;

    if (mode == GameMode::Droid) {
        // Droid includes the first object (index -1).
        list.reserve(objects.size());
        for (size_t i = 0; i < objects.size(); ++i) {
            list.push_back(std::make_unique<DifficultyHitObject>(mode, *objects[i], i > 0 ? objects[i - 1].get() : nullptr,
                                                                 clockRate, list, static_cast<int>(i) - 1));
            list.back()->computeProperties(clockRate);
        }
    } else {
        list.reserve(objects.size() - 1);
        for (size_t i = 1; i < objects.size(); ++i) {
            list.push_back(std::make_unique<DifficultyHitObject>(mode, *objects[i], objects[i - 1].get(), clockRate, list,
                                                                 static_cast<int>(i) - 1));
            list.back()->computeProperties(clockRate);
        }
    }
}

template <typename T, typename Pred>
T* findSkill(std::vector<std::unique_ptr<Skill>>& skills, Pred pred) {
    for (auto& s : skills) {
        if (auto* t = dynamic_cast<T*>(s.get())) {
            if (pred(*t)) return t;
        }
    }
    return nullptr;
}

template <typename T>
T* findSkill(std::vector<std::unique_ptr<Skill>>& skills) {
    return findSkill<T>(skills, [](const T&) { return true; });
}

} // namespace

ModSet retainDifficultyAdjustmentMods(GameMode mode, const ModSet& mods) {
    ModSet out;
    for (const auto& m : mods.all()) {
        bool keep = false;
        switch (m.id) {
            case ModId::Relax:
            case ModId::Autopilot:
            case ModId::Easy:
            case ModId::ReallyEasy:
            case ModId::Mirror:
            case ModId::HardRock:
            case ModId::Hidden:
            case ModId::Flashlight:
            case ModId::DifficultyAdjust:
            case ModId::DoubleTime:
            case ModId::NightCore:
            case ModId::HalfTime:
            case ModId::CustomSpeed:
            case ModId::WindUp:
            case ModId::WindDown: keep = true; break;
            case ModId::Precise:
            case ModId::ScoreV2:
            case ModId::FreezeFrame:
            case ModId::ReplayV6:
            case ModId::Traceable: keep = mode == GameMode::Droid; break;
            default: break;
        }
        if (keep) out.add(m);
    }
    return out;
}

double StandardDifficultyCalculator::sumCognitionDifficulty(double r, double f) { return sumCognition(r, f); }
double DroidDifficultyCalculator::sumCognitionDifficulty(double r, double f) { return sumCognition(r, f); }

// ---------------------------------------------------------------------------
// Attribute construction (shared by calculate and calculateTimed)
// ---------------------------------------------------------------------------

namespace {

// Object counts of the (possibly partial, for calculateTimed) beatmap.
struct Counts {
    int maxCombo = 0;
    int circles = 0;
    int sliders = 0;
    int spinners = 0;
    int sliderTicks = 0;
    int sliderRepeats = 0;

    void add(const HitObject& o) {
        switch (o.kind()) {
            case HitObjectKind::Circle:
                ++circles;
                ++maxCombo;
                break;
            case HitObjectKind::Slider: {
                const auto& s = static_cast<const Slider&>(o);
                ++sliders;
                maxCombo += static_cast<int>(s.nestedHitObjects().size());
                sliderTicks += s.tickCount();
                sliderRepeats += s.repeatCount();
                break;
            }
            default:
                ++spinners;
                ++maxCombo;
                break;
        }
    }

    static Counts of(const Beatmap& b) {
        Counts c;
        c.maxCombo = b.maxCombo();
        c.circles = b.hitObjects.circleCount();
        c.sliders = b.hitObjects.sliderCount();
        c.spinners = b.hitObjects.spinnerCount();
        c.sliderTicks = b.hitObjects.sliderTickCount;
        c.sliderRepeats = b.hitObjects.sliderRepeatCount;
        return c;
    }
};

void fillCommon(DifficultyAttributes& a, const Beatmap& playable, const Counts& c, const ModSet& mods, float rate) {
    a.mods = mods;
    a.clockRate = static_cast<double>(rate);
    a.maxCombo = c.maxCombo;
    a.hitCircleCount = c.circles;
    a.sliderCount = c.sliders;
    a.spinnerCount = c.spinners;
    a.overallDifficulty = static_cast<double>(playable.difficulty.od);
}

using SkillList = std::vector<std::unique_ptr<Skill>>;

SkillList createStandardSkills(const Beatmap& playable, const ModSet& mods, double clockRate) {
    SkillList skills;
    if (!mods.has(ModId::Autopilot)) {
        skills.push_back(std::make_unique<AimSkill>(GameMode::Standard, mods, true));
        skills.push_back(std::make_unique<AimSkill>(GameMode::Standard, mods, false));
    }
    if (!mods.has(ModId::Relax)) skills.push_back(std::make_unique<StandardSpeed>(mods));
    if (mods.has(ModId::Flashlight)) {
        skills.push_back(
            std::make_unique<FlashlightSkill>(GameMode::Standard, mods, static_cast<int>(playable.hitObjects.size())));
    }
    skills.push_back(std::make_unique<ReadingSkill>(GameMode::Standard, mods, clockRate, playable.hitObjects.objects));
    return skills;
}

SkillList createDroidSkills(const Beatmap& playable, const ModSet& mods, double clockRate, bool forReplay) {
    SkillList skills;
    if (!mods.has(ModId::Autopilot)) {
        skills.push_back(std::make_unique<AimSkill>(GameMode::Droid, mods, true));
        skills.push_back(std::make_unique<AimSkill>(GameMode::Droid, mods, false));
    }
    if (!mods.has(ModId::Relax)) {
        // Tap depends on rhythm, so rhythm goes first.
        skills.push_back(std::make_unique<DroidRhythm>(mods));
        skills.push_back(std::make_unique<DroidTap>(mods, true));
        if (forReplay) skills.push_back(std::make_unique<DroidTap>(mods, false));
    }
    if (mods.has(ModId::Flashlight)) {
        skills.push_back(
            std::make_unique<FlashlightSkill>(GameMode::Droid, mods, static_cast<int>(playable.hitObjects.size())));
    }
    skills.push_back(std::make_unique<ReadingSkill>(GameMode::Droid, mods, clockRate, playable.hitObjects.objects));
    return skills;
}

StandardDifficultyAttributes buildStandard(const Beatmap& playable, const Counts& counts, const ModSet& mods, float rate,
                                           SkillList& skills) {
    StandardDifficultyAttributes a;
    fillCommon(a, playable, counts, mods, rate);
    a.approachRate = static_cast<double>(playable.difficulty.ar());

    auto* aim = findSkill<AimSkill>(skills, [](const AimSkill& s) { return s.withSliders; });
    auto* aimNoSlider = findSkill<AimSkill>(skills, [](const AimSkill& s) { return !s.withSliders; });
    auto* speed = findSkill<StandardSpeed>(skills);
    auto* flashlight = findSkill<FlashlightSkill>(skills);
    auto* reading = findSkill<ReadingSkill>(skills);

    // Aim
    const double aimValue = aim ? aim->difficultyValue() : 0.0;
    const double aimNoSliderValue = aimNoSlider ? aimNoSlider->difficultyValue() : 0.0;
    a.aimDifficultSliderCount = aim ? aim->countDifficultSliders() : 0.0;
    a.aimDifficultStrainCount = aim ? aim->countTopWeightedStrains(aimValue) : 0.0;
    a.aimSliderFactor = aimValue > 0 ? aimDifficultyRating(aimNoSliderValue) / aimDifficultyRating(aimValue) : 1.0;

    const double aimNoSliderTopSliders = aimNoSlider ? aimNoSlider->countTopWeightedSliders(aimNoSliderValue) : 0.0;
    const double aimNoSliderStrains = aimNoSlider ? aimNoSlider->countTopWeightedStrains(aimNoSliderValue) : 0.0;
    a.aimTopWeightedSliderFactor = aimNoSliderTopSliders / std::max(1.0, aimNoSliderStrains - aimNoSliderTopSliders);

    // Speed
    const double speedValue = speed ? speed->difficultyValue() : 0.0;
    a.speedNoteCount = speed ? speed->relevantNoteCount() : 0.0;
    a.speedDifficultStrainCount = speed ? speed->countTopWeightedObjectDifficulties(speedValue) : 0.0;
    const double speedTopSliders = speed ? speed->countTopWeightedSliders(speedValue) : 0.0;
    a.speedTopWeightedSliderFactor = speedTopSliders / std::max(1.0, a.speedDifficultStrainCount - speedTopSliders);

    // Reading
    const double readingValue = reading ? reading->difficultyValue() : 0.0;
    a.readingDifficultNoteCount = reading ? reading->countTopWeightedObjectDifficulties(readingValue) : 0.0;

    // Ratings
    a.aimDifficulty = aimDifficultyRating(aimValue);
    a.speedDifficulty = difficultyRating(speedValue);
    a.flashlightDifficulty = difficultyRating(flashlight ? flashlight->difficultyValue() : 0.0);
    a.readingDifficulty = difficultyRating(readingValue);

    const double baseAim = VariableLengthStrainSkill::difficultyToPerformance(a.aimDifficulty);
    const double baseSpeed = HarmonicSkill::difficultyToPerformance(a.speedDifficulty);
    const double baseFlashlight = FlashlightSkill::difficultyToPerformance(a.flashlightDifficulty);
    const double baseReading = HarmonicSkill::difficultyToPerformance(a.readingDifficulty);
    const double baseCognition = sumCognition(baseReading, baseFlashlight);
    const double basePerformance = du::norm(STANDARD_NORM_EXPONENT, {baseAim, baseSpeed, baseCognition});

    a.starRating = std::cbrt(basePerformance * STANDARD_FINAL_MULTIPLIER);
    return a;
}

int64_t droidMaximumScore(const Beatmap& beatmap, const Beatmap& playable, const ModSet& mods) {
    int64_t score = beatmap.calculateMaximumScore(mods);
    if (beatmap.hitObjects.spinnerCount() > 0) {
        // DroidScoreUtils.calculateMaximumSpinnerBonus.
        const double scoreMultiplier = mod_effects::scoreMultiplier(mods, &beatmap.difficulty);
        int64_t bonus = 0;
        const double maxRps = du::PI / 2 * 120;
        const float minRps = 2 + 2 * playable.difficulty.od / 10;  // Float in Kotlin
        for (const auto& obj : beatmap.hitObjects.objects) {
            if (obj->kind() != HitObjectKind::Spinner) continue;
            const double duration = obj->duration() / 1000;
            const double required = duration * minRps;
            const double total = duration * maxRps;
            bonus += static_cast<int64_t>(kt::toInt(std::max(0.0, std::floor(total) - std::ceil(required)))) * 1000;
        }
        // (bonus * scoreMultiplier).roundToLong(): Math.round, half up.
        score += static_cast<int64_t>(std::floor(static_cast<double>(bonus) * scoreMultiplier + 0.5));
    }
    return score;
}

DroidDifficultyAttributes buildDroid(const Beatmap& beatmap, const Beatmap& playable, const Counts& counts,
                                     const ModSet& mods, float rate, SkillList& skills,
                                     const DifficultyHitObjectList& objects, bool forReplay) {
    constexpr int MINIMUM_SECTION_OBJECT_COUNT = 5;
    constexpr double THREE_FINGER_STRAIN_THRESHOLD = 175.0;

    DroidDifficultyAttributes a;
    fillCommon(a, playable, counts, mods, rate);
    a.maximumScore = droidMaximumScore(beatmap, playable, mods);

    // Aim
    auto* aim = findSkill<AimSkill>(skills, [](const AimSkill& s) { return s.withSliders; });
    auto* aimNoSlider = findSkill<AimSkill>(skills, [](const AimSkill& s) { return !s.withSliders; });
    if (aim && aimNoSlider) {
        const double aimValue = aim->difficultyValue();
        const double aimNoSliderValue = aimNoSlider->difficultyValue();

        a.aimDifficulty = aimDifficultyRating(aimValue);
        a.aimDifficultStrainCount = aim->countTopWeightedStrains(aimValue);
        a.aimDifficultSliderCount = aim->countDifficultSliders();
        a.aimSliderFactor = a.aimDifficulty > 0 ? aimDifficultyRating(aimNoSliderValue) / aimDifficultyRating(aimValue) : 1.0;

        const double topSliders = aimNoSlider->countTopWeightedSliders(aimNoSliderValue);
        const double strains = aimNoSlider->countTopWeightedStrains(aimNoSliderValue);
        a.aimTopWeightedSliderFactor = topSliders / std::max(1.0, strains - topSliders);

        if (forReplay) {
            double velocitySum = 0.0;
            for (const auto& s : aim->sliderVelocities) velocitySum += s.difficultyRating;
            for (const auto& s : aim->sliderVelocities) {
                const double rating = s.difficultyRating / velocitySum;
                // Only fast enough sliders.
                if (rating > 0.02) a.difficultSliders.push_back({s.index, rating});
            }
            std::stable_sort(a.difficultSliders.begin(), a.difficultSliders.end(),
                             [](const DifficultSlider& x, const DifficultSlider& y) {
                                 return x.difficultyRating > y.difficultyRating;
                             });
            // NOTE: Kotlin calls dropLastWhile here and discards the result, so the
            // list is NOT trimmed to the top 15%. Reproduced as-is.
        }
    }

    // Tap
    if (auto* tap = findSkill<DroidTap>(skills, [](const DroidTap& t) { return t.considerCheesability; })) {
        const double tapValue = tap->difficultyValue();
        a.tapDifficulty = difficultyRating(tapValue);
        // Kotlin passes the rating (not the value) here; reproduced as-is.
        a.tapDifficultStrainCount = tap->countTopWeightedObjectDifficulties(a.tapDifficulty);
        a.speedNoteCount = tap->relevantNoteCount();
        const double topSliders = tap->countTopWeightedSliders(tapValue);
        a.tapTopWeightedSliderFactor = topSliders / std::max(1.0, a.tapDifficultStrainCount - topSliders);

        if (forReplay) {
            if (auto* tapNoCheese = findSkill<DroidTap>(skills, [](const DroidTap& t) { return !t.considerCheesability; })) {
                bool inSpeedSection = false;
                int firstSpeedObjectIndex = 0;
                const double replayClockRate = static_cast<double>(mods.rate());
                const int n = static_cast<int>(objects.size());

                for (int i = 2; i < n; ++i) {
                    const auto& current = *objects[i];
                    const auto& prev = *objects[i - 1];
                    const auto& prevPrev = *objects[i - 2];
                    // Kotlin indexes objectDifficulties (which skips the first droid
                    // object) by array position: off by one, and objectDifficulties[n-1]
                    // is out of range there (IndexOutOfBoundsException). Reproduced up
                    // to the bound; reported as a suspected upstream bug.
                    if (i >= static_cast<int>(tapNoCheese->objectDifficulties.size())) break;
                    const double currentStrain = tapNoCheese->objectDifficulties[i];

                    if (!inSpeedSection && currentStrain >= THREE_FINGER_STRAIN_THRESHOLD) {
                        inSpeedSection = true;
                        firstSpeedObjectIndex = i;
                        continue;
                    }

                    const double currentDelta = (current.startTime - prev.startTime) / replayClockRate;
                    const double prevDelta = (prev.startTime - prevPrev.startTime) / replayClockRate;
                    const double deltaRatio = std::min(prevDelta, currentDelta) / std::max(prevDelta, currentDelta);

                    if (inSpeedSection && (currentStrain < THREE_FINGER_STRAIN_THRESHOLD ||
                                           (prevDelta < currentDelta && deltaRatio <= 0.5) || i == n - 1)) {
                        const int lastSpeedObjectIndex = i - (i == n - 1 ? 0 : 1);
                        inSpeedSection = false;
                        if (i - firstSpeedObjectIndex < MINIMUM_SECTION_OBJECT_COUNT) continue;

                        double sum = 0.0;
                        for (int k = firstSpeedObjectIndex; k <= lastSpeedObjectIndex; ++k) {
                            sum += tapNoCheese->objectDifficulties[k] / THREE_FINGER_STRAIN_THRESHOLD;
                        }
                        a.possibleThreeFingeredSections.push_back(
                            {firstSpeedObjectIndex, lastSpeedObjectIndex, std::pow(sum, 0.75)});
                    }
                }
            }
        }
    }

    // Rhythm
    if (auto* rhythm = findSkill<DroidRhythm>(skills)) a.rhythmDifficulty = difficultyRating(rhythm->difficultyValue());

    // Flashlight
    if (auto* fl = findSkill<FlashlightSkill>(skills)) a.flashlightDifficulty = difficultyRating(fl->difficultyValue());

    // Reading
    if (auto* reading = findSkill<ReadingSkill>(skills)) {
        const double readingValue = reading->difficultyValue();
        a.readingDifficulty = difficultyRating(readingValue);
        a.readingDifficultNoteCount = reading->countTopWeightedObjectDifficulties(readingValue);
    }

    const double baseAim = VariableLengthStrainSkill::difficultyToPerformance(a.aimDifficulty);
    const double baseTap = HarmonicSkill::difficultyToPerformance(a.tapDifficulty);
    const double baseFlashlight = FlashlightSkill::difficultyToPerformance(a.flashlightDifficulty);
    const double baseReading = HarmonicSkill::difficultyToPerformance(a.readingDifficulty);
    const double baseCognition = sumCognition(baseReading, baseFlashlight);
    const double basePerformance = du::norm(DROID_NORM_EXPONENT, {baseAim, baseTap, baseCognition});

    a.starRating = std::cbrt(basePerformance * DROID_FINAL_MULTIPLIER);
    return a;
}

// DifficultyCalculator.calculateTimed: attributes after each object, computed
// incrementally (skills keep their state; attributes are re-derived each step).
template <typename TAttr, typename CreateSkills, typename Build>
std::vector<TimedDifficultyAttributes<TAttr>> calculateTimedImpl(GameMode mode, const Beatmap& beatmap, const ModSet& mods,
                                                                  CreateSkills createSkills, Build build) {
    std::vector<TimedDifficultyAttributes<TAttr>> out;
    if (beatmap.hitObjects.empty()) return out;

    Playable p = makePlayable(beatmap, mode, mods);
    const Beatmap& playable = *p.beatmap;
    const float rate = mods.rateForDifficulty();  // PlayableBeatmap.speedMultiplier (rate at +inf)
    const double clockRate = static_cast<double>(rate);

    SkillList skills = createSkills(playable, clockRate);
    DifficultyHitObjectList objects;
    createDifficultyObjects(mode, playable, clockRate, objects);

    Counts progressive;
    size_t currentIndex = 0;
    out.reserve(playable.hitObjects.size());

    for (const auto& obj : playable.hitObjects.objects) {
        progressive.add(*obj);

        while (currentIndex < objects.size() && objects[currentIndex]->obj.endTime() <= obj->endTime()) {
            for (auto& s : skills) s->process(*objects[currentIndex]);
            ++currentIndex;
        }

        out.push_back({obj->endTime(), build(playable, progressive, skills), progressive.sliders, progressive.sliderTicks,
                       progressive.sliderRepeats});
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

StandardDifficultyAttributes StandardDifficultyCalculator::calculate(const Beatmap& beatmap, const ModSet& mods) const {
    Playable p = makePlayable(beatmap, GameMode::Standard, mods);
    const Beatmap& playable = *p.beatmap;
    const float rate = mods.rateForDifficulty();  // PlayableBeatmap.speedMultiplier (rate at +inf)
    const double clockRate = static_cast<double>(rate);

    SkillList skills = createStandardSkills(playable, mods, clockRate);
    DifficultyHitObjectList objects;
    createDifficultyObjects(GameMode::Standard, playable, clockRate, objects);
    for (auto& obj : objects)
        for (auto& s : skills) s->process(*obj);

    return buildStandard(playable, Counts::of(playable), mods, rate, skills);
}

std::vector<TimedDifficultyAttributes<StandardDifficultyAttributes>> StandardDifficultyCalculator::calculateTimed(
    const Beatmap& beatmap, const ModSet& mods) const {
    const float rate = mods.rateForDifficulty();  // PlayableBeatmap.speedMultiplier (rate at +inf)
    return calculateTimedImpl<StandardDifficultyAttributes>(
        GameMode::Standard, beatmap, mods,
        [&](const Beatmap& playable, double clockRate) { return createStandardSkills(playable, mods, clockRate); },
        [&](const Beatmap& playable, const Counts& c, SkillList& skills) {
            return buildStandard(playable, c, mods, rate, skills);
        });
}

DroidDifficultyAttributes DroidDifficultyCalculator::calculate(const Beatmap& beatmap, const ModSet& mods,
                                                               bool forReplay) const {
    Playable p = makePlayable(beatmap, GameMode::Droid, mods);
    const Beatmap& playable = *p.beatmap;
    const float rate = mods.rateForDifficulty();  // PlayableBeatmap.speedMultiplier (rate at +inf)
    const double clockRate = static_cast<double>(rate);

    SkillList skills = createDroidSkills(playable, mods, clockRate, forReplay);
    DifficultyHitObjectList objects;
    createDifficultyObjects(GameMode::Droid, playable, clockRate, objects);
    for (auto& obj : objects)
        for (auto& s : skills) s->process(*obj);

    return buildDroid(beatmap, playable, Counts::of(playable), mods, rate, skills, objects, forReplay);
}

std::vector<TimedDifficultyAttributes<DroidDifficultyAttributes>> DroidDifficultyCalculator::calculateTimed(
    const Beatmap& beatmap, const ModSet& mods) const {
    const float rate = mods.rateForDifficulty();  // PlayableBeatmap.speedMultiplier (rate at +inf)
    static const DifficultyHitObjectList kNoObjects;  // forReplay is false in timed calculation
    return calculateTimedImpl<DroidDifficultyAttributes>(
        GameMode::Droid, beatmap, mods,
        [&](const Beatmap& playable, double clockRate) { return createDroidSkills(playable, mods, clockRate, false); },
        [&](const Beatmap& playable, const Counts& c, SkillList& skills) {
            return buildDroid(beatmap, playable, c, mods, rate, skills, kNoObjects, false);
        });
}

} // namespace odv
