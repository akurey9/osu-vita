#pragma once
// Local scores: com.osudroid.data.ScoreInfo and IScoreInfoDAO.
//
// Stored as a JSON array (paths: scores.json) using the keys of ScoreInfo's
// JSON form (the one upstream reads from replay/score exports: "beatmapMD5",
// "replayfile", "playername", "mods", "score", "combo", "mark", "h300k", ...,
// "time", "sliderHeadHits", ...), so entries move between the two clients.

#include <optional>
#include <string>
#include <vector>

#include "beatmaps/Sections.h"
#include "odv/platform/IFileSystem.h"
#include "scoring/StatisticV2.h"
#include "utils/Json.h"

namespace odv {
class Replay;
}

namespace odv::data {

struct ScoreInfo {
    int64_t id = 0;
    std::string beatmapMD5;
    std::string playerName;
    std::string replayFilename;
    std::string mods;  // serializeMods(false)
    int64_t score = 0;
    int maxCombo = 0;
    std::string mark;
    int hit300k = 0, hit300 = 0, hit100k = 0, hit100 = 0, hit50 = 0, misses = 0;
    int64_t time = 0;
    std::optional<int> sliderHeadHits, sliderTickHits, sliderRepeatHits, sliderEndHits;
    bool needsScoreMigration = false;
    // The play's performance points (droid algorithm), worked out on the Vita when the score is saved or
    // later in the background; stored under "pp", a key upstream ignores.
    std::optional<double> pp;

    int notesHit() const { return hit300 + hit100 + hit50 + misses; }
    float accuracy() const;
    // calculateEffectiveScore: the stored (multiplier-free) score times the mods' multiplier.
    int64_t effectiveScore(const BeatmapDifficulty& difficulty) const;

    json::Value toJson() const;
    // fun ScoreInfo(json: JSONObject). Throws std::invalid_argument for missing required keys.
    static ScoreInfo fromJson(const json::Value& v);
};

// StatisticV2.toScoreInfo.
ScoreInfo toScoreInfo(const StatisticV2& stat, const std::string& beatmapMD5);
// ScoreInfo.toStatisticV2(difficulty): a saved score for the results screen and replays.
StatisticV2 toStatistic(const ScoreInfo& score, const BeatmapDifficulty* difficulty = nullptr);

// GameScene's replay file name: md5(beatmap filename + time) + the first 3 digits of the time + ".odr".
std::string replayFilenameFor(const std::string& beatmapFilename, int64_t currentTimeMillis);

class ScoreDatabase;

// GameScene's end of play: the replay is written to `replaysDir` under
// replayFilenameFor(beatmap filename, now); a score with a positive total and no
// Autoplay is also inserted (StatisticV2.toScoreInfo). `stat.time` is set to `now`
// when unset. Returns the replay file name (empty when there is no replay) and the
// new score id, if any.
struct SavedPlay {
    std::string replayFilename;
    std::optional<int64_t> scoreId;
};
SavedPlay savePlay(IFileSystem& fs, ScoreDatabase& db, odv::Replay* replay, StatisticV2& stat,
                   const std::string& beatmapFilename, const std::string& beatmapMD5, int64_t nowMs,
                   const std::string& replaysDir = paths::kReplays);

class ScoreDatabase {
public:
    bool load(IFileSystem& fs, const std::string& path);
    bool save(IFileSystem& fs, const std::string& path) const;

    int64_t insertScore(ScoreInfo score);  // assigns the next id
    std::vector<ScoreInfo> beatmapScores(const std::string& md5) const;
    // getBeatmapLeaderboard: by effective score, highest first.
    std::vector<ScoreInfo> leaderboard(const std::string& md5, const BeatmapDifficulty& difficulty) const;
    std::optional<std::string> bestMark(const std::string& md5, const BeatmapDifficulty& difficulty) const;
    bool deleteScore(int64_t id);
    size_t size() const { return scores_.size(); }
    const std::vector<ScoreInfo>& all() const { return scores_; }
    bool setPp(int64_t id, double pp);
    void clear() {
        scores_.clear();
        nextId_ = 1;
    }

private:
    std::vector<ScoreInfo> scores_;
    int64_t nextId_ = 1;
};

} // namespace odv::data
