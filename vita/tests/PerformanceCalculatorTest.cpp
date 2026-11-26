// The Kotlin repository has no performance-calculator tests, so there are no
// reference PP values to port. These tests check invariants that must hold for
// a faithful port, plus a diagnostic print of the values so they can be
// compared against the Android client by hand.

#include <memory>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"
#include "difficulty/DifficultyUtils.h"
#include "difficulty/PerformanceCalculator.h"

using namespace odv;

namespace {

const char* kLoveLetter = "YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]";

Beatmap& droidMap() {
    static auto b = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Droid);
    return *b;
}
Beatmap& standardMap() {
    static auto b = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Standard);
    return *b;
}

template <typename A>
PerformanceCalculationParameters scoreWith(const A& attr, int ok, int meh, int miss, int maxCombo) {
    PerformanceCalculationParameters p;
    const int objects = attr.hitCircleCount + attr.sliderCount + attr.spinnerCount;
    p.countOk = ok;
    p.countMeh = meh;
    p.countMiss = miss;
    p.countGreat = objects - ok - meh - miss;
    p.maxCombo = maxCombo;
    return p;
}

} // namespace

TEST_CASE("erfInvFast inverts erfFast within the approximation error") {
    for (double x : {-0.9, -0.5, -0.1, 0.1, 0.3, 0.5, 0.7, 0.9}) {
        CHECK_NEAR(x, diff_utils::erfFast(diff_utils::erfInvFast(x)), 2e-3);
    }
    CHECK_EQ(0.0, diff_utils::erfInvFast(0.0));
}

TEST_CASE("Standard PP: SS structure and component consistency") {
    auto attr = StandardDifficultyCalculator().calculate(standardMap());
    auto pp = StandardPerformanceCalculator(attr).calculate();

    CHECK(pp.aim > 0);
    CHECK(pp.speed > 0);
    CHECK(pp.accuracy > 0);
    CHECK(pp.reading > 0);
    CHECK_EQ(0.0, pp.flashlight);
    CHECK_EQ(0.0, pp.effectiveMissCount);

    const double cognition = StandardDifficultyCalculator::sumCognitionDifficulty(pp.reading, pp.flashlight);
    CHECK_NEAR(diff_utils::norm(1.1, {pp.aim, pp.speed, pp.accuracy, cognition}) * 1.12, pp.total, 1e-9);
}

TEST_CASE("Droid PP: SS structure and component consistency") {
    auto attr = DroidDifficultyCalculator().calculate(droidMap());
    auto pp = DroidPerformanceCalculator(attr).calculate();

    CHECK(pp.aim > 0);
    CHECK(pp.tap > 0);
    CHECK(pp.accuracy > 0);
    CHECK(pp.deviation > 0);
    CHECK(pp.tapDeviation > 0);
    CHECK_EQ(0.0, pp.flashlight);

    const double cognition = DroidDifficultyCalculator::sumCognitionDifficulty(pp.reading, pp.flashlight);
    CHECK_NEAR(diff_utils::norm(1.1, {pp.aim, pp.tap, pp.accuracy, cognition}) * 1.24, pp.total, 1e-9);
}

TEST_CASE("PP: explicit SS parameters equal the default (no parameters)") {
    auto sa = StandardDifficultyCalculator().calculate(standardMap());
    auto ssParams = scoreWith(sa, 0, 0, 0, sa.maxCombo);
    CHECK_NEAR(StandardPerformanceCalculator(sa).calculate().total,
               StandardPerformanceCalculator(sa).calculate(&ssParams).total, 1e-9);

    auto da = DroidDifficultyCalculator().calculate(droidMap());
    DroidPerformanceCalculationParameters dp;
    static_cast<PerformanceCalculationParameters&>(dp) = scoreWith(da, 0, 0, 0, da.maxCombo);
    CHECK_NEAR(DroidPerformanceCalculator(da).calculate().total, DroidPerformanceCalculator(da).calculate(&dp).total, 1e-9);
}

TEST_CASE("PP: worse scores give less PP (standard and droid)") {
    auto sa = StandardDifficultyCalculator().calculate(standardMap());
    const double ss = StandardPerformanceCalculator(sa).calculate().total;
    auto p100 = scoreWith(sa, 20, 0, 0, sa.maxCombo);
    auto pMiss = scoreWith(sa, 20, 0, 3, sa.maxCombo / 2);
    const double with100 = StandardPerformanceCalculator(sa).calculate(&p100).total;
    const double withMiss = StandardPerformanceCalculator(sa).calculate(&pMiss).total;
    CHECK(ss > with100);
    CHECK(with100 > withMiss);
    CHECK(withMiss > 0);

    auto da = DroidDifficultyCalculator().calculate(droidMap());
    const double dss = DroidPerformanceCalculator(da).calculate().total;
    DroidPerformanceCalculationParameters d100, dMiss;
    static_cast<PerformanceCalculationParameters&>(d100) = scoreWith(da, 20, 0, 0, da.maxCombo);
    static_cast<PerformanceCalculationParameters&>(dMiss) = scoreWith(da, 20, 0, 3, da.maxCombo / 2);
    const double dWith100 = DroidPerformanceCalculator(da).calculate(&d100).total;
    const double dWithMiss = DroidPerformanceCalculator(da).calculate(&dMiss).total;
    CHECK(dss > dWith100);
    CHECK(dWith100 > dWithMiss);
    CHECK(dWithMiss > 0);
}

TEST_CASE("PP: Double Time gives more PP than no mod") {
    auto nm = StandardDifficultyCalculator().calculate(standardMap());
    auto dt = StandardDifficultyCalculator().calculate(standardMap(), ModSet{ModId::DoubleTime});
    CHECK(dt.starRating > nm.starRating);
    CHECK(StandardPerformanceCalculator(dt).calculate().total > StandardPerformanceCalculator(nm).calculate().total);
}

TEST_CASE("Droid PP: maximum score with mods and the score-based path") {
    auto nm = DroidDifficultyCalculator().calculate(droidMap());
    auto hd = DroidDifficultyCalculator().calculate(droidMap(), ModSet{ModId::Hidden});
    // No spinner bonus difference beyond the multiplier: HD's 1.06 scales the whole score.
    CHECK(hd.maximumScore > nm.maximumScore);
    CHECK_NEAR(static_cast<double>(nm.maximumScore) * 1.06, static_cast<double>(hd.maximumScore), 2.0);

    // Both nested-miss counts set => "classic" in the Kotlin code (see the note in PerformanceCalculator.cpp).
    DroidPerformanceCalculationParameters p;
    static_cast<PerformanceCalculationParameters&>(p) = scoreWith(hd, 0, 0, 0, hd.maxCombo);
    p.nonComboBreakingSliderNestedMisses = 0;
    p.comboBreakingSliderNestedMisses = 0;
    p.totalScore = hd.maximumScore;
    auto pp = DroidPerformanceCalculator(hd).calculate(&p);
    CHECK(pp.total > 0);
    CHECK_EQ(0.0, pp.effectiveMissCount);
}

TEST_CASE("Difficulty with beatmap-changing mods") {
    auto& sm = standardMap();
    const double nm = StandardDifficultyCalculator().calculate(sm).starRating;
    const double hr = StandardDifficultyCalculator().calculate(sm, ModSet{ModId::HardRock}).starRating;
    const double ez = StandardDifficultyCalculator().calculate(sm, ModSet{ModId::Easy}).starRating;
    CHECK(hr > nm);
    {
        auto a = StandardDifficultyCalculator().calculate(sm);
        auto e = StandardDifficultyCalculator().calculate(sm, ModSet{ModId::Easy});
        std::printf("    standard NM aim %.4f speed %.4f reading %.4f | EZ aim %.4f speed %.4f reading %.4f\n",
                    a.aimDifficulty, a.speedDifficulty, a.readingDifficulty, e.aimDifficulty, e.speedDifficulty,
                    e.readingDifficulty);
    }

    auto& dm = droidMap();
    const double dnm = DroidDifficultyCalculator().calculate(dm).starRating;
    const double dhr = DroidDifficultyCalculator().calculate(dm, ModSet{ModId::HardRock}).starRating;
    const double dmr = DroidDifficultyCalculator().calculate(dm, ModSet{ModId::Mirror}).starRating;
    CHECK(dhr > dnm);
    // A mirrored map has the same shape, so its difficulty barely moves.
    CHECK_NEAR(dnm, dmr, 0.05);
    std::printf("    SR droid NM %.4f HR %.4f MR %.4f | standard NM %.4f HR %.4f EZ %.4f\n", dnm, dhr, dmr, nm, hr, ez);
}

TEST_CASE("calculateTimed: last entry equals the full calculation") {
    auto& sm = standardMap();
    auto timed = StandardDifficultyCalculator().calculateTimed(sm);
    auto full = StandardDifficultyCalculator().calculate(sm);
    REQUIRE(timed.size() == sm.hitObjects.size());
    CHECK_EQ(full.starRating, timed.back().attributes.starRating);
    CHECK_EQ(full.maxCombo, timed.back().attributes.maxCombo);
    CHECK_EQ(sm.hitObjects.sliderTickCount, timed.back().sliderTickCount);
    for (size_t i = 1; i < timed.size(); ++i) CHECK(timed[i - 1].time <= timed[i].time);

    auto& dm = droidMap();
    auto dtimed = DroidDifficultyCalculator().calculateTimed(dm);
    auto dfull = DroidDifficultyCalculator().calculate(dm);
    REQUIRE(dtimed.size() == dm.hitObjects.size());
    CHECK_EQ(dfull.starRating, dtimed.back().attributes.starRating);
    CHECK_EQ(dfull.tapDifficulty, dtimed.back().attributes.tapDifficulty);
    CHECK_EQ(dfull.maximumScore, dtimed.back().attributes.maximumScore);
}

TEST_CASE("PP values (diagnostic, compare against the Android client)") {
    auto sa = StandardDifficultyCalculator().calculate(standardMap());
    auto sp = StandardPerformanceCalculator(sa).calculate();
    std::printf("    standard SS: total %.4f  aim %.4f  speed %.4f  acc %.4f  reading %.4f\n", sp.total, sp.aim, sp.speed,
                sp.accuracy, sp.reading);

    auto da = DroidDifficultyCalculator().calculate(droidMap());
    auto dp = DroidPerformanceCalculator(da).calculate();
    std::printf("    droid    SS: total %.4f  aim %.4f  tap %.4f  acc %.4f  reading %.4f  deviation %.4f\n", dp.total,
                dp.aim, dp.tap, dp.accuracy, dp.reading, dp.deviation);
}
