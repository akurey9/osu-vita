#pragma once
// Port of ru.nsu.ccfit.zuev.osu.scoring.StatisticV2: live score, combo, HP,
// accuracy, grade and hit-error statistics during gameplay, plus the score
// table string (compile / the params constructor).
//
// Differences from the Java class:
//  - GameHelper globals become state: `healthDrain` is set by the gameplay
//    scene (GameHelper.getHealthDrain), and ScoreV2 is read from the mods
//    (GameHelper.isScoreV2 is set from the same mods in GameScene).
//  - The player name defaults to "" instead of Config.getOnlineUsername().
//  - toJson / toBoardItem (multiplayer) and toScoreInfo (Room) come with the
//    online and database layers.
//
// Numeric semantics follow Java exactly (float accuracy, int combo products
// wrapping, saturating float->long casts). One possible 1-ulp source remains:
// ScoreV2 uses Math.pow(accuracy, 10), and the C library pow may differ from
// the JVM's in the last bit, which can move the truncated score by 1 in rare
// cases.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "beatmaps/Sections.h"
#include "mods/ModSet.h"
#include "utils/JavaRandom.h"

namespace odv {

class StatisticV2 {
public:
    StatisticV2();

    // StatisticV2(String[] params, BeatmapDifficulty originalDifficulty): a score
    // table row, "mods score maxCombo mark 300k 300 100k 100 50 miss replay [time [sliderHeads ...]]".
    // Throws std::invalid_argument for malformed numbers or mods.
    static StatisticV2 fromParams(const std::vector<std::string>& params,
                                  const BeatmapDifficulty* originalDifficulty = nullptr);

    // Gameplay
    float getHp() const { return hp_; }
    void changeHp(float amount);
    void registerSpinnerHit() { addScore(100, false); }
    void registerHit(int score, bool k, bool g, bool incrementCombo = true);
    void addHitOffset(double accuracy);  // seconds; positive = late
    void reset();

    // Score
    int64_t getTotalScore() const { return totalScore_; }
    void setTotalScore(int64_t v) { totalScore_ = v; }
    int64_t getTotalScoreWithMultiplier() const;
    void setForcedScore(int64_t v) {
        forcedScore_ = v;
        totalScore_ = v;
    }
    bool isScoreValid() const { return getHigh16Bits(totalScore_) == scoreHash_; }
    void calculateModScoreMultiplier(const BeatmapDifficulty* difficulty);
    double getModScoreMultiplier() const { return modScoreMultiplier_; }

    float getAccuracy() const;
    bool isPerfect() const { return getAccuracy() == 1.f; }
    std::string getMark() const;
    void setMark(std::optional<std::string> m) { mark_ = std::move(m); }

    int getScoreMaxCombo();  // folds the current combo in, as Java does
    void setScoreMaxCombo(int v) { scoreMaxCombo_ = v; }
    int getCombo() const { return currentCombo_; }
    void setCombo(int v) { currentCombo_ = v; }
    int getNotesHit() const { return hit300_ + hit100_ + hit50_ + misses_; }

    int hit300() const { return hit300_; }
    int hit100() const { return hit100_; }
    int hit50() const { return hit50_; }
    int hit300k() const { return hit300k_; }
    int hit100k() const { return hit100k_; }
    int misses() const { return misses_; }
    void setHit300(int v) { hit300_ = v; }
    void setHit100(int v) { hit100_ = v; }
    void setHit50(int v) { hit50_ = v; }
    void setHit300k(int v) { hit300k_ = v; }
    void setHit100k(int v) { hit100k_ = v; }
    void setMisses(int v) { misses_ = v; }

    // -1 = unknown (old score rows).
    int sliderHeadHits = 0;
    int sliderTickHits = 0;
    int sliderRepeatHits = 0;
    int sliderEndHits = 0;

    double getUnstableRate() const { return unstableRate_; }
    double getAverageHitOffset() const;
    double getNegativeHitError() const;
    double getPositiveHitError() const;

    // "mods score maxCombo mark 300k 300 100k 100 50 miss heads ticks repeats ends acc time perfect name"
    std::string compile();

    void migrateLegacyMods(const BeatmapDifficulty& originalDifficulty);

    // Metadata / setup
    ModSet mods;
    std::string playerName;
    std::string replayFilename;
    std::string beatmapMD5;
    int64_t time = 0;
    float diffModifier = 1.f;
    int beatmapNoteCount = 0;
    int beatmapMaxCombo = 0;
    float healthDrain = 0.f;  // GameHelper.getHealthDrain()
    double pp = 0.0;

    // Multiplayer state (kept for parity).
    int64_t uid = -1;
    bool isAlive = true;
    bool canFail = true;

private:
    int hit300_ = 0, hit100_ = 0, hit50_ = 0;
    int hit300k_ = 0, hit100k_ = 0;
    int misses_ = 0;
    int scoreMaxCombo_ = 0;
    int currentCombo_ = 0;
    int scoreHash_ = 0;
    int64_t totalScore_ = 0;
    float hp_ = 1.f;
    int64_t forcedScore_ = -1;
    std::optional<std::string> mark_;
    int bonusScore_ = 0;
    int positiveHitOffsetCount_ = 0;
    double positiveHitOffsetSum_ = 0;
    int negativeHitOffsetCount_ = 0;
    double negativeHitOffsetSum_ = 0;
    double unstableRate_ = 0;
    int life_ = 1;
    double modScoreMultiplier_ = 1;
    JavaRandom random_;

    void addScore(int amount, bool combo);
    static int getHigh16Bits(int64_t x);
};

} // namespace odv
