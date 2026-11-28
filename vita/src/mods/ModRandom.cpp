#include "mods/ModRandom.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

#include "beatmaps/Beatmap.h"
#include "math/Precision.h"
#include "mods/ModSet.h"

namespace odv {

// --- kotlin.random.XorWowRandom ------------------------------------------------------------------------

namespace {
uint32_t u(int32_t v) { return static_cast<uint32_t>(v); }
int32_t s(uint32_t v) { return static_cast<int32_t>(v); }
} // namespace

KotlinRandom::KotlinRandom(int32_t seed) {
    const int32_t seed2 = seed >> 31;
    x_ = seed;
    y_ = seed2;
    z_ = 0;
    w_ = 0;
    v_ = ~seed;
    addend_ = s((u(seed) << 10) ^ (u(seed2) >> 4));
    for (int i = 0; i < 64; ++i) nextInt();
}

int32_t KotlinRandom::nextInt() {
    uint32_t t = u(x_);
    t ^= t >> 2;
    x_ = y_;
    y_ = z_;
    z_ = w_;
    const uint32_t v0 = u(v_);
    w_ = s(v0);
    t = (t ^ (t << 1)) ^ v0 ^ (v0 << 4);
    v_ = s(t);
    addend_ = s(u(addend_) + 362437u);
    return s(t + u(addend_));
}

int32_t KotlinRandom::nextBits(int bitCount) {
    // takeUpperBits: ushr(32 - bitCount) and (-bitCount shr 31)
    const uint32_t r = u(nextInt()) >> (32 - bitCount);
    return s(r & u(-bitCount >> 31));
}

double KotlinRandom::nextDouble() {
    // doubleFromParts(nextBits(26), nextBits(27))
    const int64_t hi = nextBits(26);
    const int64_t lo = nextBits(27);
    return static_cast<double>((hi << 27) + lo) / static_cast<double>(int64_t{1} << 53);
}

int32_t newRandomSeed() {
    std::random_device rd;
    return s(static_cast<uint32_t>(rd()) & 0x7FFFFFFFu);  // Mod settings keep seeds of 0 and up
}

// --- HitObjectGenerationUtils --------------------------------------------------------------------------

namespace {

constexpr double kPiD = 3.14159265358979323846;
constexpr float kPi = static_cast<float>(kPiD);
const Vector2 kPlayfieldSize(512.f, 384.f);
const Vector2 kPlayfieldCenter(256.f, 192.f);
const Vector2 kBorderDistance(512.f * 0.375f, 384.f * 0.375f);  // PLAYFIELD_EDGE_RATIO
constexpr int kPrecedingObjectsToShift = 10;

float fatan2(float y, float x) { return static_cast<float>(std::atan2(static_cast<double>(y), static_cast<double>(x))); }
float fcos(float a) { return static_cast<float>(std::cos(static_cast<double>(a))); }
float fsin(float a) { return static_cast<float>(std::sin(static_cast<double>(a))); }

struct PositionInfo {
    HitObject* hitObject;
    float relativeAngle = 0;
    float distanceFromPrevious = 0;
    float rotation = 0;
};

Vector2 rotateVectorTowardsVector(Vector2 initial, Vector2 destination, float rotationRatio) {
    const float initialAngle = fatan2(initial.y, initial.x);
    const float destinationAngle = fatan2(destination.y, destination.x);
    float diff = destinationAngle - initialAngle;
    while (static_cast<double>(diff) < -kPiD) diff += 2 * kPi;
    while (static_cast<double>(diff) > kPiD) diff -= 2 * kPi;
    const float finalAngle = initialAngle + rotationRatio * diff;
    return {initial.length() * fcos(finalAngle), initial.length() * fsin(finalAngle)};
}

Vector2 rotateAwayFromEdge(Vector2 previous, Vector2 relative, float rotationRatio = 0.5f) {
    const float rx = previous.x < kPlayfieldCenter.x ? (kBorderDistance.x - previous.x) / kBorderDistance.x
                                                     : (previous.x - (kPlayfieldSize.x - kBorderDistance.x)) / kBorderDistance.x;
    const float ry = previous.y < kPlayfieldCenter.y ? (kBorderDistance.y - previous.y) / kBorderDistance.y
                                                     : (previous.y - (kPlayfieldSize.y - kBorderDistance.y)) / kBorderDistance.y;
    const float distance = std::max({rx, ry, 0.f});
    return rotateVectorTowardsVector(relative, kPlayfieldCenter - previous, std::min(1.f, distance * rotationRatio));
}

Vector2 rotateVector(Vector2 v, float rotation) {
    const float angle = fatan2(v.y, v.x) + rotation;
    const float length = v.length();
    return {length * fcos(angle), length * fsin(angle)};
}

template <typename F>
void modifySlider(Slider& slider, F modify) {
    std::vector<Vector2> points;
    points.reserve(slider.path().controlPoints.size());
    for (const Vector2& c : slider.path().controlPoints) points.push_back(modify(c));
    slider.setPath(SliderPath(slider.path().pathType, std::move(points), slider.path().expectedDistance));
}

void flipSliderInPlaceHorizontally(Slider& slider) {
    modifySlider(slider, [](Vector2 c) { return Vector2(-c.x, c.y); });
}

void rotateSlider(Slider& slider, float rotation) {
    modifySlider(slider, [rotation](Vector2 c) { return rotateVector(c, rotation); });
}

float sliderRotation(const Slider& slider) {
    const Vector2 end = slider.path().positionAt(1.0);
    return fatan2(end.y, end.x);
}

Vector2 centerOfMass(const Slider& slider) {
    constexpr int kSampleStep = 50;
    const double distance = slider.distance();
    if (distance <= kSampleStep) {
        const Vector2 end = slider.path().positionAt(1.0);
        return {end.x / 2, end.y / 2};
    }
    int count = 0;
    Vector2 sum(0.f);
    for (int i = 0; i < distance; i += kSampleStep) {
        sum += slider.path().positionAt(i / distance);
        ++count;
    }
    return {sum.x / static_cast<float>(count), sum.y / static_cast<float>(count)};
}

float angleDifference(float a, float b) {
    const float diff = std::fmod(std::fabs(a - b), 2 * kPi);
    return std::min(diff, 2 * kPi - diff);
}

Vector2 clampToPlayfield(Vector2 v, float padding) {
    return {std::clamp(v.x, padding, kPlayfieldSize.x - padding), std::clamp(v.y, padding, kPlayfieldSize.y - padding)};
}

std::vector<PositionInfo> generatePositionInfos(const std::vector<std::unique_ptr<HitObject>>& objects) {
    std::vector<PositionInfo> out;
    out.reserve(objects.size());
    Vector2 previousPosition = kPlayfieldCenter;
    float previousAngle = 0;
    for (const auto& obj : objects) {
        const Vector2 relative = obj->position() - previousPosition;
        float absoluteAngle = fatan2(relative.y, relative.x);
        PositionInfo info{obj.get()};
        info.relativeAngle = absoluteAngle - previousAngle;
        info.distanceFromPrevious = relative.length();
        if (obj->kind() == HitObjectKind::Slider) {
            const float absoluteRotation = sliderRotation(static_cast<const Slider&>(*obj));
            info.rotation = absoluteRotation - absoluteAngle;
            absoluteAngle = absoluteRotation;
        }
        previousPosition = obj->endPosition();
        previousAngle = absoluteAngle;
        out.push_back(info);
    }
    return out;
}

struct WorkingObject {
    explicit WorkingObject(const PositionInfo& p)
        : info(p),
          rotationOriginal(p.hitObject->kind() == HitObjectKind::Slider ? sliderRotation(static_cast<const Slider&>(*p.hitObject))
                                                                        : 0.f),
          positionModified(p.hitObject->position()),
          endPositionModified(p.hitObject->endPosition()) {}
    PositionInfo info;
    float rotationOriginal;
    Vector2 positionModified, endPositionModified;
    HitObject& hitObject() const { return *info.hitObject; }
};

void computeModifiedPosition(WorkingObject& current, const WorkingObject* previous, const WorkingObject* beforePrevious) {
    float previousAbsoluteAngle = 0;
    if (previous) {
        if (previous->hitObject().kind() == HitObjectKind::Slider) {
            previousAbsoluteAngle = sliderRotation(static_cast<const Slider&>(previous->hitObject()));
        } else {
            const Vector2 earliest = beforePrevious ? beforePrevious->hitObject().endPosition() : kPlayfieldCenter;
            const Vector2 relative = previous->hitObject().position() - earliest;
            previousAbsoluteAngle = fatan2(relative.y, relative.x);
        }
    }
    float absoluteAngle = previousAbsoluteAngle + current.info.relativeAngle;
    Vector2 relative(current.info.distanceFromPrevious * fcos(absoluteAngle), current.info.distanceFromPrevious * fsin(absoluteAngle));
    const Vector2 lastEnd = previous ? previous->endPositionModified : kPlayfieldCenter;
    relative = rotateAwayFromEdge(lastEnd, relative);
    current.positionModified = lastEnd + relative;

    if (current.hitObject().kind() != HitObjectKind::Slider) return;
    auto& slider = static_cast<Slider&>(current.hitObject());
    absoluteAngle = fatan2(relative.y, relative.x);
    const Vector2 original = centerOfMass(slider);
    const Vector2 modified = rotateAwayFromEdge(
        current.positionModified, rotateVector(original, current.info.rotation + absoluteAngle - sliderRotation(slider)));
    const float relativeRotation = fatan2(modified.y, modified.x) - fatan2(original.y, original.x);
    if (!precision::almostEquals(relativeRotation, 0.f)) rotateSlider(slider, relativeRotation);
}

Vector2 clampHitCircle(WorkingObject& w) {
    const Vector2 previous = w.positionModified;
    w.positionModified = clampToPlayfield(w.positionModified, static_cast<float>(w.hitObject().gameplayRadius()));
    w.endPositionModified = w.positionModified;
    w.hitObject().setPosition(w.positionModified);
    return w.positionModified - previous;
}

struct Bounds {
    float left, top, right, bottom;
    float width() const { return right - left; }
    float height() const { return bottom - top; }
};

Bounds possibleMovementBounds(const Slider& slider) {
    float minX = std::numeric_limits<float>::infinity(), maxX = -minX, minY = minX, maxY = -minX;
    for (const Vector2& p : slider.path().getPathToProgress(0.0, 1.0)) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    const float radius = static_cast<float>(slider.gameplayRadius());
    minX -= radius;
    minY -= radius;
    maxX += radius;
    maxY += radius;
    return {-minX, -minY, kPlayfieldSize.x - maxX, kPlayfieldSize.y - maxY};
}

Vector2 clampSlider(WorkingObject& w) {
    auto& slider = static_cast<Slider&>(w.hitObject());
    Bounds bounds = possibleMovementBounds(slider);
    if (bounds.width() < 0 || bounds.height() < 0) {
        const float current = sliderRotation(slider);
        const float diff1 = angleDifference(w.rotationOriginal, current);
        const float diff2 = angleDifference(w.rotationOriginal + kPi, current);
        rotateSlider(slider, diff1 < diff2 ? w.rotationOriginal - current : w.rotationOriginal + kPi - current);
        bounds = possibleMovementBounds(slider);
    }
    const Vector2 previous = w.positionModified;
    const float x = bounds.width() < 0 ? std::clamp(bounds.left, 0.f, kPlayfieldSize.x)
                                       : std::clamp(previous.x, bounds.left, bounds.right);
    const float y = bounds.height() < 0 ? std::clamp(bounds.top, 0.f, kPlayfieldSize.y)
                                        : std::clamp(previous.y, bounds.top, bounds.bottom);
    w.positionModified = {x, y};
    slider.setPosition(w.positionModified);
    w.endPositionModified = slider.endPosition();
    return w.positionModified - previous;
}

void applyDecreasingShift(const std::vector<HitObject*>& objects, Vector2 shift) {
    const size_t n = objects.size();
    for (size_t i = 0; i < n; ++i) {
        HitObject& h = *objects[i];
        const float k = static_cast<float>(n - i);
        const float d = static_cast<float>(n) + 1.f;
        const Vector2 p(h.position().x + shift.x * k / d, h.position().y + shift.y * k / d);
        h.setPosition(clampToPlayfield(p, static_cast<float>(h.gameplayRadius())));
    }
}

void repositionHitObjects(const std::vector<PositionInfo>& infos) {
    std::vector<WorkingObject> working;
    working.reserve(infos.size());
    for (const PositionInfo& p : infos) working.emplace_back(p);
    const WorkingObject* previous = nullptr;
    for (size_t i = 0; i < working.size(); ++i) {
        WorkingObject& current = working[i];
        const HitObjectKind kind = current.hitObject().kind();
        if (kind == HitObjectKind::Spinner) {
            previous = &current;
            continue;
        }
        computeModifiedPosition(current, previous, i >= 2 ? &working[i - 2] : nullptr);
        Vector2 shift(0.f);
        if (kind == HitObjectKind::Circle) shift = clampHitCircle(current);
        else if (kind == HitObjectKind::Slider) shift = clampSlider(current);
        if (shift.x != 0.f || shift.y != 0.f) {
            std::vector<HitObject*> toBeShifted;
            for (int j = static_cast<int>(i) - 1; j >= std::max(static_cast<int>(i) - kPrecedingObjectsToShift, 0); --j) {
                if (working[static_cast<size_t>(j)].hitObject().kind() != HitObjectKind::Circle) break;
                toBeShifted.push_back(&working[static_cast<size_t>(j)].hitObject());
            }
            applyDecreasingShift(toBeShifted, shift);
        }
        previous = &current;
    }
}

bool isOnBeat(const Beatmap& beatmap, const HitObject& h, bool downbeatsOnly = false) {
    const TimingControlPoint& tp = beatmap.controlPoints.timing.controlPointAt(h.startTime);
    const double since = h.startTime - tp.time;
    double beatLength = tp.msPerBeat;
    if (downbeatsOnly) beatLength *= tp.timeSignature;
    return std::fmod(std::fabs(since + 1), beatLength) < 2;
}

float randomGaussian(KotlinRandom& random, float mean, float stdDev) {
    const double x1 = 1 - random.nextDouble();
    const double x2 = 1 - random.nextDouble();
    const double stdNormal = std::sqrt(-2 * std::log(x1)) * std::sin(2 * kPiD * x2);
    return mean + stdDev * static_cast<float>(stdNormal);
}

} // namespace

// --- ModRandom -----------------------------------------------------------------------------------------

void applyRandom(const Mod& mod, Beatmap& beatmap, int32_t fallbackSeed) {
    KotlinRandom random(mod.seed.value_or(fallbackSeed));
    constexpr float kMaxSharpness = 10.f, kDefaultSharpness = 7.f;
    const float sharpnessValue = mod.angleSharpness;
    const float playfieldDiagonal = kPlayfieldSize.length();

    auto randomOffset = [&](float stdDev) {
        // Range [0.5, 2]: a higher angle sharpness gives a lower multiplier.
        const float multiplier = (1.5f * kMaxSharpness - sharpnessValue) / (1.5f * kMaxSharpness - kDefaultSharpness);
        return randomGaussian(random, 0.f, stdDev * multiplier);
    };
    auto relativeTargetAngle = [&](float targetDistance, float offset, bool flowDirection) {
        const float sharpness = sharpnessValue / kMaxSharpness;  // [0.1, 1]
        const float wideness = 1 - sharpness;                     // [0, 0.9]
        const float customOffsetX = sharpness * 100 - 70;         // [-60, 30]
        const float customOffsetY = wideness * 0.25f - 0.075f;    // [-0.075, 0.15]
        const float angle =
            static_cast<float>(2.16 / (1 + 200 * std::exp(0.036 * static_cast<double>(targetDistance + customOffsetX * 2 - 310))) + 0.5) +
            offset + customOffsetY;
        const float relativeAngle = kPi - angle;
        return flowDirection ? -relativeAngle : relativeAngle;
    };

    std::vector<PositionInfo> infos = generatePositionInfos(beatmap.hitObjects.objects);
    auto previousStartedCombo = [&](size_t i) {
        // Excludes new-combo spam and 1-2 combos.
        return infos[i >= 2 ? i - 2 : 0].hitObject->indexInCurrentCombo() > 1 && infos[i - 1].hitObject->isNewCombo;
    };
    auto shouldStartNewSection = [&](size_t i) {
        if (i == 0) return true;
        const bool startedCombo = previousStartedCombo(i);
        const bool onDownBeat = isOnBeat(beatmap, *infos[i - 1].hitObject, true);
        const bool onBeat = isOnBeat(beatmap, *infos[i - 1].hitObject);
        return (startedCombo && random.nextDouble() < 0.6f) || onDownBeat || (onBeat && random.nextDouble() < 0.4f);
    };
    auto shouldApplyFlowChange = [&](size_t i) { return previousStartedCombo(i) && random.nextDouble() < 0.6; };

    float sectionOffset = 0;     // offsets the angles of all objects in a section by the same amount
    bool flowDirection = false;  // clockwise or counter-clockwise flow
    for (size_t i = 0; i < infos.size(); ++i) {
        PositionInfo& info = infos[i];
        if (shouldStartNewSection(i)) {
            sectionOffset = randomOffset(0.0008f);
            flowDirection = !flowDirection;
        }
        if (info.hitObject->kind() == HitObjectKind::Slider && random.nextDouble() < 0.5)
            flipSliderInPlaceHorizontally(static_cast<Slider&>(*info.hitObject));
        if (i == 0) {
            info.distanceFromPrevious = static_cast<float>(random.nextDouble() * kPlayfieldCenter.y);
            info.relativeAngle = static_cast<float>(random.nextDouble() * 2 * kPiD - kPiD);
        } else {
            float flowChangeOffset = 0;                    // only this object, when the flow changes
            const float oneTimeOffset = randomOffset(0.002f);  // only this object
            if (shouldApplyFlowChange(i)) {
                flowChangeOffset = randomOffset(0.002f);
                flowDirection = !flowDirection;
            }
            // sectionOffset and oneTimeOffset mainly affect patterns with large spacing; flowChangeOffset streams.
            const float totalOffset = (sectionOffset + oneTimeOffset) * info.distanceFromPrevious +
                                      flowChangeOffset * (playfieldDiagonal - info.distanceFromPrevious);
            info.relativeAngle = relativeTargetAngle(info.distanceFromPrevious, totalOffset, flowDirection);
        }
    }
    repositionHitObjects(infos);
}

} // namespace odv
