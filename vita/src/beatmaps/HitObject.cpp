#include "beatmaps/HitObject.h"

#include <algorithm>
#include <cmath>

#include "math/KotlinCompat.h"
#include "utils/CircleSizeCalculator.h"

namespace odv {
namespace {

const HitSampleInfo kSpinnerSpin = HitSampleInfo::makeBank("spinnerspin");
const HitSampleInfo kSpinnerBonus = HitSampleInfo::makeBank("spinnerbonus");
const HitSampleInfo kNormalSlide = HitSampleInfo::makeBank("sliderslide");
const HitSampleInfo kWhistleSlide = HitSampleInfo::makeBank("sliderwhistle");
const HitSampleInfo kTick = HitSampleInfo::makeBank("slidertick");

SequenceHitSampleInfo makeSequence(const std::vector<SampleControlPoint>& points, const HitSampleInfo& base) {
    SequenceHitSampleInfo seq;
    seq.samples.reserve(points.size());
    for (const auto& p : points) seq.samples.emplace_back(p.time, p.applyTo(base));
    return seq;
}

const HitSampleInfo* findBank(const std::vector<HitSampleInfo>& samples, const char* name) {
    for (const auto& s : samples) {
        if (s.isBank() && s.name == name) return &s;
    }
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// HitObject
// ---------------------------------------------------------------------------

HitObject::HitObject(HitObjectKind kind, double st, Vector2 pos, bool newCombo, int offset)
    : startTime(st), isNewCombo(newCombo), comboOffset(offset), kind_(kind), position_(pos) {}

void HitObject::applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& difficulty, GameMode mode) {
    kiai = cps.effect.controlPointAt(startTime + CONTROL_POINT_LENIENCY).isKiai;
    if (!hitWindow.isSet()) hitWindow = HitWindow::make(hitWindowType(mode));
    hitWindow.overallDifficulty = static_cast<double>(difficulty.od);

    timePreempt = static_cast<double>(kt::toInt(
        BeatmapDifficulty::difficultyRange(static_cast<double>(difficulty.ar()), PREEMPT_MAX, PREEMPT_MID, PREEMPT_MIN)));

    // Preempt can go below 450 ms (AR > 10 via mods); keep the fade-in proportional.
    timeFadeIn = 400 * std::min(1.0, timePreempt / PREEMPT_MIN);

    setStackOffsetMultiplier(mode == GameMode::Droid ? -4.f : -6.4f);

    float scale = mode == GameMode::Droid ? circle_size::droidCSToDroidScale(difficulty.difficultyCS)
                                          : circle_size::standardCSToStandardScale(difficulty.gameplayCS, true);
    setDifficultyScale(scale);
    setGameplayScale(scale);
}

void HitObject::applySamples(const BeatmapControlPoints& cps) {
    const SampleControlPoint& cp = cps.sample.controlPointAt(endTime() + CONTROL_POINT_LENIENCY);
    for (auto& s : samples) s = cp.applyTo(s);
}

void HitObject::updateComboInformation(HitObject* lastObj) {
    comboIndex_ = lastObj ? lastObj->comboIndex_ : 0;
    comboIndexWithOffsets_ = lastObj ? lastObj->comboIndexWithOffsets_ : 0;
    indexInCurrentCombo_ = lastObj ? lastObj->indexInCurrentCombo_ + 1 : 0;

    if (isNewCombo || lastObj == nullptr || lastObj->kind() == HitObjectKind::Spinner) {
        indexInCurrentCombo_ = 0;
        ++comboIndex_;

        // Spinners do not affect combo color offsets.
        if (kind_ != HitObjectKind::Spinner) comboIndexWithOffsets_ += comboOffset + 1;

        if (lastObj) lastObj->isLastInCombo = true;
    }
}

HitWindow::Type HitObject::hitWindowType(GameMode mode) const {
    switch (kind_) {
        case HitObjectKind::Circle:
        case HitObjectKind::SliderHead:
            return mode == GameMode::Droid ? HitWindow::Type::Droid : HitWindow::Type::Standard;
        default: return HitWindow::Type::Empty;  // Slider, Spinner, ticks, repeats, tails
    }
}

HitSampleInfo HitObject::createHitSampleInfo(const char* sampleName) const {
    if (const HitSampleInfo* normal = findBank(samples, HitSampleInfo::HIT_NORMAL)) {
        HitSampleInfo copy = *normal;
        copy.name = sampleName;
        return copy;
    }
    return HitSampleInfo::makeBank(sampleName, SampleBank::Normal);
}

// ---------------------------------------------------------------------------
// Spinner
// ---------------------------------------------------------------------------

void Spinner::applySamples(const BeatmapControlPoints& cps) {
    HitObject::applySamples(cps);

    auto points = cps.sample.between(startTime + CONTROL_POINT_LENIENCY, endTime() + CONTROL_POINT_LENIENCY);
    auxiliarySamples.clear();
    auxiliarySamples.push_back(makeSequence(points, kSpinnerSpin));
    auxiliarySamples.push_back(makeSequence(points, kSpinnerBonus));
}

// ---------------------------------------------------------------------------
// Slider nested objects
// ---------------------------------------------------------------------------

void SliderTick::applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& d, GameMode mode) {
    HitObject::applyDefaults(cps, d, mode);
    // Adding 200 includes the offset stable used, so repeat ticks appear early enough.
    double offset = spanIndex_ > 0 ? 200.0 : timePreempt * 0.66;
    timePreempt = (startTime - spanStartTime_) / 2 + offset;
}

SliderEndCircle::SliderEndCircle(HitObjectKind kind, const Slider& slider, int span)
    : SliderHitObject(kind, slider.startTime + slider.spanDuration() * (span + 1),
                      span % 2 == 0 ? slider.endPosition() : slider.position()),
      spanIndex(span), slider_(slider) {}

void SliderEndCircle::applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& d, GameMode mode) {
    HitObject::applyDefaults(cps, d, mode);

    if (spanIndex > 0) {
        // Repeat points after the first span appear behind the still-visible one.
        timeFadeIn = 0.0;
        // The next end circle appears exactly after the previous one on the same end is hit.
        timePreempt = slider_.spanDuration() * 2;
    } else {
        // The first end circle fades in with the slider.
        timePreempt += startTime - slider_.startTime;
    }
}

SliderTail::SliderTail(const Slider& slider) : SliderEndCircle(HitObjectKind::SliderTail, slider, slider.repeatCount()) {}

// ---------------------------------------------------------------------------
// Slider
// ---------------------------------------------------------------------------

Slider::Slider(double st, Vector2 pos, int repeatCount, SliderPath path, bool newCombo, int offset,
               std::vector<std::vector<HitSampleInfo>> ns)
    : HitObject(HitObjectKind::Slider, st, pos, newCombo, offset), nodeSamples(std::move(ns)), path_(std::move(path)),
      repeatCount_(repeatCount) {}

void Slider::setPath(SliderPath p) {
    path_ = std::move(p);
    updateNestedPositions();
}

void Slider::setPosition(const Vector2& p) {
    HitObject::setPosition(p);
    updateNestedPositions();
}

void Slider::setRepeatCount(int v) {
    repeatCount_ = std::max(0, v);
    updateNestedPositions();
}

double Slider::progressAt(double progress) const {
    double p = std::fmod(progress * spanCount(), 1.0);
    if (spanAt(progress) % 2 == 1) p = 1 - p;
    return p;
}

int Slider::spanAt(double progress) const { return kt::toInt(progress * spanCount()); }

void Slider::setStackOffsetMultiplier(float v) {
    HitObject::setStackOffsetMultiplier(v);
    for (auto& n : nested_) n->setStackOffsetMultiplier(v);
}

void Slider::setDifficultyStackHeight(int v) {
    bool wasEqual = difficultyStackHeight() == v;
    HitObject::setDifficultyStackHeight(v);
    if (!wasEqual)
        for (auto& n : nested_) n->setDifficultyStackHeight(v);
}

void Slider::setDifficultyScale(float v) {
    bool wasEqual = difficultyScale() == v;
    HitObject::setDifficultyScale(v);
    if (!wasEqual)
        for (auto& n : nested_) n->setDifficultyScale(v);
}

void Slider::setGameplayStackHeight(int v) {
    bool wasEqual = gameplayStackHeight() == v;
    HitObject::setGameplayStackHeight(v);
    if (!wasEqual)
        for (auto& n : nested_) n->setGameplayStackHeight(v);
}

void Slider::setGameplayScale(float v) {
    bool wasEqual = gameplayScale() == v;
    HitObject::setGameplayScale(v);
    if (!wasEqual)
        for (auto& n : nested_) n->setGameplayScale(v);
}

void Slider::applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& d, GameMode mode) {
    HitObject::applyDefaults(cps, d, mode);

    const TimingControlPoint& timingPoint = cps.timing.controlPointAt(startTime);
    const DifficultyControlPoint& difficultyPoint = cps.difficulty.controlPointAt(startTime);

    const double sliderVelocityAsBeatLength = -100 / difficultyPoint.speedMultiplier;
    const double bpmMultiplier =
        sliderVelocityAsBeatLength < 0
            ? kt::coerceIn(static_cast<float>(-sliderVelocityAsBeatLength), 10.f, 1000.f) / 100.0
            : 1.0;

    velocity_ = BASE_SCORING_DISTANCE * d.sliderMultiplier / (timingPoint.msPerBeat * bpmMultiplier);

    // Intentionally not BASE_SCORING_DISTANCE * sliderMultiplier: reproduces osu!stable's float error.
    const double scoringDistance = velocity_ * timingPoint.msPerBeat;

    generateTicks = difficultyPoint.generateTicks;
    tickDistance_ = generateTicks ? scoringDistance / d.sliderTickRate * tickDistanceMultiplier
                                  : std::numeric_limits<double>::infinity();

    createNestedHitObjects(cps);
    for (auto& n : nested_) n->applyDefaults(cps, d, mode);
}

void Slider::applySamples(const BeatmapControlPoints& cps) {
    const SampleControlPoint& cp = cps.sample.controlPointAt(startTime + CONTROL_POINT_LENIENCY + 1);
    for (auto& s : samples) s = cp.applyTo(s);

    for (size_t i = 0; i < nodeSamples.size(); ++i) {
        double time = startTime + i * spanDuration() + CONTROL_POINT_LENIENCY;
        const SampleControlPoint& nodePoint = cps.sample.controlPointAt(time);
        for (auto& s : nodeSamples[i]) s = nodePoint.applyTo(s);
    }

    createSlidingSamples(cps);
    updateNestedSamples(cps);
}

void Slider::createNestedHitObjects(const BeatmapControlPoints& cps) {
    // A very lenient maximum length for ticks to be generated (edited maps like /b/1573664).
    const double maxLength = 100000.0;
    const double length = std::min(maxLength, path_.expectedDistance);
    const double tickDistance = kt::coerceIn(tickDistance_, 0.0, length);
    const double minDistanceFromEnd = velocity_ * 10;
    const double tickDistanceLimit = length - minDistanceFromEnd;

    const int ticksPerSpan = (tickDistance == 0.0 || tickDistanceLimit <= 0.0)
                                 ? 0
                                 : std::max(0, kt::toInt(std::ceil(tickDistanceLimit / tickDistance)) - 1);

    const int spans = spanCount();
    const double spanDur = spanDuration();

    nested_.clear();
    nested_.reserve(2 + (spans - 1) + static_cast<size_t>(ticksPerSpan) * spans);

    auto head = std::make_unique<SliderHead>(startTime, position());
    head_ = head.get();
    nested_.push_back(std::move(head));

    for (int span = 0; span < spans; ++span) {
        if (tickDistance != 0.0) {
            const double spanStartTime = startTime + span * spanDur;
            const bool reversed = span % 2 == 1;
            std::vector<std::unique_ptr<SliderHitObject>> ticks;

            for (double d = tickDistance; d <= length; d += tickDistance) {
                if (d >= tickDistanceLimit) break;

                // Ticks are always placed from the path start so repeat spans match non-repeat spans.
                const double distanceProgress = d / length;
                const double timeProgress = reversed ? 1 - distanceProgress : distanceProgress;
                const Vector2 pathPosition = path_.positionAt(distanceProgress);
                const Vector2 tickPosition(position().x + pathPosition.x, position().y + pathPosition.y);

                ticks.push_back(std::make_unique<SliderTick>(spanStartTime + timeProgress * spanDur, tickPosition,
                                                             span, spanStartTime));
            }

            if (reversed) std::reverse(ticks.begin(), ticks.end());
            for (auto& t : ticks) nested_.push_back(std::move(t));
        }

        if (span < spans - 1) nested_.push_back(std::make_unique<SliderRepeat>(*this, span));
    }

    auto tail = std::make_unique<SliderTail>(*this);
    tail_ = tail.get();
    nested_.push_back(std::move(tail));

    std::stable_sort(nested_.begin(), nested_.end(),
                     [](const auto& a, const auto& b) { return a->startTime < b->startTime; });

    updateNestedSamples(cps);
}

void Slider::updateNestedPositions() {
    if (nested_.empty()) return;

    head_->setPosition(position());
    tail_->setPosition(endPosition());

    const double dur = duration();
    for (size_t i = 1; i + 1 < nested_.size(); ++i) {
        auto& n = nested_[i];
        double progress = (n->startTime - startTime) / dur;
        Vector2 curve = curvePositionAt(progress);
        n->setPosition(Vector2(position().x + curve.x, position().y + curve.y));
    }
}

void Slider::createSlidingSamples(const BeatmapControlPoints& cps) {
    auxiliarySamples.clear();

    const HitSampleInfo* normalSlide = findBank(samples, HitSampleInfo::HIT_NORMAL);
    const HitSampleInfo* whistleSlide = findBank(samples, HitSampleInfo::HIT_WHISTLE);
    if (!normalSlide && !whistleSlide) return;

    auto points = cps.sample.between(startTime + CONTROL_POINT_LENIENCY, endTime() + CONTROL_POINT_LENIENCY);
    if (normalSlide) auxiliarySamples.push_back(makeSequence(points, kNormalSlide));
    if (whistleSlide) auxiliarySamples.push_back(makeSequence(points, kWhistleSlide));
}

void Slider::updateNestedSamples(const BeatmapControlPoints& cps) {
    // Ensure there are node samples for every node.
    while (static_cast<int>(nodeSamples.size()) < repeatCount_ + 2) nodeSamples.push_back(samples);

    for (auto& n : nested_) {
        n->samples.clear();
        switch (n->kind()) {
            case HitObjectKind::SliderHead: n->samples = nodeSamples[0]; break;
            case HitObjectKind::SliderRepeat:
                n->samples = nodeSamples[static_cast<SliderRepeat&>(*n).spanIndex + 1];
                break;
            case HitObjectKind::SliderTail: n->samples = nodeSamples[spanCount()]; break;
            default: {
                const SampleControlPoint& cp = cps.sample.controlPointAt(n->startTime + CONTROL_POINT_LENIENCY);
                n->samples.push_back(cp.applyTo(kTick));
                break;
            }
        }
    }
}

} // namespace odv
