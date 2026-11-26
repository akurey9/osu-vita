#pragma once
// Results: a port of the legacy ScoringScene.
//
// Ported: the background (the beatmap's, else menu-background, scaled to the
// width and centred), the 0.8-alpha black top bar, ranking-panel at 0.9 size
// with the judgement sprites and ScoreNumber counts (8-digit score, 300/100/50,
// geki/katu/miss, max combo, "%2.2f%%" accuracy), ranking-title, the rank
// (from gameplay: fading in over 2 s while shrinking from 2x), ranking-perfect,
// mod icons left of the rank, the three info lines (beatmap, mapper, player and
// date), and the back/retry buttons. Everything below the top bar sits in
// ScoringScene's container moved down 100 px.
//
// Not ported: the pp/statistics line (Config.isDisplayScoreStatistics), the
// replay button, online submission and the multiplayer panel. The player line
// ends with the Vita build tag instead of BuildConfig's version.

#include <optional>
#include <string>

#include "data/BeatmapLibrary.h"
#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "scoring/StatisticV2.h"
#include "skin/Skin.h"
#include "skin/SkinTextureCache.h"
#include "ui/UiResources.h"

namespace odv::ui {

class ResultsScene {
public:
    // `fromGameplay`: the rank animates in and the retry button shows (ScoringScene with a beatmap).
    ResultsScene(const StatisticV2& stat, const data::BeatmapInfo& beatmap, bool fromGameplay, const skin::Skin& skin,
                 const skin::SkinTextureCache& textures, const UiResources& ui, int resWidth = 1280, int resHeight = 725);

    void setBackground(const gfx::TextureRegion& region) { background_ = region; }
    // ScoringScene's statistics text (Config.isDisplayScoreStatistics); lines separated by '\n'.
    void setStatisticsText(std::string text) { statistics_ = std::move(text); }
    const std::string& statisticsText() const { return statistics_; }
    void touchUp(Vector2 p);
    enum class Button { Back, Retry };
    void press(Button b);
    void update(float dt) { elapsed_ += dt; }
    void draw(gfx::SpriteBatch& b) const;

    bool takeBackRequest();
    bool takeRetryRequest();
    // A saved score with its replay file (not from gameplay): the ranking-replay button in retry's place.
    void setReplayAvailable(bool available) { replayAvailable_ = available; }
    bool takeReplayRequest();

    // The text lines, for tests.
    const std::string& infoLine() const { return info_; }
    const std::string& mapperLine() const { return mapper_; }
    const std::string& playerLine() const { return player_; }
    static std::string formatAccuracy(float accuracy);  // String.format("%2.2f%%", acc * 100)
    static std::string formatDate(int64_t epochMs);      // "yyyy/MM/dd HH:mm:ss" (UTC on the Vita)
    // The rank sprite's top-left and scale at the current time.
    Vector2 markPosition() const;
    float markScale() const;
    float markAlpha() const;

private:
    StatisticV2 stat_;
    bool fromGameplay_;
    bool replayAvailable_ = false, replay_ = false;
    const skin::Skin& skin_;
    const skin::SkinTextureCache& tex_;
    const UiResources& ui_;
    float width_, height_;
    gfx::TextureRegion background_;
    float elapsed_ = 0;
    std::string info_, mapper_, player_, statistics_;
    bool back_ = false, retry_ = false;

    void drawScoreNumber(gfx::SpriteBatch& b, const std::string& text, float x, float y) const;
    bool hit(const gfx::TextureRegion& r, float x, float y, Vector2 p) const;
    float backY() const;
};

} // namespace odv::ui
