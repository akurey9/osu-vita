#pragma once
// Gameplay presentation: draws a GameplaySession with the skin, as
// GameplayHitCircle / GameplaySlider / GameplaySpinner / SliderTickSprite /
// FollowPointConnection / GameScene's hit effects / the default GameplayHUD
// (score, accuracy, combo, health bar) do on Android.
//
// Coordinates are osu!droid's virtual screen: 1280 wide (Config.RES_WIDTH)
// and 1280 * screenHeight / screenWidth high. The session must be created
// with that resolution (GameplayConfig resWidth/resHeight) so object
// positions, skin sizes and HUD offsets all match Android; the caller scales
// the frame to the real screen (0.75 on the Vita's 960x544).
//
// Animations are evaluated from absolute times like UniversalModifierSequence
// (parallel modifiers, delay/then offsets), with the same easing formulas.
// Objects the session has removed keep drawing their upstream fade-outs.
// Hidden, Traceable and Approach Different change visuals as upstream; kiai
// brightens circle colours on the beat.
//
// Also drawn: the dimmed beatmap background, cursors (Autoplay's auto cursor,
// replay cursors, live cursors when enabled) with the optional trail, break
// arrows / pass-fail / rank, the optional countdown and the skip button.
//
// Documented gaps: new-style spinners (GameplayModernSpinner), Flashlight,
// Synesthesia colours, storyboards and video, HUD elements beyond
// score/accuracy/combo/health, the pause menu.

#include <map>
#include <set>
#include <string>
#include <vector>

#include "game/GameplaySession.h"
#include "gfx/DrawList.h"
#include "gfx/Easing.h"
#include "gfx/SliderGeometry.h"
#include "gfx/TextureAtlas.h"
#include "skin/Skin.h"
#include "skin/SkinTextureCache.h"

namespace odv::game {

struct VirtualResolution {
    int width = 1280, height = 725;
    float scaleToScreen = 0.75f;  // virtual -> real pixels
};
// Config.measureDisplaySize: width 1280, height scaled by the same ratio.
VirtualResolution virtualResolution(int screenWidth, int screenHeight);

struct GameplayVisualConfig {
    bool snakingInSliders = true;  // Config defaults
    bool snakingOutSliders = true;
    bool burstEffects = true;
    bool hitLighting = false;
    bool dimHitObjects = true;
    bool animateComboText = true;
    bool animateFollowCircle = true;
    bool showFirstApproachCircle = false;
    bool showCursor = false;           // Config.isShowCursor (live play)
    bool useParticles = false;         // cursor trail
    bool showCountdown = false;        // Config.isCorovans ("images")
    float backgroundBrightness = 0.25f;
    bool noChangeDimInBreaks = false;
    bool showHud = true;  // GameplayRenderer::setShowHud changes it during a play (L1)
    float cursorSize = 0.5f;               // Config.getCursorSize (CursorSprite base size = 2x this)
    bool keepBackgroundAspectRatio = false;
    float shakeIntensity = 1.f;            // Config.getShakeIntensity (early taps shake the object)
    int spinnerStyle = 1;                  // 0 GameplaySpinner, 1 GameplayModernSpinner
    bool comboBurst = false;               // Config.isComboburst
    // The playfield zoom (Config.getPlayfieldSize and its position): the gameplay layer, cursors
    // included, is scaled by playfieldSize and placed by the two positions (0 left/top .. 1 right/bottom).
    float playfieldSize = 1.f, playfieldHorizontalPosition = 0.5f, playfieldVerticalPosition = 0.5f;
    bool displayPlayfieldBorder = false;
    std::vector<gfx::Rgba8> customComboColors;  // Config.isUseCustomComboColors: these instead of the beatmap's
};

// The playfield transform for `config` on a resWidth x resHeight virtual screen (identity at size 1),
// and its inverse for touch input.
gfx::Affine playfieldTransform(const GameplayVisualConfig& config, float resWidth, float resHeight);
Vector2 screenToPlayfield(const GameplayVisualConfig& config, float resWidth, float resHeight, Vector2 screen);

// GameScene's skip point: max(2 s, the first object's preempt) before it, 1 s
// earlier still (and earlier by the countdown when one plays). The skip button
// exists when this is past 1 s and disappears 1 s before it.
float gameplaySkipTime(const Beatmap& playable, bool countdownShown);
// A finger within 250 px of the bottom-right corner presses skip.
bool isSkipPress(Vector2 position, int resWidth, int resHeight);

// Combo colours as GameScene picks them: beatmap colours, else the default
// Config colours; the skin's when it forces them.
std::vector<gfx::Rgba8> comboColorsFor(const Beatmap& playable, const skin::Skin& skin);

// UIAnimatedSprite's frame for `elapsed` seconds: fps <= 0 means one cycle per
// second (frame count fps); a non-looping animation holds its last frame.
size_t animationFrame(size_t frameCount, float elapsed, float fps, bool loop);

class GameplayRenderer {
public:
    void setShowHud(bool show) { config_.showHud = show; }  // Settings::hideInGameUI, toggled with L1
    // Flashlight: osu!droid's flashlight_cursor (black with a soft hole), from the assets root.
    void setFlashlightTexture(gfx::TextureRegion region) { flashlightTex_ = region; }
    GameplayRenderer(const GameplaySession& session, const skin::Skin& skin, const skin::SkinTextureCache& textures,
                     GameplayVisualConfig config = {});

    // Forward GameplaySession::onJudgement here to get hit effects.
    void onJudgement(const JudgementEvent& e);
    // The beatmap background (an invalid region: the background colour, else black).
    void setBackground(const gfx::TextureRegion& region) { background_ = region; }
    // The background video's current frame (Config "enableVideo"); invalid: the background image shows.
    void setVideoFrame(const gfx::TextureRegion& region) { videoFrame_ = region; }
    // Records the frame at the session's current time.
    void draw(gfx::SpriteBatch& batch);

    // GameScene.gameover's wind-down, in 1/60 s ticks since the fail: the gameplay layers fade by
    // 0.007 per tick and every object drifts down (y x 1.01 per tick) while tilting by a small random
    // angle that grows 0.01 rad per tick. 0 = no fail animation.
    void setFailTicks(int ticks) { failTicks_ = ticks; }

    float skipTime() const { return skipTime_; }
    bool skipAvailable(float t) const { return skipTime_ > 1 && t <= skipTime_ - 1; }

    size_t activeEffectCount() const { return effects_.size(); }
    size_t activeFadeOutCount() const { return ghosts_.size(); }

private:
    struct Effect {
        enum class Kind { Judgement, Miss, Burst, Lighting } kind;
        std::string texture;
        Vector2 position;
        float startTime;
        gfx::Rgba8 color;
        float rotation = 0;  // degrees: hit0's random tilt / the reverse arrow's angle
    };
    struct FollowPoint {
        Vector2 start, end;
        float spawnTime, fadeInTime, fadeOutTime, rotation, scale;
    };
    struct BodyCache {
        float start = -1, end = -1;
        gfx::SliderBodyMesh mesh;      // the whole body, triangulated once
        gfx::SliderBodyLayers partial;  // a snaking range, rebuilt in place
        bool whole = false;             // the current range is the whole body (draw mesh.full)
    };
    // Per-object presentation state, kept from frame to frame.
    struct ObjectState {
        HitObjectKind kind = HitObjectKind::Circle;
        bool seen = false;
        bool finished = false;      // removed or judged: fade-outs have been queued
        bool missed = false;        // judged as a miss
        // Circle piece as last drawn (circles, slider heads)
        float pieceAlpha = 0;
        // Sliders
        bool headDecided = false;   // the head's judgement has been seen
        bool headSwapped = false;   // head became an end circle (repeats remained when it was judged)
        float headSwapAlpha = 1;
        bool fcTracking = false;
        float fcSince = -1e9f;
        float fcScale = 0, fcAlpha = 0;
        float fcPulseTime = -1e9f;
        float bodyAlpha = 0;
        gfx::SliderBodyColors bodyColors;
        Vector2 position, ball;
        float scale = 1;
        // Spinners
        int bonusCount = 0;
        float bonusTime = -1e9f;
        float clearTime = -1;
    };
    // Something still fading after its object left the session.
    struct FadeOut {
        enum class Kind { CirclePiece, SliderBody, FollowCircle } kind;
        float startTime, duration, alpha;
        Vector2 position;
        float scale;
        gfx::Rgba8 color;
        int number = -1;
        float targetScale = 0;  // follow circle: shrinks towards this
        gfx::SliderBodyLayers layers;
        gfx::SliderBodyColors colors;
    };
    struct Rolling {  // com.rian.framework.RollingCounter (OutQuad, 1 s)
        double current, target, start;
        float time = 0;
        void setTarget(double v);
        void update(float dt);
    };
    struct PendingApproach {
        Vector2 position;
        float scale, alpha;
        gfx::Rgba8 color;
    };
    struct ComboBurstSprite {
        size_t frame;
        float fromX, toX, start;
    };

    gfx::TextureRegion videoFrame_;
    bool endCircleHidden_ = false;  // the skin's sliderendcircle is transparent
    int spinnerStyle_ = 1;          // the style drawn (the setting, unless the skin cannot show it)

    // Combo bursts (ComboBurst).
    std::vector<gfx::TextureRegion> comboBurstFrames_;
    bool comboBurstLoaded_ = false;
    std::vector<ComboBurstSprite> comboBursts_;
    int comboBurstNext_ = 30;
    float comboBurstFromX_ = 0;
    size_t comboBurstShow_ = 0;
    void drawComboBurst(gfx::SpriteBatch& b, float t);

    // The horizontal shake of the object being drawn (Shake.kt).
    float shakeDx_ = 0;
    static float shakeOffset(float elapsed, float magnitude);

    const GameplaySession& session_;
    const skin::Skin& skin_;
    const skin::SkinTextureCache& tex_;
    GameplayVisualConfig config_;
    // Flashlight (FlashLightEntity): the hole follows the cursor with the mod's follow delay, shrinks 10%
    // at combos 100 and 200 (combo-based size), opens to 1.5x in breaks, and the view dims to 80% while a
    // slider is held.
    gfx::TextureRegion flashlightTex_;
    bool flStarted_ = false, flBreak_ = false;
    Vector2 flPos_;
    float flCurrent_ = 6.f, flFrom_ = 6.f, flTo_ = 6.f, flAnimStart_ = -1e9f, flDim_ = 0;
    int flLastCombo_ = -1;
    void drawFlashlight(gfx::SpriteBatch& b, float t, float dt);
    std::vector<gfx::Rgba8> comboColors_;
    bool synesthesia_ = false;  // ModSynesthesia: colours by beat snap
    gfx::Rgba8 sliderBorderColor_;
    std::map<char, gfx::TextureRegion> numberFont_, scoreFont_, comboFont_;
    float scale_ = 1;  // GameScene.scale
    double originalPreempt_ = 1200;

    // Mods that change visuals
    bool hidden_ = false, fadeOutPieces_ = false, traceable_ = false, approachDifferent_ = false;
    const HitObject* hiddenFirst_ = nullptr;
    const HitObject* traceableFirst_ = nullptr;
    float approachScale_ = 3;
    gfx::Easing approachEasing_ = gfx::Easing::None;
    float kiaiModifier_ = 0;  // 0 outside kiai

    std::map<int, gfx::LinePath> renderPaths_;
    std::map<int, BodyCache> bodies_;
    std::map<int, ObjectState> states_;
    std::set<int> headHit_;
    std::vector<FollowPoint> followPoints_;
    std::vector<Effect> effects_;
    std::vector<FadeOut> ghosts_;
    std::vector<PendingApproach> approaches_;
    uint32_t rng_ = 0x2545F491u;

    int failTicks_ = 0;
    gfx::Affine failTransform(int id, Vector2 anchor) const;

    // Background, breaks, countdown, skip
    gfx::TextureRegion background_;
    float skipTime_ = 0;
    float countdownStart_ = 0, countdownLength_ = 0;  // countdownLength_ 0: none
    bool wasInBreak_ = false;
    float breakStart_ = 0, breakLength_ = 0;
    bool breakPass_ = true;

    // Cursors
    struct CursorState {
        Vector2 position;
        bool showing = false;
        float clickTime = -1e9f;
        std::vector<std::pair<Vector2, float>> trail;  // recent positions and times
        bool hasTrailFrom = false;  // the last spawn point, for filling in between frames
        Vector2 trailFrom;
        float trailFromTime = 0, trailCarry = 0;
    };
    std::vector<CursorState> cursors_;
    CursorState autoCursor_;
    int autoTargetId_ = -1;
    int autoSpinnerClicked_ = -1;
    Vector2 autoFrom_, autoTo_;
    float autoMoveStart_ = 0, autoMoveDuration_ = 0;
    int autoSliderId_ = -1;
    bool autoSliderTracking_ = false;
    float autoSliderScaleTime_ = -1e9f;
    bool autoSliderGrow_ = false;

    // HUD state
    float lastTime_ = 0, firstTime_ = 0;
    bool hasLastTime_ = false;
    Rolling score_{0, 0, 0}, accuracy_{1, 1, 1};
    int combo_ = 0;
    float comboChangeTime_ = -1e9f;
    float healthClearWidth_ = 0;
    float lastHp_ = 1;
    float markerBulgeTime_ = -1e9f, explodeTime_ = -1e9f;

    gfx::Rgba8 comboColor(const HitObject& h) const;
    gfx::Rgba8 kiaiColor(gfx::Rgba8 c) const;
    const gfx::LinePath& renderPath(int id, const Slider& s);
    float dimFactor(float t, float hitTime) const;
    bool approachVisible(const HitObject& h) const;
    bool pieceVisible(const HitObject& h) const;
    bool burstsEnabled() const;
    float animationFps() const { return skin_.animationFramerate.currentValue; }
    void updateKiai(float t);
    void queueFadeOuts(int id, ObjectState& st, float t);
    void drawFollowPoints(gfx::SpriteBatch& b, float t);
    void drawFadeOuts(gfx::SpriteBatch& b, float t);
    void drawCircle(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t);
    void drawSlider(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t);
    void drawSpinner(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t);
    void drawModernSpinner(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t);
    void drawSpinnerBonus(gfx::SpriteBatch& b, const ObjectState& st, Vector2 pos, float t);
    void drawEffects(gfx::SpriteBatch& b, float t, bool lighting);
    void drawHud(gfx::SpriteBatch& b, float t, float dt);
    void drawBackground(gfx::SpriteBatch& b, float t);
    void drawCountdown(gfx::SpriteBatch& b, float t);
    void drawBreak(gfx::SpriteBatch& b, float t);
    void updateAutoCursor(const std::vector<ObjectView>& views, float t);
    void drawCursors(gfx::SpriteBatch& b, float t);
    void drawCursor(gfx::SpriteBatch& b, CursorState& c, float t, float extraScale);
    void drawCirclePiece(gfx::SpriteBatch& b, const char* circle, const char* overlay, Vector2 pos, float scale,
                         gfx::Rgba8 color, float dim, float alpha, int number);  // number < 0: none
    void queueApproach(const HitObject& h, Vector2 pos, float scale, gfx::Rgba8 color, float t, bool startHit);
    void addEffect(Effect::Kind kind, const std::string& texture, Vector2 pos, float time, gfx::Rgba8 color,
                   float rotation = 0);
};

} // namespace odv::game
