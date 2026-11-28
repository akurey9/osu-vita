#include "game/GameplayRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "gfx/TextureText.h"

namespace odv::game {

namespace {

using gfx::Easing;
using gfx::interpolate;

constexpr float kPi = 3.14159265358979f;
constexpr float kJudgementFadeIn = 0.12f;      // GameScene.JUDGEMENT_FADE_IN_LENGTH
constexpr float kJudgementFadeOut = 0.6f;      // JUDGEMENT_FADE_OUT_LENGTH
constexpr float kJudgementFadeOutDelay = 0.5f; // JUDGEMENT_FADE_OUT_DELAY
constexpr float kBurstDuration = 0.24f;
constexpr float kLightingDuration = 1.2f;      // fadeIn(0.2).then().fadeOut(1)
constexpr float kDim = 195.f / 255.f;
constexpr float kMissWindow = 0.4f;            // HitWindow.MISS_WINDOW / 1000
constexpr float kHiddenFadeOut = 0.3f;         // ModHidden.FADE_OUT_DURATION_MULTIPLIER

float clamp01(float x) { return std::clamp(x, 0.f, 1.f); }
// Progress of a modifier starting at `start` lasting `duration` (instant when duration <= 0).
float progress(float t, float start, float duration) {
    if (duration <= 0) return t >= start ? 1.f : 0.f;
    return clamp01((t - start) / duration);
}
float lerp(float a, float b, float p) { return a + (b - a) * p; }

gfx::Rgba8 rgb(int r, int g, int b) {
    return {static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), 255};
}
gfx::Rgba8 fromSkin(const skin::SkinColor& c) { return rgb(c.red(), c.green(), c.blue()); }
gfx::Rgba8 withAlpha(gfx::Rgba8 c, float a) {
    c.a = static_cast<uint8_t>(std::lround(clamp01(a) * c.a));
    return c;
}
gfx::Rgba8 shade(gfx::Rgba8 c, float k) {
    auto m = [k](uint8_t v) { return static_cast<uint8_t>(std::lround(std::clamp(v * k, 0.f, 255.f))); };
    return {m(c.r), m(c.g), m(c.b), c.a};
}

float degrees(float dx, float dy) { return std::atan2(dy, dx) * (180.f / kPi); }

void drawCentered(gfx::SpriteBatch& b, const gfx::TextureRegion& r, Vector2 p, float scaleX, float scaleY, gfx::Rgba8 c,
                  float rotationDeg = 0, bool flipX = false) {
    if (!r.valid() || c.a == 0) return;
    const float w = r.width * scaleX, h = r.height * scaleY;
    gfx::SpriteBatch::QuadOptions o;
    o.rotation = rotationDeg * (kPi / 180.f);
    o.originX = w / 2;
    o.originY = h / 2;
    o.flipX = flipX;
    b.drawQuad(r, p.x - w / 2, p.y - h / 2, w, h, c, o);
}
void drawCentered(gfx::SpriteBatch& b, const gfx::TextureRegion& r, Vector2 p, float scale, gfx::Rgba8 c,
                  float rotationDeg = 0, bool flipX = false) {
    drawCentered(b, r, p, scale, scale, c, rotationDeg, flipX);
}

gfx::TextureRegion cropX(gfx::TextureRegion r, float fraction) {
    r.u1 = r.u0 + (r.u1 - r.u0) * fraction;
    r.width = static_cast<int>(std::lround(r.width * fraction));
    return r;
}
// FollowPointConnection.applyFollowPointMaxSize: a centred crop to at most 128x64.
gfx::TextureRegion cropCentered(gfx::TextureRegion r, int maxW, int maxH) {
    const int w = std::min(r.width, maxW), h = std::min(r.height, maxH);
    if (w == r.width && h == r.height) return r;
    const float du = (r.u1 - r.u0) / r.width, dv = (r.v1 - r.v0) / r.height;
    const int x0 = r.width / 2 - w / 2, y0 = r.height / 2 - h / 2;
    gfx::TextureRegion c = r;
    c.u0 = r.u0 + du * x0;
    c.u1 = c.u0 + du * w;
    c.v0 = r.v0 + dv * y0;
    c.v1 = c.v0 + dv * h;
    c.width = w;
    c.height = h;
    return c;
}

// java.text.DecimalFormat("0.00%") for the accuracy counter (HALF_EVEN on the
// exact binary value; ties are practically impossible for float accuracies).
std::string formatAccuracy(float accuracy) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f%%", static_cast<double>(accuracy) * 100.0);
    return buf;
}

// GameEffect.animationEffects: the judgements that may be animated ("<name>-0" loaded).
bool isAnimationEffect(const std::string& name) {
    return name == "hit0" || name == "hit50" || name == "hit100" || name == "hit100k" || name == "hit300" ||
           name == "hit300k" || name == "hit300g";
}

} // namespace

VirtualResolution virtualResolution(int screenWidth, int screenHeight) {
    VirtualResolution v;
    v.width = 1280;
    v.height = static_cast<int>(static_cast<float>(screenHeight) * 1280.f / static_cast<float>(screenWidth));
    v.scaleToScreen = static_cast<float>(screenWidth) / 1280.f;
    return v;
}

std::vector<gfx::Rgba8> comboColorsFor(const Beatmap& playable, const skin::Skin& skin) {
    std::vector<gfx::Rgba8> colors;
    for (const ComboColor& c : playable.colors.comboColors) colors.push_back(rgb(c.color.r, c.color.g, c.color.b));
    if (colors.empty()) {
        // Config's default combo colours (Config.getComboColors without custom colours).
        colors = {rgb(0x00, 0xCA, 0x00), rgb(0x12, 0x7C, 0xFF), rgb(0xF2, 0x18, 0x39), rgb(0xFF, 0xC0, 0x00)};
    }
    if (skin.forceOverrideComboColor.currentValue && !skin.comboColors.empty()) {
        colors.clear();
        for (const skin::SkinColor& c : skin.comboColors) colors.push_back(fromSkin(c));
    }
    return colors;
}

size_t animationFrame(size_t frameCount, float elapsed, float fps, bool loop) {
    if (frameCount <= 1) return 0;
    const float rate = fps > 0 ? fps : static_cast<float>(frameCount);
    const float frameTime = 1.f / rate;
    const float duration = static_cast<float>(frameCount) * frameTime;
    float e = std::max(0.f, elapsed);
    if (e >= duration) e = loop ? std::fmod(e, duration) : duration;
    const int index = static_cast<int>(e / frameTime);
    return static_cast<size_t>(std::clamp(index, 0, static_cast<int>(frameCount) - 1));
}

void GameplayRenderer::Rolling::setTarget(double v) {
    if (v != target) {
        start = current;
        target = v;
        time = 0;
    }
}

void GameplayRenderer::Rolling::update(float dt) {
    if (current == target) return;
    time = std::min(time + dt, 1.f);
    current = start + (target - start) * static_cast<double>(interpolate(Easing::Out, time));
}

namespace {
void fillRect(gfx::SpriteBatch& b, float x, float y, float w, float h, gfx::Rgba8 color);  // defined below
}

gfx::Affine playfieldTransform(const GameplayVisualConfig& config, float resWidth, float resHeight) {
    const float z = std::clamp(config.playfieldSize, 0.5f, 1.f);
    const float ox = (resWidth - resWidth * z) * std::clamp(config.playfieldHorizontalPosition, 0.f, 1.f);
    const float oy = (resHeight - resHeight * z) * std::clamp(config.playfieldVerticalPosition, 0.f, 1.f);
    return gfx::Affine::translation(ox, oy) * gfx::Affine::scaling(z, z);
}

Vector2 screenToPlayfield(const GameplayVisualConfig& config, float resWidth, float resHeight, Vector2 screen) {
    const float z = std::clamp(config.playfieldSize, 0.5f, 1.f);
    const float ox = (resWidth - resWidth * z) * std::clamp(config.playfieldHorizontalPosition, 0.f, 1.f);
    const float oy = (resHeight - resHeight * z) * std::clamp(config.playfieldVerticalPosition, 0.f, 1.f);
    return {(screen.x - ox) / z, (screen.y - oy) / z};
}

GameplayRenderer::GameplayRenderer(const GameplaySession& session, const skin::Skin& skin,
                                   const skin::SkinTextureCache& textures, GameplayVisualConfig config)
    : session_(session), skin_(skin), tex_(textures), config_(config) {
    const Beatmap& beatmap = session_.playableBeatmap();
    comboColors_ = config_.customComboColors.empty() ? comboColorsFor(beatmap, skin_) : config_.customComboColors;
    synesthesia_ = session_.statistics().mods.has(ModId::Synesthesia);
    // A skin that ships a transparent sliderendcircle hides slider ends entirely: its overlay may still
    // fall back to hitcircleoverlay, so the whole piece (and its burst) is left out.
    endCircleHidden_ = tex_.isBlank("sliderendcircle");
    // The spinner style: a skin that brings its own images for only one of the two styles shows those
    // (whatever the setting); with both or neither, the setting decides, as in osu!droid (GameObjectPool).
    spinnerStyle_ = config_.spinnerStyle;
    auto own = [this](const char* name) { return tex_.fromSkinFolder(name) && !tex_.isBlank(name); };
    const bool ownModern = own("spinner-top") || own("spinner-bottom") || own("spinner-middle");
    const bool ownClassic = own("spinner-circle") || own("spinner-background");
    if (spinnerStyle_ == 1 && ownClassic && !ownModern) spinnerStyle_ = 0;
    else if (spinnerStyle_ == 0 && ownModern && !ownClassic) spinnerStyle_ = 1;

    // GameScene's slider border colour: beatmap, then a forced skin colour, else white.
    sliderBorderColor_ = rgb(255, 255, 255);
    if (beatmap.colors.sliderBorderColor) {
        const Color4& c = *beatmap.colors.sliderBorderColor;
        sliderBorderColor_ = rgb(c.r, c.g, c.b);
    }
    if (skin_.isForceOverrideSliderBorderColor() && skin_.sliderBorderColor.currentValue)
        sliderBorderColor_ = fromSkin(*skin_.sliderBorderColor.currentValue);

    auto lookup = [this](const std::string& name) -> std::optional<gfx::TextureRegion> {
        gfx::TextureRegion r = tex_.texture(name);
        if (!r.valid()) return std::nullopt;
        return r;
    };
    numberFont_ = gfx::spriteFontCharacters(lookup, skin_.hitCirclePrefix.currentValue, "default");
    scoreFont_ = gfx::spriteFontCharacters(lookup, skin_.scorePrefix.currentValue, "score");
    comboFont_ = gfx::spriteFontCharacters(lookup, skin_.comboPrefix.currentValue, "score");

    originalPreempt_ = BeatmapDifficulty::difficultyRange(beatmap.difficulty.ar(), HitObject::PREEMPT_MAX,
                                                          HitObject::PREEMPT_MID, HitObject::PREEMPT_MIN);

    // GameHelper's visual mods.
    const ModSet& mods = session_.statistics().mods;
    if (const Mod* hd = mods.find(ModId::Hidden)) {
        hidden_ = true;
        fadeOutPieces_ = !hd->onlyFadeApproachCircles;
        hiddenFirst_ = hd->firstObject;
    }
    if (const Mod* tc = mods.find(ModId::Traceable)) {
        traceable_ = true;
        traceableFirst_ = tc->firstObject;
    }
    if (const Mod* ad = mods.find(ModId::ApproachDifferent)) {
        approachDifferent_ = true;
        approachScale_ = ad->scale;
        approachEasing_ = gfx::approachDifferentEasing(ad->style);
    }

    const auto& objects = beatmap.hitObjects.objects;
    if (!objects.empty()) scale_ = session_.screenScale(*objects.front());

    // Skip point and the optional countdown (GameScene: only when it fits before the first object).
    skipTime_ = gameplaySkipTime(beatmap, config_.showCountdown);
    const float countdown = countdownSpeed(beatmap.general.countdown);
    if (config_.showCountdown && countdown != 0 && !objects.empty()) {
        const float first = static_cast<float>(objects.front()->startTime / 1000);
        const float preempt = static_cast<float>(objects.front()->timePreempt / 1000);
        const float start = std::min(0.f, first - std::max(2.f, preempt));
        if (first - start >= countdown * 3) {
            countdownLength_ = countdown * 3;
            countdownStart_ = first - countdownLength_;
        }
    }
    // AutoCursor starts at the screen centre.
    autoCursor_.position = autoTo_ = {session_.config().resWidth / 2.f, session_.config().resHeight / 2.f};

    // FollowPointConnection.addConnection for every pair GameScene connects (when the first object spawns).
    for (size_t i = 0; i + 1 < objects.size(); ++i) {
        const HitObject& start = *objects[i];
        const HitObject& end = *objects[i + 1];
        if (start.kind() == HitObjectKind::Spinner || end.kind() == HitObjectKind::Spinner || start.isLastInCombo) continue;

        const float scale = session_.screenScale(start);
        const float startTime = static_cast<float>(start.endTime() / 1000.0);
        const Vector2 startPosition = session_.toScreen(start.gameplayStackedEndPosition());
        const Vector2 endPosition = session_.toScreen(end.gameplayStackedPosition());
        const float distanceX = endPosition.x - startPosition.x, distanceY = endPosition.y - startPosition.y;
        const float rotation = degrees(distanceX, distanceY);
        const float duration = static_cast<float>(end.startTime - start.endTime()) / 1000.f;
        const float preempt = 800.f * static_cast<float>(std::min(1.0, start.timePreempt / HitObject::PREEMPT_MIN)) / 1000.f;
        const int osuDistance =
            static_cast<int>(end.difficultyStackedPosition().getDistance(start.difficultyStackedEndPosition()));
        const float spawnTime = static_cast<float>((start.startTime - start.timePreempt) / 1000.0);

        for (int d = static_cast<int>(32 * 1.5f); d < osuDistance - 32; d += 32) {
            const float fraction = static_cast<float>(d) / static_cast<float>(osuDistance);
            FollowPoint fp;
            fp.start = {startPosition.x + distanceX * (fraction - 0.1f), startPosition.y + distanceY * (fraction - 0.1f)};
            fp.end = {startPosition.x + distanceX * fraction, startPosition.y + distanceY * fraction};
            fp.fadeOutTime = startTime + fraction * duration;
            fp.fadeInTime = fp.fadeOutTime - preempt;
            fp.spawnTime = spawnTime;
            fp.rotation = rotation;
            fp.scale = scale;
            followPoints_.push_back(fp);
        }
    }
    std::stable_sort(followPoints_.begin(), followPoints_.end(),
                     [](const FollowPoint& a, const FollowPoint& b) { return a.fadeInTime < b.fadeInTime; });
}

// ModSynesthesia: the colour of the closest beat snap divisor (BeatDivisorColors).
static gfx::Rgba8 synesthesiaColor(int divisor) {
    switch (divisor) {
        case 1: return {255, 255, 255, 255};
        case 2: return {0xED, 0x11, 0x21, 255};
        case 3: return {0x88, 0x66, 0xEE, 255};
        case 4: return {0x66, 0xCC, 0xFF, 255};
        case 6: return {0xEE, 0xAA, 0x00, 255};
        case 8: return {0xFF, 0xCC, 0x22, 255};
        case 12: return {0xCC, 0x66, 0x00, 255};
        case 16: return {0x44, 0x11, 0x88, 255};
        default: return {0xFF, 0x00, 0x00, 255};
    }
}

gfx::Rgba8 GameplayRenderer::comboColor(const HitObject& h) const {
    if (synesthesia_)
        return synesthesiaColor(session_.playableBeatmap().controlPoints.getClosestBeatDivisor(h.startTime));
    const int n = static_cast<int>(comboColors_.size());
    const int i = ((h.comboIndexWithOffsets() % n) + n) % n;
    return comboColors_[static_cast<size_t>(i)];
}

// The circle colour during kiai: each channel moved towards white by up to 50% on the beat.
gfx::Rgba8 GameplayRenderer::kiaiColor(gfx::Rgba8 c) const {
    if (kiaiModifier_ <= 0) return c;
    auto m = [this](uint8_t v) {
        const float f = static_cast<float>(v) / 255.f;
        return static_cast<uint8_t>(std::lround(std::min(1.f, f + (1.f - f) * kiaiModifier_) * 255.f));
    };
    return {m(c.r), m(c.g), m(c.b), c.a};
}

void GameplayRenderer::updateKiai(float t) {
    // GameScene: the active timing and effect points (the first ones before the map starts).
    const BeatmapControlPoints& cps = session_.playableBeatmap().controlPoints;
    const double ms = static_cast<double>(t) * 1000.0;
    auto activeOf = [ms](const auto& manager) -> const auto& {
        if (!manager.controlPoints.empty() && ms < manager.controlPoints.front().time) return manager.controlPoints.front();
        return manager.controlPointAt(ms);
    };
    const TimingControlPoint& tp = activeOf(cps.timing);
    const EffectControlPoint& ep = activeOf(cps.effect);
    kiaiModifier_ = 0;
    if (!ep.isKiai || tp.msPerBeat <= 0) return;
    const float beatLength = static_cast<float>(tp.msPerBeat / 1000);
    const float beatTime = std::fmod(std::max(0.f, t - static_cast<float>(tp.time / 1000)), beatLength);
    kiaiModifier_ = std::max(0.f, 1.f - beatTime / beatLength) * 0.5f;
}

const gfx::LinePath& GameplayRenderer::renderPath(int id, const Slider& s) {
    auto it = renderPaths_.find(id);
    if (it != renderPaths_.end()) return it->second;
    const int mah = static_cast<int>(static_cast<float>(session_.config().resHeight) * 0.8f);
    const int maw = mah / 3 * 4;
    return renderPaths_.emplace(id, gfx::toRenderPath(s.path(), maw, mah, config_.snakingOutSliders)).first->second;
}

// applyDim: 195/255 grey until MISS_WINDOW before the hit time, then colorTo(white) over 0.1 s.
float GameplayRenderer::dimFactor(float t, float hitTime) const {
    if (!config_.dimHitObjects) return 1.f;
    return lerp(kDim, 1.f, progress(t, hitTime - kMissWindow, 0.1f));
}

bool GameplayRenderer::approachVisible(const HitObject& h) const {
    return !hidden_ || (config_.showFirstApproachCircle && hiddenFirst_ == &h);
}

bool GameplayRenderer::pieceVisible(const HitObject& h) const {
    return !traceable_ || (config_.showFirstApproachCircle && traceableFirst_ == &h);
}

bool GameplayRenderer::burstsEnabled() const { return config_.burstEffects && !fadeOutPieces_ && !traceable_; }

void GameplayRenderer::addEffect(Effect::Kind kind, const std::string& texture, Vector2 pos, float time,
                                 gfx::Rgba8 color, float rotation) {
    effects_.push_back(Effect{kind, texture, pos, time, color, rotation});
}

void GameplayRenderer::onJudgement(const JudgementEvent& e) {
    const Beatmap& beatmap = session_.playableBeatmap();
    if (e.objectId < 0 || static_cast<size_t>(e.objectId) >= beatmap.hitObjects.size()) return;
    const HitObject& h = beatmap.hitObjects[static_cast<size_t>(e.objectId)];
    const gfx::Rgba8 color = comboColor(h);
    using K = JudgementEvent::Kind;
    ObjectState& st = states_[e.objectId];

    // HUDHealthBar.onNoteHit -> flash (GameScene calls it after hits, not after nested misses).
    if (e.kind != K::NestedMiss) explodeTime_ = e.time;
    // GameScene.onCircleHit with Autoplay: autoCursor.click() on every circle and slider head.
    if ((e.kind == K::Circle || e.kind == K::SliderHead) && session_.statistics().mods.has(ModId::Autoplay))
        autoCursor_.clickTime = e.time;

    auto judgement = [&](const std::string& name) {
        if (name == "hit0") {
            // A random tilt within +-8.6 degrees (deterministic here, kotlin.random upstream).
            rng_ = rng_ * 1664525u + 1013904223u;
            const float r = static_cast<float>((rng_ >> 8) & 0xFFFFFF) / static_cast<float>(0x1000000);
            addEffect(Effect::Kind::Miss, name, e.position, e.time, color, r * 17.2f - 8.6f);
            return;
        }
        if (config_.hitLighting && name != "sliderpoint10" && name != "sliderpoint30" && tex_.has("lighting"))
            addEffect(Effect::Kind::Lighting, "lighting", e.position, e.time, color);
        addEffect(Effect::Kind::Judgement, name, e.position, e.time, color);
    };
    auto burst = [&](const char* circle, const char* overlay) {
        if (!burstsEnabled()) return;
        addEffect(Effect::Kind::Burst, circle, e.position, e.time, color);
        addEffect(Effect::Kind::Burst, overlay, e.position, e.time, gfx::Rgba8{});
    };
    // Config.isAnimateFollowCircle: a tick/repeat hit pulses the follow circle (only when its scale exceeds 1).
    auto pulse = [&]() {
        if (config_.animateFollowCircle && st.fcScale > 1.f) st.fcPulseTime = e.time;
    };

    switch (e.kind) {
        case K::Circle:
            if (session_.statistics().mods.has(ModId::Autoplay)) autoCursor_.clickTime = e.time;  // autoCursor.click()
            if (e.score > 0) burst("hitcircle", "hitcircleoverlay");
            else st.missed = true;
            judgement(e.scoreName.empty() ? "hit0" : e.scoreName);
            break;
        case K::SliderHead:
            headHit_.insert(e.objectId);
            burst("sliderstartcircle", "sliderstartcircleoverlay");
            judgement("sliderpoint30");
            break;
        case K::SliderRepeat: {
            if (burstsEnabled() && h.kind() == HitObjectKind::Slider) {
                // onSliderReverse: the arrow bursts at its own angle.
                const auto& s = static_cast<const Slider&>(h);
                const gfx::LinePath& path = renderPath(e.objectId, s);
                float angle = 0;
                if (path.size() >= 2) {
                    const Vector2 start = session_.toScreen(s.gameplayStackedPosition());
                    const gfx::Vec2f end = path[path.size() - 1];
                    const bool atEnd = std::fabs(start.x + end.x - e.position.x) + std::fabs(start.y + end.y - e.position.y) < 1.f;
                    // At the end the arrow points back along the path, at the start forwards.
                    const gfx::Vec2f a = atEnd ? path[path.size() - 2] : path[1];
                    const gfx::Vec2f o = atEnd ? end : path[0];
                    angle = degrees(a.x - o.x, a.y - o.y);
                }
                addEffect(Effect::Kind::Burst, "reversearrow", e.position, e.time, gfx::Rgba8{}, angle);
            }
            pulse();
            judgement("sliderpoint30");
            break;
        }
        case K::SliderTick:
            pulse();
            judgement("sliderpoint10");
            break;
        case K::SliderEnd:
            if (e.score == 0) {
                judgement("hit0");
                break;
            }
            if (e.comboAwarded && !endCircleHidden_) burst("sliderendcircle", "sliderendcircleoverlay");
            judgement(e.scoreName.empty() ? "hit300" : e.scoreName);
            break;
        case K::Spinner:
            judgement(e.scoreName.empty() ? "hit0" : e.scoreName);
            break;
        case K::SpinnerBonus:
            // GameplaySpinner: bonusScore shows bonusScoreCounter * 1000 and restarts its pop.
            st.bonusCount++;
            st.bonusTime = e.time;
            break;
        case K::NestedMiss:
            break;
    }
}

void GameplayRenderer::queueFadeOuts(int id, ObjectState& st, float t) {
    st.finished = true;
    const Beatmap& beatmap = session_.playableBeatmap();
    if (id < 0 || static_cast<size_t>(id) >= beatmap.hitObjects.size()) return;
    const HitObject& h = beatmap.hitObjects[static_cast<size_t>(id)];

    if (st.kind == HitObjectKind::Circle) {
        // A missed circle still showing fades over 0.1 s; a hit one is replaced by the burst.
        if (st.missed && st.pieceAlpha > 0) {
            FadeOut f{FadeOut::Kind::CirclePiece, t, 0.1f, st.pieceAlpha, st.position, st.scale, comboColor(h)};
            int number = h.indexInCurrentCombo() + 1;
            if (skin_.limitComboTextLength.currentValue) number %= 10;
            f.number = number;
            ghosts_.push_back(std::move(f));
        }
        return;
    }
    if (st.kind != HitObjectKind::Slider) return;  // spinners detach at once

    // GameplaySlider.removeFromScene: the body fades (0.04 s after a hit head with snaking out, else
    // 0.24 s; Hidden detaches it), the follow circle shrinks to 0.8 and fades over 0.2 s if tracking.
    auto body = bodies_.find(id);
    if (!fadeOutPieces_ && body != bodies_.end() && st.bodyAlpha > 0) {
        const bool snakedOut = headHit_.count(id) && config_.snakingOutSliders;
        FadeOut f{FadeOut::Kind::SliderBody, t, snakedOut ? 0.04f : 0.24f, st.bodyAlpha, st.position, st.scale, {}};
        // The object is gone: its triangles move to the fade-out instead of being copied.
        f.layers = std::move(body->second.whole ? body->second.mesh.full : body->second.partial);
        body->second.mesh.valid = false;
        body->second.start = body->second.end = -1;
        f.colors = st.bodyColors;
        ghosts_.push_back(std::move(f));
    }
    if (config_.animateFollowCircle && st.fcTracking && st.fcAlpha > 0) {
        FadeOut f{FadeOut::Kind::FollowCircle, t, 0.2f, st.fcAlpha, st.ball, st.fcScale, gfx::Rgba8{}};
        f.targetScale = st.scale * 0.8f;
        ghosts_.push_back(std::move(f));
    }
}

void GameplayRenderer::drawFadeOuts(gfx::SpriteBatch& b, float t) {
    ghosts_.erase(std::remove_if(ghosts_.begin(), ghosts_.end(),
                                 [t](const FadeOut& f) { return t - f.startTime > f.duration; }),
                  ghosts_.end());
    for (const FadeOut& f : ghosts_) {
        const float p = progress(t, f.startTime, f.duration);
        switch (f.kind) {
            case FadeOut::Kind::CirclePiece:
                drawCirclePiece(b, "hitcircle", "hitcircleoverlay", f.position, f.scale, f.color, 1.f, f.alpha * (1.f - p),
                                f.number);
                break;
            case FadeOut::Kind::SliderBody:
                b.pushTransform(gfx::Affine::translation(f.position.x, f.position.y));
                gfx::drawSliderBody(b, f.layers, f.colors, f.alpha * (1.f - p));
                b.popTransform();
                b.setBlend(gfx::BlendMode::Alpha);
                break;
            case FadeOut::Kind::FollowCircle: {
                const float sc = lerp(f.scale, f.targetScale, interpolate(Easing::Out, p));
                const float alpha = f.alpha * (1.f - interpolate(Easing::In, p));
                const std::vector<gfx::TextureRegion> follow = tex_.frames("sliderfollowcircle");
                if (!follow.empty()) drawCentered(b, follow.front(), f.position, sc, withAlpha(gfx::Rgba8{}, alpha));
                break;
            }
        }
    }
}

void GameplayRenderer::draw(gfx::SpriteBatch& b) {
    const float t = session_.currentTime();
    const float dt = hasLastTime_ ? std::clamp(t - lastTime_, 0.f, 1.f) : 0.f;
    if (!hasLastTime_) firstTime_ = t;
    lastTime_ = t;
    hasLastTime_ = true;
    b.setBlend(gfx::BlendMode::Alpha);
    updateKiai(t);

    // Background scene: background and dim, countdown, hit lighting, follow points.
    drawBackground(b, t);
    // The playfield zoom (GameScene.applyPlayfieldSizeScale): everything but the background and HUD.
    const float resW = static_cast<float>(session_.config().resWidth), resH = static_cast<float>(session_.config().resHeight);
    const bool zoomed = config_.playfieldSize < 1.f;
    if (zoomed) b.pushTransform(playfieldTransform(config_, resW, resH));
    // The fail wind-down fades the gameplay layers (not the background or the HUD).
    const float layerAlpha = failTicks_ > 0 ? std::max(0.f, 1.f - 0.007f * static_cast<float>(failTicks_)) : 1.f;
    b.setAlphaScale(layerAlpha);
    drawCountdown(b, t);
    drawEffects(b, t, true);
    drawFollowPoints(b, t);
    drawBreak(b, t);  // the warning arrows sit at the bottom of the gameplay scene
    drawFadeOuts(b, t);

    const std::vector<ObjectView> views = session_.objectViews();
    approaches_.clear();
    // GameScene attaches each new object at index 0, so earlier objects draw on top.
    for (auto it = views.rbegin(); it != views.rend(); ++it) {
        if (!it->object) continue;
        ObjectState& st = states_[it->id];
        st.kind = it->object->kind();
        st.seen = true;
        if (st.finished) continue;
        if (it->done) {
            queueFadeOuts(it->id, st, t);
            continue;
        }
        const bool failing = failTicks_ > 0;
        if (failing) {
            const Vector2 anchor = st.kind == HitObjectKind::Spinner ? session_.toScreen(Vector2(256.f, 192.f))
                                                                     : session_.toScreen(it->object->gameplayStackedPosition());
            b.pushTransform(failTransform(it->id, anchor));
        }
        // Shake (com.osudroid.game.shake) after a too-early tap: the piece and its approach circle.
        shakeDx_ = st.kind != HitObjectKind::Spinner
                       ? shakeOffset(t - it->shakeTime, 8.f * session_.screenScale(*it->object) * config_.shakeIntensity)
                       : 0.f;
        if (shakeDx_ != 0) b.pushTransform(gfx::Affine::translation(shakeDx_, 0));
        switch (st.kind) {
            case HitObjectKind::Circle: drawCircle(b, *it, st, t); break;
            case HitObjectKind::Slider: drawSlider(b, *it, st, t); break;
            case HitObjectKind::Spinner: drawSpinner(b, *it, st, t); break;
            default: break;
        }
        if (shakeDx_ != 0) b.popTransform();
        shakeDx_ = 0;
        if (failing) b.popTransform();
    }
    // Approach circles are attached on top, in spawn order.
    const gfx::TextureRegion approach = tex_.texture(traceable_ ? "defaultapproachcircle" : "approachcircle");
    for (auto it = approaches_.rbegin(); it != approaches_.rend(); ++it)
        drawCentered(b, approach, it->position, it->scale, withAlpha(it->color, it->alpha));

    // Objects that left the session: queue their fade-outs, then drop their state.
    auto alive = [&views](int id) {
        return std::any_of(views.begin(), views.end(), [id](const ObjectView& v) { return v.id == id; });
    };
    for (auto it = states_.begin(); it != states_.end();) {
        if (alive(it->first)) {
            ++it;
            continue;
        }
        if (it->second.seen && !it->second.finished) queueFadeOuts(it->first, it->second, t);
        // State made by onJudgement for an object never drawn goes once the object is long over.
        const auto& objects = session_.playableBeatmap().hitObjects.objects;
        const bool stale = it->first >= 0 && static_cast<size_t>(it->first) < objects.size() &&
                           objects[static_cast<size_t>(it->first)]->endTime() / 1000.0 + 5.0 < t;
        if (it->second.seen || stale) it = states_.erase(it);
        else ++it;
    }
    for (auto it = bodies_.begin(); it != bodies_.end();) it = alive(it->first) ? std::next(it) : bodies_.erase(it);
    for (auto it = renderPaths_.begin(); it != renderPaths_.end();)
        it = alive(it->first) ? std::next(it) : renderPaths_.erase(it);

    drawEffects(b, t, false);
    b.setAlphaScale(1.f);
    {
        const ModSet& mods = session_.statistics().mods;
        if (mods.has(ModId::Autoplay) || mods.has(ModId::Autopilot)) updateAutoCursor(views, t);
    }
    drawFlashlight(b, t, dt);  // under the cursor and the HUD, as FlashLightEntity at the foreground's bottom
    drawCursors(b, t);  // foreground scene
    if (zoomed) {
        b.popTransform();
        if (config_.displayPlayfieldBorder) {
            // sceneBorder: an outline around the scaled scene.
            const gfx::Affine m = playfieldTransform(config_, resW, resH);
            float x0, y0, x1, y1;
            m.apply(0, 0, x0, y0);
            m.apply(resW, resH, x1, y1);
            const gfx::Rgba8 c{255, 255, 255, 160};
            constexpr float w = 3;
            fillRect(b, x0 - w, y0 - w, x1 - x0 + 2 * w, w, c);
            fillRect(b, x0 - w, y1, x1 - x0 + 2 * w, w, c);
            fillRect(b, x0 - w, y0, w, y1 - y0, c);
            fillRect(b, x1, y0, w, y1 - y0, c);
        }
    }
    drawComboBurst(b, t);
    if (config_.showHud) drawHud(b, t, dt);
    b.setBlend(gfx::BlendMode::Alpha);
}

void GameplayRenderer::drawFlashlight(gfx::SpriteBatch& b, float t, float dt) {
    const ModSet& mods = session_.statistics().mods;
    const Mod* fl = mods.find(ModId::Flashlight);
    if (!fl || !flashlightTex_.valid()) return;
    const float resW = static_cast<float>(session_.config().resWidth), resH = static_cast<float>(session_.config().resHeight);
    constexpr float kBase = 6.f, kAreaFade = 0.8f;  // FlashlightAreaSizedSprite.BASE_SIZE, AREA_CHANGE_FADE_DURATION
    auto changeArea = [&](float from, float to) {
        flFrom_ = from;
        flTo_ = to;
        flAnimStart_ = t;
    };
    if (!flStarted_) {
        flStarted_ = true;
        flPos_ = Vector2(resW / 2, resH / 2);
        flCurrent_ = flFrom_ = flTo_ = kBase;
    }
    // Combo-based size: at 0, 100 and 200 combo the area becomes 100%, 90%, 80% (not in breaks).
    const int combo = session_.statistics().getCombo();
    if (fl->comboBasedSize && combo != flLastCombo_ && combo <= 200 && combo % 100 == 0) {
        const float size = (1 - 0.1f * static_cast<float>(combo) / 100.f) * kBase;
        if (!flBreak_ && size != flCurrent_) changeArea(flCurrent_, size);
        flCurrent_ = size;
    }
    flLastCombo_ = combo;
    const bool inBreak = session_.inBreak();
    if (inBreak != flBreak_) {
        flBreak_ = inBreak;
        if (inBreak) changeArea(flCurrent_, 1.5f * kBase);
        else changeArea(1.5f * kBase, flCurrent_);
    }
    const float p = std::clamp((t - flAnimStart_) / kAreaFade, 0.f, 1.f);
    const float scale = (flFrom_ + (flTo_ - flFrom_) * p) * fl->sizeMultiplier;

    // The cursor: the first held finger (or the auto cursor), followed with the follow delay (Easing.Out).
    for (const CursorView& c : session_.cursorViews()) {
        if (!c.known || !c.down) continue;
        const Vector2 target(std::clamp(c.position.x, 0.f, resW), std::clamp(c.position.y, 0.f, resH));
        if (fl->followDelay <= 0) {
            flPos_ = target;
        } else {
            const float x = std::min(dt, fl->followDelay) / fl->followDelay;
            const float f = x * (2 - x);
            flPos_ = Vector2(flPos_.x + (target.x - flPos_.x) * f, flPos_.y + (target.y - flPos_.y) * f);
        }
        break;
    }

    // Holding a slider dims the view to 80% (0.05 s fades).
    bool tracking = false;
    for (const ObjectView& v : session_.objectViews())
        if (v.tracking && !v.done) tracking = true;
    const float target = tracking ? 0.8f : 0.f;
    const float step = dt / 0.05f * 0.8f;
    flDim_ = flDim_ < target ? std::min(target, flDim_ + step) : std::max(target, flDim_ - step);

    b.setBlend(gfx::BlendMode::Alpha);
    const float w = static_cast<float>(flashlightTex_.width) * scale, h = static_cast<float>(flashlightTex_.height) * scale;
    b.drawQuad(flashlightTex_, flPos_.x - w / 2, flPos_.y - h / 2, w, h);
    if (flDim_ > 0) fillRect(b, -resW, -resH, resW * 3, resH * 3, gfx::Rgba8::fromFloat(0, 0, 0, flDim_));
}

void GameplayRenderer::drawComboBurst(gfx::SpriteBatch& b, float t) {
    // ComboBurst: at combos 30, 60, 100, 200, ... the next "comboburst" image slides in from alternating
    // sides (0.5 s, sine out, fading in), waits 1 s, slides back out fading (0.5 s); a combo break resets.
    if (!config_.comboBurst) return;
    if (comboBurstFrames_.empty()) {
        if (!comboBurstLoaded_) {
            comboBurstLoaded_ = true;
            if (tex_.has("comboburst")) comboBurstFrames_.push_back(tex_.texture("comboburst"));
            for (int i = 0; i < 10; ++i)
                if (tex_.has("comboburst-" + std::to_string(i))) comboBurstFrames_.push_back(tex_.texture("comboburst-" + std::to_string(i)));
        }
        if (comboBurstFrames_.empty()) return;
    }
    const float resW = static_cast<float>(session_.config().resWidth), resH = static_cast<float>(session_.config().resHeight);
    const int combo = session_.statistics().getCombo();
    if (combo == 0) {
        comboBurstFromX_ = 0;
        comboBurstNext_ = 30;
    } else if (combo >= comboBurstNext_) {
        const gfx::TextureRegion& r = comboBurstFrames_[comboBurstShow_];
        float fromX = comboBurstFromX_, toX;
        if (fromX > 0) {
            toX = fromX - r.width;
        } else {
            fromX = -static_cast<float>(r.width);
            toX = 0;
        }
        comboBursts_.push_back(ComboBurstSprite{comboBurstShow_, fromX, toX, t});
        comboBurstShow_ = (comboBurstShow_ + 1) % comboBurstFrames_.size();
        if (comboBurstNext_ == 30) {
            comboBurstNext_ = 60;
            comboBurstFromX_ = resW;
        } else if (comboBurstNext_ == 60) {
            comboBurstNext_ = 100;
            comboBurstFromX_ = -1;
        } else {
            comboBurstNext_ += 100;
            comboBurstFromX_ = (comboBurstNext_ / 100) % 2 == 0 ? resW : -1;
        }
    }
    auto sineOut = [](float n) { return std::sin(n * 3.14159265f / 2); };
    for (auto it = comboBursts_.begin(); it != comboBursts_.end();) {
        const float e = t - it->start;
        if (e > 2.f || e < 0) {
            it = comboBursts_.erase(it);
            continue;
        }
        const gfx::TextureRegion& r = comboBurstFrames_[it->frame];
        float x, alpha;
        if (e < 0.5f) {
            x = it->fromX + (it->toX - it->fromX) * sineOut(e / 0.5f);
            alpha = e / 0.5f;
        } else if (e < 1.5f) {
            x = it->toX;
            alpha = 1;
        } else {
            const float n = (e - 1.5f) / 0.5f;
            x = it->toX + (it->fromX - it->toX) * sineOut(n);
            alpha = 1 - n;
        }
        // One coming in from the right is mirrored (ComboBurst's setFlippedHorizontal), so it faces left.
        gfx::SpriteBatch::QuadOptions opt;
        opt.flipX = it->fromX > 0;
        b.drawQuad(r, x, resH - r.height, static_cast<float>(r.width), static_cast<float>(r.height), withAlpha(gfx::Rgba8{}, alpha), opt);
        ++it;
    }
}

gfx::Affine GameplayRenderer::failTransform(int id, Vector2 anchor) const {
    const int n = failTicks_;
    // y < 0 shrinks towards 0 (x 0.6 per tick), otherwise grows (x 1.01 per tick).
    const float dy = anchor.y < 0 ? anchor.y * (std::pow(0.6f, static_cast<float>(n)) - 1.f)
                                  : anchor.y * (std::pow(1.01f, static_cast<float>(n)) - 1.f);
    // The first tick tilts by a random +-0.02 rad (Random.nextDouble(-0.02, 0.02)); later ticks add
    // 0.01 rad in the same direction. Deterministic per object here.
    uint32_t h = static_cast<uint32_t>(id) * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    const float r0 = (static_cast<float>(h & 0xFFFF) / 65535.f) * 0.04f - 0.02f;
    const float sign = r0 > 0 ? 1.f : -1.f;
    const float rotation = r0 + sign * 0.01f * static_cast<float>(std::max(0, n - 1));
    return gfx::Affine::translation(anchor.x, anchor.y + dy) * gfx::Affine::rotation(rotation) *
           gfx::Affine::translation(-anchor.x, -anchor.y);
}

void GameplayRenderer::drawFollowPoints(gfx::SpriteBatch& b, float t) {
    const bool animated = tex_.has("followpoint-0");
    const std::vector<gfx::TextureRegion> frames = animated ? tex_.frames("followpoint")
                                                            : std::vector<gfx::TextureRegion>{tex_.texture("followpoint")};
    if (frames.empty() || !frames.front().valid()) return;
    constexpr float fade = 0.4f;
    const int maxW = static_cast<int>(HitObject::OBJECT_RADIUS) * 2, maxH = static_cast<int>(HitObject::OBJECT_RADIUS);
    for (const FollowPoint& fp : followPoints_) {
        if (fp.fadeInTime > t) break;
        if (t > fp.fadeOutTime + fade) continue;
        const float p = progress(t, fp.fadeInTime, fade);
        const float e = interpolate(Easing::Out, p);
        const float alpha = t >= fp.fadeOutTime ? 1.f - progress(t, fp.fadeOutTime, fade) : p;
        const Vector2 pos{lerp(fp.start.x, fp.end.x, e), lerp(fp.start.y, fp.end.y, e)};
        // A non-looping animation from when the connection was attached.
        const gfx::TextureRegion region =
            cropCentered(frames[animationFrame(frames.size(), t - fp.spawnTime, animationFps(), false)], maxW, maxH);
        drawCentered(b, region, pos, lerp(1.5f * fp.scale, fp.scale, e), withAlpha(gfx::Rgba8{}, alpha), fp.rotation);
    }
}

void GameplayRenderer::drawCirclePiece(gfx::SpriteBatch& b, const char* circle, const char* overlay, Vector2 pos,
                                       float scale, gfx::Rgba8 color, float dim, float alpha, int number) {
    if (alpha <= 0) return;
    // The circle is tinted with the combo colour; the dim greys the whole piece.
    drawCentered(b, tex_.texture(circle), pos, scale, withAlpha(shade(color, dim), alpha));
    const gfx::Rgba8 white = shade(gfx::Rgba8{}, dim);
    drawCentered(b, tex_.texture(overlay), pos, scale, withAlpha(white, alpha));
    if (number < 0) return;

    // NumberedCirclePiece: SpriteFont(hitCirclePrefix), spacing -hitCircleOverlap,
    // texture scale comboTextScale, centred, inside the piece's scale.
    gfx::TextureTextStyle style;
    style.spacing = -skin_.hitCircleOverlap.currentValue;
    style.textureScaleX = style.textureScaleY = skin_.comboTextScale.currentValue;
    const gfx::TextureTextLayout layout = gfx::layoutTextureText(std::to_string(number), numberFont_, style);
    b.pushTransform(gfx::Affine::translation(pos.x, pos.y) * gfx::Affine::scaling(scale, scale));
    gfx::drawTextureText(b, layout, -layout.contentWidth / 2, -layout.contentHeight / 2, withAlpha(white, alpha));
    b.popTransform();
}

void GameplayRenderer::queueApproach(const HitObject& h, Vector2 pos, float scale, gfx::Rgba8 color, float t,
                                     bool startHit) {
    if (startHit) return;
    const float hitTime = static_cast<float>(h.startTime / 1000.0);
    const float preempt = static_cast<float>(h.timePreempt / 1000.0);
    const float fadeIn = static_cast<float>(h.timeFadeIn / 1000.0);
    const float begin = hitTime - preempt;
    if (t < begin) return;
    float alpha, sc;
    if (t < hitTime) {
        alpha = 0.9f * progress(t, begin, std::min(fadeIn * 2, preempt));
        // Approach Different: its own initial size and easing; otherwise 3x, scaled by any AR change.
        const float from = approachDifferent_ ? scale * approachScale_
                                              : scale * 3 * static_cast<float>(h.timePreempt / originalPreempt_);
        sc = lerp(from, scale, interpolate(approachDifferent_ ? approachEasing_ : Easing::None, progress(t, begin, preempt)));
    } else {
        alpha = 1.f - clamp01((t - hitTime) / 0.05f);
        sc = scale;
    }
    if (alpha > 0) approaches_.push_back(PendingApproach{Vector2(pos.x + shakeDx_, pos.y), sc, alpha, color});
}

float GameplayRenderer::shakeOffset(float elapsed, float magnitude) {
    // Shake.kt: +m (d/2, sine out), -m (d, in-out sine), +m (d), -m (d), 0 (d/2, sine in); d = 0.03 s.
    constexpr float d = 0.03f;
    if (magnitude == 0 || elapsed < 0 || elapsed >= 4 * d) return 0;
    constexpr float pi = 3.14159265f;
    auto inOut = [pi](float n) { return 0.5f - 0.5f * std::cos(n * pi); };
    if (elapsed < d / 2) return magnitude * std::sin(elapsed / (d / 2) * pi / 2);
    if (elapsed < 1.5f * d) return magnitude + (-2 * magnitude) * inOut((elapsed - d / 2) / d);
    if (elapsed < 2.5f * d) return -magnitude + (2 * magnitude) * inOut((elapsed - 1.5f * d) / d);
    if (elapsed < 3.5f * d) return magnitude + (-2 * magnitude) * inOut((elapsed - 2.5f * d) / d);
    const float n = (elapsed - 3.5f * d) / (d / 2);
    return -magnitude * (1 - (1 - std::cos(n * pi / 2)));  // sine in towards 0
}

void GameplayRenderer::drawCircle(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t) {
    const HitObject& h = *v.object;
    const float hitTime = static_cast<float>(h.startTime / 1000.0);
    const float preempt = static_cast<float>(h.timePreempt / 1000.0);
    const float fadeIn = static_cast<float>(h.timeFadeIn / 1000.0);
    const float ok = static_cast<float>(h.hitWindow.okWindow() / 1000.0);
    const float meh = static_cast<float>(h.hitWindow.mehWindow() / 1000.0);
    const float scale = session_.screenScale(h);
    const Vector2 pos = session_.toScreen(h.gameplayStackedPosition());
    const gfx::Rgba8 color = comboColor(h);
    const float begin = hitTime - preempt;

    float alpha = progress(t, begin, fadeIn);
    if (fadeOutPieces_) alpha *= 1.f - progress(t, begin + fadeIn, preempt * kHiddenFadeOut);  // .then().fadeOut
    else alpha *= 1.f - progress(t, hitTime + ok, meh - ok);                                   // late-miss fade
    if (!pieceVisible(h)) alpha = 0;
    int number = h.indexInCurrentCombo() + 1;
    if (skin_.limitComboTextLength.currentValue) number %= 10;
    drawCirclePiece(b, "hitcircle", "hitcircleoverlay", pos, scale, kiaiColor(color), dimFactor(t, hitTime), alpha, number);
    st.pieceAlpha = alpha;
    st.position = pos;
    st.scale = scale;
    if (approachVisible(h)) queueApproach(h, pos, scale, color, t, v.startHit);
}

void GameplayRenderer::drawSlider(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t) {
    const auto& s = static_cast<const Slider&>(*v.object);
    const HitObject& head = *s.head();
    const float hitTime = static_cast<float>(s.startTime / 1000.0);
    const float preempt = static_cast<float>(s.timePreempt / 1000.0);
    const float fadeIn = static_cast<float>(s.timeFadeIn / 1000.0);
    const float headFadeIn = static_cast<float>(head.timeFadeIn / 1000.0);
    const float ok = static_cast<float>(head.hitWindow.okWindow() / 1000.0);
    const float meh = static_cast<float>(head.hitWindow.mehWindow() / 1000.0);
    const float duration = static_cast<float>(s.duration() / 1000.0);
    const float spanDuration = static_cast<float>(s.spanDuration() / 1000.0);
    const int spanCount = s.spanCount();
    const float scale = session_.screenScale(s);
    const Vector2 pos = session_.toScreen(s.gameplayStackedPosition());
    const gfx::Rgba8 color = comboColor(s);
    const float dim = dimFactor(t, hitTime);
    const float begin = hitTime - preempt;
    const bool piecesVisible = pieceVisible(s);
    const gfx::LinePath& path = renderPath(v.id, s);
    const float maxLength = path.maxLength();
    auto pathPoint = [&](float length) {
        const gfx::Vec2f p = path.atLength(std::clamp(length, 0.f, maxLength));
        return Vector2{pos.x + p.x, pos.y + p.y};
    };
    auto pathAngle = [&](float length) {  // direction of travel at an arc length, degrees
        const gfx::Vec2f a = path.atLength(std::clamp(length - 0.5f, 0.f, maxLength));
        const gfx::Vec2f c = path.atLength(std::clamp(length + 0.5f, 0.f, maxLength));
        return degrees(c.x - a.x, c.y - a.y);
    };
    const int completed = v.completedSpans;
    const int spanIndex = std::min(completed, spanCount - 1);
    const float elapsedSpanTime = t - hitTime - static_cast<float>(completed) * spanDuration;
    st.position = pos;
    st.scale = scale;

    // Head piece alpha before it is judged.
    auto headAlpha = [&](float at) {
        float a = progress(at, begin, headFadeIn);
        if (fadeOutPieces_) a *= 1.f - progress(at, begin + headFadeIn, preempt * kHiddenFadeOut);
        else a *= 1.f - progress(at, hitTime + ok, meh - ok);
        return piecesVisible ? a : 0.f;
    };
    // When the head is judged with repeats left it becomes an end circle (no number) and the start
    // arrow shows; otherwise it detaches.
    if (v.startHit && !st.headDecided) {
        st.headDecided = true;
        if (spanCount - completed > 1) {
            st.headSwapped = true;
            // The late-miss fade stops where it was; Hidden's fade-out keeps running.
            st.headSwapAlpha = headAlpha(t);
        }
    }

    // --- Body: snaking in during the first third of the approach, snaking out in the last span.
    float startLength = 0, endLength = maxLength;
    float snakeEnd = maxLength;
    if (t < hitTime && config_.snakingInSliders) {
        snakeEnd = maxLength * clamp01((preempt + (t - hitTime)) / (preempt / 3));
        endLength = snakeEnd;
    }
    if (config_.snakingOutSliders && headHit_.count(v.id) && t >= hitTime && completed == spanCount - 1) {
        const float bodyProgress = v.reverse ? 1 - v.spanProgress : v.spanProgress;
        if (!v.reverse) startLength = bodyProgress * maxLength;
        else endLength = bodyProgress * maxLength;
    }
    BodyCache& cache = bodies_[v.id];
    if (std::fabs(cache.start - startLength) > 0.25f || std::fabs(cache.end - endLength) > 0.25f) {
        gfx::SliderBodyStyle style;
        style.bodyWidth = skin_.sliderBodyWidth.currentValue * scale;
        style.borderWidth = skin_.sliderBorderWidth.currentValue * scale;
        style.hintWidth = skin_.sliderHintWidth.currentValue * scale;
        style.hintVisible =
            skin_.sliderHintEnable.currentValue && s.distance() > skin_.sliderHintShowMinLength.currentValue;
        // Triangulated once; snaking only rebuilds the moving ends (sliderBodyRange), so a long slider
        // costs the same every frame instead of being rebuilt whole.
        if (!cache.mesh.valid) gfx::buildSliderBodyMesh(path, style, cache.mesh);
        cache.whole = &gfx::sliderBodyRange(path, cache.mesh, startLength, endLength, cache.partial) == &cache.mesh.full;
        cache.start = startLength;
        cache.end = endLength;
    }
    gfx::Rgba8 bodyColor = color;
    if (!skin_.sliderFollowComboColor.currentValue && skin_.sliderBodyColor.currentValue)
        bodyColor = fromSkin(*skin_.sliderBodyColor.currentValue);
    gfx::SliderBodyColors colors;
    // Traceable without a visible head: a transparent body (border and hint only).
    colors.body = withAlpha(shade(bodyColor, dim), piecesVisible ? skin_.sliderBodyBaseAlpha.currentValue : 0.f);
    colors.border = shade(sliderBorderColor_, dim);
    const gfx::Rgba8 hint = skin_.sliderHintColor.currentValue ? fromSkin(*skin_.sliderHintColor.currentValue) : bodyColor;
    colors.hint = withAlpha(shade(hint, dim), skin_.sliderHintAlpha.currentValue);
    float bodyAlpha = progress(t, begin, fadeIn);
    if (fadeOutPieces_)  // Hidden: fade out from the end of the fade-in to the slider's end
        bodyAlpha *= 1.f - interpolate(Easing::Out, progress(t, begin + fadeIn, duration + preempt - fadeIn));
    b.pushTransform(gfx::Affine::translation(pos.x, pos.y));
    gfx::drawSliderBody(b, cache.whole ? cache.mesh.full : cache.partial, colors, bodyAlpha);
    b.popTransform();
    b.setBlend(gfx::BlendMode::Alpha);
    st.bodyAlpha = bodyAlpha;
    st.bodyColors = colors;

    // --- Ticks of the current span (SliderTickContainer re-inits them per span).
    const gfx::TextureRegion tickTexture = tex_.texture("sliderscorepoint");
    const double spanStartMs = s.startTime + spanIndex * s.spanDuration();
    for (const auto& nested : s.nestedHitObjects()) {
        if (nested->kind() != HitObjectKind::SliderTick) continue;
        if (nested->startTime < spanStartMs || nested->startTime >= spanStartMs + s.spanDuration()) continue;
        const float tickTime = static_cast<float>(nested->startTime / 1000.0);
        const float tickPreempt = static_cast<float>(nested->timePreempt / 1000.0);
        const float tickBegin = tickTime - tickPreempt;
        if (t < tickBegin) continue;
        float alpha = progress(t, tickBegin, 0.15f);
        float sc = lerp(0.5f, 1.f, interpolate(Easing::OutElasticHalf, progress(t, tickBegin, 0.6f)));
        if (fadeOutPieces_) {
            const float fadeOutDuration = std::min(tickPreempt - 0.15f, 1.f);
            alpha *= 1.f - progress(t, tickTime - fadeOutDuration, fadeOutDuration);
        }
        if (t >= tickTime && v.startHit) {  // onHit: fade out (and grow when hit)
            const float p = progress(t, tickTime, 0.15f);
            alpha *= 1.f - interpolate(Easing::OutQuint, p);
            if (v.tracking) sc = lerp(sc, 1.5f, interpolate(Easing::Out, p));
        }
        drawCentered(b, tickTexture, session_.toScreen(nested->gameplayStackedPosition()), sc,
                     withAlpha(gfx::Rgba8{}, alpha));
    }

    // --- Tail circle and reverse arrows. onSpanFinish hides the tail and end arrow when it turns back at
    // the end with two or fewer spans left, and the head and start arrow likewise at the start.
    const int lastOdd = completed % 2 == 1 ? completed : completed - 1;
    const int lastEven = completed % 2 == 0 ? completed : completed - 1;
    const bool tailHidden = lastOdd >= 1 && spanCount - lastOdd <= 2;
    const bool headHidden = lastEven >= 2 && spanCount - lastEven <= 2;
    const float fadeInDelay = config_.snakingInSliders ? preempt / 3 : 0;
    const Vector2 endPosition = pathPoint(snakeEnd);
    float tailAlpha;
    if (fadeOutPieces_) {
        const float finalTailAlpha = (headFadeIn - fadeInDelay) / headFadeIn;
        tailAlpha = finalTailAlpha * progress(t, begin + fadeInDelay, headFadeIn - fadeInDelay) *
                    (1.f - progress(t, begin + headFadeIn, preempt * kHiddenFadeOut));
    } else {
        tailAlpha = progress(t, begin + fadeInDelay, headFadeIn);
    }
    if (!tailHidden && piecesVisible && !endCircleHidden_)
        drawCirclePiece(b, "sliderendcircle", "sliderendcircleoverlay", endPosition, scale, color, dim, tailAlpha, -1);
    const gfx::TextureRegion arrow = tex_.texture("reversearrow");
    if (spanCount > 1 && !tailHidden) {
        float pulse = 1;
        const float pt = elapsedSpanTime + (completed == 0 ? preempt : spanDuration);
        if (pt >= 0 && (config_.snakingInSliders || config_.snakingOutSliders)) {
            const float loop = std::fmod(pt, 0.3f);
            if (loop < 0.035f) pulse = 1.f + 0.3f * interpolate(Easing::Out, loop / 0.035f);
            else pulse = 1.3f - 0.3f * interpolate(Easing::Out, (loop - 0.035f) / 0.25f);
        }
        const float a = progress(t, begin + fadeInDelay, 0.15f);
        drawCentered(b, arrow, endPosition, scale * pulse, withAlpha(shade(gfx::Rgba8{}, dim), a), pathAngle(snakeEnd) + 180.f);
    }

    // --- Head: numbered until judged; then an end circle while repeats remain at the start.
    if (!v.startHit) {
        int number = s.indexInCurrentCombo() + 1;
        if (skin_.limitComboTextLength.currentValue) number %= 10;
        drawCirclePiece(b, "sliderstartcircle", "sliderstartcircleoverlay", pos, scale, kiaiColor(color), dim, headAlpha(t),
                        number);
    } else if (st.headSwapped && !headHidden && piecesVisible) {
        const float a = fadeOutPieces_ ? headAlpha(t) : st.headSwapAlpha;
        if (!endCircleHidden_) drawCirclePiece(b, "sliderendcircle", "sliderendcircleoverlay", pos, scale, kiaiColor(color), dim, a, -1);
        if (spanCount > 2) drawCentered(b, arrow, pos, scale, gfx::Rgba8{}, pathAngle(0));
    }

    // --- Ball and follow circle while sliding.
    if (t >= hitTime) {
        const float bodyProgress = v.reverse ? 1 - v.spanProgress : v.spanProgress;
        float angle = pathAngle(bodyProgress * maxLength);
        if (v.reverse) angle += 180.f;
        const std::vector<gfx::TextureRegion> ball = tex_.frames("sliderb");
        if (!ball.empty()) {
            const bool flip = v.reverse && skin_.sliderBallFlip.currentValue;
            drawCentered(b, ball[animationFrame(ball.size(), t - hitTime, 60.f, true)], v.ballPosition, scale, gfx::Rgba8{},
                         angle, flip);
        }

        if (st.fcTracking != v.tracking) {
            st.fcTracking = v.tracking;
            st.fcSince = t;
            st.fcPulseTime = -1e9f;
        }
        float fcScale = 0, fcAlpha = 0;
        const float k = t - st.fcSince;
        if (st.fcTracking) {
            const float remain = static_cast<float>(s.endTime() / 1000.0) - st.fcSince;
            fcScale = lerp(scale * 0.5f, scale, interpolate(Easing::Out, progress(k, 0, std::min(remain, 0.18f))));
            fcAlpha = progress(k, 0, std::min(remain, 0.06f));
            if (t >= st.fcPulseTime && t - st.fcPulseTime < 0.2f) fcScale = lerp(scale * 1.1f, scale, progress(t, st.fcPulseTime, 0.2f));
        } else if (st.fcSince > -1e8f) {
            fcScale = lerp(scale, scale * 2, progress(k, 0, 0.1f));
            fcAlpha = 1.f - progress(k, 0, 0.1f);
        }
        const bool fcAnimated = tex_.has("sliderfollowcircle-0");
        const std::vector<gfx::TextureRegion> follow = fcAnimated
            ? tex_.frames("sliderfollowcircle") : std::vector<gfx::TextureRegion>{tex_.texture("sliderfollowcircle")};
        if (!follow.empty() && fcAlpha > 0)
            drawCentered(b, follow[animationFrame(follow.size(), t - hitTime, animationFps(), true)], v.ballPosition, fcScale,
                         withAlpha(gfx::Rgba8{}, fcAlpha));
        st.fcScale = fcScale;
        st.fcAlpha = fcAlpha;
        st.ball = v.ballPosition;
    }

    if (approachVisible(s)) queueApproach(head, pos, scale, color, t, v.startHit);
}

void GameplayRenderer::drawSpinner(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t) {
    const HitObject& h = *v.object;
    const float hitTime = static_cast<float>(h.startTime / 1000.0);
    const float preempt = static_cast<float>(h.timePreempt / 1000.0);
    const float duration = static_cast<float>(h.duration() / 1000.0);
    const Vector2 pos = session_.toScreen(Vector2(256.f, 192.f));
    if (spinnerStyle_ == 1) {
        drawModernSpinner(b, v, st, t);
        return;
    }
    const float fadeDuration = preempt * 0.25f;
    const float fadeInStart = hitTime - fadeDuration;
    const float alpha = progress(t, fadeInStart, fadeDuration);

    const gfx::TextureRegion background = tex_.texture("spinner-background");
    const float bgScale = background.valid() ? static_cast<float>(session_.config().resWidth) / background.width : 1.f;
    drawCentered(b, background, pos, bgScale, withAlpha(gfx::Rgba8{}, alpha));

    // The metre is revealed from the bottom: the region's height is truncated to whole texture rows.
    const gfx::TextureRegion metre = tex_.texture("spinner-metre");
    if (metre.valid() && background.valid() && v.fill > 0) {
        // Upstream stretches the metre to the background's size; a skin whose metre has another shape came
        // out squashed. It keeps its own proportions here, scaled like the background and centred on it.
        const float bw = metre.width * bgScale, bh = metre.height * bgScale;
        const int rows = static_cast<int>(static_cast<float>(metre.height) * std::min(1.f, v.fill));
        const float f = std::min(1.f, v.fill);
        gfx::TextureRegion part = metre;
        part.v0 = metre.v0 + (metre.v1 - metre.v0) * (static_cast<float>(metre.height - rows) / metre.height);
        part.height = rows;
        if (rows > 0)
            b.drawQuad(part, pos.x - bw / 2, pos.y - bh / 2 + bh * (1 - f), bw, bh * f, withAlpha(gfx::Rgba8{}, alpha));
    }

    drawCentered(b, tex_.texture("spinner-circle"), pos, 1.f, withAlpha(gfx::Rgba8{}, alpha), v.rotations * 360.f);

    if (!hidden_ && t >= hitTime && duration > 0) {
        const float p = progress(t, hitTime, duration);
        drawCentered(b, tex_.texture("spinner-approachcircle"), pos, lerp(2.f, 0.f, p),
                     withAlpha(gfx::Rgba8{}, lerp(0.75f, 1.f, p)));
    }

    const float spinAlpha = progress(t, fadeInStart, fadeDuration) *
                            (1.f - progress(t, fadeInStart + fadeDuration + preempt / 2, fadeDuration));
    drawCentered(b, tex_.texture("spinner-spin"), {pos.x, pos.y * 1.5f}, 1.f, withAlpha(gfx::Rgba8{}, spinAlpha));

    if (v.clear) {
        if (st.clearTime < 0) st.clearTime = t;
        const float p = progress(t, st.clearTime, 0.25f);
        drawCentered(b, tex_.texture("spinner-clear"), {pos.x, pos.y * 0.5f}, lerp(1.5f, 1.f, p), withAlpha(gfx::Rgba8{}, p));
    }

    drawSpinnerBonus(b, st, pos, t);
}

void GameplayRenderer::drawModernSpinner(gfx::SpriteBatch& b, const ObjectView& v, ObjectState& st, float t) {
    // GameplayModernSpinner: glow, bottom, top, then middle and middle2, centred; all fade in over the
    // preempt before the start. The top turns to the finger, the bottom by half that; everything grows
    // 0.9 -> 1 with the fill, the glow (tinted 0, 0.8, 1) shows at fill x 0.8, the middle reddens.
    const HitObject& h = *v.object;
    const float hitTime = static_cast<float>(h.startTime / 1000.0);
    const float preempt = static_cast<float>(h.timePreempt / 1000.0);
    const Vector2 pos = session_.toScreen(Vector2(256.f, 192.f));
    const float alpha = progress(t, hitTime - preempt, preempt);
    const float percent = std::min(1.f, v.fill);
    const float sc = 0.9f + percent * 0.1f;
    const bool backgroundVisible = !traceable_ || (config_.showFirstApproachCircle && traceableFirst_ == &h);

    // A bonus spin flashes the glow white for 0.1 s (colorTo(1, 1, 1, 0.1)).
    gfx::Rgba8 glow = gfx::Rgba8::fromFloat(0.f, 0.8f, 1.f, percent * 0.8f * alpha);
    if (st.bonusCount > 0 && t - st.bonusTime >= 0 && t - st.bonusTime < 0.2f) {
        const float k = t - st.bonusTime < 0.1f ? (t - st.bonusTime) / 0.1f : 1.f - (t - st.bonusTime - 0.1f) / 0.1f;
        glow = gfx::Rgba8::fromFloat(k, 0.8f + 0.2f * k, 1.f, percent * 0.8f * alpha);
    }
    drawCentered(b, tex_.texture("spinner-glow"), pos, sc, glow);
    drawCentered(b, tex_.texture("spinner-bottom"), pos, sc, withAlpha(gfx::Rgba8{}, alpha), v.spinnerAngle / 2);
    drawCentered(b, tex_.texture("spinner-top"), pos, sc, withAlpha(gfx::Rgba8{}, alpha), v.spinnerAngle);
    if (backgroundVisible) {
        drawCentered(b, tex_.texture("spinner-middle"), pos, sc, gfx::Rgba8::fromFloat(1.f, 1.f - percent, 1.f - percent, alpha));
        drawCentered(b, tex_.texture("spinner-middle2"), pos, sc, withAlpha(gfx::Rgba8{}, alpha));
    }
    drawSpinnerBonus(b, st, pos, t);
}

void GameplayRenderer::drawSpinnerBonus(gfx::SpriteBatch& b, const ObjectState& st, Vector2 pos, float t) {
    // ScoreNumber(x, y + 100, scale 1.1, centred): letters placed at the running width x 1.1 of
    // widths already x 1.1 (so spaced by 1.331 x their texture widths), shifted left by half the
    // width / 1.1, each popping 1.1 -> 1.65 (0.2 s) -> 1.1 (0.4 s) around its own centre.
    if (st.bonusCount > 0) {
        const std::string text = std::to_string(st.bonusCount * 1000);
        constexpr float k = 1.1f;
        float total = 0;
        std::vector<std::pair<gfx::TextureRegion, float>> letters;
        for (char c : text) {
            auto it = scoreFont_.find(c);
            if (it == scoreFont_.end()) continue;
            letters.emplace_back(it->second, total * k);
            total += it->second.width * k * k;
        }
        const float shift = total / (2 * k);
        const float e = t - st.bonusTime;
        const float pop = e < 0.2f ? lerp(k, k * 1.5f, progress(e, 0, 0.2f)) : lerp(k * 1.5f, k, progress(e, 0.2f, 0.4f));
        for (const auto& [region, x] : letters) {
            const float w = region.width * k, hgt = region.height * k;
            const Vector2 centre{pos.x + x - shift + w / 2, pos.y + 100 + hgt / 2};
            drawCentered(b, region, centre, k * pop, gfx::Rgba8{});
        }
    }
}

void GameplayRenderer::drawEffects(gfx::SpriteBatch& b, float t, bool lighting) {
    if (!lighting) {
        const float judgementLength = kJudgementFadeIn + kJudgementFadeOutDelay + kJudgementFadeOut;
        effects_.erase(std::remove_if(effects_.begin(), effects_.end(),
                                      [&](const Effect& e) {
                                          const float life = e.kind == Effect::Kind::Burst      ? kBurstDuration
                                                             : e.kind == Effect::Kind::Lighting ? kLightingDuration
                                                                                                : judgementLength;
                                          return t - e.startTime > life;
                                      }),
                       effects_.end());
    }

    for (const Effect& e : effects_) {
        if ((e.kind == Effect::Kind::Lighting) != lighting) continue;
        const float k = t - e.startTime;
        if (k < 0) continue;
        const bool animated = isAnimationEffect(e.texture) && tex_.has(e.texture + "-0");
        const std::vector<gfx::TextureRegion> frames =
            animated ? tex_.frames(e.texture) : std::vector<gfx::TextureRegion>{tex_.texture(e.texture)};
        if (frames.empty() || !frames.front().valid()) continue;
        // fadeIn(0.12).then(0.5).fadeOut(0.6)
        const float judgementAlpha =
            progress(k, 0, kJudgementFadeIn) * (1.f - progress(k, kJudgementFadeIn + kJudgementFadeOutDelay, kJudgementFadeOut));
        // Legacy animated judgements play their frames once without transforms.
        const gfx::TextureRegion& current = frames[animationFrame(frames.size(), k, animationFps(), false)];

        switch (e.kind) {
            case Effect::Kind::Lighting: {
                // GL_SRC_ALPHA, GL_DST_ALPHA: additive while the framebuffer's alpha is 1.
                const float sc = lerp(scale_ * 0.8f, scale_ * 1.2f, interpolate(Easing::Out, progress(k, 0, 0.6f)));
                const float alpha = progress(k, 0, 0.2f) * (1.f - progress(k, 0.2f, 1.f));
                b.setBlend(gfx::BlendMode::Additive);
                drawCentered(b, frames.front(), e.position, sc, withAlpha(e.color, alpha));
                b.setBlend(gfx::BlendMode::Alpha);
                break;
            }
            case Effect::Kind::Burst: {
                const float p = progress(k, 0, kBurstDuration);
                drawCentered(b, frames.front(), e.position, lerp(scale_, scale_ * 1.4f, interpolate(Easing::Out, p)),
                             withAlpha(e.color, 1.f - p), e.rotation);
                break;
            }
            case Effect::Kind::Judgement: {
                if (animated && frames.size() > 1) {
                    drawCentered(b, current, e.position, scale_, withAlpha(gfx::Rgba8{}, judgementAlpha));
                    break;
                }
                // 0.6 -> 1.1 (0.096 s) -> hold -> 0.9 (0.12..0.144) -> 0.95 -> 1 (0.144..0.168)
                const float f = kJudgementFadeIn;
                float sc;
                if (k < f * 0.8f) sc = lerp(0.6f, 1.1f, progress(k, 0, f * 0.8f));
                else if (k < f) sc = 1.1f;
                else if (k < f * 1.2f) sc = lerp(1.1f, 0.9f, progress(k, f, f * 0.2f));
                else sc = lerp(0.95f, 1.f, progress(k, f * 1.2f, f * 0.2f));
                drawCentered(b, frames.front(), e.position, scale_ * sc, withAlpha(gfx::Rgba8{}, judgementAlpha));
                break;
            }
            case Effect::Kind::Miss: {
                if (animated && frames.size() > 1) {
                    drawCentered(b, current, e.position, scale_, withAlpha(gfx::Rgba8{}, judgementAlpha));
                    break;
                }
                const float sc = lerp(scale_ * 1.6f, scale_, interpolate(Easing::In, progress(k, 0, 0.1f)));
                const float rest = kJudgementFadeOutDelay + kJudgementFadeOut;
                const float dy = lerp(-5.f, 80.f, interpolate(Easing::In, progress(k, 0, rest)));
                float rotation = lerp(0.f, e.rotation, progress(k, 0, kJudgementFadeIn));
                if (k >= kJudgementFadeIn)
                    rotation = lerp(e.rotation, e.rotation * 2,
                                    interpolate(Easing::In, progress(k, kJudgementFadeIn, rest - kJudgementFadeIn)));
                drawCentered(b, frames.front(), {e.position.x, e.position.y + dy}, sc, withAlpha(gfx::Rgba8{}, judgementAlpha),
                             rotation);
                break;
            }
        }
    }
}

void GameplayRenderer::drawHud(gfx::SpriteBatch& b, float t, float dt) {
    const StatisticV2& stat = session_.statistics();
    const float width = static_cast<float>(session_.config().resWidth);
    const float height = static_cast<float>(session_.config().resHeight);
    b.setBlend(gfx::BlendMode::Alpha);

    // --- Break overlays at the bottom of the HUD: pass/fail and the current rank.
    if (session_.inBreak()) {
        const float e = t - breakStart_;
        if (breakLength_ > 3) {
            // From (length - 1) / 2: visible, then delay .25, out .025, delay .025, in .025, delay .6725, out .3.
            const float k = e - (breakLength_ - 1) / 2;
            float alpha = 0;
            if (k >= 0) {
                if (k < 0.25f) alpha = 1;
                else if (k < 0.275f) alpha = 1.f - (k - 0.25f) / 0.025f;
                else if (k < 0.3f) alpha = 0;
                else if (k < 0.325f) alpha = (k - 0.3f) / 0.025f;
                else if (k < 0.9975f) alpha = 1;
                else alpha = 1.f - progress(k, 0.9975f, 0.3f);
            }
            drawCentered(b, tex_.texture(breakPass_ ? "section-pass" : "section-fail"), {width / 2, height / 2}, 1.f,
                         withAlpha(gfx::Rgba8{}, alpha));
        }
        const auto zero = scoreFont_.find('0');
        const float zeroWidth = zero != scoreFont_.end() ? static_cast<float>(zero->second.width) : 0.f;
        const gfx::TextureRegion mark = tex_.texture("ranking-" + stat.getMark() + "-small");
        if (mark.valid()) {
            const float x = width - zeroWidth * 11, w = mark.width * 1.2f, h = mark.height * 1.2f;
            b.drawQuad(mark, x, 5, w, h);  // scale 1.2 from its top-left
        }
    }

    // --- Skip button: play-skip at the bottom-right, alpha 0.7, until 1 s before the skip point.
    if (skipAvailable(t)) {
        const bool animated = tex_.has("play-skip-0");
        const std::vector<gfx::TextureRegion> frames =
            animated ? tex_.frames("play-skip") : std::vector<gfx::TextureRegion>{tex_.texture("play-skip")};
        const gfx::TextureRegion& f = frames[animationFrame(frames.size(), t - firstTime_, animationFps(), true)];
        if (f.valid())
            b.drawQuad(f, width - f.width, height - f.height, static_cast<float>(f.width), static_cast<float>(f.height),
                       withAlpha(gfx::Rgba8{}, 0.7f));
    }

    // --- Health bar (hidden during breaks).
    const float hp = stat.getHp();
    if (hp > lastHp_) markerBulgeTime_ = t;
    lastHp_ = hp;
    if (!session_.inBreak()) {
        const gfx::TextureRegion background = tex_.texture("scorebar-bg");
        const bool newStyle = background.valid() && tex_.has("scorebar-marker");
        if (background.valid()) b.drawQuad(background, 0, 0, static_cast<float>(background.width), static_cast<float>(background.height));
        // UIAnimatedSprite("scorebar-colour", hyphen, animationFramerate), sized by its first frame.
        const bool fillAnimated = tex_.has("scorebar-colour-0");
        const std::vector<gfx::TextureRegion> fillFrames = fillAnimated
            ? tex_.frames("scorebar-colour") : std::vector<gfx::TextureRegion>{tex_.texture("scorebar-colour")};
        const gfx::TextureRegion fill = fillFrames.front();
        const gfx::TextureRegion& fillFrame = fillFrames[animationFrame(fillFrames.size(), t - firstTime_, animationFps(), true)];
        const float fx = newStyle ? 7.5f * 1.6f : 3.f * 1.6f, fy = newStyle ? 7.8f * 1.6f : 10.f * 1.6f;
        const float fw = static_cast<float>(fill.width), fh = static_cast<float>(fill.height);
        // Interpolation.floatAt(clamp(dt, 0, 0.2), current, target, 0, 0.2, OutQuint)
        healthClearWidth_ += ((1.f - hp) * fw - healthClearWidth_) * interpolate(Easing::OutQuint, std::clamp(dt, 0.f, 0.2f) / 0.2f);
        const float visible = std::max(0.f, fw - healthClearWidth_);

        gfx::Rgba8 tint{};
        if (newStyle) {
            float red, greenBlue;
            if (hp < 0.2f) {
                red = lerp(0.f, 1.f, clamp01((0.2f - hp) / 0.2f));
                greenBlue = 0;
            } else if (hp < 0.5f) {
                red = lerp(1.f, 0.f, clamp01((0.5f - hp) / 0.5f));
                greenBlue = red;
            } else {
                red = greenBlue = 1;
            }
            tint = gfx::Rgba8::fromFloat(red, greenBlue, greenBlue, 1);
        }
        if (fillFrame.valid() && fw > 0 && visible > 0)
            b.drawQuad(cropX(fillFrame, std::min(1.f, visible / static_cast<float>(fillFrame.width))), fx, fy, visible, fh, tint);

        gfx::TextureRegion marker;
        if (newStyle) marker = tex_.texture("scorebar-marker");
        else if (hp < 0.2f) marker = tex_.texture("scorebar-kidanger2");
        else if (hp < 0.5f) marker = tex_.texture("scorebar-kidanger");
        else marker = tex_.texture("scorebar-ki");
        const Vector2 markerPos{fx + visible, fy + (newStyle ? fh / 2 : 0.f)};
        const float bulge = lerp(1.4f, 1.f, interpolate(Easing::Out, progress(t, markerBulgeTime_, 0.2f)));
        const bool additive = !newStyle || hp >= 0.5f;
        b.setBlend(additive ? gfx::BlendMode::Additive : gfx::BlendMode::Alpha);
        drawCentered(b, marker, markerPos, bulge, tint);
        // flash(): the explode copy grows and fades over 0.12 s.
        const float ep = progress(t, explodeTime_, 0.12f);
        if (ep < 1) {
            const bool epic = hp >= 0.5f;
            b.setBlend(epic ? gfx::BlendMode::Additive : gfx::BlendMode::Alpha);
            drawCentered(b, marker, markerPos, lerp(1.f, epic ? 2.f : 1.6f, ep), withAlpha(tint, 1.f - ep));
        }
        b.setBlend(gfx::BlendMode::Alpha);
    }

    // --- Score counter: TopRight, scale 0.96, (-10, 0); digits use the widest digit's width.
    score_.setTarget(static_cast<double>(stat.getTotalScoreWithMultiplier()));
    score_.update(dt);
    float digitWidth = 0;
    for (char c = '0'; c <= '9'; ++c) {
        auto it = scoreFont_.find(c);
        if (it != scoreFont_.end()) digitWidth = std::max(digitWidth, static_cast<float>(it->second.width));
    }
    gfx::TextureTextStyle scoreStyle;
    scoreStyle.spacing = -skin_.scoreOverlap.currentValue;
    for (char c = '0'; c <= '9'; ++c) scoreStyle.fixedCharWidths[c] = digitWidth;
    char scoreText[32];
    std::snprintf(scoreText, sizeof scoreText, "%08lld", static_cast<long long>(score_.current));
    const gfx::TextureTextLayout scoreLayout = gfx::layoutTextureText(scoreText, scoreFont_, scoreStyle);
    constexpr float scoreScale = 0.96f;
    const float scoreX = width - 10.f - scoreLayout.contentWidth * scoreScale;
    b.pushTransform(gfx::Affine::translation(scoreX, 0) * gfx::Affine::scaling(scoreScale, scoreScale));
    gfx::drawTextureText(b, scoreLayout, 0, 0);
    b.popTransform();

    // --- Accuracy counter: TopRight, scale 0.6 * 0.96, (-17, 9) moved below the score (applyDefaultLayout).
    accuracy_.setTarget(static_cast<double>(stat.getAccuracy()));
    accuracy_.update(dt);
    gfx::TextureTextStyle accuracyStyle;
    for (char c = '0'; c <= '9'; ++c) accuracyStyle.fixedCharWidths[c] = digitWidth;
    for (char c : {'.', '%'}) {
        auto it = scoreFont_.find(c);
        if (it != scoreFont_.end()) accuracyStyle.fixedCharWidths[c] = static_cast<float>(it->second.width);
    }
    accuracyStyle.measureText = "100.00%";
    accuracyStyle.align = gfx::TextAlign::Right;
    const gfx::TextureTextLayout accuracyLayout =
        gfx::layoutTextureText(formatAccuracy(static_cast<float>(accuracy_.current)), scoreFont_, accuracyStyle);
    constexpr float accuracyScale = 0.6f * 0.96f;
    const float accuracyX = width - 17.f - accuracyLayout.contentWidth * accuracyScale;
    const float accuracyY = 9.f + 0.f + scoreLayout.contentHeight;
    b.pushTransform(gfx::Affine::translation(accuracyX, accuracyY) * gfx::Affine::scaling(accuracyScale, accuracyScale));
    gfx::drawTextureText(b, accuracyLayout, 0, 0);
    b.popTransform();

    // --- Combo counter: BottomLeft, scale 1.28, (10, -10), scaled around its bottom-left corner.
    const int combo = stat.getCombo();
    if (combo != combo_) {
        combo_ = combo;
        comboChangeTime_ = t;
    }
    gfx::TextureTextStyle comboStyle;
    comboStyle.spacing = -skin_.comboOverlap.currentValue;
    const gfx::TextureTextLayout comboLayout = gfx::layoutTextureText(std::to_string(combo_) + "x", comboFont_, comboStyle);
    constexpr float comboScale = 1.28f;
    const float comboX = 10.f, comboBottom = height - 10.f;
    auto drawCombo = [&](float extraScale, float alpha) {
        const float sc = comboScale * extraScale;
        b.pushTransform(gfx::Affine::translation(comboX, comboBottom - comboLayout.contentHeight * sc) * gfx::Affine::scaling(sc, sc));
        gfx::drawTextureText(b, comboLayout, 0, 0, withAlpha(gfx::Rgba8{}, alpha));
        b.popTransform();
    };
    float bump = 1.f;
    if (config_.animateComboText) {
        const float k = t - comboChangeTime_;
        if (k < 0.05f) bump = lerp(1.f, 1.1f, interpolate(Easing::In, progress(k, 0, 0.05f)));
        else if (k < 0.1f) bump = lerp(1.1f, 1.f, interpolate(Easing::Out, progress(k, 0.05f, 0.05f)));
    }
    drawCombo(bump, 1.f);
    if (config_.animateComboText) {
        const float p = progress(t, comboChangeTime_, 0.3f);
        if (p < 1) drawCombo(lerp(1.56f, 1.f, p), lerp(0.6f, 0.f, p));
    }
}


// ---------------------------------------------------------------------------------------------
// Background, countdown, breaks, skip and cursors
// ---------------------------------------------------------------------------------------------

float gameplaySkipTime(const Beatmap& playable, bool countdownShown) {
    const auto& objects = playable.hitObjects.objects;
    if (objects.empty()) return 0;
    const float first = static_cast<float>(objects.front()->startTime / 1000);
    const float preempt = static_cast<float>(objects.front()->timePreempt / 1000);
    float skip = first - std::max(2.f, preempt) - 1;
    const float speed = countdownSpeed(playable.general.countdown);
    if (countdownShown && speed != 0) skip -= speed * 3;  // Countdown.COUNTDOWN_LENGTH
    return skip;
}

bool isSkipPress(Vector2 position, int resWidth, int resHeight) {
    const float dx = position.x - static_cast<float>(resWidth), dy = position.y - static_cast<float>(resHeight);
    return dx * dx + dy * dy < 250.f * 250.f;
}

namespace {

void fillRect(gfx::SpriteBatch& b, float x, float y, float w, float h, gfx::Rgba8 color) {
    if (color.a == 0) return;
    const float xy[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
    b.drawTriangles(xy, 6, color);
}

// Draws a region with its top-left at (x, y), scaled around its centre.
void drawTopLeft(gfx::SpriteBatch& b, const gfx::TextureRegion& r, float x, float y, float scale, gfx::Rgba8 c,
                 float rotationDeg = 0, bool flipX = false) {
    if (!r.valid()) return;
    drawCentered(b, r, {x + r.width / 2.f, y + r.height / 2.f}, scale, c, rotationDeg, flipX);
}

} // namespace

void GameplayRenderer::drawBackground(gfx::SpriteBatch& b, float t) {
    const float width = static_cast<float>(session_.config().resWidth);
    const float height = static_cast<float>(session_.config().resHeight);
    const BeatmapEvents& events = session_.playableBeatmap().events;

    // GameScene: the beatmap's background, "menu-background" without one, else a rectangle in
    // the background colour (black by default); scaled to the screen width and centred.
    gfx::TextureRegion bg = background_;
    if (!bg.valid() && !events.backgroundFilename) bg = tex_.texture("menu-background");
    if (videoFrame_.valid()) bg = videoFrame_;  // the video replaces the image once it has a frame
    if (bg.valid()) {
        // Config.isKeepBackgroundAspectRatio: fit the height (the whole image shows) instead of the width.
        const float factor = config_.keepBackgroundAspectRatio ? height / static_cast<float>(bg.height)
                                                               : width / static_cast<float>(bg.width);
        // A video frame is drawn opaque (premultiplied: its colour as it is, whatever its alpha byte holds).
        const bool video = videoFrame_.valid();
        if (video) b.setBlend(gfx::BlendMode::Premultiplied);
        drawCentered(b, bg, {width / 2, height / 2}, factor, gfx::Rgba8{});
        if (video) b.setBlend(gfx::BlendMode::Alpha);
    } else {
        gfx::Rgba8 color{0, 0, 0, 255};
        if (events.backgroundColor) color = rgb(events.backgroundColor->r, events.backgroundColor->g, events.backgroundColor->b);
        fillRect(b, 0, 0, width, height, color);
    }

    // The dim rectangle: alpha 1 - brightness, lifted during breaks (BreakAnimator.setBgFade).
    float percent = 0;
    if (wasInBreak_ && breakLength_ > 1 && !config_.noChangeDimInBreaks) {
        const float e = t - breakStart_;
        if (e < 0.5f) percent = std::max(0.f, e) * 2;
        else if (breakLength_ - e < 0.5f) percent = std::max(0.f, breakLength_ - e) * 2;
        else percent = 1;
    }
    fillRect(b, 0, 0, width, height, withAlpha(gfx::Rgba8{0, 0, 0, 255}, (1 - config_.backgroundBrightness) * (1 - percent)));
}

void GameplayRenderer::drawCountdown(gfx::SpriteBatch& b, float t) {
    if (countdownLength_ <= 0) return;
    const float e = t - countdownStart_, L = countdownLength_;
    if (e < 0 || e >= L) return;
    const Vector2 c = session_.toScreen(Vector2(256.f, 192.f));
    const float width = static_cast<float>(session_.config().resWidth);
    // count3/2/1: fadeIn L/18, a delay, fadeOut L/18, from their start times.
    auto count = [&](float start, float holdEighteenths) {
        const float k = e - start;
        if (k < 0) return 0.f;
        const float f = L / 18;
        return progress(k, 0, f) * (1.f - progress(k, f + L * holdEighteenths / 18, f));
    };
    // Bottom to top: count3, count2, count1, go, ready.
    const gfx::TextureRegion c3 = tex_.texture("count3"), c2 = tex_.texture("count2"), c1 = tex_.texture("count1");
    if (c3.valid()) drawTopLeft(b, c3, 0, c.y - c3.height / 2.f, 1, withAlpha(gfx::Rgba8{}, count(L * 2 / 6, 8)));
    if (c2.valid()) drawTopLeft(b, c2, width - c2.width, c.y - c2.height / 2.f, 1, withAlpha(gfx::Rgba8{}, count(L * 3 / 6, 5)));
    if (c1.valid()) drawTopLeft(b, c1, c.x - c1.width / 2.f, c.y - c1.height / 2.f, 1, withAlpha(gfx::Rgba8{}, count(L * 4 / 6, 2)));
    {  // go: fade in while turning from -180, hold L/18, fade out L/18
        const float k = e - L * 5 / 6, f = L / 18;
        if (k >= 0) {
            const float alpha = progress(k, 0, f) * (1.f - progress(k, 2 * f, f));
            drawCentered(b, tex_.texture("go"), c, 1, withAlpha(gfx::Rgba8{}, alpha), lerp(-180.f, 0.f, progress(k, 0, f)));
        }
    }
    {  // ready: fade in while turning from -90 (L/9), hold L/9, fade out while growing to 1.5 (L/9)
        const float f = L / 9;
        const float alpha = progress(e, 0, f) * (1.f - progress(e, 2 * f, f));
        drawCentered(b, tex_.texture("ready"), c, lerp(1.f, 1.5f, progress(e, 2 * f, f)), withAlpha(gfx::Rgba8{}, alpha),
                     lerp(-90.f, 0.f, progress(e, 0, f)));
    }
}

void GameplayRenderer::drawBreak(gfx::SpriteBatch& b, float t) {
    const bool inBreak = session_.inBreak();
    if (inBreak && !wasInBreak_) {
        // BreakAnimator.init(period.duration / 1000) when GameScene reaches the break.
        breakStart_ = t;
        breakLength_ = 0;
        for (const BreakPeriod& p : session_.playableBeatmap().events.breaks)
            if (p.startTime / 1000 <= t + 1e-3f) breakLength_ = p.duration() / 1000;
        breakPass_ = session_.statistics().getHp() > 0.5f;
    }
    wasInBreak_ = inBreak;
    if (!inBreak) return;

    // The warning arrows blink (fade in 0.05, hold 0.1, fade out 0.1) during the last second.
    const float e = t - breakStart_;
    if (breakLength_ - e <= 1) {
        const float width = static_cast<float>(session_.config().resWidth);
        const float height = static_cast<float>(session_.config().resHeight);
        const float phase = std::fmod(std::max(0.f, e), 0.25f);
        const float alpha = phase < 0.05f ? phase / 0.05f : phase < 0.15f ? 1.f : 1.f - (phase - 0.15f) / 0.1f;
        const gfx::TextureRegion arrow = tex_.texture("play-warningarrow");
        if (arrow.valid()) {
            const float w = static_cast<float>(arrow.width), h = static_cast<float>(arrow.height);
            const gfx::Rgba8 c = withAlpha(gfx::Rgba8{}, alpha);
            drawTopLeft(b, arrow, 64, 72, 1, c);
            drawTopLeft(b, arrow, 64, height - h, 1, c);
            drawTopLeft(b, arrow, width - w - 64, 72, 1, c, 0, true);
            drawTopLeft(b, arrow, width - w - 64, height - h, 1, c, 0, true);
        }
    }
}

void GameplayRenderer::updateAutoCursor(const std::vector<ObjectView>& views, float t) {
    // AutoCursor.moveToObject for GameScene's judgeable object (the first one not judged).
    const ObjectView* judgeable = nullptr;
    for (const ObjectView& v : views)
        if (v.object && !v.judged) {
            judgeable = &v;
            break;
        }
    if (judgeable && judgeable->id != autoTargetId_) {
        const HitObject& h = *judgeable->object;
        const bool spinner = h.kind() == HitObjectKind::Spinner;
        Vector2 target = spinner ? session_.toScreen(Vector2(256.f, 192.f)) : session_.toScreen(h.gameplayStackedPosition());
        if (spinner) target.y += 50;
        float deltaT = static_cast<float>(h.startTime / 1000) - t;
        if (deltaT < 0.085f && !spinner) deltaT = 0.085f;
        autoTargetId_ = judgeable->id;
        if (deltaT <= 0) {
            autoCursor_.position = autoTo_ = target;
            autoMoveDuration_ = 0;
            autoCursor_.clickTime = t;
        } else {
            autoFrom_ = autoCursor_.position;
            autoTo_ = target;
            autoMoveStart_ = t;
            autoMoveDuration_ = deltaT;
        }
    }

    // updateAutoBasedPos: a sliding slider's ball, or a point circling a spinning spinner
    // (50 px, sin/cos of the angle in degrees taken as radians, as upstream).
    std::optional<Vector2> based;
    for (const ObjectView& v : views) {
        if (!v.object || v.done) continue;
        const float hitTime = static_cast<float>(v.object->startTime / 1000);
        if (t < hitTime) continue;
        if (v.object->kind() == HitObjectKind::Slider) {
            based = v.ballPosition;
            if (v.id != autoSliderId_ || v.tracking != autoSliderTracking_) {
                if (v.tracking && !(v.id == autoSliderId_ && autoSliderTracking_)) {
                    autoSliderGrow_ = true;  // onSliderTracking: 1 -> 1.25 over 0.25 s
                    autoSliderScaleTime_ = t;
                }
                autoSliderId_ = v.id;
                autoSliderTracking_ = v.tracking;
            }
        } else if (v.object->kind() == HitObjectKind::Spinner) {
            // GameScene.onSpinnerStart with Autoplay: autoCursor.click().
            if (v.id != autoSpinnerClicked_ && session_.statistics().mods.has(ModId::Autoplay)) {
                autoSpinnerClicked_ = v.id;
                autoCursor_.clickTime = t;
            }
            const Vector2 c = session_.toScreen(Vector2(256.f, 192.f));
            const float angle = v.rotations * 360.f;
            based = Vector2{c.x + 50 * std::sin(angle), c.y + 50 * std::cos(angle)};
        }
    }
    if (autoSliderId_ >= 0 && autoSliderGrow_) {
        const bool stillSliding = std::any_of(views.begin(), views.end(),
                                              [this](const ObjectView& v) { return v.id == autoSliderId_ && !v.done; });
        if (!stillSliding) {
            autoSliderGrow_ = false;  // onSliderEnd: 1.25 -> 1 over 0.25 s
            autoSliderScaleTime_ = t;
            autoSliderId_ = -1;
            autoSliderTracking_ = false;
        }
    }

    // The move modifier (Easing.Out) wins while it runs; afterwards the based position applies.
    if (autoMoveDuration_ > 0 && t < autoMoveStart_ + autoMoveDuration_) {
        const float p = interpolate(Easing::Out, progress(t, autoMoveStart_, autoMoveDuration_));
        autoCursor_.position = {lerp(autoFrom_.x, autoTo_.x, p), lerp(autoFrom_.y, autoTo_.y, p)};
    } else if (based) {
        autoCursor_.position = *based;
    } else {
        autoCursor_.position = autoTo_;
    }
    autoCursor_.showing = true;
}

void GameplayRenderer::drawCursor(gfx::SpriteBatch& b, CursorState& c, float t, float extraScale) {
    // CursorSprite: base size cursorSize * 2 (1 by default), a 14 s rotation loop when the skin rotates it.
    const float baseSize = config_.cursorSize * 2.f;
    const float rotation = skin_.rotateCursor.currentValue ? std::fmod(std::max(0.f, t - firstTime_), 14.f) / 14.f * 360.f : 0.f;

    if (config_.useParticles) {
        // CursorTrail: particles at the cursor, living 0.1 s x speed, alpha from the speed multiplier to 0.
        const float speed = session_.speedMultiplier();
        const float life = 0.1f * speed;
        // CursorTrail spawns refresh rate x 2 particles a second (120 at 60 Hz) where the cursor is. One
        // particle per drawn frame left a few far-apart dots at the Vita's frame rate, so the particles a
        // frame would have spawned are placed along the way from the last spawn point, in time order.
        constexpr float kSpawnRate = 120.f;
        if (c.showing) {
            if (!c.hasTrailFrom || t < c.trailFromTime || t - c.trailFromTime > 0.25f) {
                c.trail.emplace_back(c.position, t);  // a new touch: start here
                c.trailCarry = 0;
            } else if (t > c.trailFromTime) {
                const float count = (t - c.trailFromTime) * kSpawnRate + c.trailCarry;
                const int n = static_cast<int>(count);
                c.trailCarry = count - static_cast<float>(n);
                for (int i = 1; i <= n; ++i) {
                    const float f = static_cast<float>(i) / static_cast<float>(n);
                    c.trail.emplace_back(Vector2(lerp(c.trailFrom.x, c.position.x, f), lerp(c.trailFrom.y, c.position.y, f)),
                                         lerp(c.trailFromTime, t, f));
                }
            }
            c.hasTrailFrom = true;
            c.trailFrom = c.position;
            c.trailFromTime = t;
        } else {
            c.hasTrailFrom = false;
        }
        c.trail.erase(std::remove_if(c.trail.begin(), c.trail.end(),
                                     [&](const auto& p) { return t - p.second > life || p.second > t; }),
                      c.trail.end());
        // While the clock stands still (pause, fail menu) nothing ages out: keep the trail bounded
        // (0.1 s x 120/s x the fastest rate is about 24; 64 leaves room).
        if (c.trail.size() > 64) c.trail.erase(c.trail.begin(), c.trail.end() - 64);
        const gfx::TextureRegion trail = tex_.texture("cursortrail");
        const float trailRotation = skin_.rotateCursorTrail.currentValue ? rotation : 0.f;
        for (const auto& [pos, born] : c.trail)
            drawCentered(b, trail, pos, baseSize, withAlpha(gfx::Rgba8{}, speed * (1.f - (t - born) / 0.1f)), trailRotation);
    }
    if (!c.showing) return;

    // handleClick: 1 -> 1.25 (0.25 s) -> 1.
    float sc = extraScale;
    const float k = t - c.clickTime;
    if (k >= 0 && k < 0.25f) sc = lerp(1.f, 1.25f, k / 0.25f);
    else if (k >= 0.25f && k < 0.5f) sc = lerp(1.25f, 1.f, (k - 0.25f) / 0.25f);
    drawCentered(b, tex_.texture("cursor"), c.position, baseSize * sc, gfx::Rgba8{}, rotation);
}

void GameplayRenderer::drawCursors(gfx::SpriteBatch& b, float t) {
    const ModSet& mods = session_.statistics().mods;
    if (mods.has(ModId::Autoplay) || mods.has(ModId::Autopilot)) {
        // The slider listener's scale applies unless a later click replaced it.
        float extra = 1;
        if (autoSliderScaleTime_ > autoCursor_.clickTime) {
            const float p = progress(t, autoSliderScaleTime_, 0.25f);
            extra = autoSliderGrow_ ? lerp(1.f, 1.25f, p) : lerp(1.25f, 1.f, p);
            autoCursor_.clickTime = -1e9f;
        }
        drawCursor(b, autoCursor_, t, extra);
        return;
    }
    if (!session_.isReplaying() && !config_.showCursor) return;
    const std::vector<CursorView> views = session_.cursorViews();
    cursors_.resize(views.size());
    for (size_t i = 0; i < views.size(); ++i) {
        CursorState& c = cursors_[i];
        if (views[i].known) c.position = views[i].position;
        c.showing = views[i].known && views[i].down;
        if (views[i].pressed) c.clickTime = t;
        drawCursor(b, c, t, 1);
    }
}

} // namespace odv::game
