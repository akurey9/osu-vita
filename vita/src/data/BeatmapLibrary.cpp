#include "data/BeatmapLibrary.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "beatmaps/BeatmapParser.h"
#include "difficulty/DifficultyCalculator.h"
#include "math/JavaNumbers.h"

namespace odv::data {

namespace {

// --- JSON helpers --------------------------------------------------------------------------

json::Value num(int64_t v) { return json::Value::number(std::to_string(v)); }
json::Value num(float v) { return json::Value::number(jvm::floatToString(v)); }
json::Value str(const std::string& s) { return json::Value::string(s); }

std::string getString(const json::Value& o, const char* key, const std::string& fallback = {}) {
    const json::Value* v = o.get(key);
    return v && v->type == json::Value::Type::String ? v->text : fallback;
}
std::optional<std::string> getOptString(const json::Value& o, const char* key) {
    const json::Value* v = o.get(key);
    if (!v || v->isNull()) return std::nullopt;
    return v->text;
}
int64_t getLong(const json::Value& o, const char* key, int64_t fallback = 0) {
    const json::Value* v = o.get(key);
    if (!v || v->type != json::Value::Type::Number) return fallback;
    try {
        return std::stoll(v->text);
    } catch (...) {
        return fallback;
    }
}
std::optional<int64_t> getOptLong(const json::Value& o, const char* key) {
    const json::Value* v = o.get(key);
    if (!v || v->type != json::Value::Type::Number) return std::nullopt;
    return getLong(o, key);
}
float getFloat(const json::Value& o, const char* key, float fallback = 0) {
    const json::Value* v = o.get(key);
    if (!v || v->type != json::Value::Type::Number) return fallback;
    return v->floatOrNull().value_or(fallback);
}
std::optional<float> getOptFloat(const json::Value& o, const char* key) {
    const json::Value* v = o.get(key);
    if (!v || v->type != json::Value::Type::Number) return std::nullopt;
    return v->floatOrNull();
}
bool getBool(const json::Value& o, const char* key, bool fallback = false) {
    const json::Value* v = o.get(key);
    return v && v->type == json::Value::Type::Bool ? v->text == "true" : fallback;
}

std::vector<DirEntry> list(IFileSystem& fs, const std::string& path) {
    std::vector<DirEntry> entries;
    fs.listDir(
        path.c_str(),
        [](const DirEntry& e, void* user) {
            static_cast<std::vector<DirEntry>*>(user)->push_back(e);
            return true;
        },
        &entries);
    return entries;
}

std::string lastSegment(const std::string& path) {
    std::string p = path;
    while (!p.empty() && (p.back() == '/' || p.back() == '\\')) p.pop_back();
    const size_t slash = p.find_last_of("/\\");
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

} // namespace

// --- BeatmapInfo -------------------------------------------------------------------------------

const std::string& BeatmapInfo::titleText(bool forceRomanized) const {
    if (forceRomanized) return title;
    return titleUnicode.find_first_not_of(" \t\r\n") == std::string::npos ? title : titleUnicode;
}

const std::string& BeatmapInfo::artistText(bool forceRomanized) const {
    if (forceRomanized) return artist;
    return artistUnicode.find_first_not_of(" \t\r\n") == std::string::npos ? artist : artistUnicode;
}

bool MetadataDisplay::forceRomanized = true;  // the app sets the user's setting at start-up
std::function<bool(const std::string&)> MetadataDisplay::canDisplay;

const std::string& BeatmapInfo::titleText() const {
    const std::string& t = titleText(MetadataDisplay::forceRomanized);
    return MetadataDisplay::canDisplay && !MetadataDisplay::canDisplay(t) ? title : t;
}

const std::string& BeatmapInfo::artistText() const {
    const std::string& a = artistText(MetadataDisplay::forceRomanized);
    return MetadataDisplay::canDisplay && !MetadataDisplay::canDisplay(a) ? artist : a;
}

std::string BeatmapInfo::fullBeatmapsetName() const {
    std::string s;
    if (setId && *setId != -1) s += std::to_string(*setId) + " ";
    s += artist.empty() ? "Unknown Artist" : artist;
    s += " - ";
    s += title.empty() ? "Unknown Title" : title;
    return s;
}

std::string BeatmapInfo::fullBeatmapName() const {
    std::string s = artist.empty() ? "Unknown Artist" : artist;
    s += " - ";
    s += title.empty() ? "Unknown Title" : title;
    s += " (";
    s += creator.empty() ? "Unknown Creator" : creator;
    s += ") [";
    s += version.empty() ? "Unknown Version" : version;
    s += "]";
    return s;
}

void BeatmapInfo::apply(const Beatmap& beatmap) {
    md5 = beatmap.md5;
    audioFilename = beatmap.general.audioFilename;
    backgroundFilename = beatmap.events.backgroundFilename;
    title = beatmap.metadata.title;
    titleUnicode = beatmap.metadata.titleUnicode;
    artist = beatmap.metadata.artist;
    artistUnicode = beatmap.metadata.artistUnicode;
    creator = beatmap.metadata.creator;
    version = beatmap.metadata.version;
    tags = beatmap.metadata.tags;
    source = beatmap.metadata.source;
    approachRate = beatmap.difficulty.ar();
    overallDifficulty = beatmap.difficulty.od;
    circleSize = beatmap.difficulty.gameplayCS;
    hpDrainRate = beatmap.difficulty.hp;
    length = beatmap.duration();
    previewTime = beatmap.general.previewTime;
    hitCircleCount = beatmap.hitObjects.circleCount();
    sliderCount = beatmap.hitObjects.sliderCount();
    spinnerCount = beatmap.hitObjects.spinnerCount();
    maxCombo = beatmap.maxCombo();
    epilepsyWarning = beatmap.general.epilepsyWarning;

    // BPM summary: min, max, and the BPM held longest up to the last object.
    float minBpm = std::numeric_limits<float>::max(), maxBpm = 0, overall = 0;
    double overallDuration = 0;
    const auto& timing = beatmap.controlPoints.timing.controlPoints;
    const double lastTime = !beatmap.hitObjects.empty() ? beatmap.hitObjects.objects.back()->endTime()
                            : !timing.empty()         ? timing.back().time
                                                      : 0.0;
    for (size_t i = 0; i < timing.size(); ++i) {
        const auto& t = timing[i];
        const float bpm = static_cast<float>(t.bpm);
        minBpm = minBpm != std::numeric_limits<float>::max() ? std::min(minBpm, bpm) : bpm;
        maxBpm = maxBpm != 0 ? std::max(maxBpm, bpm) : bpm;
        if (t.time > lastTime) {
            if (overall == 0) {
                overall = bpm;
                overallDuration = 0;
            }
            continue;
        }
        // osu!stable forced the first control point to start at 0.
        const double current = i == 0 ? 0.0 : t.time;
        const double next = i == timing.size() - 1 ? lastTime : timing[i + 1].time;
        const double duration = next - current;
        if (overall == 0 || overallDuration < duration) {
            overall = bpm;
            overallDuration = duration;
        }
    }
    if (overall == 0) overall = 60;
    bpmMin = minBpm;
    bpmMax = maxBpm;
    mostCommonBPM = overall;
}

BeatmapInfo makeBeatmapInfo(const Beatmap& beatmap, int64_t dateImported) {
    BeatmapInfo b;
    b.md5 = beatmap.md5;
    b.id = beatmap.metadata.beatmapId;
    const std::string path = beatmap.filePath;
    b.filename = lastSegment(path);
    b.setDirectory = lastSegment(beatmap.beatmapsetPath());
    b.setId = beatmap.metadata.beatmapSetId;
    b.dateImported = dateImported;
    b.apply(beatmap);
    return b;
}

json::Value BeatmapInfo::toJson() const {
    json::Value o = json::Value::object();
    o.set("filename", str(filename));
    o.set("md5", str(md5));
    o.set("id", id ? num(*id) : json::Value::null());
    o.set("audioFilename", str(audioFilename));
    o.set("backgroundFilename", backgroundFilename ? str(*backgroundFilename) : json::Value::null());
    o.set("status", status ? num(static_cast<int64_t>(*status)) : json::Value::null());
    o.set("setDirectory", str(setDirectory));
    o.set("setId", setId ? num(static_cast<int64_t>(*setId)) : json::Value::null());
    o.set("title", str(title));
    o.set("titleUnicode", str(titleUnicode));
    o.set("artist", str(artist));
    o.set("artistUnicode", str(artistUnicode));
    o.set("creator", str(creator));
    o.set("version", str(version));
    o.set("tags", str(tags));
    o.set("source", str(source));
    o.set("dateImported", num(dateImported));
    o.set("approachRate", num(approachRate));
    o.set("overallDifficulty", num(overallDifficulty));
    o.set("circleSize", num(circleSize));
    o.set("hpDrainRate", num(hpDrainRate));
    o.set("droidStarRating", droidStarRating ? num(*droidStarRating) : json::Value::null());
    o.set("standardStarRating", standardStarRating ? num(*standardStarRating) : json::Value::null());
    o.set("bpmMax", num(bpmMax));
    o.set("bpmMin", num(bpmMin));
    o.set("mostCommonBPM", num(mostCommonBPM));
    o.set("length", num(length));
    o.set("previewTime", num(static_cast<int64_t>(previewTime)));
    o.set("hitCircleCount", num(static_cast<int64_t>(hitCircleCount)));
    o.set("spinnerCount", num(static_cast<int64_t>(spinnerCount)));
    o.set("sliderCount", num(static_cast<int64_t>(sliderCount)));
    o.set("maxCombo", num(static_cast<int64_t>(maxCombo)));
    o.set("epilepsyWarning", json::Value::boolean(epilepsyWarning));
    return o;
}

BeatmapInfo BeatmapInfo::fromJson(const json::Value& o) {
    BeatmapInfo b;
    b.filename = getString(o, "filename");
    b.md5 = getString(o, "md5");
    b.id = getOptLong(o, "id");
    b.audioFilename = getString(o, "audioFilename");
    b.backgroundFilename = getOptString(o, "backgroundFilename");
    if (auto v = getOptLong(o, "status")) b.status = static_cast<int>(*v);
    b.setDirectory = getString(o, "setDirectory");
    if (auto v = getOptLong(o, "setId")) b.setId = static_cast<int>(*v);
    b.title = getString(o, "title");
    b.titleUnicode = getString(o, "titleUnicode");
    b.artist = getString(o, "artist");
    b.artistUnicode = getString(o, "artistUnicode");
    b.creator = getString(o, "creator");
    b.version = getString(o, "version");
    b.tags = getString(o, "tags");
    b.source = getString(o, "source");
    b.dateImported = getLong(o, "dateImported");
    b.approachRate = getFloat(o, "approachRate");
    b.overallDifficulty = getFloat(o, "overallDifficulty");
    b.circleSize = getFloat(o, "circleSize");
    b.hpDrainRate = getFloat(o, "hpDrainRate");
    b.droidStarRating = getOptFloat(o, "droidStarRating");
    b.standardStarRating = getOptFloat(o, "standardStarRating");
    b.bpmMax = getFloat(o, "bpmMax");
    b.bpmMin = getFloat(o, "bpmMin");
    b.mostCommonBPM = getFloat(o, "mostCommonBPM");
    b.length = getLong(o, "length");
    b.previewTime = static_cast<int>(getLong(o, "previewTime", -1));
    b.hitCircleCount = static_cast<int>(getLong(o, "hitCircleCount"));
    b.spinnerCount = static_cast<int>(getLong(o, "spinnerCount"));
    b.sliderCount = static_cast<int>(getLong(o, "sliderCount"));
    b.maxCombo = static_cast<int>(getLong(o, "maxCombo"));
    b.epilepsyWarning = getBool(o, "epilepsyWarning");
    return b;
}

// --- BeatmapLibrary --------------------------------------------------------------------------

bool BeatmapLibrary::load(IFileSystem& fs, const std::string& path) {
    beatmaps_.clear();
    auto bytes = readWholeFile(fs, path.c_str());
    if (!bytes) return false;
    try {
        const json::Value root = json::parse(std::string(bytes->begin(), bytes->end()));
        const json::Value* list = root.get("beatmaps");
        if (!list || !list->isArray()) return false;
        for (const json::Value& v : list->items)
            if (v.isObject()) beatmaps_.push_back(BeatmapInfo::fromJson(v));
    } catch (const std::exception&) {
        beatmaps_.clear();
        return false;
    }
    return true;
}

bool BeatmapLibrary::save(IFileSystem& fs, const std::string& path) const {
    json::Value root = json::Value::object();
    root.set("version", num(static_cast<int64_t>(1)));
    json::Value list = json::Value::array();
    list.items.reserve(beatmaps_.size());
    for (const BeatmapInfo& b : beatmaps_) list.items.push_back(b.toJson());
    root.set("beatmaps", std::move(list));
    const std::string text = json::write(root);
    // Write a temporary file, then rename, so a crash never leaves a truncated index.
    const std::string tmp = path + ".tmp";
    if (writeWholeFile(fs, tmp.c_str(), std::vector<uint8_t>(text.begin(), text.end())) != Status::Ok) return false;
    fs.remove(path.c_str());
    return fs.rename(tmp.c_str(), path.c_str()) == Status::Ok;
}

bool BeatmapLibrary::isSetImported(const std::string& directory) const {
    return std::any_of(beatmaps_.begin(), beatmaps_.end(), [&](const BeatmapInfo& b) { return b.setDirectory == directory; });
}

int BeatmapLibrary::scan(IFileSystem& fs, int64_t now, const std::set<std::string>& forceUpdateDirectories,
                         const std::function<void(const std::string& directory)>& progress) {
    fs.makeDirs(songsDir_.c_str());
    std::vector<std::string> present;
    std::vector<BeatmapInfo> pending;
    for (const DirEntry& e : list(fs, songsDir_)) {
        if (!e.isDir) continue;
        const std::string directory = e.name;
        present.push_back(directory);
        const bool forced = forceUpdateDirectories.count(directory) != 0;
        if (!forced && isSetImported(directory)) continue;
        if (progress) progress(directory);
        if (forced) beatmaps_.erase(std::remove_if(beatmaps_.begin(), beatmaps_.end(),
                                                   [&](const BeatmapInfo& b) { return b.setDirectory == directory; }),
                                    beatmaps_.end());
        // scanBeatmapSetFolder: every *.osu file that parses.
        const std::string setDir = songsDir_ + directory;
        for (const DirEntry& f : list(fs, setDir)) {
            const std::string name = f.name;
            if (f.isDir || name.size() < 4 || name.compare(name.size() - 4, 4, ".osu") != 0) continue;
            try {
                auto beatmap = BeatmapParser(native(setDir + "/" + name)).parse(true);
                if (!beatmap) continue;
                BeatmapInfo info = makeBeatmapInfo(*beatmap, now);
                info.setDirectory = directory;  // the folder name, not the resolved native path
                info.filename = name;
                pending.push_back(std::move(info));
            } catch (const std::exception&) {
                // Unparseable files are skipped (upstream logs them).
            }
        }
    }
    const int added = static_cast<int>(pending.size());
    for (BeatmapInfo& b : pending) beatmaps_.push_back(std::move(b));

    // Sets whose folders disappeared leave the library.
    beatmaps_.erase(std::remove_if(beatmaps_.begin(), beatmaps_.end(),
                                   [&](const BeatmapInfo& b) {
                                       return std::find(present.begin(), present.end(), b.setDirectory) == present.end();
                                   }),
                    beatmaps_.end());
    return added;
}

std::vector<BeatmapSetInfo> BeatmapLibrary::sets() const {
    std::vector<BeatmapSetInfo> out;
    for (size_t i = 0; i < beatmaps_.size(); ++i) {
        const BeatmapInfo& b = beatmaps_[i];
        auto it = std::find_if(out.begin(), out.end(), [&](const BeatmapSetInfo& s) { return s.directory == b.setDirectory; });
        if (it == out.end()) {
            out.push_back(BeatmapSetInfo{b.setId, b.setDirectory, {}});
            it = out.end() - 1;
        }
        it->beatmaps.push_back(i);
    }
    return out;
}

const BeatmapInfo* BeatmapLibrary::findByMd5(const std::string& md5) const {
    for (const BeatmapInfo& b : beatmaps_)
        if (b.md5 == md5) return &b;
    return nullptr;
}

void BeatmapLibrary::deleteSet(IFileSystem& fs, const std::string& directory) {
    (void)fs;  // the files are removed by content::removeRecursive in the caller
    beatmaps_.erase(std::remove_if(beatmaps_.begin(), beatmaps_.end(),
                                   [&](const BeatmapInfo& b) { return b.setDirectory == directory; }),
                    beatmaps_.end());
}

bool BeatmapLibrary::calculateDifficulty(BeatmapInfo& b) const {
    try {
        auto beatmap = BeatmapParser(native(beatmapPath(b)), b.md5).parse(true);
        if (!beatmap) throw std::runtime_error("parse failed");
        const std::string directory = b.setDirectory, filename = b.filename;
        b.apply(*beatmap);
        b.setDirectory = directory;
        b.filename = filename;
        if (!b.droidStarRating) b.droidStarRating = static_cast<float>(DroidDifficultyCalculator().calculate(*beatmap).starRating);
        if (!b.standardStarRating)
            b.standardStarRating = static_cast<float>(StandardDifficultyCalculator().calculate(*beatmap).starRating);
        return true;
    } catch (const std::exception&) {
        b.droidStarRating = 0.f;
        b.standardStarRating = 0.f;
        return false;
    }
}

} // namespace odv::data
