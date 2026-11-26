// Port of tests/test/kotlin/com/osudroid/beatmaps/parser/BeatmapParserTest.kt
// plus StackingTest.kt. Expected values are copied verbatim from the Kotlin tests.

#include <memory>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"

using namespace odv;

namespace {

Beatmap& load(std::unique_ptr<Beatmap>& slot, const char* name) {
    if (!slot) slot = BeatmapParser(odvtest::beatmapPath(name)).parse(true);
    return *slot;
}

std::unique_ptr<Beatmap> g_v3, g_v14, g_nan, g_outOfRange;

Beatmap& v3() { return load(g_v3, "Kenji Ninuma - DISCOPRINCE (peppy) [Normal]"); }
Beatmap& v14() {
    return load(g_v14, "YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]");
}
Beatmap& nanMap() { return load(g_nan, "nan-control-points"); }
Beatmap& outOfRange() { return load(g_outOfRange, "out-of-range-difficulty"); }

void checkBank(const HitSampleInfo& s, const char* name, SampleBank bank, int custom, int volume, bool layered) {
    CHECK(s.isBank());
    CHECK_EQ(std::string(name), s.name);
    CHECK(bank == s.bank);
    CHECK_EQ(custom, s.customSampleBank);
    CHECK_EQ(volume, s.volume);
    CHECK_EQ(layered, s.isLayered);
}

} // namespace

TEST_CASE("Parser: format version header") {
    CHECK_EQ(3, v3().formatVersion);
    CHECK_EQ(14, v14().formatVersion);
}

TEST_CASE("Parser: v3 colors section") { CHECK(v3().colors.comboColors.empty()); }

TEST_CASE("Parser: v14 colors section") {
    auto& c = v14().colors;
    REQUIRE(c.comboColors.size() == 4);
    auto test = [](const Color4& col, int r, int g, int b) {
        CHECK_EQ(r, col.r);
        CHECK_EQ(g, col.g);
        CHECK_EQ(b, col.b);
    };
    test(c.comboColors[0].color, 98, 243, 255);
    test(c.comboColors[1].color, 251, 170, 251);
    test(c.comboColors[2].color, 102, 171, 255);
    test(c.comboColors[3].color, 162, 205, 232);
    CHECK(!c.sliderBorderColor.has_value());
}

TEST_CASE("Parser: v3 control points section") {
    auto& cp = v3().controlPoints;
    CHECK(cp.difficulty.controlPoints.empty());
    CHECK(cp.effect.controlPoints.empty());
    CHECK(cp.sample.controlPoints.empty());
    CHECK_EQ(size_t(1), cp.timing.controlPoints.size());
}

TEST_CASE("Parser: v14 control points section") {
    auto& cp = v14().controlPoints;
    CHECK_EQ(size_t(14), cp.difficulty.controlPoints.size());
    CHECK_EQ(size_t(14), cp.effect.controlPoints.size());
    CHECK_EQ(size_t(526), cp.sample.controlPoints.size());
    CHECK_EQ(size_t(5), cp.timing.controlPoints.size());
}

TEST_CASE("Parser: v3 difficulty section") {
    auto& d = v3().difficulty;
    CHECK_EQ(6.f, d.ar());
    CHECK_EQ(4.f, d.difficultyCS);
    CHECK_EQ(4.f, d.gameplayCS);
    CHECK_EQ(6.f, d.hp);
    CHECK_EQ(6.f, d.od);
    CHECK_EQ(1.4, d.sliderMultiplier);
    CHECK_EQ(2.0, d.sliderTickRate);
}

TEST_CASE("Parser: v14 difficulty section") {
    auto& d = v14().difficulty;
    CHECK_EQ(9.f, d.ar());
    CHECK_EQ(4.f, d.difficultyCS);
    CHECK_EQ(4.f, d.gameplayCS);
    CHECK_EQ(5.f, d.hp);
    CHECK_EQ(8.f, d.od);
    CHECK_EQ(1.9, d.sliderMultiplier);
    CHECK_EQ(1.0, d.sliderTickRate);
}

TEST_CASE("Parser: v3 events section") {
    auto& e = v3().events;
    CHECK(e.backgroundFilename == std::string("katamari2.jpg"));
    REQUIRE(e.backgroundColor.has_value());
    CHECK_EQ(54, e.backgroundColor->r);
    CHECK_EQ(140, e.backgroundColor->g);
    CHECK_EQ(191, e.backgroundColor->b);
    CHECK_EQ(size_t(3), e.breaks.size());
    CHECK(!e.videoFilename.has_value());
    CHECK_EQ(0, e.videoStartTime);
}

TEST_CASE("Parser: v14 events section") {
    auto& e = v14().events;
    CHECK(e.backgroundFilename == std::string("school.jpg"));
    CHECK(!e.backgroundColor.has_value());
    CHECK(e.breaks.empty());
    CHECK(e.videoFilename == std::string("Yoasobi.mp4"));
    CHECK_EQ(-150, e.videoStartTime);
}

TEST_CASE("Parser: v3 general section") {
    auto& g = v3().general;
    CHECK_EQ(std::string("20.mp3"), g.audioFilename);
    CHECK_EQ(0, g.audioLeadIn);
    CHECK(g.countdown == BeatmapCountdown::Normal);
    CHECK(!g.letterboxInBreaks);
    CHECK_EQ(0, g.mode);
    CHECK_EQ(-1, g.previewTime);
    CHECK(g.sampleBank == SampleBank::Normal);
    CHECK_EQ(100, g.sampleVolume);
    CHECK(!g.samplesMatchPlaybackRate);
}

TEST_CASE("Parser: v14 general section") {
    auto& g = v14().general;
    CHECK_EQ(std::string("audio.mp3"), g.audioFilename);
    CHECK_EQ(0, g.audioLeadIn);
    CHECK(g.countdown == BeatmapCountdown::NoCountdown);
    CHECK(!g.letterboxInBreaks);
    CHECK_EQ(0, g.mode);
    CHECK_EQ(49037, g.previewTime);
    CHECK(g.sampleBank == SampleBank::Soft);
    CHECK_EQ(100, g.sampleVolume);
    CHECK(!g.samplesMatchPlaybackRate);
}

TEST_CASE("Parser: v3 hit object counters") {
    auto& h = v3().hitObjects;
    CHECK_EQ(size_t(194), h.size());
    CHECK_EQ(160, h.circleCount());
    CHECK_EQ(30, h.sliderCount());
    CHECK_EQ(75, h.sliderTickCount);
    CHECK_EQ(4, h.spinnerCount());
}

TEST_CASE("Parser: v14 hit object counters") {
    auto& h = v14().hitObjects;
    CHECK_EQ(size_t(592), h.size());
    CHECK_EQ(198, h.circleCount());
    CHECK_EQ(393, h.sliderCount());
    CHECK_EQ(21, h.sliderTickCount);
    CHECK_EQ(1, h.spinnerCount());
}

TEST_CASE("Parser: v3 hit object samples") {
    auto& obj = v3().hitObjects[0];
    REQUIRE(obj.kind() == HitObjectKind::Circle);
    REQUIRE(obj.samples.size() == 2);
    checkBank(obj.samples[0], HitSampleInfo::HIT_NORMAL, SampleBank::Normal, 0, 100, true);
    checkBank(obj.samples[1], HitSampleInfo::HIT_FINISH, SampleBank::Normal, 0, 100, false);
}

TEST_CASE("Parser: v14 hit object samples") {
    auto& obj = v14().hitObjects[1];
    REQUIRE(obj.kind() == HitObjectKind::Slider);
    REQUIRE(obj.samples.size() == 2);
    checkBank(obj.samples[0], HitSampleInfo::HIT_NORMAL, SampleBank::Soft, 1, 40, true);
    checkBank(obj.samples[1], HitSampleInfo::HIT_CLAP, SampleBank::Drum, 1, 40, false);
}

TEST_CASE("Parser: v3 hit object node samples") {
    auto& obj = v3().hitObjects[19];
    REQUIRE(obj.kind() == HitObjectKind::Slider);
    for (const auto& node : static_cast<Slider&>(obj).nodeSamples) {
        REQUIRE(!node.empty());
        checkBank(node[0], HitSampleInfo::HIT_NORMAL, SampleBank::Normal, 0, 100, false);
    }
}

TEST_CASE("Parser: v14 hit object node samples") {
    auto& obj = v14().hitObjects[1];
    REQUIRE(obj.kind() == HitObjectKind::Slider);
    for (const auto& node : static_cast<Slider&>(obj).nodeSamples) {
        REQUIRE(node.size() == 2);
        checkBank(node[0], HitSampleInfo::HIT_NORMAL, SampleBank::Soft, 1, 40, true);
        checkBank(node[1], HitSampleInfo::HIT_CLAP, SampleBank::Drum, 1, 40, false);
    }
}

TEST_CASE("Parser: v3 metadata section") {
    auto& m = v3().metadata;
    CHECK_EQ(std::string("Kenji Ninuma"), m.artist);
    CHECK(m.artistUnicode.empty());
    CHECK_EQ(-1, m.beatmapId);
    CHECK_EQ(-1, m.beatmapSetId);
    CHECK_EQ(std::string("peppy"), m.creator);
    CHECK_EQ(std::string("DISCO\xE2\x98\x85PRINCE"), m.title);  // DISCO★PRINCE (UTF-8)
    CHECK(m.titleUnicode.empty());
    CHECK_EQ(std::string("Normal"), m.version);
    CHECK(m.source.empty());
    CHECK(m.tags.empty());
}

TEST_CASE("Parser: v14 metadata section") {
    auto& m = v14().metadata;
    CHECK_EQ(std::string("YOASOBI"), m.artist);
    CHECK_EQ(std::string("YOASOBI"), m.artistUnicode);
    CHECK_EQ(3324715, m.beatmapId);
    CHECK_EQ(1585863, m.beatmapSetId);
    CHECK_EQ(std::string("ohm002"), m.creator);
    CHECK_EQ(std::string("Love Letter"), m.title);
    // ラブレター (UTF-8)
    CHECK_EQ(std::string("\xE3\x83\xA9\xE3\x83\x96\xE3\x83\xAC\xE3\x82\xBF\xE3\x83\xBC"), m.titleUnicode);
    CHECK_EQ(std::string("Please accept my overflowing emotions."), m.version);
    CHECK(m.source.empty());
    CHECK(!m.tags.empty());
}

TEST_CASE("Parser: max combo") {
    CHECK_EQ(314, v3().maxCombo());
    CHECK_EQ(1033, v14().maxCombo());
}

TEST_CASE("Parser: difficulty properties are clamped to 0-10") {
    auto& d = outOfRange().difficulty;
    CHECK_EQ(10.f, d.difficultyCS);
    CHECK_EQ(10.f, d.gameplayCS);
    CHECK_EQ(10.f, d.ar());
    CHECK_EQ(10.f, d.od);
    CHECK_EQ(10.f, d.hp);
}

TEST_CASE("Parser: NaN control points") {
    auto& cp = nanMap().controlPoints;
    CHECK_EQ(size_t(1), cp.timing.controlPoints.size());
    CHECK_EQ(size_t(2), cp.difficulty.controlPoints.size());
    CHECK_EQ(500.0, cp.timing.controlPointAt(1000.0).msPerBeat);

    auto& a = cp.difficulty.controlPointAt(2000.0);
    CHECK_EQ(1.0, a.speedMultiplier);
    CHECK(!a.generateTicks);

    auto& b = cp.difficulty.controlPointAt(3000.0);
    CHECK_EQ(1.0, b.speedMultiplier);
    CHECK(b.generateTicks);
}

TEST_CASE("Parser: MD5 is computed (32 lowercase hex chars)") {
    const std::string& md5 = v14().md5;
    CHECK_EQ(size_t(32), md5.size());
    bool hex = true;
    for (char c : md5) hex &= (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    CHECK(hex);
}

TEST_CASE("Parser: MD5 matches reference hashes") {
    // Reference values from an independent tool (PowerShell Get-FileHash -Algorithm MD5).
    CHECK_EQ(std::string("98762466267def676d8603dfc3e7c2e3"), v3().md5);
    CHECK_EQ(std::string("25c52561f192730bebd8260fd7a1e8d5"), v14().md5);
}

TEST_CASE("Parser: malformed line counts (diagnostic)") {
    const char* names[] = {"Kenji Ninuma - DISCOPRINCE (peppy) [Normal]",
                           "YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]",
                           "nan-control-points", "out-of-range-difficulty", "stacking-edge-case-one",
                           "stacking-edge-case-two"};
    for (const char* n : names) {
        BeatmapParser p(odvtest::beatmapPath(n));
        p.parse(true);
        std::printf("    %-75s skipped %d line(s)\n", n, p.malformedLineCount());
    }
}

TEST_CASE("Parser: missing file throws") {
    bool threw = false;
    try {
        BeatmapParser(odvtest::beatmapPath("does-not-exist")).parse(true);
    } catch (const BeatmapParseError&) {
        threw = true;
    }
    CHECK(threw);
}

// --- StackingTest.kt ---------------------------------------------------------

TEST_CASE("Stacking: edge case one") {
    auto b = BeatmapParser(odvtest::beatmapPath("stacking-edge-case-one")).parse(true);
    auto& objs = b->hitObjects.objects;
    for (size_t i = 0; i + 1 < objs.size(); ++i) {
        CHECK_EQ(0, objs[i]->difficultyStackHeight());
        CHECK_EQ(0, objs[i]->gameplayStackHeight());
    }
}

TEST_CASE("Stacking: edge case two") {
    auto b = BeatmapParser(odvtest::beatmapPath("stacking-edge-case-two")).parse(true);
    auto& objs = b->hitObjects.objects;
    CHECK_EQ(size_t(3), objs.size());
    for (size_t i = 0; i + 1 < objs.size(); ++i) {
        CHECK_EQ(0, objs[i]->difficultyStackHeight());
        CHECK_EQ(0, objs[i]->gameplayStackHeight());
    }
}
