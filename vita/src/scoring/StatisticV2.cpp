#include "scoring/StatisticV2.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "math/JavaNumbers.h"
#include "mods/ModEffects.h"
#include "mods/ModSettings.h"

namespace odv {

namespace {

constexpr int kScoreV2MaxScore = 1000000;
constexpr float kScoreV2AccPortion = 0.3f;
constexpr float kScoreV2ComboPortion = 0.7f;

// Java (long) cast of a float/double: truncation, NaN -> 0, saturation.
int64_t toLong(double v) {
    if (std::isnan(v)) return 0;
    if (v >= 9223372036854775807.0) return std::numeric_limits<int64_t>::max();
    if (v <= -9223372036854775808.0) return std::numeric_limits<int64_t>::min();
    return static_cast<int64_t>(v);
}

// Java int multiplication (wraps on overflow).
int32_t mulInt(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
}

int64_t parseLong(const std::string& s) {
    auto v = jvm::toLongOrNull(s);
    if (!v) throw std::invalid_argument("Invalid number in score row: " + s);
    return *v;
}

int32_t parseInt(const std::string& s) {
    auto v = jvm::toIntOrNull(s);
    if (!v) throw std::invalid_argument("Invalid number in score row: " + s);
    return *v;
}

int64_t clockSeed() {
    return static_cast<int64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
}

} // namespace

StatisticV2::StatisticV2() : random_(clockSeed()) {}

StatisticV2 StatisticV2::fromParams(const std::vector<std::string>& params, const BeatmapDifficulty* originalDifficulty) {
    StatisticV2 s;
    if (params.size() < 6) return s;
    if (params.size() < 10) throw std::invalid_argument("Score row is too short");

    s.mods = mod_settings::deserialize(params[0]);
    s.setForcedScore(parseLong(params[1]));
    s.scoreMaxCombo_ = parseInt(params[2]);
    s.mark_ = params[3];
    s.hit300k_ = parseInt(params[4]);
    s.hit300_ = parseInt(params[5]);
    s.hit100k_ = parseInt(params[6]);
    s.hit100_ = parseInt(params[7]);
    s.hit50_ = parseInt(params[8]);
    s.misses_ = parseInt(params[9]);

    // params[10] is the "replay available" flag, unused here.
    if (params.size() >= 12) s.time = parseLong(params[11]);

    s.sliderHeadHits = params.size() >= 13 ? parseInt(params[12]) : -1;
    s.sliderTickHits = params.size() >= 14 ? parseInt(params[13]) : -1;
    s.sliderRepeatHits = params.size() >= 15 ? parseInt(params[14]) : -1;
    s.sliderEndHits = params.size() >= 16 ? parseInt(params[15]) : -1;

    if (originalDifficulty) s.migrateLegacyMods(*originalDifficulty);
    return s;
}

void StatisticV2::changeHp(float amount) {
    hp_ += amount;
    if (hp_ < 0) {
        hp_ = 0;
        life_ = std::max(0, life_ - 1);
        if (canFail && life_ == 0) isAlive = false;
    }
    if (hp_ > 1) {
        hp_ = 1;
        isAlive = true;
    }
}

int64_t StatisticV2::getTotalScoreWithMultiplier() const {
    if (forcedScore_ > 0) return forcedScore_;
    // Math.round(double): floor(x + 0.5), saturating.
    return toLong(std::floor(static_cast<double>(totalScore_) * modScoreMultiplier_ + 0.5));
}

void StatisticV2::registerHit(int score, bool k, bool g, bool incrementCombo) {
    if (score == 1000) {
        addScore(score, false);
        return;
    }
    if (score < 50 && score > 0) {
        changeHp(0.05f);
        addScore(score, false);
        currentCombo_++;
        return;
    }
    if (score == 0 && k) {
        changeHp(-(5 + healthDrain) / 100.f);
        if (currentCombo_ > scoreMaxCombo_) scoreMaxCombo_ = currentCombo_;
        currentCombo_ = 0;
        return;
    }

    switch (score) {
        case 300:
            changeHp(k ? 0.10f : 0.05f);
            if (g) hit300k_++;
            hit300_++;
            addScore(300, true);
            if (incrementCombo) currentCombo_++;
            break;
        case 100:
            changeHp(k ? 0.15f : 0.05f);
            if (k) hit100k_++;
            hit100_++;
            addScore(100, true);
            if (incrementCombo) currentCombo_++;
            break;
        case 50:
            changeHp(0.05f);
            hit50_++;
            addScore(50, true);
            if (incrementCombo) currentCombo_++;
            break;
        default:
            changeHp(-(5 + healthDrain) / 100.f);
            misses_++;
            if (currentCombo_ > scoreMaxCombo_) scoreMaxCombo_ = currentCombo_;
            currentCombo_ = 0;
            // Still add score to update the ScoreV2 value.
            addScore(0, false);
            break;
    }
}

float StatisticV2::getAccuracy() const {
    const int notesHit = getNotesHit();
    if (notesHit == 0) return 1;
    // (hit300 * 6f + hit100 * 2 + hit50) / (6 * notesHit), all in float.
    const float numerator = static_cast<float>(hit300_) * 6.f + static_cast<float>(hit100_ * 2) + static_cast<float>(hit50_);
    return numerator / static_cast<float>(6 * notesHit);
}

void StatisticV2::addScore(int amount, bool combo) {
    if (!isScoreValid()) {
        scoreHash_ = random_.nextInt(1313) | 3455;
        return;
    }

    if (mods.has(ModId::ScoreV2)) {
        if (amount == 1000) bonusScore_ += amount;

        int currentMaxCombo = getScoreMaxCombo();
        // The combo increment in registerHit has not happened yet, but ScoreV2 needs it.
        if (combo && currentCombo_ == currentMaxCombo) currentMaxCombo++;

        // float * int / int, then widened.
        const float comboPortionF =
            kScoreV2ComboPortion * static_cast<float>(currentMaxCombo) / static_cast<float>(beatmapMaxCombo);
        const double comboPortion = comboPortionF;
        const double accuracyPortion = static_cast<double>(kScoreV2AccPortion) *
                                       std::pow(static_cast<double>(getAccuracy()), 10.0) *
                                       static_cast<double>(getNotesHit()) / static_cast<double>(beatmapNoteCount);

        totalScore_ = toLong(kScoreV2MaxScore * (comboPortion + accuracyPortion)) + bonusScore_;
    } else {
        const float comboBonus = static_cast<float>(mulInt(amount, currentCombo_)) * diffModifier / 25;
        if (static_cast<float>(amount) + comboBonus > 0) {
            // Score addition can be negative due to the difficulty modifier; it is skipped then.
            if (static_cast<float>(totalScore_) + comboBonus + static_cast<float>(amount) < 0 ||
                totalScore_ == std::numeric_limits<int64_t>::max()) {
                totalScore_ = std::numeric_limits<int64_t>::max();
            } else {
                totalScore_ += amount;
                if (combo) totalScore_ += toLong(comboBonus);
            }
        }
    }
    scoreHash_ = getHigh16Bits(totalScore_);
}

std::string StatisticV2::getMark() const {
    if (mark_) return *mark_;

    const bool isH = mods.has(ModId::Hidden) || mods.has(ModId::Flashlight);
    const float notesHit = static_cast<float>(getNotesHit());
    const float r300 = static_cast<float>(hit300_) / notesHit;
    const float r50 = static_cast<float>(hit50_) / notesHit;

    if (hit100_ == 0 && hit50_ == 0 && misses_ == 0) return isH ? "XH" : "X";
    if (r300 > 0.9f && misses_ == 0 && r50 < 0.01f) return isH ? "SH" : "S";
    if ((r300 > 0.8f && misses_ == 0) || r300 > 0.9f) return "A";
    if ((r300 > 0.7f && misses_ == 0) || r300 > 0.8f) return "B";
    if (r300 > 0.6f) return "C";
    return "D";
}

int StatisticV2::getScoreMaxCombo() {
    if (currentCombo_ > scoreMaxCombo_) scoreMaxCombo_ = currentCombo_;
    return scoreMaxCombo_;
}

void StatisticV2::addHitOffset(double accuracy) {
    const double msAccuracy = accuracy * 1000;

    if (accuracy >= 0) {
        positiveHitOffsetSum_ += msAccuracy;
        positiveHitOffsetCount_++;
    } else {
        negativeHitOffsetSum_ += msAccuracy;
        negativeHitOffsetCount_++;
    }

    // Running standard deviation:
    // https://math.stackexchange.com/questions/775391
    const int count = positiveHitOffsetCount_ + negativeHitOffsetCount_;
    const double sum = positiveHitOffsetSum_ + negativeHitOffsetSum_;

    if (count > 1) {
        // Math.pow(x, 2) is x*x on the JVM (HotSpot intrinsic) and in bionic.
        const double prev = unstableRate_ / 10;
        unstableRate_ = 10 * std::sqrt(((count - 1) * (prev * prev) +
                                        (msAccuracy - sum / count) * (msAccuracy - (sum - msAccuracy) / (count - 1))) /
                                       count);
    }
}

double StatisticV2::getAverageHitOffset() const {
    const int count = positiveHitOffsetCount_ + negativeHitOffsetCount_;
    return count > 0 ? (positiveHitOffsetSum_ + negativeHitOffsetSum_) / count : 0;
}

double StatisticV2::getNegativeHitError() const {
    return negativeHitOffsetCount_ == 0 ? 0 : negativeHitOffsetSum_ / negativeHitOffsetCount_;
}

double StatisticV2::getPositiveHitError() const {
    return positiveHitOffsetCount_ == 0 ? 0 : positiveHitOffsetSum_ / positiveHitOffsetCount_;
}

std::string StatisticV2::compile() {
    std::string b = mod_settings::serialize(mods, false);
    auto add = [&b](const std::string& s) {
        b += ' ';
        b += s;
    };
    add(std::to_string(getTotalScore()));
    add(std::to_string(getScoreMaxCombo()));
    add(getMark());
    add(std::to_string(hit300k_));
    add(std::to_string(hit300_));
    add(std::to_string(hit100k_));
    add(std::to_string(hit100_));
    add(std::to_string(hit50_));
    add(std::to_string(misses_));
    add(std::to_string(sliderHeadHits));
    add(std::to_string(sliderTickHits));
    add(std::to_string(sliderRepeatHits));
    add(std::to_string(sliderEndHits));
    add(jvm::floatToString(getAccuracy()));
    add(std::to_string(time));
    add(isPerfect() ? "1" : "0");
    add(playerName);
    return b;
}

void StatisticV2::calculateModScoreMultiplier(const BeatmapDifficulty* difficulty) {
    modScoreMultiplier_ = mod_effects::scoreMultiplier(mods, difficulty);
}

void StatisticV2::migrateLegacyMods(const BeatmapDifficulty& originalDifficulty) {
    legacy_mods::migrate(mods, originalDifficulty);
}

void StatisticV2::reset() {
    hit300_ = hit100_ = hit50_ = 0;
    hit300k_ = hit100k_ = 0;
    misses_ = 0;
    sliderHeadHits = sliderTickHits = sliderRepeatHits = sliderEndHits = 0;
    scoreMaxCombo_ = 0;
    currentCombo_ = 0;
    totalScore_ = 0;
    scoreHash_ = getHigh16Bits(0);
    hp_ = 1;
    life_ = 1;
    isAlive = true;
    mark_.reset();
    bonusScore_ = 0;
    positiveHitOffsetCount_ = 0;
    positiveHitOffsetSum_ = 0;
    negativeHitOffsetCount_ = 0;
    negativeHitOffsetSum_ = 0;
    unstableRate_ = 0;
    pp = 0;
}

int StatisticV2::getHigh16Bits(int64_t x) {
    // (int) (x >> 12) % 3389: arithmetic shift, truncating cast, Java remainder.
    const int32_t truncated = static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(x >> 12)));
    return truncated % 3389;
}

} // namespace odv
