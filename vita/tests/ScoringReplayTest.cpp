// StatisticV2, the .odr replay format and its building blocks (DEFLATE/ZIP and
// Java serialization), plus a port of ReplayMoveArrayTest.kt.
//
// The inflate vectors were produced by zlib (Python's zlib module), so the
// decoder is checked against an independent encoder. The legacy replay stream
// is assembled byte by byte from the Java Object Serialization specification.

#include <cfloat>
#include <cstring>
#include <memory>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"
#include "mods/ModSettings.h"
#include "replay/Replay.h"
#include "scoring/StatisticV2.h"
#include "utils/JavaRandom.h"
#include "utils/JavaSerialization.h"
#include "utils/Zip.h"

using namespace odv;

namespace {

const char* kLoveLetter = "YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]";

std::vector<uint8_t> bytesOf(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

const std::string kText = [] {
    const std::string chunk =
        "osu!droid replays are a ZIP holding one Java serialization stream. "
        "The Vita port must read every block type: stored, fixed and dynamic Huffman. "
        "Repetition helps LZ77: droid droid droid droid droid, replay replay replay replay. ";
    return chunk + chunk + chunk;
}();

// zlib level 9, raw deflate: a single dynamic-Huffman block.
const uint8_t kDynamicDeflate[] = {
    0xed, 0x8f, 0x31, 0x0e, 0xc2, 0x30, 0x10, 0x04, 0xbf, 0xb2, 0xf4, 0x51, 0xda, 0x48, 0x79, 0x01, 0x20, 0x0a, 0x84,
    0x10, 0x45, 0xba, 0x23, 0xbe, 0x90, 0x13, 0xb6, 0xcf, 0xb2, 0x9d, 0x08, 0xf3, 0x7a, 0x22, 0xa0, 0x84, 0x0f, 0x20,
    0x9a, 0xdd, 0x6a, 0x47, 0xb3, 0x9a, 0xa6, 0x95, 0x89, 0x2a, 0x06, 0x91, 0x83, 0xa5, 0x92, 0x40, 0x91, 0x41, 0xe8,
    0x36, 0x7b, 0x8c, 0x6a, 0x8d, 0xf8, 0x0b, 0xd4, 0x33, 0xb6, 0x34, 0x13, 0x12, 0x47, 0x21, 0x2b, 0x77, 0xca, 0xa2,
    0x1e, 0x29, 0x47, 0x26, 0x57, 0xe3, 0x38, 0x32, 0x4e, 0x92, 0x09, 0x41, 0x63, 0x86, 0x9b, 0x52, 0x5e, 0x58, 0x64,
    0xc0, 0x33, 0xc7, 0x82, 0xb3, 0xd5, 0xfe, 0x8a, 0x5c, 0x02, 0xb7, 0xcb, 0x42, 0x23, 0x9b, 0x0a, 0x83, 0xdc, 0xd8,
    0x80, 0xbc, 0x81, 0x29, 0x9e, 0x9c, 0xf4, 0x58, 0x4f, 0xc3, 0xe0, 0xc8, 0xd7, 0x38, 0x70, 0xe0, 0x2c, 0x4f, 0xfe,
    0xc8, 0x36, 0x24, 0xec, 0xba, 0xa6, 0x69, 0xf1, 0x52, 0xfc, 0x92, 0xd5, 0xdb, 0xfd, 0x63, 0xd5, 0xd0, 0xff, 0xc5,
    0x1f, 0xb8, 0xf8, 0x00};

// Builds Java serialization streams by hand.
struct StreamBuilder {
    std::vector<uint8_t> out;
    std::vector<uint8_t> block;

    StreamBuilder() { u16(0xACED), u16(5); }
    void u8(uint8_t v) { out.push_back(v); }
    void u16(uint16_t v) { u8(v >> 8), u8(v & 0xFF); }
    void u32(uint32_t v) { u16(v >> 16), u16(v & 0xFFFF); }
    void u64(uint64_t v) { u32(static_cast<uint32_t>(v >> 32)), u32(static_cast<uint32_t>(v)); }
    void utf(const std::string& s) {
        u16(static_cast<uint16_t>(s.size()));
        out.insert(out.end(), s.begin(), s.end());
    }
    void str(const std::string& s) { flush(), u8(0x74), utf(s); }
    void ref(uint32_t handle) { u8(0x71), u32(0x7E0000 + handle); }

    void b8(uint8_t v) { block.push_back(v); }
    void b16(uint16_t v) { b8(v >> 8), b8(v & 0xFF); }
    void b32(uint32_t v) { b16(v >> 16), b16(v & 0xFFFF); }
    void b64(uint64_t v) { b32(static_cast<uint32_t>(v >> 32)), b32(static_cast<uint32_t>(v)); }
    void bFloat(float f) {
        uint32_t bits;
        std::memcpy(&bits, &f, 4);
        b32(bits);
    }
    void flush() {
        if (block.empty()) return;
        u8(0x77), u8(static_cast<uint8_t>(block.size()));
        out.insert(out.end(), block.begin(), block.end());
        block.clear();
    }
};

} // namespace

// --- JavaRandom / StatisticV2 ----------------------------------------------------------

TEST_CASE("JavaRandom matches java.util.Random") {
    JavaRandom r(42);
    CHECK_EQ(-1170105035, r.nextInt());
}

TEST_CASE("StatisticV2: classic score, combo, accuracy, grade, compile") {
    StatisticV2 s;
    s.playerName = "player";
    for (int i = 0; i < 8; ++i) s.registerHit(300, false, false);
    s.registerHit(100, false, false);
    s.registerHit(0, false, false);

    // 300 + 300 * combo / 25 for combos 0..7, then 100 + 100 * 8 / 25; the miss adds nothing.
    CHECK_EQ(int64_t(2868), s.getTotalScore());
    CHECK_EQ(9, s.getScoreMaxCombo());
    CHECK_EQ(0, s.getCombo());
    CHECK_EQ(50.f / 60.f, s.getAccuracy());
    CHECK_EQ(std::string("C"), s.getMark());
    CHECK(s.isScoreValid());
    CHECK_EQ(std::string("[] 2868 9 C 0 8 0 1 0 1 0 0 0 0 0.8333333 0 0 player"), s.compile());
}

TEST_CASE("StatisticV2: grades and the hidden variants") {
    StatisticV2 ss;
    for (int i = 0; i < 10; ++i) ss.registerHit(300, false, false);
    CHECK_EQ(std::string("X"), ss.getMark());
    ss.mods.add(Mod::make(ModId::Hidden));
    CHECK_EQ(std::string("XH"), ss.getMark());

    StatisticV2 s;
    for (int i = 0; i < 95; ++i) s.registerHit(300, false, false);
    for (int i = 0; i < 5; ++i) s.registerHit(100, false, false);
    CHECK_EQ(std::string("S"), s.getMark());
    s.mods.add(Mod::make(ModId::Flashlight));
    CHECK_EQ(std::string("SH"), s.getMark());
}

TEST_CASE("StatisticV2: ScoreV2 SS is exactly one million") {
    StatisticV2 s;
    s.mods.add(Mod::make(ModId::ScoreV2));
    s.beatmapMaxCombo = 10;
    s.beatmapNoteCount = 10;
    for (int i = 0; i < 10; ++i) s.registerHit(300, false, false);
    CHECK_EQ(int64_t(1000000), s.getTotalScore());

    // A spinner bonus (1000) is added on top.
    s.registerHit(1000, false, false);
    CHECK_EQ(int64_t(1001000), s.getTotalScore());
}

TEST_CASE("StatisticV2: HP drain, slider ticks and tamper detection") {
    StatisticV2 s;
    s.healthDrain = 5;
    s.registerHit(0, false, false);  // miss: -(5 + 5) / 100
    CHECK_NEAR(0.9, s.getHp(), 1e-6);
    s.registerHit(30, false, false);  // slider tick: +0.05, combo +1, score +30
    CHECK_NEAR(0.95, s.getHp(), 1e-6);
    CHECK_EQ(1, s.getCombo());
    CHECK_EQ(int64_t(30), s.getTotalScore());
    s.registerHit(0, true, false);  // slider part missed: combo break, not a miss
    CHECK_EQ(0, s.getCombo());
    CHECK_EQ(1, s.misses());

    s.setTotalScore(12345);  // edited without updating the hash
    CHECK(!s.isScoreValid());
    s.registerHit(300, false, false);
    CHECK_EQ(int64_t(12345), s.getTotalScore());
    CHECK(!s.isScoreValid());
}

TEST_CASE("StatisticV2: unstable rate is 10x the population deviation") {
    StatisticV2 s;
    for (double ms : {10.0, -10.0, 20.0, -20.0}) s.addHitOffset(ms / 1000);
    CHECK_NEAR(10 * std::sqrt(250.0), s.getUnstableRate(), 1e-9);
    CHECK_NEAR(0.0, s.getAverageHitOffset(), 1e-12);
    CHECK_NEAR(15.0, s.getPositiveHitError(), 1e-9);
    CHECK_NEAR(-15.0, s.getNegativeHitError(), 1e-9);
}

TEST_CASE("StatisticV2: score table row (params constructor)") {
    auto s = StatisticV2::fromParams(
        {R"([{"acronym":"HD"},{"acronym":"SC"}])", "123456", "300", "S", "10", "200", "5", "20", "3", "1", "1", "98765",
         "150", "40", "20", "145"});
    CHECK_EQ(int64_t(123456), s.getTotalScoreWithMultiplier());
    CHECK_EQ(300, s.getScoreMaxCombo());
    CHECK_EQ(std::string("S"), s.getMark());
    CHECK_EQ(200, s.hit300());
    CHECK_EQ(1, s.misses());
    CHECK_EQ(int64_t(98765), s.time);
    CHECK_EQ(150, s.sliderHeadHits);
    CHECK_EQ(145, s.sliderEndHits);
    CHECK(s.mods.has(ModId::SmallCircle));

    BeatmapDifficulty d;
    d.gameplayCS = 4.f;
    auto migrated = StatisticV2::fromParams({"[{\"acronym\":\"SC\"}]", "1", "1", "X", "0", "1", "0", "0", "0", "0"}, &d);
    CHECK(!migrated.mods.has(ModId::SmallCircle));
    REQUIRE(migrated.mods.find(ModId::DifficultyAdjust) != nullptr);
    CHECK_EQ(8.f, *migrated.mods.find(ModId::DifficultyAdjust)->cs);
    CHECK_EQ(-1, migrated.sliderHeadHits);
}

// --- ReplayMoveArrayTest.kt ---------------------------------------------------------------

TEST_CASE("MoveArray: redundant move point overwrites previous point in place") {
    MoveArray array(10);
    array.pushBack(0, 0, 0, TouchType::Down);
    array.pushBack(10, 10, 10, TouchType::Move);
    // (20, 20) makes (10, 10) the midpoint of the last two points.
    CHECK(array.pushBack(20, 20, 20, TouchType::Move));
    CHECK_EQ(2, array.size);
    CHECK_EQ(20, array[1].time);
    CHECK_EQ(20.f, array[1].x);
    CHECK_EQ(20.f, array[1].y);
    CHECK(array[1].touchType == TouchType::Move);
}

TEST_CASE("MoveArray: non-redundant move point is appended") {
    MoveArray array(10);
    array.pushBack(0, 0, 0, TouchType::Down);
    array.pushBack(10, 10, 10, TouchType::Move);
    CHECK(!array.pushBack(20, 100, 0, TouchType::Move));
    CHECK_EQ(3, array.size);
    CHECK_EQ(10.f, array[1].x);
    CHECK_EQ(100.f, array[2].x);
}

TEST_CASE("Replay: reserving movement capacity grows but never shrinks buffers") {
    Replay replay(true);
    replay.reserveMovementCapacity(100.f);
    CHECK_EQ(6000, replay.cursorMoves[0].allocated);
    CHECK_EQ(2000, replay.cursorMoves[1].allocated);
    CHECK_EQ(15, replay.cursorMoves[2].allocated);
    replay.reserveMovementCapacity(1.f);
    CHECK_EQ(6000, replay.cursorMoves[0].allocated);
    CHECK_EQ(2000, replay.cursorMoves[1].allocated);
}

TEST_CASE("Replay: reserving movement capacity is capped for very long durations") {
    Replay replay(true);
    replay.reserveMovementCapacity(FLT_MAX);
    CHECK_EQ(Replay::MAX_RESERVED_MOVEMENT_CAPACITY, replay.cursorMoves[0].allocated);
    CHECK_EQ(Replay::MAX_RESERVED_MOVEMENT_CAPACITY, replay.cursorMoves[1].allocated);
}

// --- DEFLATE / ZIP --------------------------------------------------------------------------

TEST_CASE("CRC-32 check value") {
    const std::string s = "123456789";
    CHECK_EQ(0xCBF43926u, zip::crc32(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
}

TEST_CASE("Inflate: zlib dynamic-Huffman and stored blocks") {
    size_t consumed = 0;
    auto out = zip::inflate(kDynamicDeflate, sizeof(kDynamicDeflate), &consumed);
    CHECK_EQ(kText, std::string(out.begin(), out.end()));
    CHECK_EQ(sizeof(kDynamicDeflate), consumed);
    CHECK_EQ(0x8e9d61bau, zip::crc32(out.data(), out.size()));

    // Stored block exactly as zlib level 0 writes it: BFINAL|BTYPE=00, LEN, NLEN, data.
    std::vector<uint8_t> stored = {0x01, 0xa9, 0x02, 0x56, 0xfd};
    stored.insert(stored.end(), kText.begin(), kText.end());
    auto out2 = zip::inflate(stored.data(), stored.size());
    CHECK_EQ(kText, std::string(out2.begin(), out2.end()));

    bool threw = false;
    try {
        zip::inflate(kDynamicDeflate, 40);
    } catch (const zip::ZipError&) {
        threw = true;
    }
    CHECK(threw);
}

TEST_CASE("Deflate round trip (fixed Huffman + LZ77)") {
    std::vector<std::vector<uint8_t>> inputs;
    inputs.push_back({});
    inputs.push_back(bytesOf("a"));
    inputs.push_back(bytesOf(kText));
    inputs.push_back(std::vector<uint8_t>(100000, 0x42));  // long matches, max length 258
    std::vector<uint8_t> noisy(70000);
    uint32_t x = 12345;
    for (auto& b : noisy) {
        x = x * 1103515245u + 12345u;
        b = static_cast<uint8_t>((x >> 16) & 0x0F);  // compressible but irregular; spans > 32 KiB window
    }
    inputs.push_back(noisy);

    for (const auto& in : inputs) {
        auto packed = zip::deflate(in);
        auto unpacked = zip::inflate(packed.data(), packed.size());
        CHECK(unpacked == in);
    }
    CHECK(zip::deflate(bytesOf(kText)).size() < kText.size() / 2);
}

TEST_CASE("ZIP single entry write/read and corruption detection") {
    auto file = zip::writeSingleEntry("data", bytesOf(kText));
    auto e = zip::readFirstEntry(file);
    CHECK_EQ(std::string("data"), e.name);
    CHECK_EQ(kText, std::string(e.data.begin(), e.data.end()));

    file[14] ^= 0xFF;  // damage the CRC in the local header
    bool threw = false;
    try {
        zip::readFirstEntry(file);
    } catch (const zip::ZipError&) {
        threw = true;
    }
    CHECK(threw);
}

// --- Java serialization ---------------------------------------------------------------------

TEST_CASE("Java serialization: primitives across block boundaries and strings") {
    javaser::Writer w;
    std::vector<uint8_t> filler(2000);
    for (size_t i = 0; i < filler.size(); ++i) filler[i] = static_cast<uint8_t>(i);
    w.write(filler.data(), filler.size());
    w.writeInt(-123456789);  // straddles the 1024-byte block boundary
    w.writeLong(INT64_MIN + 7);
    w.writeFloat(1.5f);
    w.writeShort(-2);
    w.writeString(std::string("a\0b", 3) + "\xC3\xA9\xF0\x9F\x8E\xB5");  // NUL, é, an emoji
    w.writeString(std::string(70000, 'x'));                            // TC_LONGSTRING
    w.writeIntObject(Replay::VERSION_CLASS, Replay::VERSION_SERIAL_UID, {{"version", 9}});
    auto bytes = w.finish();

    javaser::Reader r(bytes);
    std::vector<uint8_t> back(filler.size());
    r.readFully(back.data(), back.size());
    CHECK(back == filler);
    CHECK_EQ(-123456789, r.readInt());
    CHECK_EQ(INT64_MIN + 7, r.readLong());
    CHECK_EQ(1.5f, r.readFloat());
    CHECK_EQ(int16_t(-2), r.readShort());
    CHECK_EQ(std::string("a\0b", 3) + "\xC3\xA9\xF0\x9F\x8E\xB5", r.readString());
    CHECK_EQ(std::string(70000, 'x'), r.readString());
    auto obj = r.readObject();
    REQUIRE(obj != nullptr);
    CHECK_EQ(std::string(Replay::VERSION_CLASS), obj->desc->name);
    CHECK_EQ(Replay::VERSION_SERIAL_UID, obj->desc->serialVersionUID);
    CHECK_EQ(int64_t(9), obj->field("version")->i);

    // Modified UTF-8: NUL is C0 80, the emoji is a surrogate pair of 3-byte units.
    CHECK_EQ(std::string("a\xC0\x80" "b"), javaser::toModifiedUtf8(std::string("a\0b", 3)));
    CHECK_EQ(size_t(6), javaser::toModifiedUtf8("\xF0\x9F\x8E\xB5").size());
}

TEST_CASE("Java serialization: ReplayVersion object bytes follow the protocol") {
    javaser::Writer w;
    w.writeIntObject(Replay::VERSION_CLASS, Replay::VERSION_SERIAL_UID, {{"version", 9}});
    auto b = w.finish();
    const std::string name = Replay::VERSION_CLASS;
    // magic, version, TC_OBJECT, TC_CLASSDESC, name, suid, SC_SERIALIZABLE, 1 field 'I' "version",
    // TC_ENDBLOCKDATA, TC_NULL super, value 9.
    REQUIRE(b.size() == 4 + 2 + 2 + name.size() + 8 + 1 + 2 + 1 + 2 + 7 + 2 + 4);
    CHECK(b[0] == 0xAC && b[1] == 0xED && b[2] == 0x00 && b[3] == 0x05);
    CHECK(b[4] == 0x73 && b[5] == 0x72);
    CHECK(b[6] == 0x00 && b[7] == name.size());
    const size_t suidAt = 8 + name.size();
    CHECK(b[suidAt] == 0x40 && b[suidAt + 7] == 0x47);  // 4643121693566795335 = 0x406FAE9479F57E47
    CHECK(b[suidAt + 8] == 0x02);
    CHECK(b[b.size() - 6] == 0x78 && b[b.size() - 5] == 0x70);
    CHECK(b[b.size() - 1] == 0x09);
}

// --- Replays ----------------------------------------------------------------------------------

namespace {

Replay sampleReplay() {
    Replay r(true);
    r.setBeatmap("YOASOBI - Love Letter", "Please accept my overflowing emotions.", "0123456789abcdef0123456789abcdef");

    StatisticV2 s;
    s.playerName = "vita player";
    s.time = 1700000000000LL;
    s.mods = ModSet{Mod::make(ModId::HardRock), Mod::customSpeed(1.25f)};
    for (int i = 0; i < 5; ++i) s.registerHit(300, true, i == 0);
    s.registerHit(100, false, false);
    r.stat = s;

    r.addPress(100, 256.f, 192.f, 0);
    r.addMove(116, 260.5f, 190.25f, 0);
    r.addMove(132, 300.f, 150.f, 0);
    r.addUp(150, 0);
    r.addPress(200, 10.f, 20.f, 1);
    r.addUp(260, 1);

    r.setObjectCount(3);
    r.addObjectResult(0, -12, {});
    r.addObjectScore(0, ResultType::Hit300);
    std::vector<bool> ticks(12, false);
    ticks[0] = ticks[3] = ticks[11] = true;  // spans two bytes
    r.addObjectResult(1, 25, ticks);
    r.addObjectScore(1, ResultType::Hit100);
    r.addObjectScore(2, ResultType::Miss);
    return r;
}

} // namespace

TEST_CASE("Replay: version 9 save/load round trip") {
    Replay original = sampleReplay();
    const auto file = original.save();

    Replay loaded;
    loaded.load(file, "sample.odr", true);

    CHECK_EQ(9, loaded.replayVersion);
    CHECK_EQ(original.beatmapsetName, loaded.beatmapsetName);
    CHECK_EQ(original.beatmapName, loaded.beatmapName);
    CHECK_EQ(original.md5, loaded.md5);

    REQUIRE(loaded.stat.has_value());
    StatisticV2& s = *loaded.stat;
    CHECK_EQ(std::string("vita player"), s.playerName);
    CHECK_EQ(std::string("sample.odr"), s.replayFilename);
    CHECK_EQ(original.md5, s.beatmapMD5);
    CHECK_EQ(int64_t(1700000000000LL), s.time);
    CHECK_EQ(1, s.hit300k());
    CHECK_EQ(5, s.hit300());
    CHECK_EQ(1, s.hit100());
    CHECK_EQ(original.stat->getTotalScore(), s.getTotalScore());
    CHECK_EQ(6, s.getScoreMaxCombo());
    CHECK(s.mods.has(ModId::HardRock));
    REQUIRE(s.mods.find(ModId::CustomSpeed) != nullptr);
    CHECK_EQ(1.25f, s.mods.find(ModId::CustomSpeed)->trackRateMultiplier);

    REQUIRE(loaded.cursorMoves.size() == size_t(Replay::CURSOR_COUNT));
    const MoveArray& c0 = loaded.cursorMoves[0];
    REQUIRE(c0.size == 4);
    CHECK_EQ(100, c0[0].time);
    CHECK(c0[0].touchType == TouchType::Down);
    CHECK_EQ(260.5f, c0[1].x);
    CHECK_EQ(190.25f, c0[1].y);
    CHECK(c0[3].touchType == TouchType::Up);
    CHECK_EQ(150, c0[3].time);
    CHECK_EQ(2, loaded.cursorMoves[1].size);
    CHECK_EQ(0, loaded.cursorMoves[5].size);

    REQUIRE(loaded.objectData.size() == size_t(3));
    CHECK_EQ(int16_t(-12), loaded.objectData[0].accuracy);
    CHECK(loaded.objectData[0].tickSet.empty());
    CHECK_EQ(int8_t(4), loaded.objectData[0].result);
    CHECK_EQ(int16_t(25), loaded.objectData[1].accuracy);
    CHECK(loaded.objectData[1].tick(0) && loaded.objectData[1].tick(3) && loaded.objectData[1].tick(11));
    CHECK(!loaded.objectData[1].tick(1) && !loaded.objectData[1].tick(12));
    CHECK_EQ(int8_t(1), loaded.objectData[2].result);

    // Saving again gives the same file.
    loaded.stat->setScoreMaxCombo(6);
    CHECK(loaded.save() == file);
}

TEST_CASE("Replay: header-only load leaves gameplay data untouched") {
    const auto file = sampleReplay().save();
    Replay info;
    info.load(file, "x.odr", false);
    REQUIRE(info.stat.has_value());
    CHECK(info.cursorMoves.empty());
    CHECK(!info.hasObjectData);
}

TEST_CASE("Replay: corrupted files are rejected") {
    auto file = sampleReplay().save();
    bool threw = false;
    try {
        Replay r;
        std::vector<uint8_t> truncated(file.begin(), file.begin() + file.size() / 2);
        r.load(truncated, "t.odr", true);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

TEST_CASE("Replay: legacy version 4 replay (EnumSet<GameMod>, short coordinates)") {
    StreamBuilder b;
    // ReplayVersion { version = 4 }: handles 0 (desc), 1 (object)
    b.u8(0x73), b.u8(0x72), b.utf(Replay::VERSION_CLASS), b.u64(Replay::VERSION_SERIAL_UID), b.u8(0x02);
    b.u16(1), b.u8('I'), b.utf("version"), b.u8(0x78), b.u8(0x70), b.u32(4);
    b.str("Old Set");  // 2
    b.str("Old Diff"); // 3
    b.str("d41d8cd98f00b204e9800998ecf8427e");  // 4

    b.b64(1400000000000ULL);                      // time
    b.b32(3), b.b32(90), b.b32(1), b.b32(8), b.b32(2), b.b32(1);  // 300k 300 100k 100 50 miss
    b.b32(424242);                                // score (int, forced before v8)
    b.b32(150);                                   // max combo
    b.bFloat(0.95f), b.b8(0);                     // accuracy + perfect (before v6)
    b.str("old player");                          // 5

    // EnumSet<GameMod> -> java.util.EnumSet$SerializationProxy
    b.u8(0x73), b.u8(0x72), b.utf("java.util.EnumSet$SerializationProxy"), b.u64(0x058BD47A2E4FE03CULL), b.u8(0x02);
    b.u16(2);
    b.u8('L'), b.utf("elementType"), b.str("Ljava/lang/Class;");     // desc 6, string 7
    b.u8('['), b.utf("elements"), b.str("[Ljava/lang/Enum;");         // string 8
    b.u8(0x78), b.u8(0x70);                                           // object 9
    // elementType = GameMod.class: TC_CLASS, GameMod desc (10) -> java.lang.Enum desc (11), class (12)
    b.u8(0x76), b.u8(0x72), b.utf("ru.nsu.ccfit.zuev.osu.game.mods.GameMod"), b.u64(0), b.u8(0x12), b.u16(0);
    b.u8(0x78), b.u8(0x72), b.utf("java.lang.Enum"), b.u64(0), b.u8(0x12), b.u16(0), b.u8(0x78), b.u8(0x70);
    // elements = Enum[2] { MOD_HIDDEN, MOD_DOUBLETIME }: array desc 13, array 14
    b.u8(0x75), b.u8(0x72), b.utf("[Ljava.lang.Enum;"), b.u64(0xA88DEA2DD13F9C0EULL), b.u8(0x02), b.u16(0);
    b.u8(0x78), b.u8(0x70), b.u32(2);
    b.u8(0x7E), b.ref(10), b.str("MOD_HIDDEN");      // enum 15, name 16
    b.u8(0x7E), b.ref(10), b.str("MOD_DOUBLETIME");  // enum 17, name 18
    b.str("x1.25");  // extra mod string (v4+)

    // One cursor: DOWN (100, 200), MOVE (110, 210), UP — coordinates are shorts before v5.
    b.b32(1);
    b.b32(3);
    b.b32((50u << 2) | 0), b.b16(100), b.b16(200);
    b.b32((60u << 2) | 1), b.b16(110), b.b16(210);
    b.b32((70u << 2) | 2);
    // Two objects.
    b.b32(2);
    b.b16(static_cast<uint16_t>(-7)), b.b8(0), b.b8(4);
    b.b16(30), b.b8(1), b.b8(0x05), b.b8(3);  // ticks 0 and 2
    b.flush();

    Replay r;
    r.load(zip::writeSingleEntry("data", b.out), "old.odr", true);

    CHECK_EQ(4, r.replayVersion);
    CHECK_EQ(std::string("Old Set"), r.beatmapsetName);
    CHECK_EQ(std::string("Old Diff"), r.beatmapName);
    REQUIRE(r.stat.has_value());
    CHECK_EQ(std::string("old player"), r.stat->playerName);
    CHECK_EQ(90, r.stat->hit300());
    CHECK_EQ(int64_t(424242), r.stat->getTotalScoreWithMultiplier());  // forced score
    CHECK_EQ(150, r.stat->getScoreMaxCombo());

    const ModSet& m = r.stat->mods;
    CHECK(m.has(ModId::Hidden));
    CHECK(m.has(ModId::DoubleTime));
    CHECK(m.has(ModId::ReplayV6));
    REQUIRE(m.find(ModId::CustomSpeed) != nullptr);
    CHECK_EQ(1.25f, m.find(ModId::CustomSpeed)->trackRateMultiplier);
    CHECK_EQ(size_t(4), m.all().size());

    REQUIRE(r.cursorMoves.size() == size_t(1));
    REQUIRE(r.cursorMoves[0].size == 3);
    CHECK_EQ(50, r.cursorMoves[0][0].time);
    CHECK_EQ(100.f, r.cursorMoves[0][0].x);
    CHECK_EQ(210.f, r.cursorMoves[0][1].y);
    CHECK(r.cursorMoves[0][2].touchType == TouchType::Up);

    REQUIRE(r.objectData.size() == size_t(2));
    CHECK_EQ(int16_t(-7), r.objectData[0].accuracy);
    CHECK(r.objectData[1].tick(0) && !r.objectData[1].tick(1) && r.objectData[1].tick(2));
    CHECK_EQ(int8_t(3), r.objectData[1].result);
}

TEST_CASE("Replay: populateStatistics on Love Letter") {
    auto beatmap = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Droid);
    const auto& objects = beatmap->hitObjects.objects;

    int sliders = 0, ticks = 0, repeats = 0;
    for (const auto& o : objects) {
        if (o->kind() != HitObjectKind::Slider) continue;
        ++sliders;
        for (const auto& n : static_cast<const Slider&>(*o).nestedHitObjects()) {
            if (n->kind() == HitObjectKind::SliderTick) ++ticks;
            if (n->kind() == HitObjectKind::SliderRepeat) ++repeats;
        }
    }
    REQUIRE(sliders > 0);

    Replay r;
    r.replayVersion = 9;
    r.setObjectCount(static_cast<int>(objects.size()));
    for (size_t i = 0; i < objects.size(); ++i) r.addObjectScore(static_cast<int>(i), ResultType::Hit300);

    StatisticV2 s;
    r.populateStatistics(*beatmap, s);
    CHECK_EQ(sliders, s.sliderHeadHits);
    CHECK_EQ(ticks, s.sliderTickHits);
    CHECK_EQ(repeats, s.sliderRepeatHits);
    CHECK_EQ(sliders, s.sliderEndHits);

    for (size_t i = 0; i < objects.size(); ++i) r.addObjectScore(static_cast<int>(i), ResultType::Miss);
    r.populateStatistics(*beatmap, s);
    CHECK_EQ(0, s.sliderHeadHits + s.sliderTickHits + s.sliderRepeatHits + s.sliderEndHits);

    // A 100 with the head hit on time and every nested object hit: ticks are
    // counted as head hits (upstream behaviour, see Replay.cpp).
    size_t firstSlider = 0;
    while (objects[firstSlider]->kind() != HitObjectKind::Slider) ++firstSlider;
    const auto& nested = static_cast<const Slider&>(*objects[firstSlider]).nestedHitObjects();
    std::vector<bool> tickSet(nested.size() - 1, true);
    r.addObjectScore(static_cast<int>(firstSlider), ResultType::Hit100);
    r.addObjectResult(static_cast<int>(firstSlider), 0, tickSet);
    r.populateStatistics(*beatmap, s);
    int nestedTicks = 0, nestedRepeats = 0;
    for (size_t j = 1; j < nested.size(); ++j) {
        if (nested[j]->kind() == HitObjectKind::SliderTick) ++nestedTicks;
        if (nested[j]->kind() == HitObjectKind::SliderRepeat) ++nestedRepeats;
    }
    CHECK_EQ(1 + nestedTicks, s.sliderHeadHits);
    CHECK_EQ(0, s.sliderTickHits);
    CHECK_EQ(nestedRepeats, s.sliderRepeatHits);
    CHECK_EQ(1, s.sliderEndHits);
}

TEST_CASE("Replay coordinates: track <-> real for a 960x544 Vita screen") {
    // MAP_ACTUAL_HEIGHT = (int) (544 * 0.8f) = 435, MAP_ACTUAL_WIDTH = 435 / 3 * 4 = 580.
    ReplayPoint centre = trackToRealCoords({256, 192}, 960, 544, false);
    CHECK_NEAR(480.0, centre.x, 1e-4);
    CHECK_NEAR(272.0, centre.y, 1e-3);
    ReplayPoint back = realToTrackCoords(centre, 960, 544, false, false, 544);
    CHECK_NEAR(256.0, back.x, 1e-3);
    CHECK_NEAR(192.0, back.y, 1e-3);

    ReplayPoint flipped = trackToRealCoords({256, 0}, 960, 544, true);
    ReplayPoint unflipped = trackToRealCoords({256, 384}, 960, 544, false);
    CHECK_NEAR(unflipped.y, flipped.y, 1e-3);
}
