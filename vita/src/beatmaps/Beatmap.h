#pragma once
// Ports of com.osudroid.beatmaps.{Beatmap, IBeatmap} and sections.BeatmapHitObjects.
// Mod conversion (Beatmap.convert / createXPlayableBeatmap) and maximum score
// are ported with the mod system.

#include <memory>
#include <string>
#include <vector>

#include "beatmaps/ControlPoints.h"
#include "beatmaps/HitObject.h"
#include "beatmaps/Sections.h"
#include "mods/ModSet.h"

namespace odv {

class BeatmapHitObjects {
public:
    std::vector<std::unique_ptr<HitObject>> objects;

    int circleCount() const { return circleCount_; }
    int sliderCount() const { return sliderCount_; }
    int spinnerCount() const { return spinnerCount_; }
    int sliderRepeatCount = 0;
    int sliderTickCount = 0;

    // Inserts keeping start-time order; equal start times keep parse order.
    HitObject& add(std::unique_ptr<HitObject> obj);
    std::unique_ptr<HitObject> remove(int index);
    void clear();

    size_t size() const { return objects.size(); }
    bool empty() const { return objects.empty(); }
    HitObject& operator[](size_t i) { return *objects[i]; }
    const HitObject& operator[](size_t i) const { return *objects[i]; }

private:
    int circleCount_ = 0;
    int sliderCount_ = 0;
    int spinnerCount_ = 0;

    int findInsertionIndex(double startTime) const;
};

class Beatmap {
public:
    explicit Beatmap(GameMode m) : mode(m) {}
    Beatmap(const Beatmap&) = delete;
    Beatmap& operator=(const Beatmap&) = delete;

    GameMode mode;
    int formatVersion = 14;
    BeatmapGeneral general;
    BeatmapMetadata metadata;
    BeatmapDifficulty difficulty;
    BeatmapEvents events;
    BeatmapColor colors;
    BeatmapControlPoints controlPoints;
    BeatmapHitObjects hitObjects;
    std::string filePath;
    std::string md5;

    int maxCombo() const;
    int duration() const;

    std::string beatmapsetPath() const {
        size_t slash = filePath.find_last_of('/');
        return slash == std::string::npos ? filePath : filePath.substr(0, slash);
    }

    double getOffsetTime(double time) const { return time + (formatVersion < 5 ? 24 : 0); }
    int getOffsetTime(int time) const { return time + (formatVersion < 5 ? 24 : 0); }

    // Port of Beatmap.convert + BeatmapConverter: a fresh copy of the hit
    // objects with defaults re-applied for `mode` and the mods applied.
    // Mods are stateful (time ramps, HD/TC first object), as in Kotlin.
    // Throws std::invalid_argument for ModRandom (not ported yet).
    std::unique_ptr<Beatmap> convert(GameMode mode, const ModSet& mods) const;

    // Beatmap.calculateMaximumScore(mods).
    int64_t calculateMaximumScore(const ModSet& mods) const;
};

} // namespace odv
