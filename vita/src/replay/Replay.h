#pragma once
// Port of ru.nsu.ccfit.zuev.osu.scoring.Replay: recording, saving and loading
// .odr replays (format versions 0-9, writing version 9), and
// populateStatistics.
//
// File layout: a ZIP holding one entry, "data", which is a Java serialization
// stream: ReplayVersion object, beatmapset name, beatmap name, MD5, the score
// (version >= 3), the cursor movements, then per-object results.
//
// Differences from the Java class:
//  - Works on byte buffers; file I/O goes through the platform layer.
//  - Cursor positions stay in the file's coordinate space (osu!droid "track"
//    coordinates, already flipped for Hard Rock) after loading. Java converts
//    them to screen coordinates while loading; here the playback layer does it
//    with trackToRealCoords below, so loading does not depend on the screen
//    resolution. Version <= 1 replays are converted from their old 1024x600
//    space into track coordinates while loading.
//  - load() throws ReplayError instead of returning false and showing a toast.
//  - If the caller did not call setObjectCount() before load(), the object
//    count stored in the file is used (Java would fail with a null array).
//  - Loading gameplay data from a version < 3 replay (no score) assumes no mods;
//    Java fails with a NullPointerException there.

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "scoring/StatisticV2.h"

namespace odv {

class Beatmap;

struct ReplayError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class TouchType : uint8_t { Down = 0, Move = 1, Up = 2 };
enum class ResultType : int8_t { Hit300 = 4, Hit100 = 3, Hit50 = 2, Miss = 1 };

struct ReplayMovement {
    int32_t time = 0;
    float x = 0, y = 0;
    TouchType touchType = TouchType::Down;  // the raw 2-bit id; 3 can occur in damaged files
};

// Replay.MoveArray: a growable array with the same capacity rules as Java
// (reallocation by 3/2, redundant MOVE points overwritten in place).
class MoveArray {
public:
    explicit MoveArray(int startSize = 0);

    std::vector<ReplayMovement> movements;  // movements.size() == allocated
    int size = 0;
    int allocated = 0;

    void reallocate(int newSize);
    bool checkNewPoint(float px, float py) const;
    // Returns true when the point replaced the previous (redundant) one.
    bool pushBack(int32_t time, float x, float y, TouchType touchType);
    void pushBackUp(int32_t time);

    const ReplayMovement& operator[](int i) const { return movements[i]; }
};

struct ReplayObjectData {
    int16_t accuracy = 0;
    std::vector<bool> tickSet;  // empty = null
    int8_t result = 0;

    bool tick(size_t i) const { return i < tickSet.size() && tickSet[i]; }  // BitSet.get
};

class Replay {
public:
    static constexpr int MAX_RESERVED_MOVEMENT_CAPACITY = 1 << 18;
    static constexpr int CURSOR_COUNT = 10;  // GameScene.CursorCount
    static constexpr int VERSION = 9;        // Replay.ReplayVersion.version
    static constexpr const char* VERSION_CLASS = "ru.nsu.ccfit.zuev.osu.scoring.Replay$ReplayVersion";
    static constexpr int64_t VERSION_SERIAL_UID = 4643121693566795335LL;

    explicit Replay(bool allocateMoves = false);

    void reserveMovementCapacity(float durationSeconds);
    void setBeatmap(std::string beatmapsetName, std::string beatmapName, std::string md5);
    void setObjectCount(int count);
    void addObjectResult(int id, int16_t accuracy, std::vector<bool> ticks);
    void addObjectScore(int id, ResultType score);

    // Positions are track coordinates (cursor trackPosition in GameScene).
    void addPress(int32_t timeMs, float x, float y, int pid);
    void addMove(int32_t timeMs, float x, float y, int pid);
    void addUp(int32_t timeMs, int pid);

    // The .odr file. Requires `stat`.
    std::vector<uint8_t> save() const;
    // Throws ReplayError (or the zip/serialization errors it wraps) when the file is corrupted.
    void load(const std::vector<uint8_t>& file, const std::string& replayFilename, bool withGameplayData);

    // Replay.populateStatistics: slider nested hit counts from per-object data.
    void populateStatistics(const Beatmap& beatmap, StatisticV2& stat) const;

    std::vector<MoveArray> cursorMoves;
    std::vector<int> cursorIndex;
    std::vector<int> lastMoveIndex;
    std::vector<ReplayObjectData> objectData;
    bool hasObjectData = false;  // Java: objectData != null
    int replayVersion = 0;
    std::optional<StatisticV2> stat;
    std::string md5;
    std::string beatmapName;
    std::string beatmapsetName;
    int pointsSkipped = 0;
};

// Coordinate conversions from ru.nsu.ccfit.zuev.osu.Utils / Constants, for a
// screen of resWidth x resHeight (Config.RES_WIDTH/RES_HEIGHT).
struct ReplayPoint {
    float x, y;
};
ReplayPoint trackToRealCoords(ReplayPoint track, int resWidth, int resHeight, bool flipVertically);
ReplayPoint realToTrackCoords(ReplayPoint real, float width, float height, bool isOld, bool hardRock, int resHeight);

} // namespace odv
