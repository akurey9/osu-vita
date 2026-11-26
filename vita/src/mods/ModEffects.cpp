#include "mods/ModEffects.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "beatmaps/Beatmap.h"
#include "difficulty/DifficultyUtils.h"
#include "math/KotlinCompat.h"
#include "utils/CircleSizeCalculator.h"

namespace odv::mod_effects {
namespace cs = circle_size;
namespace {

constexpr float PLAYFIELD_WIDTH = 512.f;
constexpr float PLAYFIELD_HEIGHT = 384.f;
constexpr double HIDDEN_FADE_IN_DURATION_MULTIPLIER = 0.4;

double inverseDifficultyRange(double value, double diff0, double diff5, double diff10) {
    auto sign = [](double x) { return x > 0 ? 1.0 : (x < 0 ? -1.0 : x); };
    if (sign(value - diff5) == sign(diff10 - diff0)) return (value - diff5) / (diff10 - diff5) * 5 + 5;
    return (value - diff5) / (diff5 - diff0) * 5 + 5;
}

double preemptOf(double ar) {
    return BeatmapDifficulty::difficultyRange(ar, HitObject::PREEMPT_MAX, HitObject::PREEMPT_MID, HitObject::PREEMPT_MIN);
}
double arOf(double preempt) {
    return inverseDifficultyRange(preempt, HitObject::PREEMPT_MAX, HitObject::PREEMPT_MID, HitObject::PREEMPT_MIN);
}

// Old-droid (ReplayV6) circle-size adjustment shared by EZ/RE (+) and HR (-).
void applyOldCsAdjustment(BeatmapDifficulty& d, float sign) {
    const float difficultyScale = cs::droidCSToOldDroidDifficultyScale(d.difficultyCS);
    const float gameplayScale = cs::droidCSToOldDroidGameplayScale(d.gameplayCS);
    const float scaleAdjustment = 0.125f;
    d.difficultyCS = cs::droidOldDifficultyScaleToDroidCS(
        difficultyScale + sign * cs::droidOldDifficultyScaleScreenPixelsToOsuPixels(scaleAdjustment));
    d.gameplayCS = cs::droidOldGameplayScaleToDroidCS(
        gameplayScale + sign * cs::droidOldGameplayScaleScreenPixelsToOsuPixels(scaleAdjustment));
}

bool useNewScaling(GameMode mode, const ModSet& context) {
    return mode == GameMode::Standard || !context.has(ModId::ReplayV6);
}

// HitObjectGenerationUtils.reflect{Horizontally,Vertically}AlongPlayfield
void reflect(HitObject& h, bool horizontal) {
    const Vector2 p = h.position();
    h.setPosition(horizontal ? Vector2(PLAYFIELD_WIDTH - p.x, p.y) : Vector2(p.x, PLAYFIELD_HEIGHT - p.y));

    if (h.kind() == HitObjectKind::Slider) {
        auto& s = static_cast<Slider&>(h);
        std::vector<Vector2> cps;
        cps.reserve(s.path().controlPoints.size());
        for (const auto& c : s.path().controlPoints) cps.push_back(horizontal ? Vector2(-c.x, c.y) : Vector2(c.x, -c.y));
        s.setPath(SliderPath(s.path().pathType, std::move(cps), s.path().expectedDistance));
    }
}

void applyOldFadeAdjustment(HitObject& h, const ModSet& mods) {
    const float initialTrackRate = mods.rate();
    const float currentTrackRate = mods.rate(h.startTime);
    h.timePreempt *= currentTrackRate / initialTrackRate;
    h.timeFadeIn *= currentTrackRate;
}

// ModWithVisibilityAdjustment.getFirstAdjustableObject (Hidden/Traceable: not a spinner).
const HitObject* firstAdjustable(const Beatmap& b) {
    for (const auto& h : b.hitObjects.objects) {
        if (h->kind() != HitObjectKind::Spinner) return h.get();
    }
    return nullptr;
}

void hiddenFadeIn(HitObject& h) {
    // Sliders keep their default fade-in to match osu!stable; their nested objects don't.
    if (h.kind() != HitObjectKind::Slider) {
        h.timeFadeIn = h.timePreempt * HIDDEN_FADE_IN_DURATION_MULTIPLIER;
    } else {
        for (const auto& n : static_cast<Slider&>(h).nestedHitObjects()) hiddenFadeIn(*n);
    }
}

void freezeFrameFadeIn(HitObject& h, double lastNewComboTime) {
    if (h.kind() != HitObjectKind::Spinner) h.timePreempt += h.startTime - lastNewComboTime;

    if (h.kind() == HitObjectKind::Slider) {
        for (const auto& n : static_cast<Slider&>(h).nestedHitObjects()) {
            switch (n->kind()) {
                case HitObjectKind::SliderTick: break;  // ticks are not adjusted
                case HitObjectKind::SliderRepeat:
                    if (static_cast<SliderRepeat&>(*n).spanIndex > 1) break;  // only the first two repeats
                    freezeFrameFadeIn(*n, lastNewComboTime);
                    break;
                default: freezeFrameFadeIn(*n, lastNewComboTime); break;
            }
        }
    }
}

void revertObjectScale(HitObject& h, const BeatmapDifficulty& d) {
    const float droidScale = cs::droidCSToOldDroidDifficultyScale(d.difficultyCS);
    const double radius = cs::droidScaleToStandardRadius(droidScale);
    const float standardCS = cs::standardRadiusToStandardCS(radius, true);
    h.setDifficultyScale(cs::standardCSToStandardScale(standardCS, true));
    h.setGameplayScale(cs::droidCSToOldDroidGameplayScale(d.gameplayCS));
    h.setStackOffsetMultiplier(4.f);
}

void replayV6(Beatmap& b) {
    if (b.mode != GameMode::Droid) return;
    auto& objects = b.hitObjects.objects;
    if (objects.empty()) return;

    for (auto& o : objects) {
        o->setDifficultyStackHeight(0);
        o->setGameplayStackHeight(0);
    }

    const float maxDeltaTime = 2000 * b.general.stackLeniency;

    for (size_t i = 0; i + 1 < objects.size(); ++i) {
        HitObject& current = *objects[i];
        HitObject& next = *objects[i + 1];

        revertObjectScale(current, b.difficulty);
        revertObjectScale(next, b.difficulty);

        if (current.kind() == HitObjectKind::Circle && next.startTime - current.startTime < maxDeltaTime) {
            const float distanceSquared = next.position().getDistanceSquared(current.position());
            const float droidDifficultyScale = cs::standardScaleToOldDroidDifficultyScale(current.difficultyScale(), true);

            if (distanceSquared < droidDifficultyScale) next.setDifficultyStackHeight(current.difficultyStackHeight() + 1);

            // HitObject.screenSpaceGameplayScale: device-dependent (see CircleSizeCalculator.h).
            const float screenSpaceGameplayScale = current.gameplayScale() * cs::screenHeight() / 480;
            if (distanceSquared < screenSpaceGameplayScale) next.setGameplayStackHeight(current.gameplayStackHeight() + 1);
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------

void applyToDifficulty(const Mod& mod, GameMode mode, BeatmapDifficulty& d, const ModSet& context) {
    switch (mod.id) {
        case ModId::Easy: {
            constexpr float RATIO = 0.5f;
            if (useNewScaling(mode, context)) {
                d.difficultyCS *= RATIO;
                d.gameplayCS *= RATIO;
            } else {
                applyOldCsAdjustment(d, +1.f);
            }
            d.setAR(d.ar() * RATIO);
            d.od *= RATIO;
            d.hp *= RATIO;
            break;
        }
        case ModId::HardRock: {
            auto apply = [](float v, float ratio = 1.4f) { return std::min(v * ratio, 10.f); };
            if (useNewScaling(mode, context)) {
                d.difficultyCS = apply(d.difficultyCS, 1.3f);
                d.gameplayCS = apply(d.gameplayCS, 1.3f);
            } else {
                applyOldCsAdjustment(d, -1.f);
            }
            d.setAR(apply(d.ar()));
            d.od = apply(d.od);
            d.hp = apply(d.hp);
            break;
        }
        case ModId::SmallCircle:
            d.gameplayCS += 4;
            d.difficultyCS = useNewScaling(mode, context) ? d.difficultyCS + 4 : cs::droidCSToOldDroidDifficultyScale(d.gameplayCS);
            break;
        case ModId::ReallyEasy: {
            constexpr float RATIO = 0.5f;
            const Mod* da = context.find(ModId::DifficultyAdjust);

            if (!da || !da->ar) {
                float ar = d.ar();
                if (context.has(ModId::Easy)) {
                    ar *= 2;
                    ar -= 0.5f;
                }
                const float speedMultiplier = context.rate();
                ar -= 0.5f;
                ar -= speedMultiplier - 1;
                d.setAR(ar);
            }

            if (!da || !da->cs) {
                if (useNewScaling(mode, context)) {
                    d.difficultyCS *= RATIO;
                    d.gameplayCS *= RATIO;
                } else {
                    applyOldCsAdjustment(d, +1.f);
                }
            }

            if (!da || !da->od) d.od *= RATIO;
            if (!da || !da->hp) d.hp *= RATIO;
            break;
        }
        case ModId::DifficultyAdjust:
            d.difficultyCS = mod.cs.value_or(d.difficultyCS);
            d.gameplayCS = mod.cs.value_or(d.gameplayCS);
            d.setAR(mod.ar.value_or(d.ar()));
            d.od = mod.od.value_or(d.od);
            d.hp = mod.hp.value_or(d.hp);

            if (mod.ar && context.has(ModId::ReplayV6)) {
                const double preempt = preemptOf(static_cast<double>(*mod.ar));
                const float trackRate = context.rate();
                d.setAR(static_cast<float>(arOf(preempt * trackRate)));
            }
            break;
        default: break;
    }
}

void applyToHitObject(const Mod& mod, GameMode mode, HitObject& h, const ModSet& mods) {
    switch (mod.id) {
        case ModId::HardRock: reflect(h, false); break;
        case ModId::Mirror:
            if (mod.reflection == MirrorType::Horizontal || mod.reflection == MirrorType::Both) reflect(h, true);
            if (mod.reflection == MirrorType::Vertical || mod.reflection == MirrorType::Both) reflect(h, false);
            break;
        case ModId::Precise: {
            if (mode == GameMode::Standard || h.kind() == HitObjectKind::Spinner) break;
            // For sliders the window is enforced on the head; everything else is instant hit/miss.
            HitObject* target = &h;
            if (h.kind() == HitObjectKind::Slider) target = const_cast<SliderHead*>(static_cast<Slider&>(h).head());
            const double od = target->hitWindow.isSet() ? target->hitWindow.overallDifficulty : 5.0;
            target->hitWindow = HitWindow::make(HitWindow::Type::PreciseDroid, od);
            break;
        }
        case ModId::DifficultyAdjust:
            if (!mod.ar || !mods.has(ModId::ReplayV6)) break;
            applyOldFadeAdjustment(h, mods);
            if (h.kind() == HitObjectKind::Slider) {
                for (const auto& n : static_cast<Slider&>(h).nestedHitObjects()) applyOldFadeAdjustment(*n, mods);
            }
            break;
        default: break;
    }
}

void applyToBeatmap(const Mod& mod, Beatmap& b) {
    switch (mod.id) {
        case ModId::ReplayV6: replayV6(b); break;
        case ModId::Hidden:
            mod.firstObject = firstAdjustable(b);
            for (auto& h : b.hitObjects.objects) hiddenFadeIn(*h);
            break;
        case ModId::Traceable: mod.firstObject = firstAdjustable(b); break;
        case ModId::FreezeFrame: {
            double lastNewComboTime = 0.0;
            for (auto& h : b.hitObjects.objects) {
                if (h->isNewCombo) lastNewComboTime = h->startTime;
                freezeFrameFadeIn(*h, lastNewComboTime);
            }
            break;
        }
        case ModId::WindUp:
        case ModId::WindDown: {
            const auto& objs = b.hitObjects.objects;
            mod.initialRateTime = objs.empty() ? 0.0 : objs.front()->startTime;
            const double lastEnd = objs.empty() ? 0.0 : objs.back()->endTime();
            mod.finalRateTime = diff_utils::linear(mod.initialRateTime, lastEnd, 0.75);  // FINAL_RATE_PROGRESS
            break;
        }
        default: break;
    }
}

void applyMods(BeatmapDifficulty& d, GameMode mode, const ModSet& mods, bool withRateChange) {
    ModSet adjustment;
    if (const Mod* rv6 = mods.find(ModId::ReplayV6)) adjustment.add(*rv6);

    for (const auto& m : mods.all()) {
        if (m.id == ModId::Easy || m.id == ModId::HardRock || m.id == ModId::SmallCircle) applyToDifficulty(m, mode, d, adjustment);
    }
    for (const auto& m : mods.all()) {
        if (m.id == ModId::ReallyEasy || m.id == ModId::DifficultyAdjust) applyToDifficulty(m, mode, d, mods);
    }

    if (!withRateChange) return;

    const float trackRate = mods.rateForDifficulty();
    const double preempt = preemptOf(static_cast<double>(d.ar())) / trackRate;
    d.setAR(static_cast<float>(arOf(preempt)));

    const bool precise = mods.has(ModId::Precise);
    const HitWindow window = HitWindow::make(precise ? HitWindow::Type::PreciseDroid : HitWindow::Type::Droid, d.od);
    const double greatWindow = window.greatWindow() / trackRate;
    d.od = static_cast<float>(precise ? HitWindow::preciseGreatWindowToOD(greatWindow)
                                      : HitWindow::droidGreatWindowToOD(greatWindow));
}

// ---------------------------------------------------------------------------
// ScoreMultiplierCalculator
// ---------------------------------------------------------------------------

namespace {

double halfTimeMultiplier(float speed) { return std::max(0.1, speed * 1.5 - 0.5); }
double doubleTimeMultiplier(float speed) { return 1 + (speed - 1) * 0.46; }

double flashlightMultiplier(const Mod& fl) {
    // 1.2x, reduced by 0.02 per 0.1 increase in flashlight size.
    const double value = kt::coerceIn(1.2 - 0.2 * (fl.sizeMultiplier - 1), 1.02, 1.2);
    return !fl.comboBasedSize ? 1 + (value - 1) / 5 : value;
}

double timeRampMultiplier(const Mod& m) {
    const float minSpeed = std::min(m.initialRate, m.finalRate);
    const float maxSpeed = std::max(m.initialRate, m.finalRate);
    const double minMul = minSpeed < 1.f ? halfTimeMultiplier(minSpeed) : doubleTimeMultiplier(minSpeed);
    const double maxMul = maxSpeed < 1.f ? halfTimeMultiplier(maxSpeed) : doubleTimeMultiplier(maxSpeed);
    return 0.8 * minMul + 0.2 * maxMul;
}

double difficultyAdjustMultiplier(const Mod& da, const BeatmapDifficulty* difficulty) {
    double multiplier = 1.0;
    if (da.cs && difficulty) {
        const double diff = static_cast<double>(*da.cs - difficulty->difficultyCS);
        multiplier *= diff >= 0 ? 1 + 0.0075 * std::pow(diff, 1.5) : 2 / (1 + std::exp(-0.5 * diff));
    }
    if (da.od && difficulty) {
        const double diff = static_cast<double>(*da.od - difficulty->od);
        multiplier *= diff >= 0 ? 1.0 + 0.005 * std::pow(diff, 1.3) : 2.0 / (1.0 + std::exp(-0.25 * diff));
    }
    return multiplier;
}

} // namespace

double scoreMultiplier(const ModSet& mods, const BeatmapDifficulty* difficulty) {
    if (mods.empty()) return 1.0;

    std::optional<BeatmapDifficulty> applied;
    if (difficulty) {
        applied = *difficulty;
        applyMods(*applied, GameMode::Droid, mods);
    }

    double result = 1.0;
    std::vector<ModId> remaining;
    for (const auto& m : mods.all()) remaining.push_back(m.id);
    auto take = [&](ModId id) {
        auto it = std::find(remaining.begin(), remaining.end(), id);
        if (it == remaining.end()) return false;
        remaining.erase(it);
        return true;
    };

    // Combinations (only with more than one mod): FL + FR.
    if (mods.all().size() > 1 && mods.has(ModId::Flashlight) && mods.has(ModId::FreezeFrame)) {
        result *= 1 + (flashlightMultiplier(*mods.find(ModId::Flashlight)) - 1) / 2;
        take(ModId::Flashlight);
        take(ModId::FreezeFrame);
    }

    // Group: all rate-adjust mods together (combined float rate).
    {
        float combinedRate = 1.f;
        bool any = false;
        for (const auto& m : mods.all()) {
            if (m.isRateAdjust() && std::find(remaining.begin(), remaining.end(), m.id) != remaining.end()) {
                combinedRate = combinedRate * m.trackRateMultiplier;
                any = true;
                take(m.id);
            }
        }
        if (any) result *= combinedRate < 1.f ? halfTimeMultiplier(combinedRate) : doubleTimeMultiplier(combinedRate);
    }

    // Singles.
    for (ModId id : remaining) {
        const Mod& m = *mods.find(id);
        switch (id) {
            case ModId::Easy: result *= 0.8; break;
            case ModId::NoFail: result *= 0.5; break;
            case ModId::ReallyEasy: result *= 0.3; break;
            case ModId::HardRock: result *= 1.04; break;
            case ModId::Precise:
                result *= applied ? 1.02 + 0.08 * std::pow(applied->od / 10.0, 2) : 1.06;
                break;
            case ModId::Hidden: result *= m.onlyFadeApproachCircles ? 1.06 - 0.03 : 1.06; break;
            case ModId::Traceable: result *= 1.03; break;
            case ModId::Flashlight: result *= flashlightMultiplier(m); break;
            case ModId::DifficultyAdjust: result *= difficultyAdjustMultiplier(m, difficulty); break;
            case ModId::Relax:
            case ModId::Autopilot: result *= 1e-3; break;
            case ModId::WindUp:
            case ModId::WindDown: result *= timeRampMultiplier(m); break;
            case ModId::Random:
            case ModId::ApproachDifferent: result *= 0.7; break;
            case ModId::Synesthesia: result *= 0.99; break;
            default: break;
        }
    }
    return result;
}

} // namespace odv::mod_effects
