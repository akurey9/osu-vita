// Ports of DroidDifficultyCalculatorTest.kt, StandardDifficultyCalculatorTest.kt
// and DroidDifficultyHitObjectTest.kt. Expected values and tolerances are copied
// verbatim from the Kotlin tests.

#include <memory>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"
#include "difficulty/DifficultyCalculator.h"
#include "difficulty/DifficultyHitObject.h"

using namespace odv;

namespace {
const char* kLoveLetter = "YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]";
}

TEST_CASE("Droid calculator: difficulty adjustment mod retention") {
    ModSet mods{ModId::DoubleTime, ModId::Precise, ModId::NoFail};
    ModSet retained = retainDifficultyAdjustmentMods(GameMode::Droid, mods);
    CHECK_EQ(size_t(2), retained.all().size());
    CHECK(retained.has(ModId::DoubleTime));
    CHECK(retained.has(ModId::Precise));
}

TEST_CASE("Standard calculator: difficulty adjustment mod retention") {
    ModSet mods{ModId::DoubleTime, ModId::Flashlight, ModId::NoFail};
    ModSet retained = retainDifficultyAdjustmentMods(GameMode::Standard, mods);
    CHECK_EQ(size_t(2), retained.all().size());
    CHECK(retained.has(ModId::DoubleTime));
    CHECK(retained.has(ModId::Flashlight));
}

TEST_CASE("Droid calculator: sample beatmap") {
    auto beatmap = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Droid);
    DroidDifficultyCalculator calc;

    auto a = calc.calculate(*beatmap);
    CHECK_NEAR(1.8685609988004601, a.aimDifficulty, 1e-5);
    CHECK_NEAR(1.5232876547341971, a.tapDifficulty, 1e-5);
    CHECK_NEAR(0.7649500351332285, a.rhythmDifficulty, 1e-5);
    CHECK_NEAR(0.0801694219632239, a.readingDifficulty, 1e-5);
    CHECK_NEAR(3.6102343529781975, a.starRating, 1e-6);

    auto fl = calc.calculate(*beatmap, ModSet{ModId::Flashlight});
    CHECK_NEAR(0.807450764182394, fl.flashlightDifficulty, 1e-5);
}

TEST_CASE("Standard calculator: sample beatmap") {
    auto beatmap = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Standard);
    StandardDifficultyCalculator calc;

    auto a = calc.calculate(*beatmap);
    CHECK_NEAR(2.568987389160326, a.aimDifficulty, 1e-5);
    CHECK_NEAR(1.6068820368372714, a.speedDifficulty, 1e-5);
    CHECK_NEAR(0.6702351583919557, a.readingDifficulty, 1e-5);
    CHECK_NEAR(4.503017656805915, a.starRating, 1e-6);

    auto fl = calc.calculate(*beatmap, ModSet{ModId::Flashlight});
    CHECK_NEAR(1.600869468825618, fl.flashlightDifficulty, 1e-5);
}

TEST_CASE("Calculators: exact values (diagnostic)") {
    auto d = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Droid);
    auto s = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Standard);
    auto da = DroidDifficultyCalculator().calculate(*d);
    auto sa = StandardDifficultyCalculator().calculate(*s);
    std::printf("    droid    SR %.17g (Kotlin test 3.6102343529781975), diff %.3g\n", da.starRating,
                da.starRating - 3.6102343529781975);
    std::printf("    standard SR %.17g (Kotlin test 4.503017656805915),  diff %.3g\n", sa.starRating,
                sa.starRating - 4.503017656805915);
    std::printf("    droid maximumScore (no mods) %lld\n", static_cast<long long>(da.maximumScore));
}

TEST_CASE("Calculators: cross-mode conversion runs (standard-parsed map, droid calc)") {
    auto beatmap = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Standard);
    auto a = DroidDifficultyCalculator().calculate(*beatmap);
    // Converting must reproduce the droid-parsed result exactly (same objects, defaults re-applied).
    CHECK_NEAR(3.6102343529781975, a.starRating, 1e-6);
}

TEST_CASE("Calculators: Random with a seed rates the same every time") {
    auto beatmap = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Droid);
    Mod rd = Mod::make(ModId::Random);
    rd.setSeed(42);
    ModSet mods;
    mods.add(rd);
    const double a = DroidDifficultyCalculator().calculate(*beatmap, mods).starRating;
    const double b = DroidDifficultyCalculator().calculate(*beatmap, mods).starRating;
    CHECK_EQ(a, b);
    CHECK(a > 0);
}

// --- DroidDifficultyHitObjectTest.kt ---------------------------------------------

namespace {

struct DroidObjectsFixture {
    std::vector<std::unique_ptr<HitObject>> hitObjects;
    DifficultyHitObjectList objects;

    DroidObjectsFixture() {
        hitObjects.push_back(std::make_unique<HitCircle>(1000.0, Vector2(100.f), true, 0));
        hitObjects.push_back(std::make_unique<Slider>(
            1500.0, Vector2(150, 100), 0, SliderPath(SliderPathType::Linear, {Vector2(0.f), Vector2(100, 0)}, 100.0), true,
            0, std::vector<std::vector<HitSampleInfo>>{}));

        BeatmapControlPoints cps;
        cps.timing.add(TimingControlPoint(0.0, 300.0, 4));
        BeatmapDifficulty difficulty;
        difficulty.setAR(9.f);

        for (auto& h : hitObjects) h->applyDefaults(cps, difficulty, GameMode::Droid);

        for (size_t i = 0; i < hitObjects.size(); ++i) {
            objects.push_back(std::make_unique<DifficultyHitObject>(GameMode::Droid, *hitObjects[i],
                                                                    i > 0 ? hitObjects[i - 1].get() : nullptr, 1.0,
                                                                    objects, static_cast<int>(i) - 1));
            objects.back()->computeProperties(1.0);
        }
    }
};

DroidObjectsFixture& fixture() {
    static DroidObjectsFixture f;
    return f;
}

} // namespace

TEST_CASE("DroidDifficultyHitObject: previous/next index") {
    auto& o = fixture().objects;
    CHECK(o[0]->previous(0) == nullptr);
    CHECK(o[1]->previous(0) != nullptr);
    CHECK(o[0]->next(0) != nullptr);
    CHECK(o[1]->next(0) == nullptr);
}

TEST_CASE("DroidDifficultyHitObject: opacity before hit time") {
    auto& o = *fixture().objects[0];
    ModSet none, hidden{ModId::Hidden}, traceable{ModId::Traceable};

    CHECK_NEAR(0.0, o.opacityAt(400.0, &none), 0.0);
    CHECK_NEAR(0.5, o.opacityAt(600.0, &none), 1e-2);
    CHECK_NEAR(1.0, o.opacityAt(800.0, &none), 0.0);
    CHECK_NEAR(1.0, o.opacityAt(1000.0, &none), 0.0);

    CHECK_NEAR(0.0, o.opacityAt(400.0, &hidden), 0.0);
    CHECK_NEAR(0.5, o.opacityAt(600.0, &hidden), 1e-2);
    CHECK_NEAR(1.0, o.opacityAt(800.0, &hidden), 0.0);
    CHECK_NEAR(0.44, o.opacityAt(900.0, &hidden), 1e-2);
    CHECK_NEAR(0.0, o.opacityAt(1000.0, &hidden), 0.0);

    CHECK_NEAR(0.0, o.opacityAt(400.0, &traceable), 0.0);
    CHECK_NEAR(0.0, o.opacityAt(700.0, &traceable), 0.0);
    CHECK_NEAR(0.0, o.opacityAt(1000.0, &traceable), 0.0);
}

TEST_CASE("DroidDifficultyHitObject: opacity after hit time") {
    auto& o = *fixture().objects[0];
    ModSet none, hidden{ModId::Hidden}, traceable{ModId::Traceable};
    CHECK_NEAR(0.0, o.opacityAt(1100.0, &none), 0.0);
    CHECK_NEAR(0.0, o.opacityAt(1100.0, &hidden), 0.0);
    CHECK_NEAR(0.0, o.opacityAt(1100.0, &traceable), 0.0);
}
