#pragma once
// Ports of com.osudroid.beatmaps.hitobjects.{HitObject, HitCircle, Spinner, Slider}
// and sliderobject.*.
//
// Differences from Kotlin, by design:
//  - Kotlin caches stacked/end positions behind invalidation flags. Every
//    cache is invalidated before first use during parsing, so here they are
//    computed on demand (same results, less state).
//  - Screen-space positions (Config.RES_WIDTH/HEIGHT) belong to the renderer
//    and are not part of this layer.
//  - Hit windows are a value type (HitWindow) instead of a class hierarchy.

#include <cmath>
#include <limits>
#include <memory>
#include <vector>

#include "beatmaps/ControlPoints.h"
#include "beatmaps/HitSampleInfo.h"
#include "beatmaps/HitWindow.h"
#include "beatmaps/Sections.h"
#include "beatmaps/SliderPath.h"
#include "math/Vector2.h"

namespace odv {

enum class HitObjectKind { Circle, Slider, Spinner, SliderHead, SliderTick, SliderRepeat, SliderTail };

class HitObject {
public:
    static constexpr float OBJECT_RADIUS = 64.f;
    static constexpr int CONTROL_POINT_LENIENCY = 5;
    static constexpr double PREEMPT_MAX = 1800.0;
    static constexpr double PREEMPT_MID = 1200.0;
    static constexpr double PREEMPT_MIN = 450.0;

    HitObject(HitObjectKind kind, double startTime, Vector2 position, bool isNewCombo, int comboOffset);
    virtual ~HitObject() = default;
    HitObject(const HitObject&) = delete;
    HitObject& operator=(const HitObject&) = delete;

    HitObjectKind kind() const { return kind_; }

    const double startTime;
    const bool isNewCombo;
    const int comboOffset;

    virtual double endTime() const { return startTime; }
    double duration() const { return endTime() - startTime; }

    const Vector2& position() const { return position_; }
    virtual void setPosition(const Vector2& p) { position_ = p; }
    virtual Vector2 endPosition() const { return position_; }

    int indexInCurrentCombo() const { return indexInCurrentCombo_; }
    int comboIndex() const { return comboIndex_; }
    int comboIndexWithOffsets() const { return comboIndexWithOffsets_; }
    bool isLastInCombo = false;
    bool isFirstNote() const { return comboIndex_ == 1 && indexInCurrentCombo_ == 0; }

    double timePreempt = 600.0;
    double timeFadeIn = 400.0;
    bool kiai = false;
    HitWindow hitWindow;  // assigned by applyDefaults if not already set

    std::vector<HitSampleInfo> samples;
    std::vector<SequenceHitSampleInfo> auxiliarySamples;

    // --- Stacking / scale ---------------------------------------------------
    float stackOffsetMultiplier() const { return stackOffsetMultiplier_; }
    virtual void setStackOffsetMultiplier(float v) { stackOffsetMultiplier_ = v; }

    int difficultyStackHeight() const { return difficultyStackHeight_; }
    virtual void setDifficultyStackHeight(int v) { difficultyStackHeight_ = v; }
    float difficultyScale() const { return difficultyScale_; }
    virtual void setDifficultyScale(float v) { difficultyScale_ = v; }
    double difficultyRadius() const { return static_cast<double>(OBJECT_RADIUS * difficultyScale_); }

    int gameplayStackHeight() const { return gameplayStackHeight_; }
    virtual void setGameplayStackHeight(int v) { gameplayStackHeight_ = v; }
    float gameplayScale() const { return gameplayScale_; }
    virtual void setGameplayScale(float v) { gameplayScale_ = v; }
    double gameplayRadius() const { return static_cast<double>(OBJECT_RADIUS * gameplayScale_); }

    Vector2 difficultyStackOffset() const {
        return Vector2(difficultyStackHeight_ * difficultyScale_ * stackOffsetMultiplier_);
    }
    Vector2 gameplayStackOffset() const {
        return Vector2(gameplayStackHeight_ * gameplayScale_ * stackOffsetMultiplier_);
    }
    virtual Vector2 difficultyStackedPosition() const { return position_ + difficultyStackOffset(); }
    virtual Vector2 difficultyStackedEndPosition() const { return difficultyStackedPosition(); }
    virtual Vector2 gameplayStackedPosition() const { return position_ + gameplayStackOffset(); }
    virtual Vector2 gameplayStackedEndPosition() const { return gameplayStackedPosition(); }

    // --- Processing ---------------------------------------------------------
    virtual void applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& difficulty, GameMode mode);
    virtual void applySamples(const BeatmapControlPoints& cps);
    void updateComboInformation(HitObject* lastObj);

protected:
    HitSampleInfo createHitSampleInfo(const char* sampleName) const;
    // Circles and slider heads get a mode-specific window; everything else is empty.
    virtual HitWindow::Type hitWindowType(GameMode mode) const;

private:
    HitObjectKind kind_;
    Vector2 position_;
    int indexInCurrentCombo_ = 0;
    int comboIndex_ = 0;
    int comboIndexWithOffsets_ = 0;
    float stackOffsetMultiplier_ = 0.f;
    int difficultyStackHeight_ = 0;
    float difficultyScale_ = 0.f;
    int gameplayStackHeight_ = 0;
    float gameplayScale_ = 0.f;
};

class HitCircle final : public HitObject {
public:
    HitCircle(double startTime, Vector2 position, bool isNewCombo, int comboOffset)
        : HitObject(HitObjectKind::Circle, startTime, position, isNewCombo, comboOffset) {}
};

class Spinner final : public HitObject {
public:
    Spinner(double startTime, double endTime, bool isNewCombo)
        : HitObject(HitObjectKind::Spinner, startTime, Vector2(256.f, 192.f), isNewCombo, 0), endTime_(endTime) {}

    double endTime() const override { return endTime_; }
    Vector2 difficultyStackedPosition() const override { return position(); }
    Vector2 difficultyStackedEndPosition() const override { return position(); }
    Vector2 gameplayStackedPosition() const override { return position(); }
    Vector2 gameplayStackedEndPosition() const override { return position(); }

    void applySamples(const BeatmapControlPoints& cps) override;

private:
    double endTime_;
};

class Slider;

class SliderHitObject : public HitObject {
public:
    SliderHitObject(HitObjectKind kind, double startTime, Vector2 position)
        : HitObject(kind, startTime, position, false, 0) {}
};

class SliderHead final : public SliderHitObject {
public:
    SliderHead(double startTime, Vector2 position) : SliderHitObject(HitObjectKind::SliderHead, startTime, position) {}
};

class SliderTick final : public SliderHitObject {
public:
    SliderTick(double startTime, Vector2 position, int spanIndex, double spanStartTime)
        : SliderHitObject(HitObjectKind::SliderTick, startTime, position), spanIndex_(spanIndex),
          spanStartTime_(spanStartTime) {}

    void applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& d, GameMode mode) override;

private:
    int spanIndex_;
    double spanStartTime_;
};

class SliderEndCircle : public SliderHitObject {
public:
    SliderEndCircle(HitObjectKind kind, const Slider& slider, int spanIndex);
    const int spanIndex;
    void applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& d, GameMode mode) override;

protected:
    const Slider& slider_;
};

class SliderRepeat final : public SliderEndCircle {
public:
    SliderRepeat(const Slider& slider, int spanIndex) : SliderEndCircle(HitObjectKind::SliderRepeat, slider, spanIndex) {}
};

class SliderTail final : public SliderEndCircle {
public:
    explicit SliderTail(const Slider& slider);
};

class Slider final : public HitObject {
public:
    static constexpr double LEGACY_LAST_TICK_OFFSET = 36.0;
    static constexpr float BASE_SCORING_DISTANCE = 100.f;

    Slider(double startTime, Vector2 position, int repeatCount, SliderPath path, bool isNewCombo, int comboOffset,
           std::vector<std::vector<HitSampleInfo>> nodeSamples);

    std::vector<std::vector<HitSampleInfo>> nodeSamples;
    double tickDistanceMultiplier = 1.0;
    bool generateTicks = true;

    double endTime() const override { return startTime + spanCount() * path_.expectedDistance / velocity_; }

    const SliderPath& path() const { return path_; }
    void setPath(SliderPath p);
    void setPosition(const Vector2& p) override;
    Vector2 endPosition() const override { return position() + curvePositionAt(1.0); }

    double distance() const { return path_.expectedDistance; }
    int repeatCount() const { return repeatCount_; }
    void setRepeatCount(int v);
    int spanCount() const { return repeatCount_ + 1; }
    int tickCount() const { return static_cast<int>(nested_.size()) - 2 - repeatCount_; }
    double spanDuration() const { return duration() / spanCount(); }
    double velocity() const { return velocity_; }
    double tickDistance() const { return tickDistance_; }

    const std::vector<std::unique_ptr<SliderHitObject>>& nestedHitObjects() const { return nested_; }
    const SliderHead* head() const { return head_; }
    const SliderTail* tail() const { return tail_; }

    Vector2 curvePositionAt(double progress) const { return path_.positionAt(progressAt(progress)); }
    double progressAt(double progress) const;
    int spanAt(double progress) const;

    void setStackOffsetMultiplier(float v) override;
    void setDifficultyStackHeight(int v) override;
    void setDifficultyScale(float v) override;
    void setGameplayStackHeight(int v) override;
    void setGameplayScale(float v) override;

    Vector2 difficultyStackedEndPosition() const override { return endPosition() + difficultyStackOffset(); }
    Vector2 gameplayStackedEndPosition() const override { return endPosition() + gameplayStackOffset(); }

    void applyDefaults(const BeatmapControlPoints& cps, const BeatmapDifficulty& d, GameMode mode) override;
    void applySamples(const BeatmapControlPoints& cps) override;

private:
    SliderPath path_;
    int repeatCount_;
    double velocity_ = 0.0;
    double tickDistance_ = 0.0;
    std::vector<std::unique_ptr<SliderHitObject>> nested_;
    SliderHead* head_ = nullptr;
    SliderTail* tail_ = nullptr;

    void createNestedHitObjects(const BeatmapControlPoints& cps);
    void updateNestedPositions();
    void createSlidingSamples(const BeatmapControlPoints& cps);
    void updateNestedSamples(const BeatmapControlPoints& cps);
};

} // namespace odv
