#include "game/GameplaySession.h"
#include "mods/ModRandom.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "beatmaps/HitObject.h"
#include "mods/ModSettings.h"

namespace odv::game {

namespace {

constexpr int kCursorCount = 10;            // GameScene.CursorCount
constexpr int kMaximumActiveCursorCount = 3;
constexpr double kRelaxLeniency = 12.0;     // ModRelax.RELAX_LENIENCY (ms)
constexpr int kMapWidth = 512, kMapHeight = 384;

enum SliderNested { SLIDER_START = 1, SLIDER_REPEAT = 2, SLIDER_END = 3, SLIDER_TICK = 4 };

float sqr(float x) { return x * x; }
float squaredDistance(Vector2 a, Vector2 b) { return (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y); }
float lengthOf(Vector2 v) { return static_cast<float>(std::sqrt(static_cast<double>(v.x * v.x + v.y * v.y))); }
float signumF(float v) { return v > 0 ? 1.f : v < 0 ? -1.f : v; }

// Java (short) of a float: to int (saturating), then wrap to 16 bits.
int16_t toShort(float v) {
    int32_t i;
    if (std::isnan(v)) i = 0;
    else if (v >= 2147483647.f) i = std::numeric_limits<int32_t>::max();
    else if (v <= -2147483648.f) i = std::numeric_limits<int32_t>::min();
    else i = static_cast<int32_t>(v);
    return static_cast<int16_t>(static_cast<uint16_t>(static_cast<uint32_t>(i)));
}

enum class PressKind { Ignore, Shake, Hit };
struct Press {
    PressKind kind = PressKind::Ignore;
    CursorEvent event;
};

// GameHelper.SliderPath: screen-space offsets from the slider head with cumulative lengths.
struct GameplaySliderPath {
    std::vector<float> x, y, length;
    int anchorCount() const { return static_cast<int>(x.size()); }

    float getX(int i) const { return at(x, i); }
    float getY(int i) const { return at(y, i); }
    float getLength(int i) const { return at(length, i); }

    static float at(const std::vector<float>& v, int i) {
        if (v.empty() || i < 0) return 0.f;
        if (i >= static_cast<int>(v.size())) return v.back();
        return v[i];
    }

    int indexOfDistance(float d) const {
        const int n = anchorCount();
        if (n == 0 || d < getLength(0)) return 0;
        if (d >= getLength(n - 1)) return n;
        int l = 0, r = n - 2;
        while (l <= r) {
            const int pivot = l + ((r - l) >> 1);
            const float len = getLength(pivot);
            if (len < d) l = pivot + 1;
            else if (len > d) r = pivot - 1;
            else return pivot;
        }
        return l;
    }

    Vector2 positionAt(float percentage) const {
        const int n = anchorCount();
        if (n == 0) return {0, 0};
        const float distance = percentage * getLength(n - 1);
        const int index = indexOfDistance(distance);
        if (index <= 0) return {getX(0), getY(0)};
        if (index >= n) return {getX(n - 1), getY(n - 1)};
        const float d0 = getLength(index - 1), d1 = getLength(index);
        if (std::fabs(d0 - d1) <= 1e-3f) return {getX(index - 1), getY(index - 1)};  // Precision.almostEquals
        const float t = std::clamp((distance - d0) / (d1 - d0), 0.f, 1.f);
        return {getX(index - 1) + (getX(index) - getX(index - 1)) * t, getY(index - 1) + (getY(index) - getY(index - 1)) * t};
    }
};

} // namespace

// ---------------------------------------------------------------------------
// Shared state (GameScene + GameObjectListener)
// ---------------------------------------------------------------------------

class GameplayObject;

struct GameplaySession::Impl {
    GameplaySession& s;
    explicit Impl(GameplaySession& session) : s(session) {}

    std::vector<const HitObject*> objects;
    Cursor cursors[kCursorCount];
    CursorView cursorViews[kCursorCount];
    std::vector<std::unique_ptr<GameplayObject>> active;
    GameplayObject* judgeable = nullptr;

    HitWindow hitWindow;  // playableBeatmap.hitWindow
    float od = 5.f, hp = 5.f;
    bool autoplay = false, autopilot = false, relax = false, suddenDeath = false, perfect = false, easy = false,
         scoreV2 = false, hardRock = false;

    size_t objectIndex = 0;
    int lastObjectId = -1;
    bool gameStarted = false;
    double distToNextObject = 0;
    float leadOut = 0;
    int failCount = 0;
    bool comboWas100 = false, comboWasMissed = false;
    float currentTime = 0;  // gameplay clock, seconds
    int64_t previousFrameTime = 0;

    // Breaks (BreakAnimator's timing).
    size_t breakIndex = 0;
    float breakLength = 0, breakTime = 0;
    bool inBreak = false, breakOver = false;

    // Replay playback.
    const Replay* replay = nullptr;
    std::vector<int> replayCursorIndex, replayLastMoveIndex;
    int replayVersion = 0;

    void registerAccuracy(bool spinner, double acc);
    void onCircleHit(int id, float acc, bool endCombo, int8_t forcedScore);
    void onSliderHit(int id, int score, bool endCombo, int type, bool incrementCombo);
    void onSliderEnd(int id, int accuracy, const std::vector<bool>& tickSet);
    void onSpinnerHit(int id, int score, bool endCombo, int totalScore);
    std::string registerHit(int objectId, int score, bool endCombo, bool incrementCombo = true);
    void gameover() {
        if (!s.gameOver_) s.gameOver_ = true;
    }
    Vector2 judgementPos;  // set by the object before each listener call (GameScene's judgementPos argument)
    void emit(int id, JudgementEvent::Kind k, int score, std::string name = {}, bool comboAwarded = true) {
        if (s.onJudgement) s.onJudgement(JudgementEvent{id, k, score, currentTime, judgementPos, std::move(name), comboAwarded});
    }
    bool isObjectHittable(const GameplayObject* o) const { return o == judgeable; }
    bool fixFrameOffset() const { return s.config_.fixFrameOffset; }
    bool removeSliderLock() const { return s.config_.removeSliderLock; }
    int resHeight() const { return s.config_.resHeight; }
    StatisticV2& stat() { return s.stat_; }
    float elapsedTime() const { return currentTime; }
};

// ---------------------------------------------------------------------------
// Gameplay objects
// ---------------------------------------------------------------------------

class GameplayObject {
public:
    explicit GameplayObject(GameplaySession::Impl& l) : listener(l) {}
    virtual ~GameplayObject() = default;
    virtual void update(float dt) = 0;
    virtual bool isJudged() const { return false; }
    virtual void fillView(ObjectView& v) const {
        v.id = id;
        v.startHit = startHit;
        v.judged = isJudged();
        v.shakeTime = shakeTime;
    }

    float shakeTime = -1e9f;  // see ObjectView::shakeTime

    int id = -1;
    bool autoPlay = false;
    bool startHit = false;
    bool endsCombo = false;
    float hitTime = 0;
    Vector2 position;
    const ReplayObjectData* replayData = nullptr;
    float lifetimeEnd = std::numeric_limits<float>::max();

protected:
    GameplaySession::Impl& listener;

    bool canHit(const CursorEvent& e, const HitWindow& w) const {
        if (e.isActionUp()) return false;
        const float hittableRange = listener.autopilot
                                        ? static_cast<float>(std::clamp(w.mehWindow() + 100, 200.0, HitWindow::MISS_WINDOW)) / 1000
                                        : static_cast<float>(HitWindow::MISS_WINDOW) / 1000;
        return e.hitTime(listener.fixFrameOffset()) / 1000 >= hitTime - hittableRange;
    }

    bool isHit(const HitObject& h, const CursorEvent& e) const {
        if (e.isActionUp()) return false;
        return squaredDistance(position, e.position) <= sqr(static_cast<float>(listener.s.screenRadius(h)));
    }

    bool isPressOnObject(const HitObject& h, int cursorIndex, const CursorEvent& down) const {
        for (int j = 0; j < kCursorCount; ++j) {
            if (cursorIndex == j) {
                if (isHit(h, down)) return true;
            } else {
                const CursorEvent* closest = listener.cursors[j].closestEventBefore(down.systemTime);
                if (closest && !closest->isActionUp() && isHit(h, *closest)) return true;
            }
        }
        return false;
    }

    Press checkNotelockedPresses(const HitObject& h) {
        if (autoPlay || listener.autopilot || listener.relax || !h.hitWindow.isSet()) return {};
        bool pressed = false;
        for (int i = 0; i < kCursorCount; ++i) {
            Cursor& c = listener.cursors[i];
            for (size_t index = 0; index < c.downEventCount(); ++index) {
                if (!c.isDownEventClaimed(index) && isPressOnObject(h, i, c.downEvent(index))) {
                    c.claimDownEvent(index);
                    pressed = true;
                }
            }
        }
        return pressed ? Press{PressKind::Shake, {}} : Press{};
    }

    // GameObject.checkPresses
    Press checkPresses(const HitObject& h, double objectElapsedTime) {
        if (!listener.isObjectHittable(this)) return checkNotelockedPresses(h);

        if (listener.autopilot) {
            for (int i = 0; i < kCursorCount; ++i) {
                Cursor& c = listener.cursors[i];
                while (c.latestProcessedDownEventIndex < c.downEventCount()) {
                    const CursorEvent& e = c.downEvent(c.latestProcessedDownEventIndex++);
                    if (canHit(e, h.hitWindow)) return {PressKind::Hit, e};
                }
            }
            return {};
        }

        if (listener.relax) {
            for (int i = 0; i < kCursorCount; ++i) {
                Cursor& c = listener.cursors[i];
                const auto& events = c.events();
                if (!events.empty()) {
                    while (c.latestProcessedEventIndex < events.size()) {
                        const CursorEvent& e = events[c.latestProcessedEventIndex++];
                        if (e.isActionUp()) continue;
                        const bool hit = isHit(h, e);
                        if (e.isActionDown() && hit && canHit(e, h.hitWindow)) return {PressKind::Hit, e};
                        if (objectElapsedTime >= -kRelaxLeniency / 1000 && hit) return {PressKind::Hit, e};
                    }
                } else {
                    const CursorEvent* e = c.latestEvent();
                    if (e && !e->isActionUp() && objectElapsedTime >= -kRelaxLeniency / 1000 && isHit(h, *e))
                        return {PressKind::Hit, *e};
                }
            }
            return {};
        }

        bool pressedEarly = false;
        for (int i = 0; i < kCursorCount; ++i) {
            Cursor& c = listener.cursors[i];
            while (c.latestProcessedDownEventIndex < c.downEventCount()) {
                const size_t index = c.latestProcessedDownEventIndex++;
                const CursorEvent& down = c.downEvent(index);
                if (!canHit(down, h.hitWindow)) {
                    if (!c.isDownEventClaimed(index) && isPressOnObject(h, i, down)) {
                        c.claimDownEvent(index);
                        pressedEarly = true;
                    }
                    continue;
                }
                if (isPressOnObject(h, i, down)) {
                    c.claimDownEvent(index);
                    return {PressKind::Hit, down};
                }
            }
        }
        return pressedEarly ? Press{PressKind::Shake, {}} : Press{};
    }
};

// --- GameplayHitCircle -------------------------------------------------------------------------------

class GameplayCircle final : public GameplayObject {
public:
    GameplayCircle(GameplaySession::Impl& l, const HitObject& circle) : GameplayObject(l), circle_(circle) {
        position = l.s.toScreen(circle.gameplayStackedPosition());
        endsCombo = circle.isLastInCombo;
        hitTime = static_cast<float>(circle.startTime) / 1000;
        hitOffset_ = static_cast<float>(circle.hitWindow.mehWindow()) / 1000;
        passedTime_ = -static_cast<float>(circle.timePreempt) / 1000;
    }

    bool isJudged() const override { return startHit; }

    void fillView(ObjectView& v) const override {
        GameplayObject::fillView(v);
        v.object = &circle_;
        v.done = startHit;
    }

    void update(float dt) override {
        if (!circle_.hitWindow.isSet() || isJudged()) return;
        passedTime_ = listener.elapsedTime() - hitTime;
        const double mehWindow = circle_.hitWindow.mehWindow() / 1000;

        if (replayData) {
            if (passedTime_ + dt / 2 > replayData->accuracy / 1000.f) {
                hitOffset_ = replayData->accuracy / 1000.f;
                listener.registerAccuracy(false, hitOffset_);
                startHit = true;
                listener.judgementPos = position;
                listener.onCircleHit(id, hitOffset_, endsCombo, replayData->result);
                remove();
                return;
            }
        } else if (!autoPlay) {
            const Press press = checkPresses(circle_, passedTime_);
            if (press.kind == PressKind::Shake) shakeTime = listener.elapsedTime();
            if (press.kind == PressKind::Hit) {
                hitOffset_ = static_cast<float>((press.event.hitTime(listener.fixFrameOffset()) - circle_.startTime) / 1000);
                listener.registerAccuracy(false, hitOffset_);
                startHit = true;
                listener.judgementPos = position;
                listener.onCircleHit(id, hitOffset_, endsCombo, 0);
                remove();
                return;
            }
        }

        if (passedTime_ < 0) return;

        if (autoPlay) {
            hitOffset_ = 0;
            listener.registerAccuracy(false, 0);
            listener.judgementPos = position;
            listener.onCircleHit(id, 0, endsCombo, static_cast<int8_t>(ResultType::Hit300));
            startHit = true;
            remove();
        } else if (passedTime_ > mehWindow) {
            startHit = true;
            const int8_t forced = replayData ? replayData->result : 0;
            remove();
            listener.registerAccuracy(false, mehWindow + 1);
            listener.judgementPos = position;
            listener.onCircleHit(id, 10, false, forced);
        }
    }

private:
    const HitObject& circle_;
    float passedTime_;
    float hitOffset_;

    void remove() { lifetimeEnd = hitTime + hitOffset_; }
};

// --- GameplaySlider ----------------------------------------------------------------------------------

class GameplaySliderObject final : public GameplayObject {
public:
    GameplaySliderObject(GameplaySession::Impl& l, const Slider& slider) : GameplayObject(l), slider_(slider) {
        position = l.s.toScreen(slider.gameplayStackedPosition());
        hitTime = static_cast<float>(slider.startTime) / 1000;
        timePreempt_ = static_cast<float>(slider.timePreempt) / 1000;
        endsCombo = slider.isLastInCombo;
        elapsedSpanTime_ = -timePreempt_;
        duration_ = slider.duration() / 1000;
        spanDuration_ = slider.spanDuration() / 1000;
        hitWindow_ = slider.head()->hitWindow;

        // GameHelper.convertSliderPath(Slider): screen-space offsets and cumulative lengths.
        const int mah = static_cast<int>(static_cast<float>(l.resHeight()) * 0.8f);
        const int maw = mah / 3 * 4;
        const float widthScale = static_cast<float>(maw) / kMapWidth;
        const float heightScale = static_cast<float>(mah) / kMapHeight;
        const auto& calc = slider.path().calculatedPath();
        const auto& cum = slider.path().cumulativeLength();
        for (size_t i = 0; i < calc.size(); ++i) {
            path_.x.push_back(calc[i].x * widthScale);
            path_.y.push_back(calc[i].y * heightScale);
            path_.length.push_back(i < cum.size() ? static_cast<float>(cum[i]) : 0.f);
        }
    }

    bool isJudged() const override { return listener.removeSliderLock() ? startHit : isOver_; }

    void fillView(ObjectView& v) const override {
        GameplayObject::fillView(v);
        v.object = &slider_;
        v.done = removed_;
        const float percentage = std::clamp(static_cast<float>(elapsedSpanTime_ / spanDuration_), 0.f, 1.f);
        v.spanProgress = elapsedSpanTime_ < 0 ? 0.f : percentage;
        v.reverse = reverse_;
        v.completedSpans = completedSpanCount_;
        v.ballPosition = positionAt(reverse_ ? 1 - v.spanProgress : v.spanProgress);
        v.tracking = elapsedSpanTime_ >= 0 && tracking();
    }

    void update(float dt) override {
        if (removed_) return;
        elapsedSpanTime_ = listener.elapsedTime() - hitTime - completedSpanCount_ * spanDuration_;
        const double elapsedTime = completedSpanCount_ * spanDuration_ + elapsedSpanTime_;

        if (!startHit) {
            if (!replayData) {
                if (!autoPlay) {
                    if (elapsedTime <= lateHitThreshold()) {
                        const Press press = checkPresses(*slider_.head(), elapsedTime);
                        if (press.kind == PressKind::Shake) shakeTime = listener.elapsedTime();
                        if (press.kind == PressKind::Hit)
                            onHeadHit((press.event.hitTime(listener.fixFrameOffset()) - slider_.startTime) / 1000);
                    } else {
                        onHeadHit(lateHitOffset());  // too late: miss
                    }
                } else if (elapsedSpanTime_ >= 0) {
                    onHeadHit(0);
                }
            } else {
                const double accuracy = replayData->accuracy / 1000.0;
                if (elapsedTime + dt / 2 > accuracy) onHeadHit(accuracy);
            }
        }

        if (removed_) return;
        if (elapsedSpanTime_ < 0) return;  // approaching

        const float percentage = std::clamp(static_cast<float>(elapsedSpanTime_ / spanDuration_), 0.f, 1.f);
        const float bodyProgress = reverse_ ? 1 - percentage : percentage;
        const Vector2 ballPos = positionAt(bodyProgress);
        updateTracking(ballPos);
        judgeTicks();

        if (percentage >= 1) onSpanFinish();
    }

private:
    const Slider& slider_;
    GameplaySliderPath path_;
    HitWindow hitWindow_;
    float timePreempt_;
    double elapsedSpanTime_;
    double duration_, spanDuration_;
    int completedSpanCount_ = 0;
    bool reverse_ = false;
    size_t currentNestedObjectIndex_ = 0;
    int ticksGot_ = 0;
    int trackingCursorId_ = -1;
    bool isTracking_ = false;
    int firstHitAccuracy_ = 0;
    std::vector<bool> tickSet_;
    size_t replayTickIndex_ = 0;
    bool isOver_ = false;
    bool removed_ = false;

    Vector2 positionAt(float percentage) const {
        Vector2 p = path_.positionAt(percentage);
        p.x += position.x;
        p.y += position.y;
        return p;
    }

    void setTick(bool v) {
        if (tickSet_.size() <= replayTickIndex_) tickSet_.resize(replayTickIndex_ + 1, false);
        tickSet_[replayTickIndex_++] = v;
    }

    double lateHitThreshold() const {
        const double meh = hitWindow_.mehWindow() / 1000;
        // Replays older than version 7 cap the head window to the slider's duration.
        if (replayData && listener.replayVersion <= 7) return std::min(meh, duration_);
        return meh;
    }

    double lateHitOffset() const { return (hitWindow_.mehWindow() + 13) / 1000.0; }

    double gameplayPassedTimeMs() const {
        return slider_.startTime + (completedSpanCount_ * spanDuration_ + elapsedSpanTime_) * 1000;
    }

    bool tracking() const {
        return (isTracking_ && !replayData) || (replayData && replayData->tick(replayTickIndex_));
    }

    float trackingThresholdSquared(bool trackingNow) const {
        const float radius = static_cast<float>(listener.s.screenRadius(slider_));
        float t = radius * radius;
        if (trackingNow) t *= 4;  // the follow circle is twice the object radius
        return t;
    }

    bool isCursorTracking(Vector2 trackingPosition, const CursorEvent& e) const {
        if (e.isActionUp()) return false;
        if (listener.autopilot) return true;
        return squaredDistance(trackingPosition, e.position) <= trackingThresholdSquared(tracking());
    }

    void updateTracking(Vector2 ballPos) {
        if (!startHit) {
            isTracking_ = false;
            trackingCursorId_ = -1;
            return;
        }
        if (autoPlay || replayData) {
            trackingCursorId_ = 0;
            isTracking_ = true;
            return;
        }
        if (trackingCursorId_ != -1) {
            const CursorEvent* latest = listener.cursors[trackingCursorId_].latestEvent();
            if (latest && !latest->isActionUp()) {
                isTracking_ = isCursorTracking(ballPos, *latest);
            } else {
                trackingCursorId_ = -1;
                isTracking_ = false;
            }
        }
        if (trackingCursorId_ == -1) {
            for (int i = 0; i < kCursorCount; ++i) {
                const CursorEvent* latest = listener.cursors[i].latestEvent();
                if (latest && isCursorTracking(ballPos, *latest)) {
                    trackingCursorId_ = i;
                    isTracking_ = true;
                    break;
                }
            }
        }
    }

    void onHeadHit(double hitOffset) {
        if (startHit || !hitWindow_.isSet()) return;
        startHit = true;
        firstHitAccuracy_ = replayData ? replayData->accuracy : static_cast<int>(hitOffset * 1000);
        const double meh = hitWindow_.mehWindow() / 1000;

        listener.judgementPos = position;
        if (!replayData || listener.replayVersion >= 6 || meh <= duration_) {
            listener.registerAccuracy(false, hitOffset);
            const bool headWasHit = -meh <= hitOffset && hitOffset <= lateHitThreshold();
            if (headWasHit) {
                ticksGot_++;
                listener.onSliderHit(id, 30, false, SLIDER_START, true);
            } else {
                listener.onSliderHit(id, -1, false, SLIDER_START, false);
            }
        } else if (hitOffset <= duration_) {
            // Pre-v6 replays: with a 50 window longer than the slider, an unhit head does not exist.
            listener.registerAccuracy(false, hitOffset);
            ticksGot_++;
            listener.onSliderHit(id, 30, false, SLIDER_START, true);
        }
        currentNestedObjectIndex_++;

        // Late head hit: nested objects already passed are hit if the cursor stayed in the follow area.
        const float progress = static_cast<float>(std::clamp(elapsedSpanTime_ / spanDuration_, 0.0, 1.0));
        const Vector2 ballPos = positionAt(reverse_ ? 1 - progress : progress);
        const float followSquared = trackingThresholdSquared(true);
        updateTracking(ballPos);
        const double currentTime = gameplayPassedTimeMs();
        const auto& nested = slider_.nestedHitObjects();

        bool allTicksInRange = false;
        if (tracking() && !replayData) {
            allTicksInRange = true;
            if (!autoPlay) {
                for (size_t i = 1; i + 1 < nested.size(); ++i) {
                    if (nested[i]->startTime > currentTime) break;
                    const Vector2 np = listener.s.toScreen(nested[i]->gameplayStackedPosition());
                    if (squaredDistance(np, ballPos) > followSquared) {
                        allTicksInRange = false;
                        break;
                    }
                }
            }
        }

        completedSpanCount_ = 0;
        for (size_t i = 1; i + 1 < nested.size(); ++i) {
            if (nested[i]->startTime > currentTime) break;
            const bool isTick = nested[i]->kind() == HitObjectKind::SliderTick;
            const bool hit = allTicksInRange || (replayData && replayData->tick(replayTickIndex_));
            const int type = isTick ? SLIDER_TICK : SLIDER_REPEAT;
            listener.judgementPos = listener.s.toScreen(nested[i]->gameplayStackedPosition());
            if (hit) {
                ticksGot_++;
                setTick(true);
                listener.onSliderHit(id, isTick ? 10 : 30, false, type, true);
            } else {
                setTick(false);
                listener.onSliderHit(id, -1, false, type, false);
            }
            if (!isTick) ++completedSpanCount_;
            currentNestedObjectIndex_++;
        }
        elapsedSpanTime_ = listener.elapsedTime() - hitTime - completedSpanCount_ * spanDuration_;
    }

    void judgeTicks() {
        if (!startHit || slider_.tickCount() <= 0) return;
        const auto& nested = slider_.nestedHitObjects();
        const double currentTime = gameplayPassedTimeMs();
        while (currentNestedObjectIndex_ < nested.size() && nested[currentNestedObjectIndex_]->kind() == HitObjectKind::SliderTick &&
               currentTime >= nested[currentNestedObjectIndex_]->startTime) {
            const bool t = tracking();
            if (t) ticksGot_++;
            setTick(t);
            listener.judgementPos = listener.s.toScreen(nested[currentNestedObjectIndex_]->gameplayStackedPosition());
            listener.onSliderHit(id, t ? 10 : -1, false, SLIDER_TICK, t);
            currentNestedObjectIndex_++;
        }
    }

    void onSpanFinish() {
        if (!hitWindow_.isSet()) return;
        ++completedSpanCount_;
        const int remainingSpans = slider_.spanCount() - completedSpanCount_;
        const bool stillHasSpan = remainingSpans > 0;
        const bool t = tracking();
        listener.judgementPos = positionAt(reverse_ ? 0.f : 1.f);

        if (startHit) {
            if (t) ticksGot_++;
            setTick(t);
            if (stillHasSpan) listener.onSliderHit(id, t ? 30 : -1, false, SLIDER_REPEAT, t);
            currentNestedObjectIndex_++;
        }

        if (stillHasSpan) {
            reverse_ = !reverse_;
            elapsedSpanTime_ -= spanDuration_;
            if (elapsedSpanTime_ >= spanDuration_) {
                // Low frame rate / short spans: judge this span's ticks before moving on.
                judgeTicks();
                onSpanFinish();
            }
            return;
        }

        isOver_ = true;
        if (!startHit) onHeadHit(lateHitOffset());  // the head was never hit: miss everything

        int score = 0;
        if (!replayData) {
            int firstHitScore = 0;
            if (listener.scoreV2) {
                if (std::abs(firstHitAccuracy_) <= hitWindow_.greatWindow()) firstHitScore = 300;
                else if (std::abs(firstHitAccuracy_) <= hitWindow_.okWindow()) firstHitScore = 100;
            }
            const int totalTicks = static_cast<int>(slider_.nestedHitObjects().size());
            if (ticksGot_ > 0) score = 50;
            if (ticksGot_ >= totalTicks / 2 && (!listener.scoreV2 || firstHitScore >= 100)) score = 100;
            if (ticksGot_ >= totalTicks && (!listener.scoreV2 || firstHitScore == 300)) score = 300;
        } else if (replayData->result == static_cast<int8_t>(ResultType::Hit300)) {
            score = 300;
        } else if (replayData->result == static_cast<int8_t>(ResultType::Hit100)) {
            score = 100;
        } else if (replayData->result == static_cast<int8_t>(ResultType::Hit50)) {
            score = 50;
        }

        // Before replay version 6, slider ends always give combo.
        const bool awardCombo = t || (replayData && listener.replayVersion < 6);
        listener.judgementPos = positionAt(reverse_ ? 0.f : 1.f);
        listener.onSliderHit(id, score, endsCombo, SLIDER_END, awardCombo);
        listener.onSliderEnd(id, firstHitAccuracy_, tickSet_);
        removed_ = true;
        lifetimeEnd = static_cast<float>(slider_.endTime()) / 1000;
    }
};

// --- GameplaySpinner --------------------------------------------------------------------------------

class GameplaySpinnerObject final : public GameplayObject {
public:
    GameplaySpinnerObject(GameplaySession::Impl& l, const HitObject& spinner, float rps) : GameplayObject(l), spinner_(spinner) {
        position = l.s.toScreen(Vector2(kMapWidth / 2.f, kMapHeight / 2.f));
        endsCombo = true;
        duration_ = std::max(static_cast<float>(spinner.duration()) / 1000.f, 0.f);
        needRotations_ = rps * duration_;
        if (duration_ < 0.05f) needRotations_ = 0.1f;
        clear_ = duration_ <= 0.f;
        hitTime = static_cast<float>(spinner.startTime) / 1000.f;
        passedTime_ = -static_cast<float>(spinner.timePreempt) / 1000.f;
    }

    bool isJudged() const override { return listener.removeSliderLock() || passedTime_ >= duration_; }

    void fillView(ObjectView& v) const override {
        GameplayObject::fillView(v);
        v.object = &spinner_;
        v.done = removed_;
        v.rotations = static_cast<float>(fullRotations_ + bonusScoreCounter_ - 1) + std::fabs(rotations_);
        v.fill = std::min(1.f, (std::fabs(rotations_) + fullRotations_) / needRotations_);
        v.clear = clear_;
        v.spinnerAngle = angleDeg_;
    }

    void update(float dt) override {
        if (removed_) return;
        passedTime_ = listener.elapsedTime() - hitTime;
        if (passedTime_ < 0) return;

        if (!startHit) {
            startHit = true;
            if (autoPlay && passedTime_ > 0) applySeekRotations();
        }

        bool haveMouse = false;
        for (int i = 0; i < kCursorCount; ++i) {
            const CursorEvent* latest = listener.cursors[i].latestEvent();
            if (!haveMouse) {
                Vector2 mouse;
                if (autoPlay) {
                    mouse = position;
                } else if (latest && !latest->isActionUp()) {
                    mouse = latest->position;
                } else {
                    continue;
                }
                haveMouse = true;
                currMouse_ = {mouse.x - position.x, mouse.y - position.y};
            }
            if (!hasOldMouse_ || (!autoPlay && latest && latest->isActionDown())) {
                hasOldMouse_ = true;
                oldMouse_ = currMouse_;
                return;
            }
        }

        if (haveMouse) {
            // GameplayModernSpinner: the top turns to the finger (Utils.direction), Autoplay by its rotations.
            angleDeg_ = std::atan2(currMouse_.y, currMouse_.x) * 180.f / 3.14159265f;
            const float len1 = lengthOf(currMouse_), len2 = lengthOf(oldMouse_);
            // Upstream takes the cross product of the unit vectors, sin(angle), which is the angle for the
            // small steps between 60+ Hz touch events. On the Vita a frame can be 33 ms, and a fast spin turns
            // 60-120 degrees between samples, where sin() undercounts and then falls off: one-finger spins
            // barely registered. The signed angle (atan2 of cross and dot) is the same for small steps and
            // right up to half a turn per frame.
            const float cross = (currMouse_.x / len1) * (oldMouse_.y / len2) - (currMouse_.y / len1) * (oldMouse_.x / len2);
            const float dot = (currMouse_.x / len1) * (oldMouse_.x / len2) + (currMouse_.y / len1) * (oldMouse_.y / len2);
            float dfill = std::atan2(cross, dot);
            if (std::fabs(len1) < 0.0001f || std::fabs(len2) < 0.0001f) dfill = 0;
            if (autoPlay) {
                dfill = 5 * 4 * dt;
                angleDeg_ = (rotations_ + dfill / 4.f) * 360.f;
            }
            rotations_ += dfill / 4.f;
            const float percentFill = (std::fabs(rotations_) + fullRotations_) / needRotations_;

            if (percentFill > 1 || clear_) {
                clear_ = true;
                if (std::fabs(rotations_) > 1) {
                    rotations_ -= 1 * signumF(rotations_);
                    listener.judgementPos = position;
                    listener.onSpinnerHit(id, 1000, false, 0);
                    bonusScoreCounter_++;
                    listener.stat().changeHp(bonusHpRate() * 0.01f * duration_ / needRotations_);
                }
            } else if (std::fabs(rotations_) > 1) {
                rotations_ -= 1 * signumF(rotations_);
                if (!replayData || replayData->accuracy / 4 > fullRotations_) {
                    fullRotations_++;
                    listener.stat().registerSpinnerHit();
                    listener.stat().changeHp(spinHpRate() * 0.01f * duration_ / needRotations_);
                }
            }
            oldMouse_ = currMouse_;
        }

        if (passedTime_ >= duration_) remove();
    }

private:
    const HitObject& spinner_;
    float duration_, needRotations_;
    float passedTime_;
    int fullRotations_ = 0;
    float rotations_ = 0;
    bool clear_ = false;
    int bonusScoreCounter_ = 1;
    bool hasOldMouse_ = false;
    Vector2 oldMouse_, currMouse_;
    float angleDeg_ = 0;
    bool removed_ = false;

    float spinHpRate() const {
        const float hd = listener.hp;
        return hd > 0 ? 1 + (hd / 2.f) : 0.375f;
    }
    float bonusHpRate() const {
        const float hd = listener.hp;
        return hd > 0 ? 1 + (hd / 4.f) : 0.375f;
    }

    void applySeekRotations() {
        const float totalRotations = 5.f * passedTime_;
        const int whole = static_cast<int>(totalRotations);
        if (clear_) {
            for (int i = 0; i < whole; ++i) {
                bonusScoreCounter_++;
                listener.judgementPos = position;
                listener.onSpinnerHit(id, 1000, false, 0);
                listener.stat().changeHp(bonusHpRate() * 0.01f * duration_ / needRotations_);
            }
        } else {
            const int preClear = std::min(whole, static_cast<int>(std::ceil(needRotations_)) - 1);
            for (int i = 0; i < preClear; ++i) {
                fullRotations_++;
                listener.stat().registerSpinnerHit();
                listener.stat().changeHp(spinHpRate() * 0.01f * duration_ / needRotations_);
            }
            if (totalRotations > needRotations_) {
                clear_ = true;
                const int bonus = std::max(0, whole - static_cast<int>(std::ceil(needRotations_)) + 1);
                for (int i = 0; i < bonus; ++i) {
                    bonusScoreCounter_++;
                    listener.judgementPos = position;
                    listener.onSpinnerHit(id, 1000, false, 0);
                    listener.stat().changeHp(bonusHpRate() * 0.01f * duration_ / needRotations_);
                }
            }
        }
        rotations_ = totalRotations - whole;
    }

    void remove() {
        removed_ = true;
        lifetimeEnd = hitTime + duration_;
        if (replayData) {
            while (fullRotations_ + bonusScoreCounter_ < replayData->accuracy / 4 + 1) {
                fullRotations_++;
                listener.judgementPos = position;
                listener.onSpinnerHit(id, 1000, false, 0);
            }
            if (fullRotations_ >= needRotations_) clear_ = true;
        }
        float percentFill = (std::fabs(rotations_) + fullRotations_) / needRotations_;
        if (needRotations_ <= 0.1f) {
            clear_ = true;
            percentFill = 1;
        }
        int score = 0;
        if (percentFill > 0.9f) score = 50;
        if (percentFill > 0.95f) score = 100;
        if (clear_) score = 300;
        if (replayData) {
            switch (replayData->accuracy % 4) {
                case 0: score = 0; break;
                case 1: score = 50; break;
                case 2: score = 100; break;
                case 3: score = 300; break;
                default: break;  // negative remainders keep the computed score
            }
        }
        listener.judgementPos = position;
        listener.onSpinnerHit(id, score, endsCombo, bonusScoreCounter_ + fullRotations_ - 1);
    }
};

// ---------------------------------------------------------------------------
// GameScene hit handling
// ---------------------------------------------------------------------------

void GameplaySession::Impl::registerAccuracy(bool spinner, double acc) {
    const double meh = hitWindow.mehWindow() / 1000;
    if (std::fabs(acc) <= meh && !spinner) s.stat_.addHitOffset(acc);
}

std::string GameplaySession::Impl::registerHit(int objectId, int score, bool endCombo, bool incrementCombo) {
    if (s.gameOver_) return "hit0";
    Replay* rec = s.recording_.get();
    const bool writeReplay = objectId != -1 && rec && !replay;
    StatisticV2& stat = s.stat_;

    if (score == 0) {
        comboWasMissed = true;
        stat.registerHit(0, false, false, incrementCombo);
        if (writeReplay) rec->addObjectScore(objectId, ResultType::Miss);
        if (suddenDeath) {
            stat.changeHp(-1.0f);
            gameover();
        }
        return "hit0";
    }

    std::string name = "hit300";
    if (score == 50) {
        stat.registerHit(50, false, false, incrementCombo);
        if (writeReplay) rec->addObjectScore(objectId, ResultType::Hit50);
        name = "hit50";
        comboWas100 = true;
    } else if (score == 100) {
        comboWas100 = true;
        if (writeReplay) rec->addObjectScore(objectId, ResultType::Hit100);
        if (endCombo && !comboWasMissed) {
            stat.registerHit(100, true, false, incrementCombo);
            name = "hit100k";
        } else {
            stat.registerHit(100, false, false, incrementCombo);
            name = "hit100";
        }
    } else if (score == 300) {
        if (writeReplay) rec->addObjectScore(objectId, ResultType::Hit300);
        if (endCombo && !comboWasMissed) {
            if (!comboWas100) {
                stat.registerHit(300, true, true, incrementCombo);
                name = "hit300g";
            } else {
                stat.registerHit(300, true, false, incrementCombo);
                name = "hit300k";
            }
        } else {
            stat.registerHit(300, false, false, incrementCombo);
        }
    }
    if (endCombo) {
        comboWas100 = false;
        comboWasMissed = false;
    }
    return name;
}

void GameplaySession::Impl::onCircleHit(int id, float acc, bool endCombo, int8_t forcedScore) {
    const float accuracy = std::fabs(acc);
    if (s.recording_ && !replay) s.recording_->addObjectResult(id, toShort(acc * 1000), {});

    if (accuracy > hitWindow.mehWindow() / 1000 || forcedScore == static_cast<int8_t>(ResultType::Miss)) {
        emit(id, JudgementEvent::Kind::Circle, 0, registerHit(id, 0, endCombo));
        return;
    }
    int score;
    if (forcedScore == static_cast<int8_t>(ResultType::Hit300) || (forcedScore == 0 && accuracy <= hitWindow.greatWindow() / 1000))
        score = 300;
    else if (forcedScore == static_cast<int8_t>(ResultType::Hit100) || (forcedScore == 0 && accuracy <= hitWindow.okWindow() / 1000))
        score = 100;
    else
        score = 50;
    emit(id, JudgementEvent::Kind::Circle, score, registerHit(id, score, endCombo));
}

void GameplaySession::Impl::onSliderHit(int id, int score, bool endCombo, int type, bool incrementCombo) {
    StatisticV2& stat = s.stat_;
    if (score == 0) {  // whole slider missed
        emit(id, JudgementEvent::Kind::SliderEnd, 0, registerHit(id, 0, endCombo));
        return;
    }
    if (score == -1) {  // nested object missed
        if (suddenDeath) {
            stat.changeHp(-1.0f);
            gameover();
        }
        stat.registerHit(0, true, false);
        emit(id, JudgementEvent::Kind::NestedMiss, -1);
        return;
    }
    switch (type) {
        case SLIDER_START:
            if (incrementCombo) {
                stat.registerHit(30, false, false);
                stat.sliderHeadHits++;
                emit(id, JudgementEvent::Kind::SliderHead, 30);
            }
            break;
        case SLIDER_REPEAT:
            if (incrementCombo) {
                stat.registerHit(30, false, false);
                stat.sliderRepeatHits++;
                emit(id, JudgementEvent::Kind::SliderRepeat, 30);
            }
            break;
        case SLIDER_TICK:
            if (incrementCombo) {
                stat.registerHit(10, false, false);
                stat.sliderTickHits++;
                emit(id, JudgementEvent::Kind::SliderTick, 10);
            }
            break;
        case SLIDER_END:
            if (incrementCombo) stat.sliderEndHits++;
            emit(id, JudgementEvent::Kind::SliderEnd, score, registerHit(id, score, endCombo, incrementCombo), incrementCombo);
            break;
        default: break;
    }
}

void GameplaySession::Impl::onSliderEnd(int id, int accuracy, const std::vector<bool>& tickSet) {
    if (s.recording_ && !replay) s.recording_->addObjectResult(id, static_cast<int16_t>(accuracy), tickSet);
}

void GameplaySession::Impl::onSpinnerHit(int id, int score, bool endCombo, int totalScore) {
    if (score == 1000) {
        s.stat_.registerHit(score, false, false);
        emit(id, JudgementEvent::Kind::SpinnerBonus, 1000);
        return;
    }
    if (s.recording_ && !replay) {
        int16_t acc = static_cast<int16_t>(totalScore * 4);
        switch (score) {
            case 300: acc = static_cast<int16_t>(acc + 3); break;
            case 100: acc = static_cast<int16_t>(acc + 2); break;
            case 50: acc = static_cast<int16_t>(acc + 1); break;
            default: break;
        }
        s.recording_->addObjectResult(id, acc, {});
    }
    const std::string name = registerHit(id, score == 300 || score == 100 || score == 50 ? score : 0, endCombo);
    emit(id, JudgementEvent::Kind::Spinner, score, score == 300 || score == 100 || score == 50 ? name : "hit0");
    if (score == 300 || score == 100 || score == 50) {
        // Simulated hit offset for the hit error meter only (not added to the unstable rate).
        const double fake = score == 300 ? 0 : score == 100 ? hitWindow.greatWindow() + 1 : hitWindow.okWindow() + 1;
        registerAccuracy(true, fake / 1000);
    }
}

// ---------------------------------------------------------------------------
// GameplaySession
// ---------------------------------------------------------------------------

GameplaySession::GameplaySession(const Beatmap& parsed, ModSet mods, GameplayConfig config)
    : impl_(std::make_unique<Impl>(*this)), parsed_(parsed), config_(config) {
    // Only relevant mods are applied.
    ModSet relevant;
    for (const Mod& m : mods.all())
        if (m.isRelevant()) relevant.add(m);
    // ModRandom picks its seed on the first play; it is kept in the statistics so the replay matches.
    if (Mod* random = relevant.find(ModId::Random); random && !random->seed) random->seed = newRandomSeed();

    playable_ = parsed.convert(GameMode::Droid, relevant);
    Impl& I = *impl_;
    for (const auto& o : playable_->hitObjects.objects) I.objects.push_back(o.get());

    I.od = playable_->difficulty.od;
    I.hp = playable_->difficulty.hp;
    I.hitWindow = HitWindow::make(relevant.has(ModId::Precise) ? HitWindow::Type::PreciseDroid : HitWindow::Type::Droid, I.od);
    I.autoplay = relevant.has(ModId::Autoplay);
    I.autopilot = relevant.has(ModId::Autopilot);
    I.relax = relevant.has(ModId::Relax);
    I.suddenDeath = relevant.has(ModId::SuddenDeath);
    I.perfect = relevant.has(ModId::Perfect);
    I.easy = relevant.has(ModId::Easy);
    I.scoreV2 = relevant.has(ModId::ScoreV2);
    I.hardRock = relevant.has(ModId::HardRock);
    speedMultiplier_ = relevant.rate(-std::numeric_limits<double>::infinity());

    // GameScene.prepareStatistics
    stat_.mods = relevant;
    stat_.migrateLegacyMods(parsed.difficulty);
    stat_.calculateModScoreMultiplier(&parsed.difficulty);
    stat_.canFail = !relevant.has(ModId::NoFail) && !relevant.has(ModId::Relax) && !relevant.has(ModId::Autopilot) &&
                    !relevant.has(ModId::Autoplay);
    float diffModifier = 1 + std::min(parsed.difficulty.od, 10.f) / 10.f + std::min(parsed.difficulty.hp, 10.f) / 10.f;
    diffModifier += (std::min(parsed.difficulty.gameplayCS, 17.62f) - 3) / 4.f;
    stat_.diffModifier = diffModifier;
    stat_.beatmapNoteCount = static_cast<int>(I.objects.size());
    stat_.beatmapMaxCombo = parsed.maxCombo();
    stat_.healthDrain = I.hp;

    if (config_.recordReplay && !I.autoplay) {
        recording_ = std::make_unique<Replay>(true);
        recording_->setObjectCount(static_cast<int>(I.objects.size()));
        recording_->setBeatmap(parsed.metadata.artist + " - " + parsed.metadata.title, parsed.metadata.version, parsed.md5);
    }
}

GameplaySession::~GameplaySession() = default;

Vector2 GameplaySession::toScreen(Vector2 p) const {
    const int mah = static_cast<int>(static_cast<float>(config_.resHeight) * 0.8f);
    const int maw = mah / 3 * 4;
    const float xScale = maw / static_cast<float>(kMapWidth);
    const float yScale = mah / static_cast<float>(kMapHeight);
    const float xOffset = (config_.resWidth - maw) / 2.f;
    const float yOffset = (config_.resHeight - mah) / 2.f;
    return {p.x * xScale + xOffset, p.y * yScale + yOffset};
}

float GameplaySession::screenScale(const HitObject& h) const {
    return h.gameplayScale() * static_cast<float>(config_.resHeight) / 480;
}

double GameplaySession::screenRadius(const HitObject& h) const {
    return static_cast<double>(HitObject::OBJECT_RADIUS * screenScale(h));
}

std::vector<ObjectView> GameplaySession::objectViews() const {
    std::vector<ObjectView> views;
    views.reserve(impl_->active.size());
    for (const auto& o : impl_->active) {
        ObjectView v;
        o->fillView(v);
        views.push_back(v);
    }
    return views;
}

float GameplaySession::currentTime() const { return impl_->currentTime; }
bool GameplaySession::inBreak() const { return impl_->inBreak; }
bool GameplaySession::isReplaying() const { return impl_->replay != nullptr; }

void GameplaySession::registerRemainingMisses() {
    Impl& I = *impl_;
    Replay* rec = I.replay ? nullptr : recording_.get();
    for (const auto& o : I.active) {
        if (o->isJudged()) continue;
        stat_.registerHit(0, false, false);
        if (rec) rec->addObjectScore(o->id, ResultType::Miss);
    }
    while (I.objectIndex < I.objects.size()) {
        ++I.objectIndex;
        stat_.registerHit(0, false, false);
        if (rec) rec->addObjectScore(++I.lastObjectId, ResultType::Miss);
    }
}
std::vector<CursorView> GameplaySession::cursorViews() const {
    return std::vector<CursorView>(impl_->cursorViews, impl_->cursorViews + kCursorCount);
}

void GameplaySession::playReplay(const Replay& replay) {
    Impl& I = *impl_;
    I.replay = &replay;
    I.replayVersion = replay.replayVersion;
    I.replayCursorIndex.assign(replay.cursorMoves.size(), 0);
    I.replayLastMoveIndex.assign(replay.cursorMoves.size(), -1);
    recording_.reset();
}

void GameplaySession::touch(int id, CursorAction action, float x, float y, int64_t systemTimeMs, float clockSeconds) {
    Impl& I = *impl_;
    if (I.replay || gameOver_ || id < 0 || id >= kCursorCount) return;
    Cursor& cursor = I.cursors[id];

    if (action == CursorAction::Down) {
        if (cursor.mouseBlocked) {
            cursor.mouseBlocked = false;
            return;
        }
        int activeCount = 0;
        for (int i = 0; i < kCursorCount && activeCount < kMaximumActiveCursorCount; ++i)
            if (I.cursors[i].isMouseDown()) ++activeCount;
        if (activeCount >= kMaximumActiveCursorCount) return;
    }

    const double offset = I.previousFrameTime > 0 ? (systemTimeMs - I.previousFrameTime) * static_cast<double>(speedMultiplier_) : 0;
    const int eventTime = static_cast<int>(std::floor(static_cast<double>(clockSeconds * 1000) + offset + 0.5));

    CursorEvent e;
    e.systemTime = systemTimeMs;
    e.trackTime = clockSeconds * 1000;
    e.offset = offset;
    e.action = action;
    const float w = static_cast<float>(config_.resWidth), h = static_cast<float>(config_.resHeight);
    e.position = {std::clamp(x, 0.f, w), std::clamp(y, 0.f, h)};
    // CursorEvent.apply: track position (osu!pixels), flipped for Hard Rock.
    float ty = y;
    if (I.hardRock) ty = -(ty - h / 2.f) + h / 2.f;
    const int mah = static_cast<int>(h * 0.8f);
    const int maw = mah / 3 * 4;
    e.trackPosition = {(x - (w - maw) / 2.f) * (kMapWidth / static_cast<float>(maw)),
                       (ty - (h - mah) / 2.f) * (kMapHeight / static_cast<float>(mah))};

    if (action == CursorAction::Down) {
        cursor.addEvent(e);
        if (recording_) recording_->addPress(eventTime, e.trackPosition.x, e.trackPosition.y, id);
    } else if (cursor.isMouseDown() && action == CursorAction::Move) {
        cursor.addEvent(e);
        if (recording_) recording_->addMove(eventTime, e.trackPosition.x, e.trackPosition.y, id);
    } else if (cursor.isMouseDown() && action == CursorAction::Up) {
        cursor.addEvent(e);
        if (recording_) recording_->addUp(eventTime, id);
    }
}

void GameplaySession::frame(float dt, float clockSeconds, int64_t frameSystemTimeMs) {
    Impl& I = *impl_;
    if (finished_) return;
    I.currentTime = clockSeconds;
    I.previousFrameTime = frameSystemTimeMs;
    const float mSecPassed = clockSeconds * 1000;

    // Wind Up / Wind Down: the speed follows the clock.
    if (!gameOver_) speedMultiplier_ = stat_.mods.rate(mSecPassed);

    // Replay playback: emulate cursor events up to a quarter frame ahead, then interpolate moves.
    if (I.replay) {
        const float replayTimeMs = clockSeconds * 1000;
        const float catchUpMs = (clockSeconds + dt / 4) * 1000;
        for (size_t i = 0; i < I.replayCursorIndex.size() && i < kCursorCount; ++i) {
            const MoveArray& moves = I.replay->cursorMoves[i];
            int cIndex = I.replayCursorIndex[i];
            const ReplayMovement* movement = nullptr;
            while (cIndex < moves.size && (movement = &moves.movements[cIndex])->time <= catchUpMs) {
                CursorEvent e;
                e.systemTime = movement->time;
                e.trackTime = static_cast<float>(movement->time);
                e.offset = 0;
                const ReplayPoint real = trackToRealCoords({movement->x, movement->y}, config_.resWidth, config_.resHeight, I.hardRock);
                e.position = {real.x, real.y};
                if (movement->touchType == TouchType::Down) {
                    e.action = CursorAction::Down;
                    I.replayLastMoveIndex[i] = -1;
                } else if (movement->touchType == TouchType::Move) {
                    e.action = CursorAction::Move;
                    I.replayLastMoveIndex[i] = cIndex;
                } else {
                    e.action = CursorAction::Up;
                }
                I.cursors[i].addEvent(e);
                I.replayCursorIndex[i]++;
                cIndex++;
            }
            if (movement && movement->touchType == TouchType::Move && I.replayLastMoveIndex[i] >= 0) {
                const ReplayMovement& last = moves.movements[I.replayLastMoveIndex[i]];
                const int duration = last.time - movement->time;
                if (duration == 0) continue;
                const float t = (replayTimeMs - movement->time) / duration;
                const ReplayPoint a = trackToRealCoords({last.x, last.y}, config_.resWidth, config_.resHeight, I.hardRock);
                const ReplayPoint b = trackToRealCoords({movement->x, movement->y}, config_.resWidth, config_.resHeight, I.hardRock);
                CursorEvent e;
                e.systemTime = static_cast<int64_t>(mSecPassed);
                e.trackTime = static_cast<float>(static_cast<int64_t>(mSecPassed));
                e.offset = 0;
                e.action = CursorAction::Move;
                e.position = {a.x * t + b.x * (1 - t), a.y * t + b.y * (1 - t)};
                I.cursors[i].addEvent(e);
            }
        }
    }

    const TimingControlPoint& timing = playable_->controlPoints.timing.controlPointAt(mSecPassed);

    if (!gameOver_) {
        const auto& breaks = playable_->events.breaks;
        if (I.breakIndex < breaks.size() && !I.inBreak && breaks[I.breakIndex].startTime / 1000 <= clockSeconds) {
            const BreakPeriod& period = breaks[I.breakIndex++];
            I.gameStarted = false;
            I.inBreak = true;
            I.breakOver = false;
            I.breakLength = period.duration() / 1000;
            I.breakTime = 0;
        }
        if (I.breakOver) {
            I.breakOver = false;
            I.gameStarted = true;
        }
    }

    if (I.gameStarted && !gameOver_) {
        double rate = 0.375;
        if (I.hp > 0 && I.distToNextObject > 0) rate = 1 + I.hp / (2 * I.distToNextObject);
        stat_.changeHp(static_cast<float>(-rate) * 0.01f * dt);
        if (stat_.getHp() <= 0 && stat_.canFail) {
            if (I.easy && I.failCount < 3) {
                I.failCount++;
                stat_.changeHp(1.f);
            } else {
                I.gameover();
                return;
            }
        }
    }

    // Expired objects.
    I.active.erase(std::remove_if(I.active.begin(), I.active.end(),
                                  [&](const std::unique_ptr<GameplayObject>& o) { return clockSeconds >= o->lifetimeEnd && o->isJudged(); }),
                   I.active.end());

    bool shouldBePunished = false;
    while (I.objectIndex < I.objects.size()) {
        const HitObject& obj = *I.objects[I.objectIndex];
        const float lifetimeStart = static_cast<float>(obj.startTime) / 1000 - static_cast<float>(obj.timePreempt) / 1000;
        if (clockSeconds - lifetimeStart < 0) break;

        I.gameStarted = true;
        ++I.objectIndex;
        if (obj.startTime > config_.trackLengthMs) {
            shouldBePunished = true;
            break;
        }
        const HitObject* next = I.objectIndex < I.objects.size() ? I.objects[I.objectIndex] : nullptr;
        I.distToNextObject = next ? std::max(next->startTime - obj.startTime, timing.msPerBeat / 2) / 1000 : 0;

        std::unique_ptr<GameplayObject> g;
        switch (obj.kind()) {
            case HitObjectKind::Circle:
                g = std::make_unique<GameplayCircle>(I, obj);
                g->autoPlay = I.autoplay;
                break;
            case HitObjectKind::Spinner: {
                const float rps = 2 + 2 * I.od / 10.f;
                g = std::make_unique<GameplaySpinnerObject>(I, obj, rps);
                g->autoPlay = I.autoplay || I.autopilot;
                break;
            }
            case HitObjectKind::Slider:
                g = std::make_unique<GameplaySliderObject>(I, static_cast<const Slider&>(obj));
                g->autoPlay = I.autoplay;
                break;
            default: break;
        }
        if (!g) continue;
        g->id = ++I.lastObjectId;
        if (I.replay && I.replay->hasObjectData && g->id < static_cast<int>(I.replay->objectData.size()))
            g->replayData = &I.replay->objectData[g->id];
        I.active.push_back(std::move(g));
    }

    // updateActiveObjects
    auto searchJudgeable = [&](size_t start) -> GameplayObject* {
        for (size_t i = start; i < I.active.size(); ++i)
            if (!I.active[i]->isJudged()) return I.active[i].get();
        return nullptr;
    };
    I.judgeable = searchJudgeable(0);
    for (size_t i = 0; i < I.active.size(); ++i) {
        GameplayObject* obj = I.active[i].get();
        obj->update(dt);
        if (I.isObjectHittable(obj) && (obj->isJudged() || (config_.removeSliderLock && obj->startHit)))
            I.judgeable = searchJudgeable(i + 1);
    }

    // Break timing (BreakAnimator.update runs with the passive objects).
    if (I.inBreak) {
        I.breakTime += dt;
        if (I.breakTime >= I.breakLength) {
            I.inBreak = false;
            I.breakOver = true;
        }
    }

    if (I.perfect && stat_.hit100() + stat_.hit50() + stat_.misses() > 0) I.gameover();

    bool allJudged = std::all_of(I.active.begin(), I.active.end(), [](const auto& o) { return o->isJudged(); });
    if (shouldBePunished || (!gameOver_ && I.objectIndex >= I.objects.size() && allJudged && I.leadOut > 2)) {
        finished_ = true;
        if (recording_) {
            recording_->stat = stat_;
        }
    } else if (I.objectIndex >= I.objects.size() && allJudged) {
        I.gameStarted = false;
        I.leadOut += dt;
    }

    for (int i = 0; i < kCursorCount; ++i) {
        const Cursor& c = I.cursors[i];
        CursorView& v = I.cursorViews[i];
        if (const CursorEvent* latest = c.latestEvent()) {
            v.known = true;
            v.position = latest->position;
        }
        v.down = c.isMouseDown();
        v.pressed = c.downEventCount() > 0;
    }
    for (Cursor& c : I.cursors) c.reset(frameSystemTimeMs, clockSeconds * 1000);
}

} // namespace odv::game
