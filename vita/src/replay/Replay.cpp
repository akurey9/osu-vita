#include "replay/Replay.h"

#include <algorithm>
#include <cmath>

#include "beatmaps/Beatmap.h"
#include "beatmaps/HitObject.h"
#include "mods/ModEffects.h"
#include "mods/ModSettings.h"
#include "utils/JavaSerialization.h"
#include "utils/Zip.h"

namespace odv {

// ---------------------------------------------------------------------------
// MoveArray
// ---------------------------------------------------------------------------

MoveArray::MoveArray(int startSize) : movements(std::max(0, startSize)), allocated(std::max(0, startSize)) {}

void MoveArray::reallocate(int newSize) {
    if (newSize <= allocated) return;
    movements.resize(newSize);
    allocated = newSize;
}

bool MoveArray::checkNewPoint(float px, float py) const {
    if (size < 2) return false;
    const ReplayMovement& minusTwo = movements[size - 2];
    const ReplayMovement& previous = movements[size - 1];
    const float tx = (px + minusTwo.x) * 0.5f;
    const float ty = (py + minusTwo.y) * 0.5f;
    const float dx = previous.x - tx;
    const float dy = previous.y - ty;
    return dx * dx + dy * dy <= 25;
}

bool MoveArray::pushBack(int32_t time, float x, float y, TouchType touchType) {
    ReplayMovement* movement;
    bool replaced = false;
    if (touchType == TouchType::Move && checkNewPoint(x, y)) {
        // The previous point is redundant and gets replaced in place.
        movement = &movements[size - 1];
        replaced = true;
    } else {
        // Java grows by 3/2 when size + 1 >= allocated; the max() keeps tiny
        // arrays (where 3/2 of the capacity rounds down to itself) growing.
        if (size + 1 >= allocated) reallocate(std::max(allocated * 3 / 2, size + 2));
        movement = &movements[size++];
    }
    movement->time = time;
    movement->x = x;
    movement->y = y;
    movement->touchType = touchType;
    return replaced;
}

void MoveArray::pushBackUp(int32_t time) {
    if (size >= allocated) reallocate(std::max(allocated * 3 / 2, size + 1));
    movements[size] = ReplayMovement{time, 0.f, 0.f, TouchType::Up};
    size++;
}

// ---------------------------------------------------------------------------
// Replay
// ---------------------------------------------------------------------------

Replay::Replay(bool allocateMoves) {
    if (allocateMoves) {
        cursorMoves.emplace_back(200);
        cursorMoves.emplace_back(50);
        for (int i = 2; i < CURSOR_COUNT; ++i) cursorMoves.emplace_back(15);
    }
    cursorIndex.assign(CURSOR_COUNT, 0);
    lastMoveIndex.assign(CURSOR_COUNT, -1);
}

void Replay::reserveMovementCapacity(float durationSeconds) {
    // Rough lower bounds of recorded points per second after redundant points are skipped.
    const int pointsPerSecond[] = {60, 20};
    for (size_t i = 0; i < 2 && i < cursorMoves.size(); ++i) {
        // (long) Math.ceil(Math.max(0, durationSeconds) * pointsPerSecond[i]), float math then widened.
        const float product = std::max(0.f, durationSeconds) * static_cast<float>(pointsPerSecond[i]);
        const double c = std::ceil(static_cast<double>(product));
        const int64_t capacity = c >= 9.2e18 ? INT64_MAX : static_cast<int64_t>(c);
        cursorMoves[i].reallocate(static_cast<int>(std::min<int64_t>(capacity, MAX_RESERVED_MOVEMENT_CAPACITY)));
    }
}

void Replay::setBeatmap(std::string setName, std::string name, std::string hash) {
    beatmapsetName = std::move(setName);
    beatmapName = std::move(name);
    md5 = std::move(hash);
}

void Replay::setObjectCount(int count) {
    objectData.assign(std::max(0, count), ReplayObjectData{});
    hasObjectData = true;
}

void Replay::addObjectResult(int id, int16_t accuracy, std::vector<bool> ticks) {
    if (id < 0 || !hasObjectData || id >= static_cast<int>(objectData.size())) return;
    objectData[id].accuracy = accuracy;
    objectData[id].tickSet = std::move(ticks);
}

void Replay::addObjectScore(int id, ResultType score) {
    if (id < 0 || !hasObjectData || id >= static_cast<int>(objectData.size())) return;
    objectData[id].result = static_cast<int8_t>(score);
}

void Replay::addPress(int32_t timeMs, float x, float y, int pid) {
    if (pid < 0 || pid >= static_cast<int>(cursorMoves.size())) return;
    if (cursorMoves[pid].pushBack(timeMs, x, y, TouchType::Down)) pointsSkipped++;
}

void Replay::addMove(int32_t timeMs, float x, float y, int pid) {
    if (pid < 0 || pid >= static_cast<int>(cursorMoves.size())) return;
    if (cursorMoves[pid].pushBack(timeMs, x, y, TouchType::Move)) pointsSkipped++;
}

void Replay::addUp(int32_t timeMs, int pid) {
    if (pid < 0 || pid >= static_cast<int>(cursorMoves.size())) return;
    cursorMoves[pid].pushBackUp(timeMs);
}

std::vector<uint8_t> Replay::save() const {
    if (!stat) throw ReplayError("Replay::save requires a statistic");

    javaser::Writer os;
    os.writeIntObject(VERSION_CLASS, VERSION_SERIAL_UID, {{"version", VERSION}});
    os.writeString(beatmapsetName);
    os.writeString(beatmapName);
    os.writeString(md5);

    StatisticV2 s = *stat;  // getScoreMaxCombo folds the current combo in
    os.writeLong(s.time);
    os.writeInt(s.hit300k());
    os.writeInt(s.hit300());
    os.writeInt(s.hit100k());
    os.writeInt(s.hit100());
    os.writeInt(s.hit50());
    os.writeInt(s.misses());
    os.writeLong(s.getTotalScore());
    os.writeInt(s.getScoreMaxCombo());
    os.writeString(s.playerName);
    os.writeString(mod_settings::serialize(s.mods));

    os.writeInt(static_cast<int32_t>(cursorMoves.size()));
    for (const MoveArray& move : cursorMoves) {
        os.writeInt(move.size);
        for (int i = 0; i < move.size; ++i) {
            const ReplayMovement& m = move.movements[i];
            // (time << 2) + id, Java int arithmetic.
            os.writeInt(static_cast<int32_t>((static_cast<uint32_t>(m.time) << 2) + static_cast<uint32_t>(m.touchType)));
            if (m.touchType != TouchType::Up) {
                os.writeFloat(m.x);
                os.writeFloat(m.y);
            }
        }
    }

    os.writeInt(static_cast<int32_t>(objectData.size()));
    for (const ReplayObjectData& data : objectData) {
        os.writeShort(data.accuracy);

        // BitSet.length(): highest set bit + 1.
        size_t length = 0;
        for (size_t i = data.tickSet.size(); i > 0; --i) {
            if (data.tickSet[i - 1]) {
                length = i;
                break;
            }
        }
        if (length == 0) {
            os.writeByte(0);
        } else {
            std::vector<uint8_t> bytes((length + 7) / 8, 0);
            for (size_t i = 0; i < length; ++i)
                if (data.tickSet[i]) bytes[bytes.size() - i / 8 - 1] |= static_cast<uint8_t>(1 << (i % 8));
            os.writeByte(static_cast<int8_t>(bytes.size()));  // (byte) cast, as Java
            os.write(bytes.data(), bytes.size());
        }
        os.writeByte(data.result);
    }

    return zip::writeSingleEntry("data", os.finish());
}

namespace {

// Enum constant names reachable from a deserialized object (the GameMod values
// inside EnumSet$SerializationProxy.elements).
void collectEnumNames(const javaser::ObjectPtr& o, std::vector<std::string>& names, int depth = 0) {
    if (!o || depth > 16) return;
    switch (o->kind) {
        case javaser::Object::Kind::Enum: names.push_back(o->str); break;
        case javaser::Object::Kind::Array:
            for (const auto& e : o->elements) collectEnumNames(e.obj, names, depth + 1);
            break;
        case javaser::Object::Kind::Instance:
            for (const auto& f : o->fields) collectEnumNames(f.second.obj, names, depth + 1);
            break;
        default: break;
    }
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

void Replay::load(const std::vector<uint8_t>& file, const std::string& replayFilename, bool withGameplayData) {
    const zip::Entry entry = zip::readFirstEntry(file);
    javaser::Reader os(entry.data);

    cursorMoves.clear();
    int version = 0;

    javaser::ObjectPtr first = os.readObject();
    if (!first) throw ReplayError("replay starts with null");
    std::string setName;
    if (first->kind == javaser::Object::Kind::Instance && first->desc && endsWith(first->desc->name, "Replay$ReplayVersion")) {
        const javaser::Value* v = first->field("version");
        if (!v) throw ReplayError("ReplayVersion without a version field");
        version = static_cast<int>(v->i);
        replayVersion = version;
        setName = os.readString();
    } else if (first->kind == javaser::Object::Kind::String) {
        setName = first->str;
    } else {
        throw ReplayError("unexpected first object in replay");
    }
    beatmapsetName = setName;
    beatmapName = os.readString();
    md5 = os.readString();

    if (version >= 3) {
        StatisticV2 s;
        s.replayFilename = replayFilename;
        s.beatmapMD5 = md5;
        s.time = os.readLong();
        s.setHit300k(os.readInt());
        s.setHit300(os.readInt());
        s.setHit100k(os.readInt());
        s.setHit100(os.readInt());
        s.setHit50(os.readInt());
        s.setMisses(os.readInt());

        if (version >= 9) s.setTotalScore(os.readLong());
        else if (version == 8) s.setTotalScore(os.readInt());
        else s.setForcedScore(os.readInt());

        s.setScoreMaxCombo(os.readInt());

        if (version < 6) {
            os.readFloat();    // accuracy, derived from hit results since v6
            os.readBoolean();  // perfect
        }

        s.playerName = os.readString();

        if (version >= 7) {
            s.mods = mod_settings::deserialize(os.readString());
        } else {
            std::vector<std::string> names;
            collectEnumNames(os.readObject(), names);
            std::vector<legacy_mods::GameMod> gameMods;
            for (const auto& n : names) {
                auto g = legacy_mods::gameModFromName(n);
                if (!g) throw ReplayError("unknown legacy mod " + n);
                gameMods.push_back(*g);
            }
            const std::string extra = version >= 4 ? os.readString() : "";
            s.mods = legacy_mods::convert(gameMods, extra);
            s.mods.add(Mod::make(ModId::ReplayV6));
        }
        stat = std::move(s);
    }

    if (!withGameplayData) return;

    const bool hardRock = stat && stat->mods.has(ModId::HardRock);
    const int32_t cursorCount = os.readInt();
    if (cursorCount < 0 || cursorCount > 1024) throw ReplayError("invalid cursor count");
    cursorIndex.assign(cursorCount, 0);
    lastMoveIndex.assign(cursorCount, -1);

    for (int c = 0; c < cursorCount; ++c) {
        const int32_t size = os.readInt();
        if (size < 0 || static_cast<size_t>(size) > entry.data.size()) throw ReplayError("invalid movement count");
        MoveArray array(size);
        array.size = size;
        for (int i = 0; i < size; ++i) {
            ReplayMovement& m = array.movements[i];
            const int32_t packed = os.readInt();
            m.touchType = static_cast<TouchType>(packed & 3);
            m.time = packed >> 2;  // arithmetic shift, as Java's >>=
            if (m.touchType != TouchType::Up) {
                float x = version < 5 ? static_cast<float>(os.readShort()) : os.readFloat();
                float y = version < 5 ? static_cast<float>(os.readShort()) : os.readFloat();
                // Config.getTextureQuality() is 1.
                if (version <= 1) {
                    // Old replays stored 1024x600 screen positions.
                    const ReplayPoint p = realToTrackCoords({x, y}, 1024, 600, true, hardRock, 600);
                    x = p.x;
                    y = p.y;
                }
                m.x = x;
                m.y = y;
            }
        }
        cursorMoves.push_back(std::move(array));
    }

    const int32_t storedCount = os.readInt();
    if (!hasObjectData) {
        if (storedCount < 0 || static_cast<size_t>(storedCount) > entry.data.size()) throw ReplayError("invalid object count");
        objectData.assign(storedCount, ReplayObjectData{});
        hasObjectData = true;
    }

    for (auto& data : objectData) {
        data = ReplayObjectData{};
        data.accuracy = os.readShort();
        const int len = os.readByte();  // signed, as Java
        if (len > 0) {
            std::vector<uint8_t> bytes(len);
            os.readFully(bytes.data(), bytes.size());
            data.tickSet.assign(static_cast<size_t>(len) * 8, false);
            for (int j = 0; j < len * 8; ++j) data.tickSet[j] = (bytes[len - j / 8 - 1] & (1 << (j % 8))) != 0;
        }
        if (version >= 1) data.result = os.readByte();
    }
}

void Replay::populateStatistics(const Beatmap& beatmap, StatisticV2& s) const {
    const auto& objects = beatmap.hitObjects.objects;
    // A replay that is potentially malformed or failed to load.
    if (!hasObjectData || objects.size() != objectData.size()) return;

    s.sliderHeadHits = 0;
    s.sliderTickHits = 0;
    s.sliderRepeatHits = 0;
    s.sliderEndHits = 0;

    BeatmapDifficulty difficulty = beatmap.difficulty;
    mod_effects::applyMods(difficulty, GameMode::Droid, s.mods);

    const HitWindow hitWindow =
        HitWindow::make(s.mods.has(ModId::Precise) ? HitWindow::Type::PreciseDroid : HitWindow::Type::Droid, difficulty.od);
    const double mehWindow = hitWindow.mehWindow();

    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i]->kind() != HitObjectKind::Slider) continue;
        const auto& slider = static_cast<const Slider&>(*objects[i]);
        const auto& nested = slider.nestedHitObjects();
        const ReplayObjectData& data = objectData[i];

        // Miss: every nested object was missed.
        if (data.result == static_cast<int8_t>(ResultType::Miss)) continue;

        // Great: every nested object was hit.
        if (data.result == static_cast<int8_t>(ResultType::Hit300)) {
            s.sliderHeadHits++;
            s.sliderEndHits++;
            for (size_t j = 1; j + 1 < nested.size(); ++j) {
                switch (nested[j]->kind()) {
                    case HitObjectKind::SliderHead: s.sliderHeadHits++; break;
                    case HitObjectKind::SliderTick: s.sliderTickHits++; break;
                    case HitObjectKind::SliderRepeat: s.sliderRepeatHits++; break;
                    default: s.sliderEndHits++; break;
                }
            }
            continue;
        }

        // Other results: judge each nested object. The head's result is stored
        // as its hit offset (GameplaySlider.onSliderHeadHit logic).
        const short accuracy = data.accuracy;
        const double sliderDuration = slider.duration();

        if (replayVersion >= 6 || mehWindow <= sliderDuration) {
            if (-mehWindow <= accuracy && accuracy <= std::min(mehWindow, sliderDuration)) s.sliderHeadHits++;
        } else if (accuracy <= sliderDuration) {
            // Before v6, when the 50 window is longer than the slider, the head
            // counts as not existing unless it was hit before the slider ended.
            s.sliderHeadHits++;
        }

        if (!data.tickSet.empty()) {
            for (size_t j = 1; j < nested.size(); ++j) {
                if (!data.tick(j - 1)) continue;
                switch (nested[j]->kind()) {
                    // UPSTREAM BUG (kept for parity): Replay.java counts a hit
                    // slider tick here as a slider *head* hit
                    // (`stat.addSliderHeadHit()` in the SliderTick branch).
                    case HitObjectKind::SliderTick: s.sliderHeadHits++; break;
                    case HitObjectKind::SliderRepeat: s.sliderRepeatHits++; break;
                    default: s.sliderEndHits++; break;
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Coordinates (Utils.trackToRealCoords / realToTrackCoords, Constants)
// ---------------------------------------------------------------------------

namespace {
constexpr int MAP_WIDTH = 512;
constexpr int MAP_HEIGHT = 384;
constexpr int MAP_ACTUAL_WIDTH_OLD = 820;
constexpr int MAP_ACTUAL_HEIGHT_OLD = 570;
int mapActualHeight(int resHeight) { return static_cast<int>(static_cast<float>(resHeight) * 0.8f); }
int mapActualWidth(int resHeight) { return mapActualHeight(resHeight) / 3 * 4; }
} // namespace

ReplayPoint trackToRealCoords(ReplayPoint p, int resWidth, int resHeight, bool flipVertically) {
    const int maw = mapActualWidth(resHeight);
    const int mah = mapActualHeight(resHeight);
    p.x *= static_cast<float>(maw) / static_cast<float>(MAP_WIDTH);
    p.y *= static_cast<float>(mah) / static_cast<float>(MAP_HEIGHT);
    p.y += static_cast<float>(resHeight - mah) / 2.f;
    p.x += static_cast<float>(resWidth - maw) / 2.f;
    if (flipVertically) {
        p.y -= static_cast<float>(resHeight) / 2.f;
        p.y *= -1;
        p.y += static_cast<float>(resHeight) / 2.f;
    }
    return p;
}

ReplayPoint realToTrackCoords(ReplayPoint p, float width, float height, bool isOld, bool hardRock, int resHeight) {
    if (hardRock) {
        p.y -= height / 2;
        p.y *= -1;
        p.y += height / 2;
    }
    const int aw = isOld ? MAP_ACTUAL_WIDTH_OLD : mapActualWidth(resHeight);
    const int ah = isOld ? MAP_ACTUAL_HEIGHT_OLD : mapActualHeight(resHeight);
    p.y -= (height - static_cast<float>(ah)) / 2.f;
    p.x -= (width - static_cast<float>(aw)) / 2.f;
    p.x *= static_cast<float>(MAP_WIDTH) / static_cast<float>(aw);
    p.y *= static_cast<float>(MAP_HEIGHT) / static_cast<float>(ah);
    return p;
}

} // namespace odv
