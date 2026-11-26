#pragma once
// The local beatmap library: com.osudroid.data.BeatmapInfo /
// BeatmapSetInfo, LibraryManager's scan and DifficultyCalculationManager.
//
// Storage: Android keeps these in Room (SQLite). The Vita stores the same
// columns, with the same names, in a JSON file (paths: library.json), which
// avoids an SQLite dependency; the index is small enough to load whole.
//
// Differences from upstream, on purpose:
//  - the scan parses hit objects (upstream parses without them and lets the
//    difficulty pass fill counts later), so counts and max combo are known at once;
//  - star ratings stay null until requested (calculateDifficulty), instead of
//    a background pass over the whole library.

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "beatmaps/Beatmap.h"
#include "odv/platform/IFileSystem.h"
#include "utils/Json.h"

namespace odv::data {

// Display preferences shared by the scenes that show beatmap metadata.
struct MetadataDisplay {
    static bool forceRomanized;                                // Config.isForceRomanized
    static std::function<bool(const std::string&)> canDisplay;  // whether the UI font can draw a string
};

struct BeatmapInfo {
    std::string filename;  // relative to the set directory
    std::string md5;
    std::optional<int64_t> id;
    std::string audioFilename;
    std::optional<std::string> backgroundFilename;
    std::optional<int> status;
    std::string setDirectory;  // relative to the Songs folder
    std::optional<int> setId;
    std::string title, titleUnicode, artist, artistUnicode, creator, version, tags, source;
    int64_t dateImported = 0;
    float approachRate = 0, overallDifficulty = 0, circleSize = 0, hpDrainRate = 0;
    std::optional<float> droidStarRating, standardStarRating;
    float bpmMax = 0, bpmMin = 0, mostCommonBPM = 0;
    int64_t length = 0;
    int previewTime = -1;
    int hitCircleCount = 0, spinnerCount = 0, sliderCount = 0, maxCombo = 0;
    bool epilepsyWarning = false;

    int totalHitObjectCount() const { return hitCircleCount + sliderCount + spinnerCount; }
    // titleText/artistText with Config.isForceRomanized. Without an argument they follow
    // MetadataDisplay: the setting, and romanized text whenever the UI font cannot draw the Unicode
    // text (the Vita's text atlas has Latin-1 only, so CJK titles would come out blank).
    const std::string& titleText(bool forceRomanized) const;
    const std::string& artistText(bool forceRomanized) const;
    const std::string& titleText() const;
    const std::string& artistText() const;
    bool needsDifficultyCalculation() const { return !droidStarRating || !standardStarRating; }
    std::string fullBeatmapsetName() const;
    std::string fullBeatmapName() const;

    // BeatmapInfo.apply(Beatmap): metadata, difficulty, counts and the BPM summary.
    void apply(const Beatmap& beatmap);

    json::Value toJson() const;
    static BeatmapInfo fromJson(const json::Value& v);
};

// fun BeatmapInfo(data, lastModified, calculateDifficulty = false)
BeatmapInfo makeBeatmapInfo(const Beatmap& beatmap, int64_t dateImported);

struct BeatmapSetInfo {
    std::optional<int> id;
    std::string directory;
    std::vector<size_t> beatmaps;  // indices into BeatmapLibrary::beatmaps()
};

class BeatmapLibrary {
public:
    // `nativePath` maps a library path to one the C++ file APIs open (identity on the Vita;
    // HostFileSystem::resolve in host tests).
    using PathResolver = std::function<std::string(const std::string&)>;
    explicit BeatmapLibrary(std::string songsDir = paths::kSongs, PathResolver nativePath = {})
        : songsDir_(std::move(songsDir)), nativePath_(std::move(nativePath)) {}

    bool load(IFileSystem& fs, const std::string& path);
    bool save(IFileSystem& fs, const std::string& path) const;

    // LibraryManager.scanDirectory: imports set folders not yet in the library (or forced),
    // and drops sets whose folders are gone. Returns the number of beatmaps added.
    // `now` stands in for the folder's lastModified (dateImported), in ms.
    int scan(IFileSystem& fs, int64_t now, const std::set<std::string>& forceUpdateDirectories = {},
             const std::function<void(const std::string& directory)>& progress = {});

    const std::vector<BeatmapInfo>& beatmaps() const { return beatmaps_; }
    BeatmapInfo& beatmap(size_t i) { return beatmaps_[i]; }
    // getBeatmapSetList: sets in first-insertion order, each with its beatmaps.
    std::vector<BeatmapSetInfo> sets() const;
    const BeatmapInfo* findByMd5(const std::string& md5) const;
    bool isSetImported(const std::string& directory) const;
    void deleteSet(IFileSystem& fs, const std::string& directory);

    std::string setPath(const std::string& directory) const { return songsDir_ + directory; }
    std::string beatmapPath(const BeatmapInfo& b) const { return songsDir_ + b.setDirectory + "/" + b.filename; }

    // DifficultyCalculationManager for one beatmap: full parse, apply, both star ratings.
    // Returns false when the file cannot be parsed (ratings become 0, as upstream on error).
    bool calculateDifficulty(BeatmapInfo& b) const;

private:
    std::string songsDir_;
    PathResolver nativePath_;
    std::vector<BeatmapInfo> beatmaps_;

    std::string native(const std::string& path) const { return nativePath_ ? nativePath_(path) : path; }
};

} // namespace odv::data
