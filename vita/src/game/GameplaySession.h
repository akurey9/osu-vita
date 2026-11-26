#pragma once
// Headless port of osu!droid's gameplay rules: GameScene's update loop and
// hit handling, with GameplayHitCircle / GameplaySlider / GameplaySpinner's
// judgement (everything except drawing, sound and HUD), live touch input,
// Autoplay/Autopilot/Relax, replay recording and replay playback.
//
// Positions are screen space for a resWidth x resHeight screen, as on
// Android (Config.RES_WIDTH/HEIGHT); the playfield is 0.8 of the height.
//
// Drawing is GameplayRenderer. Not covered: hit sounds, combo bursts, skip,
// kiai, Flashlight's cursor following, storyboard/video, multiplayer.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "beatmaps/Beatmap.h"
#include "game/Cursor.h"
#include "mods/ModSet.h"
#include "replay/Replay.h"
#include "scoring/StatisticV2.h"

namespace odv::game {

struct GameplayConfig {
    int resWidth = 960;
    int resHeight = 544;
    bool fixFrameOffset = true;     // Config.isFixFrameOffset (default true)
    bool removeSliderLock = false;  // Config.isRemoveSliderLock (default false)
    int trackLengthMs = 0x7FFFFFFF; // SongService length: objects after it end the play
    bool recordReplay = true;
};

// What happened to an object, for presentation layers and tests.
struct JudgementEvent {
    int objectId;
    enum class Kind { Circle, SliderHead, SliderTick, SliderRepeat, SliderEnd, NestedMiss, Spinner, SpinnerBonus } kind;
    int score;  // 300/100/50/30/10/0, -1 for a nested miss, 1000 for spinner bonus
    float time; // gameplay clock, seconds
    Vector2 position;  // screen space, where GameScene draws the judgement
    std::string scoreName;     // registerHit's texture name ("hit300g", "hit0", ...) for Circle/SliderEnd/Spinner
    bool comboAwarded = true;  // SliderEnd: the end gave combo (GameScene's incrementCombo)
};

// Read-only state of an object on screen, for drawing.
struct ObjectView {
    int id = -1;
    const HitObject* object = nullptr;
    bool startHit = false;  // circle/slider head judged, spinner started
    bool judged = false;
    bool done = false;      // judgement finished: only fade-outs remain
    // Sliders
    Vector2 ballPosition;   // screen space
    bool tracking = false;
    bool reverse = false;
    int completedSpans = 0;
    float spanProgress = 0; // 0..1 within the current span
    // Spinners
    float rotations = 0;    // full turns so far (including bonus)
    float fill = 0;         // required-rotation progress, 0..1
    float spinnerAngle = 0; // GameplayModernSpinner: the finger's direction from the centre, degrees
    // Circles and slider heads: gameplay time of the last too-early tap (PressResult.Shake), for the shake.
    float shakeTime = -1e9f;
    bool clear = false;
};

// One finger's cursor after the last frame, for drawing cursors.
struct CursorView {
    bool known = false;    // the finger has reported at least once
    Vector2 position;      // screen space
    bool down = false;     // held (down or moving)
    bool pressed = false;  // pressed during the last frame (CursorSprite.handleClick)
};

class GameplaySession {
public:
    // `parsed` must outlive the session. Mods are applied as GameScene does
    // (Beatmap.convert to a droid playable beatmap, irrelevant mods dropped).
    GameplaySession(const Beatmap& parsed, ModSet mods, GameplayConfig config = {});
    ~GameplaySession();

    // Plays back a loaded replay (its statistics and mods should match `mods`).
    void playReplay(const Replay& replay);

    // Live input, processed before the next frame(): pointer id 0..9, screen position,
    // the event's system time (ms) and the gameplay clock at processing time.
    void touch(int pointerId, CursorAction action, float x, float y, int64_t systemTimeMs, float clockSeconds);

    // One update tick (GameScene.onManagedUpdate): `clockSeconds` is the gameplay clock now,
    // `frameSystemTimeMs` the frame's system time (previousFrameTime for offsets).
    void frame(float dt, float clockSeconds, int64_t frameSystemTimeMs);

    bool finished() const { return finished_; }
    bool gameOver() const { return gameOver_; }
    const StatisticV2& statistics() const { return stat_; }
    StatisticV2& statistics() { return stat_; }
    Replay* recordedReplay() { return recording_.get(); }
    const Beatmap& playableBeatmap() const { return *playable_; }
    float speedMultiplier() const { return speedMultiplier_; }
    const GameplayConfig& config() const { return config_; }

    std::function<void(const JudgementEvent&)> onJudgement;

    // Objects currently alive (spawned and not expired), in spawn order.
    std::vector<ObjectView> objectViews() const;
    float currentTime() const;  // gameplay clock of the last frame, seconds
    bool inBreak() const;
    bool isReplaying() const;
    // GameScene.saveFailedReplay's first step: every object still on screen and every object not
    // yet spawned counts as a miss (statistics and the recorded replay).
    void registerRemainingMisses();
    std::vector<CursorView> cursorViews() const;  // one per pointer id 0..9

    // Screen-space helpers shared with presentation code.
    Vector2 toScreen(Vector2 osuPixels) const;
    float screenScale(const HitObject& h) const;    // HitObject.screenSpaceGameplayScale
    double screenRadius(const HitObject& h) const;  // HitObject.screenSpaceGameplayRadius

    // Internals shared with the gameplay objects (GameObjectListener).
    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
    const Beatmap& parsed_;
    std::unique_ptr<Beatmap> playable_;
    GameplayConfig config_;
    StatisticV2 stat_;
    std::unique_ptr<Replay> recording_;
    bool finished_ = false;
    bool gameOver_ = false;
    float speedMultiplier_ = 1.f;
};

} // namespace odv::game
