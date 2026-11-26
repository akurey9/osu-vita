#include "data/ScoreDatabase.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "mods/ModEffects.h"
#include "mods/ModSettings.h"
#include "replay/Replay.h"
#include "utils/Md5.h"

namespace odv::data {

namespace {

json::Value num(int64_t v) { return json::Value::number(std::to_string(v)); }

const json::Value& required(const json::Value& o, const char* key) {
    const json::Value* v = o.get(key);
    if (!v || v->isNull()) throw std::invalid_argument(std::string("score: missing ") + key);
    return *v;
}
std::string getString(const json::Value& o, const char* key) { return required(o, key).text; }
int64_t getLong(const json::Value& o, const char* key) {
    const json::Value& v = required(o, key);
    try {
        return std::stoll(v.text);
    } catch (...) {
        throw std::invalid_argument(std::string("score: bad number for ") + key);
    }
}
int64_t optLong(const json::Value& o, const char* key, int64_t fallback) {
    const json::Value* v = o.get(key);
    if (!v || v->isNull()) return fallback;
    try {
        return std::stoll(v->text);
    } catch (...) {
        return fallback;
    }
}
std::optional<int> optCount(const json::Value& o, const char* key) {
    const int64_t v = optLong(o, key, -1);
    return v >= 0 ? std::optional<int>(static_cast<int>(v)) : std::nullopt;
}
// FilenameUtils.getName
std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

} // namespace

float ScoreInfo::accuracy() const {
    const int n = notesHit();
    if (n == 0) return 1.f;
    return (hit300 * 6.f + hit100 * 2.f + hit50) / (6.f * n);
}

int64_t ScoreInfo::effectiveScore(const BeatmapDifficulty& difficulty) const {
    if (needsScoreMigration) return score;
    ModSet modSet;
    try {
        modSet = mod_settings::deserialize(mods);
    } catch (const std::exception&) {
        return score;
    }
    // (score * multiplier).roundToLong()
    return static_cast<int64_t>(std::floor(static_cast<double>(score) * mod_effects::scoreMultiplier(modSet, &difficulty) + 0.5));
}

json::Value ScoreInfo::toJson() const {
    json::Value o = json::Value::object();
    o.set("id", num(id));
    o.set("beatmapMD5", json::Value::string(beatmapMD5));
    o.set("playername", json::Value::string(playerName));
    o.set("replayfile", json::Value::string(replayFilename));
    o.set("mods", json::Value::string(mods));
    o.set("score", num(score));
    o.set("combo", num(maxCombo));
    o.set("mark", json::Value::string(mark));
    o.set("h300k", num(hit300k));
    o.set("h300", num(hit300));
    o.set("h100k", num(hit100k));
    o.set("h100", num(hit100));
    o.set("h50", num(hit50));
    o.set("misses", num(misses));
    o.set("time", num(time));
    o.set("sliderHeadHits", num(sliderHeadHits.value_or(-1)));
    o.set("sliderTickHits", num(sliderTickHits.value_or(-1)));
    o.set("sliderRepeatHits", num(sliderRepeatHits.value_or(-1)));
    o.set("sliderEndHits", num(sliderEndHits.value_or(-1)));
    if (needsScoreMigration) o.set("needsScoreMigration", json::Value::boolean(true));
    if (pp) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f", *pp);
        o.set("pp", json::Value::number(buf));
    }
    return o;
}

ScoreInfo ScoreInfo::fromJson(const json::Value& o) {
    ScoreInfo s;
    s.beatmapMD5 = getString(o, "beatmapMD5");
    s.replayFilename = baseName(getString(o, "replayfile"));
    s.id = optLong(o, "id", 0);
    s.playerName = getString(o, "playername");
    s.mods = getString(o, "mods");
    s.score = getLong(o, "score");
    s.maxCombo = static_cast<int>(getLong(o, "combo"));
    s.mark = getString(o, "mark");
    s.hit300k = static_cast<int>(getLong(o, "h300k"));
    s.hit300 = static_cast<int>(getLong(o, "h300"));
    s.hit100k = static_cast<int>(getLong(o, "h100k"));
    s.hit100 = static_cast<int>(getLong(o, "h100"));
    s.hit50 = static_cast<int>(getLong(o, "h50"));
    s.misses = static_cast<int>(getLong(o, "misses"));
    s.time = getLong(o, "time");
    s.sliderHeadHits = optCount(o, "sliderHeadHits");
    s.sliderTickHits = optCount(o, "sliderTickHits");
    s.sliderRepeatHits = optCount(o, "sliderRepeatHits");
    s.sliderEndHits = optCount(o, "sliderEndHits");
    const json::Value* m = o.get("needsScoreMigration");
    s.needsScoreMigration = m && m->text == "true";
    if (const json::Value* pp = o.get("pp"); pp && pp->type == json::Value::Type::Number) {
        if (auto v = pp->floatOrNull(); v && std::isfinite(*v) && *v >= 0) s.pp = *v;
    }
    return s;
}

ScoreInfo toScoreInfo(const StatisticV2& stat, const std::string& beatmapMD5) {
    StatisticV2 copy = stat;  // getScoreMaxCombo folds the current combo in
    ScoreInfo s;
    s.beatmapMD5 = beatmapMD5;
    s.playerName = stat.playerName;
    s.replayFilename = stat.replayFilename;
    s.mods = mod_settings::serialize(stat.mods, false);
    s.score = stat.getTotalScore();
    s.maxCombo = copy.getScoreMaxCombo();
    s.mark = stat.getMark();
    s.hit300k = stat.hit300k();
    s.hit300 = stat.hit300();
    s.hit100k = stat.hit100k();
    s.hit100 = stat.hit100();
    s.hit50 = stat.hit50();
    s.misses = stat.misses();
    s.time = stat.time;
    if (stat.sliderHeadHits >= 0) s.sliderHeadHits = stat.sliderHeadHits;
    if (stat.sliderTickHits >= 0) s.sliderTickHits = stat.sliderTickHits;
    if (stat.sliderRepeatHits >= 0) s.sliderRepeatHits = stat.sliderRepeatHits;
    if (stat.sliderEndHits >= 0) s.sliderEndHits = stat.sliderEndHits;
    return s;
}

StatisticV2 toStatistic(const ScoreInfo& s, const BeatmapDifficulty* difficulty) {
    StatisticV2 st;
    st.playerName = s.playerName;
    st.beatmapMD5 = s.beatmapMD5;
    st.replayFilename = s.replayFilename;
    try {
        st.mods = mod_settings::deserialize(s.mods);
    } catch (const std::exception&) {
        st.mods = ModSet{};
    }
    // Pending-migration rows store the total with the multiplier: a forced score keeps it from applying twice.
    if (s.needsScoreMigration) st.setForcedScore(s.score);
    else st.setTotalScore(s.score);
    st.setScoreMaxCombo(s.maxCombo);
    st.setMark(s.mark);
    st.setHit300k(s.hit300k);
    st.setHit300(s.hit300);
    st.setHit100k(s.hit100k);
    st.setHit100(s.hit100);
    st.setHit50(s.hit50);
    st.setMisses(s.misses);
    st.time = s.time;
    st.sliderHeadHits = s.sliderHeadHits.value_or(-1);
    st.sliderTickHits = s.sliderTickHits.value_or(-1);
    st.sliderRepeatHits = s.sliderRepeatHits.value_or(-1);
    st.sliderEndHits = s.sliderEndHits.value_or(-1);
    if (difficulty) st.migrateLegacyMods(*difficulty);
    st.calculateModScoreMultiplier(difficulty);
    return st;
}

std::string replayFilenameFor(const std::string& beatmapFilename, int64_t currentTimeMillis) {
    const std::string time = std::to_string(currentTimeMillis);
    Md5 md5;
    const std::string input = beatmapFilename + time;
    md5.update(input.data(), input.size());
    return md5.hexDigest() + time.substr(0, std::min<size_t>(3, time.size())) + ".odr";
}

SavedPlay savePlay(IFileSystem& fs, ScoreDatabase& db, Replay* replay, StatisticV2& stat, const std::string& beatmapFilename,
                   const std::string& beatmapMD5, int64_t nowMs, const std::string& replaysDir) {
    SavedPlay saved;
    if (!replay) return saved;
    if (stat.time == 0) stat.time = nowMs;
    saved.replayFilename = replayFilenameFor(beatmapFilename, nowMs);
    replay->stat = stat;
    fs.makeDirs(replaysDir.c_str());
    const std::string path = (replaysDir.empty() || replaysDir.back() == '/' ? replaysDir : replaysDir + "/") + saved.replayFilename;
    if (writeWholeFile(fs, path.c_str(), replay->save()) != Status::Ok) {
        saved.replayFilename.clear();
        return saved;
    }
    if (stat.getTotalScoreWithMultiplier() > 0 && !stat.mods.has(ModId::Autoplay)) {
        stat.replayFilename = saved.replayFilename;
        stat.beatmapMD5 = beatmapMD5;
        saved.scoreId = db.insertScore(toScoreInfo(stat, beatmapMD5));
    }
    return saved;
}

bool ScoreDatabase::load(IFileSystem& fs, const std::string& path) {
    scores_.clear();
    nextId_ = 1;
    auto bytes = readWholeFile(fs, path.c_str());
    if (!bytes) return false;
    try {
        const json::Value root = json::parse(std::string(bytes->begin(), bytes->end()));
        const json::Value* list = root.get("scores");
        if (!list || !list->isArray()) return false;
        for (const json::Value& v : list->items) {
            try {
                ScoreInfo s = ScoreInfo::fromJson(v);
                nextId_ = std::max(nextId_, s.id + 1);
                scores_.push_back(std::move(s));
            } catch (const std::exception&) {
                // A malformed entry is skipped, the rest still load.
            }
        }
    } catch (const std::exception&) {
        scores_.clear();
        return false;
    }
    return true;
}

bool ScoreDatabase::save(IFileSystem& fs, const std::string& path) const {
    json::Value root = json::Value::object();
    root.set("version", num(1));
    json::Value list = json::Value::array();
    for (const ScoreInfo& s : scores_) list.items.push_back(s.toJson());
    root.set("scores", std::move(list));
    const std::string text = json::write(root);
    const std::string tmp = path + ".tmp";
    if (writeWholeFile(fs, tmp.c_str(), std::vector<uint8_t>(text.begin(), text.end())) != Status::Ok) return false;
    fs.remove(path.c_str());
    return fs.rename(tmp.c_str(), path.c_str()) == Status::Ok;
}

int64_t ScoreDatabase::insertScore(ScoreInfo score) {
    score.id = nextId_++;
    scores_.push_back(std::move(score));
    return scores_.back().id;
}

std::vector<ScoreInfo> ScoreDatabase::beatmapScores(const std::string& md5) const {
    std::vector<ScoreInfo> out;
    for (const ScoreInfo& s : scores_)
        if (s.beatmapMD5 == md5) out.push_back(s);
    return out;
}

std::vector<ScoreInfo> ScoreDatabase::leaderboard(const std::string& md5, const BeatmapDifficulty& difficulty) const {
    std::vector<std::pair<int64_t, ScoreInfo>> scored;
    for (ScoreInfo& s : beatmapScores(md5)) scored.emplace_back(s.effectiveScore(difficulty), std::move(s));
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<ScoreInfo> out;
    for (auto& [effective, s] : scored) out.push_back(std::move(s));
    return out;
}

std::optional<std::string> ScoreDatabase::bestMark(const std::string& md5, const BeatmapDifficulty& difficulty) const {
    const auto board = leaderboard(md5, difficulty);
    if (board.empty()) return std::nullopt;
    return board.front().mark;
}

bool ScoreDatabase::setPp(int64_t id, double pp) {
    for (ScoreInfo& s : scores_) {
        if (s.id != id) continue;
        s.pp = pp;
        return true;
    }
    return false;
}

bool ScoreDatabase::deleteScore(int64_t id) {
    const auto it = std::find_if(scores_.begin(), scores_.end(), [id](const ScoreInfo& s) { return s.id == id; });
    if (it == scores_.end()) return false;
    scores_.erase(it);
    return true;
}

} // namespace odv::data
