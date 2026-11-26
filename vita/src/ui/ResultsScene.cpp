#include "ui/ResultsScene.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace odv::ui {

namespace {

constexpr float kContainerY = 100;  // ScoringScene's scaledContainer position

// ModIcon texture names: "selection-mod-" + the mod's name without spaces, lowercased (Autopilot: "relax2").
const char* iconSuffix(ModId id) {
    switch (id) {
        case ModId::Easy: return "easy";
        case ModId::NoFail: return "nofail";
        case ModId::HalfTime: return "halftime";
        case ModId::ReallyEasy: return "reallyeasy";
        case ModId::HardRock: return "hardrock";
        case ModId::SuddenDeath: return "suddendeath";
        case ModId::Perfect: return "perfect";
        case ModId::DoubleTime: return "doubletime";
        case ModId::NightCore: return "nightcore";
        case ModId::OldNightCore: return "oldnightcore";
        case ModId::Hidden: return "hidden";
        case ModId::Flashlight: return "flashlight";
        case ModId::Precise: return "precise";
        case ModId::Traceable: return "traceable";
        case ModId::Relax: return "relax";
        case ModId::Autopilot: return "relax2";
        case ModId::Autoplay: return "autoplay";
        case ModId::CustomSpeed: return "customspeed";
        case ModId::DifficultyAdjust: return "difficultyadjust";
        case ModId::Mirror: return "mirror";
        case ModId::SmallCircle: return "smallcircle";
        case ModId::ReplayV6: return "replayv6";
        case ModId::WindUp: return "windup";
        case ModId::WindDown: return "winddown";
        case ModId::FreezeFrame: return "freezeframe";
        case ModId::Random: return "random";
        case ModId::ApproachDifferent: return "approachdifferent";
        case ModId::ScoreV2: return "scorev2";
        case ModId::Synesthesia: return "synesthesia";
        case ModId::Muted: return "muted";
    }
    return "";
}

gfx::TextureRegion firstFrame(const skin::SkinTextureCache& tex, const std::string& name) {
    gfx::TextureRegion r = tex.texture(name);
    if (r.valid()) return r;
    const auto frames = tex.frames(name);
    return frames.empty() ? gfx::TextureRegion{} : frames.front();
}

} // namespace

std::string ResultsScene::formatAccuracy(float accuracy) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%2.2f%%", static_cast<double>(accuracy) * 100.0);
    return buf;
}

std::string ResultsScene::formatDate(int64_t epochMs) {
    const std::time_t seconds = static_cast<std::time_t>(epochMs / 1000);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &seconds);
#else
    gmtime_r(&seconds, &tm);
#endif
    char buf[80];
    std::snprintf(buf, sizeof buf, "%04d/%02d/%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                  tm.tm_min, tm.tm_sec);
    return buf;
}

ResultsScene::ResultsScene(const StatisticV2& stat, const data::BeatmapInfo& beatmap, bool fromGameplay, const skin::Skin& skin,
                           const skin::SkinTextureCache& textures, const UiResources& ui, int resWidth, int resHeight)
    : stat_(stat), fromGameplay_(fromGameplay), skin_(skin), tex_(textures), ui_(ui), width_(static_cast<float>(resWidth)),
      height_(static_cast<float>(resHeight)) {
    info_ = beatmap.artistText() + " - " + beatmap.titleText() + " [" + beatmap.version + "]";
    mapper_ = "Beatmap by " + beatmap.creator;
    // Custom speed and difficulty adjust settings follow the mapper, as "[1.25x,AR9.0,...]".
    std::string extra;
    char buf[32];
    if (const Mod* cs = stat_.mods.find(ModId::CustomSpeed); cs && cs->trackRateMultiplier != 1.f) {
        std::snprintf(buf, sizeof buf, "%.2fx,", static_cast<double>(cs->trackRateMultiplier));
        extra += buf;
    }
    if (const Mod* da = stat_.mods.find(ModId::DifficultyAdjust)) {
        const std::pair<const char*, std::optional<float>> values[] = {{"AR", da->ar}, {"OD", da->od}, {"CS", da->cs}, {"HP", da->hp}};
        for (const auto& [name, v] : values)
            if (v) {
                std::snprintf(buf, sizeof buf, "%s%.1f,", name, static_cast<double>(*v));
                extra += buf;
            }
    }
    if (stat_.mods.has(ModId::CustomSpeed) || stat_.mods.has(ModId::DifficultyAdjust)) {
        if (!extra.empty() && extra.back() == ',') extra.pop_back();
        mapper_ += " [" + extra + "]";
    }
    player_ = "Played by " + stat_.playerName + " on " + formatDate(stat_.time) + "  osu!vita";
}

bool ResultsScene::takeBackRequest() {
    const bool r = back_;
    back_ = false;
    return r;
}

bool ResultsScene::takeRetryRequest() {
    const bool r = retry_;
    retry_ = false;
    return r;
}

float ResultsScene::backY() const {
    const gfx::TextureRegion back = tex_.texture("ranking-back");
    return height_ - static_cast<float>(back.height) - 10;
}

bool ResultsScene::hit(const gfx::TextureRegion& r, float x, float y, Vector2 p) const {
    return r.valid() && p.x >= x && p.x < x + r.width && p.y >= y && p.y < y + r.height;
}

void ResultsScene::touchUp(Vector2 p) {
    const gfx::TextureRegion back = tex_.texture("ranking-back"), retry = tex_.texture("ranking-retry");
    const gfx::TextureRegion replay = tex_.texture("ranking-replay");
    if (hit(back, width_ - back.width - 10, backY(), p)) back_ = true;
    else if (fromGameplay_ && hit(retry, width_ - back.width - 10, backY() - retry.height - 10, p)) retry_ = true;
    else if (!fromGameplay_ && replayAvailable_ && hit(replay, width_ - back.width - 10, backY() - replay.height - 10, p))
        replay_ = true;
}

void ResultsScene::press(Button b) {
    if (b == Button::Back) back_ = true;
    else if (fromGameplay_) retry_ = true;
    else if (replayAvailable_) replay_ = true;  // Cross watches the replay of a saved score
}

bool ResultsScene::takeReplayRequest() {
    const bool r = replay_;
    replay_ = false;
    return r;
}

Vector2 ResultsScene::markPosition() const {
    const gfx::TextureRegion mark = tex_.texture("ranking-" + stat_.getMark());
    return Vector2(width_ * 5 / 6 - mark.width / 2.f, 80.f);
}

float ResultsScene::markScale() const {
    if (!fromGameplay_) return 1.f;
    return 2.f + (1.f - 2.f) * std::min(1.f, elapsed_ / 2.f);  // ScaleModifier(2, 2, 1)
}

float ResultsScene::markAlpha() const { return fromGameplay_ ? std::min(1.f, elapsed_ / 2.f) : 1.f; }

// ScoreNumber(x, y, text, scale 1, not centred): score-font letters side by side.
void ResultsScene::drawScoreNumber(gfx::SpriteBatch& b, const std::string& text, float x, float y) const {
    const std::string prefix = skin_.scorePrefix.currentValue;
    float pen = 0;
    for (char ch : text) {
        std::string name;
        if (ch >= '0' && ch <= '9') name = std::string(1, ch);
        else if (ch == '.' || ch == ',') name = "comma";
        else if (ch == '%') name = "percent";
        else name = "x";
        gfx::TextureRegion r = tex_.texture(prefix + "-" + name);
        if (!r.valid()) r = tex_.texture("score-" + name);
        if (!r.valid()) continue;
        b.drawQuad(r, x + pen, y, static_cast<float>(r.width), static_cast<float>(r.height));
        pen += static_cast<float>(r.width);
    }
}

void ResultsScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    const gfx::TextureRegion bg = background_.valid() ? background_ : tex_.texture("menu-background");
    if (bg.valid()) {
        const float h = static_cast<float>(bg.height) * width_ / static_cast<float>(bg.width);
        b.drawQuad(bg, 0, (height_ - h) / 2, width_, h);
    }
    // The black top bar (100 px, alpha 0.8).
    const float bar[12] = {0, 0, width_, 0, width_, 100, 0, 0, width_, 100, 0, 100};
    b.drawTriangles(bar, 6, gfx::Rgba8{0, 0, 0, 204});

    // --- The panel container, 100 px down.
    const float cy = kContainerY;
    const gfx::TextureRegion panel = tex_.texture("ranking-panel");
    if (panel.valid()) b.drawQuad(panel, 0, cy, panel.width * 0.9f, panel.height * 0.9f);
    auto centred = [&](const char* name, float x, float y) {
        const gfx::TextureRegion r = firstFrame(tex_, name);
        if (r.valid()) b.drawQuad(r, x - r.width / 2.f, cy + y - r.height / 2.f, static_cast<float>(r.width), static_cast<float>(r.height));
    };
    centred("hit300", 70, 130);
    centred("hit100", 70, 130 + 92);
    centred("hit50", 70, 130 + 92 * 2);
    centred("hit300g", 340, 130);
    centred("hit100k", 340, 130 + 92);
    centred("hit0", 340, 130 + 92 * 2);

    StatisticV2 stat = stat_;  // getScoreMaxCombo folds the current combo
    std::string score = std::to_string(stat.getTotalScoreWithMultiplier());
    while (score.size() < 8) score.insert(score.begin(), '0');
    drawScoreNumber(b, score, 220, cy + 18);
    drawScoreNumber(b, std::to_string(stat.hit300()) + "x", 138, cy + 110);
    drawScoreNumber(b, std::to_string(stat.hit100()) + "x", 138, cy + 110 + 85);
    drawScoreNumber(b, std::to_string(stat.hit50()) + "x", 138, cy + 110 + 85 * 2);
    drawScoreNumber(b, std::to_string(stat.hit300k()) + "x", 400, cy + 110);
    drawScoreNumber(b, std::to_string(stat.hit100k()) + "x", 400, cy + 110 + 85);
    drawScoreNumber(b, std::to_string(stat.misses()) + "x", 400, cy + 110 + 85 * 2);

    const gfx::TextureRegion maxComboText = tex_.texture("ranking-maxcombo"), accText = tex_.texture("ranking-accuracy");
    if (maxComboText.valid()) b.drawQuad(maxComboText, 20, cy + 332, static_cast<float>(maxComboText.width), static_cast<float>(maxComboText.height));
    if (accText.valid()) b.drawQuad(accText, 260, cy + 332, static_cast<float>(accText.width), static_cast<float>(accText.height));
    drawScoreNumber(b, std::to_string(stat.getScoreMaxCombo()) + "x", 20, cy + 332 + 38);
    drawScoreNumber(b, formatAccuracy(stat.getAccuracy()), 260, cy + 332 + 38);
    if (stat.isPerfect()) {
        // Below the accuracy number (its height: a score digit's).
        const gfx::TextureRegion perfect = tex_.texture("ranking-perfect");
        const gfx::TextureRegion digit = tex_.texture("score-0");
        if (perfect.valid())
            b.drawQuad(perfect, 0, cy + 332 + 38 + digit.height + 10, static_cast<float>(perfect.width), static_cast<float>(perfect.height));
    }

    // --- Scene-level: ranking-title, the rank, mod icons.
    const gfx::TextureRegion title = tex_.texture("ranking-title");
    if (title.valid()) b.drawQuad(title, width_ * 5 / 6 - title.width / 2.f, 0, static_cast<float>(title.width), static_cast<float>(title.height));
    const gfx::TextureRegion mark = tex_.texture("ranking-" + stat_.getMark());
    if (mark.valid()) {
        const Vector2 pos = markPosition();
        const float s = markScale();
        const float cx = pos.x + mark.width / 2.f, cyMark = pos.y + mark.height / 2.f;
        b.drawQuad(mark, cx - mark.width * s / 2, cyMark - mark.height * s / 2, mark.width * s, mark.height * s,
                   gfx::Rgba8::fromFloat(1, 1, 1, markAlpha()));
    }
    {
        const Vector2 pos = markPosition();
        float modX = pos.x - 30;
        const float modY = pos.y + (mark.valid() ? mark.height : 0) * 2.f / 3.f;
        for (const Mod& mod : stat_.mods.all()) {
            if (!mod.isUserPlayable()) continue;
            const gfx::TextureRegion icon = tex_.texture(std::string("selection-mod-") + iconSuffix(mod.id));
            if (icon.valid()) b.drawQuad(icon, modX, modY, 68, 66);
            modX -= 30;
        }
    }

    // --- Info lines.
    const gfx::BitmapFont& font = ui_.mainFont();
    const gfx::BitmapFont& small = ui_.smallFont();
    float y = 2;
    font.draw(b, font.ellipsize(info_, width_ - 8), 4, y);
    y += font.lineHeight() + 2;
    small.draw(b, mapper_, 4, y);
    y += small.lineHeight() + 2;
    small.draw(b, player_, 4, y);
    // Config.isDisplayScoreStatistics: the ppinfo text (star rating and pp, then error and UR) at x 244,
    // bottom-aligned, on a black rectangle at 50% (6 px wider each side, 2 px taller).
    if (!statistics_.empty()) {
        const auto m = small.measure(statistics_);
        const float sy = height_ - m.height - 2;
        const float rect[12] = {240, sy - 2, 240 + m.width + 12, sy - 2, 240 + m.width + 12, sy + m.height + 2,
                                240, sy - 2, 240 + m.width + 12, sy + m.height + 2, 240, sy + m.height + 2};
        b.drawTriangles(rect, 6, gfx::Rgba8{0, 0, 0, 128});
        small.draw(b, statistics_, 244, sy);
    }

    // --- Buttons: back at the bottom-right, retry above it.
    const gfx::TextureRegion back = tex_.texture("ranking-back"), retry = tex_.texture("ranking-retry");
    if (back.valid()) b.drawQuad(back, width_ - back.width - 10, backY(), static_cast<float>(back.width), static_cast<float>(back.height));
    if (fromGameplay_ && retry.valid())
        b.drawQuad(retry, width_ - back.width - 10, backY() - retry.height - 10, static_cast<float>(retry.width),
                   static_cast<float>(retry.height));
    const gfx::TextureRegion replay = tex_.texture("ranking-replay");
    if (!fromGameplay_ && replayAvailable_ && replay.valid())
        b.drawQuad(replay, width_ - back.width - 10, backY() - replay.height - 10, static_cast<float>(replay.width),
                   static_cast<float>(replay.height));
}

} // namespace odv::ui
