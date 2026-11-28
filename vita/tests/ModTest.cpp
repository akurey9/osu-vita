// Ports of the Kotlin mod tests that cover mod *behaviour* (tests/test/kotlin/
// com/osudroid/mods/*Test.kt) and ScoreMultiplierCalculatorTest.kt. Expected
// values and tolerances are copied from the Kotlin tests. Settings
// serialisation, APIMod and LegacyModConverter tests come with .

#include "TestFramework.h"
#include "beatmaps/Beatmap.h"
#include "beatmaps/BeatmapProcessor.h"
#include "mods/ModEffects.h"

using namespace odv;
namespace me = mod_effects;

namespace {

BeatmapDifficulty diff(float cs, float ar, float od, float hp) {
    BeatmapDifficulty d;
    d.difficultyCS = d.gameplayCS = cs;
    d.setAR(ar);
    d.od = od;
    d.hp = hp;
    return d;
}

BeatmapDifficulty diffCS(float cs) {
    BeatmapDifficulty d;
    d.difficultyCS = d.gameplayCS = cs;
    return d;
}

void checkDiff(const BeatmapDifficulty& d, float cs, float ar, float od, float hp, double tol) {
    CHECK_NEAR(cs, d.difficultyCS, tol);
    CHECK_NEAR(cs, d.gameplayCS, tol);
    CHECK_NEAR(ar, d.ar(), tol);
    CHECK_NEAR(od, d.od, tol);
    CHECK_NEAR(hp, d.hp, tol);
}

const ModSet kNone;

} // namespace

// --- ModEasyTest.kt ------------------------------------------------------------

TEST_CASE("EZ: droid") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::Easy), GameMode::Droid, d, kNone);
    checkDiff(d, 2, 4.5f, 3.5f, 3, 1e-2);
}

TEST_CASE("EZ: droid with ReplayV6") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::Easy), GameMode::Droid, d, ModSet{ModId::ReplayV6});
    CHECK_NEAR(3.1128423f, d.difficultyCS, 1e-2);
    CHECK_NEAR(4.5f, d.ar(), 1e-2);
    CHECK_NEAR(3.5f, d.od, 1e-2);
    CHECK_NEAR(3.f, d.hp, 1e-2);
}

TEST_CASE("EZ: standard") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::Easy), GameMode::Standard, d, kNone);
    checkDiff(d, 2, 4.5f, 3.5f, 3, 1e-2);
}

TEST_CASE("EZ/HR/RE: compatibility with Difficulty Adjust") {
    for (ModId id : {ModId::Easy, ModId::HardRock, ModId::ReallyEasy}) {
        Mod m = Mod::make(id);
        Mod da = Mod::difficultyAdjust(4.f);
        CHECK(m.isCompatibleWith(da));
        da.ar = 9.f;
        CHECK(m.isCompatibleWith(da));
        da.od = 7.f;
        CHECK(m.isCompatibleWith(da));
        da.hp = 6.f;
        CHECK(!m.isCompatibleWith(da));
    }
}

// --- ModHardRockTest.kt ----------------------------------------------------------

TEST_CASE("HR: droid") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::HardRock), GameMode::Droid, d, kNone);
    checkDiff(d, 5.2f, 10, 9.8f, 8.4f, 1e-2);
}

TEST_CASE("HR: droid with ReplayV6") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::HardRock), GameMode::Droid, d, ModSet{ModId::ReplayV6});
    CHECK_NEAR(4.887154f, d.difficultyCS, 1e-2);
    CHECK_NEAR(10.f, d.ar(), 1e-2);
    CHECK_NEAR(9.8f, d.od, 1e-2);
    CHECK_NEAR(8.4f, d.hp, 1e-2);
}

TEST_CASE("HR: standard") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::HardRock), GameMode::Standard, d, kNone);
    checkDiff(d, 5.2f, 10, 9.8f, 8.4f, 1e-2);
}

TEST_CASE("HR: object application") {
    auto d = diff(4, 9, 7, 6);
    const Mod hr = Mod::make(ModId::HardRock);
    me::applyToDifficulty(hr, GameMode::Droid, d, kNone);

    Slider s(0.0, Vector2(100, 100), 0, SliderPath(SliderPathType::Linear, {Vector2(0.f), Vector2(200, 200)}, 282.842712),
             true, 0, {});
    s.applyDefaults(BeatmapControlPoints(), d, GameMode::Droid);
    me::applyToHitObject(hr, GameMode::Droid, s, kNone);

    CHECK(s.position() == Vector2(100, 284));
    CHECK_NEAR(450.0, s.timePreempt, 1e-2);
    CHECK(s.path().controlPoints[1] == Vector2(200, -200));
    REQUIRE(s.nestedHitObjects().size() > 2);
    const auto& tick = *s.nestedHitObjects()[1];
    CHECK_NEAR(170.71068f, tick.position().x, 1e-4);
    CHECK_NEAR(213.28932f, tick.position().y, 1e-4);
}

// --- ModReallyEasyTest.kt -----------------------------------------------------------

TEST_CASE("RE: droid / standard") {
    for (GameMode mode : {GameMode::Droid, GameMode::Standard}) {
        auto d = diff(4, 9, 7, 6);
        me::applyToDifficulty(Mod::make(ModId::ReallyEasy), mode, d, kNone);
        checkDiff(d, 2, 8.5f, 3.5f, 3, 1e-2);
    }
}

TEST_CASE("RE: droid with ReplayV6") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::ReallyEasy), GameMode::Droid, d, ModSet{ModId::ReplayV6});
    CHECK_NEAR(3.1128423f, d.difficultyCS, 1e-2);
    CHECK_NEAR(8.5f, d.ar(), 1e-2);
    CHECK_NEAR(3.5f, d.od, 1e-2);
    CHECK_NEAR(3.f, d.hp, 1e-2);
}

TEST_CASE("RE: with Difficulty Adjust") {
    auto d = diff(4, 9, 7, 6);
    ModSet ctx{Mod::difficultyAdjust(4.f, 9.f, 7.f, 6.f)};
    me::applyToDifficulty(Mod::make(ModId::ReallyEasy), GameMode::Droid, d, ctx);
    checkDiff(d, 4, 9, 7, 6, 1e-2);
}

TEST_CASE("RE: with Custom Speed") {
    auto d = diff(4, 9, 7, 6);
    me::applyToDifficulty(Mod::make(ModId::ReallyEasy), GameMode::Droid, d, ModSet{Mod::customSpeed(1.25f)});
    checkDiff(d, 2, 8.25f, 3.5f, 3, 1e-2);
}

TEST_CASE("RE: AR with Custom Speed and other rate mods of the same rate") {
    for (const ModSet& ctx : {ModSet{Mod::customSpeed(1.5f)}, ModSet{ModId::DoubleTime}}) {
        auto d = diff(4, 9, 7, 6);
        me::applyToDifficulty(Mod::make(ModId::ReallyEasy), GameMode::Droid, d, ctx);
        CHECK_NEAR(8.f, d.ar(), 1e-2);
    }
}

// --- ModSmallCircleTest.kt ---------------------------------------------------------

TEST_CASE("SC: droid / standard") {
    auto d = diffCS(3);
    me::applyToDifficulty(Mod::make(ModId::SmallCircle), GameMode::Droid, d, kNone);
    CHECK_EQ(7.f, d.gameplayCS);

    auto s = diffCS(3);
    me::applyToDifficulty(Mod::make(ModId::SmallCircle), GameMode::Standard, s, kNone);
    CHECK_EQ(7.f, s.difficultyCS);
    CHECK_EQ(7.f, s.gameplayCS);
}

TEST_CASE("SC: compatibility with Difficulty Adjust") {
    Mod sc = Mod::make(ModId::SmallCircle);
    Mod da = Mod::make(ModId::DifficultyAdjust);
    CHECK(sc.isCompatibleWith(da));
    da.cs = 4.f;
    CHECK(!sc.isCompatibleWith(da));
}

// --- ModDifficultyAdjustTest.kt -------------------------------------------------------

TEST_CASE("DA: override without additional mods") {
    BeatmapDifficulty d;
    me::applyToDifficulty(Mod::difficultyAdjust(4.f, 8.f, 7.f, 6.f), GameMode::Droid, d, kNone);
    checkDiff(d, 4, 8, 7, 6, 0.0);
}

TEST_CASE("DA: override with additional mods") {
    BeatmapDifficulty d;
    ModSet ctx;  // HR + RE as passed by the Kotlin test (they are evicted by a full DA in a real ModSet)
    ctx.add(Mod::make(ModId::HardRock));
    ctx.add(Mod::make(ModId::ReallyEasy));
    me::applyToDifficulty(Mod::difficultyAdjust(6.f, 6.f, 6.f, 6.f), GameMode::Droid, d, ctx);
    checkDiff(d, 6, 6, 6, 6, 0.0);
}

TEST_CASE("DA: AR override with non-1x speed") {
    BeatmapDifficulty d;
    me::applyToDifficulty(Mod::difficultyAdjust(std::nullopt, 9.f), GameMode::Droid, d, ModSet{ModId::DoubleTime});
    CHECK_EQ(9.f, d.ar());

    BeatmapDifficulty old;
    me::applyToDifficulty(Mod::difficultyAdjust(std::nullopt, 9.f), GameMode::Droid, old,
                          ModSet{ModId::DoubleTime, ModId::ReplayV6});
    CHECK_EQ(7.f, old.ar());
}

TEST_CASE("DA: object fade-in with non-1x speed AR override (new and old scaling)") {
    struct Case {
        ModSet mods;
        double preempt, fadeIn, tickPreempt;
    };
    for (const Case& c : {Case{ModSet{ModId::DoubleTime}, 600.0, 400.0, 896.0},
                          Case{ModSet{ModId::DoubleTime, ModId::ReplayV6}, 900.0, 600.0, 1094.0}}) {
        BeatmapDifficulty d;
        const Mod da = Mod::difficultyAdjust(std::nullopt, 9.f);
        me::applyToDifficulty(da, GameMode::Droid, d, c.mods);

        Slider s(0.0, Vector2(0.f), 0, SliderPath(SliderPathType::Linear, {Vector2(0.f), Vector2(256, 0)}, 256.0), true, 0,
                 {});
        s.applyDefaults(BeatmapControlPoints(), d, GameMode::Droid);
        me::applyToHitObject(da, GameMode::Droid, s, c.mods);

        CHECK_NEAR(c.preempt, s.timePreempt, 1e-2);
        CHECK_NEAR(c.fadeIn, s.timeFadeIn, 1e-2);
        CHECK_NEAR(c.preempt, s.head()->timePreempt, 1e-2);
        CHECK_NEAR(c.fadeIn, s.head()->timeFadeIn, 1e-2);
        REQUIRE(s.nestedHitObjects().size() > 2);
        CHECK_NEAR(c.tickPreempt, s.nestedHitObjects()[1]->timePreempt, 1e-2);
        CHECK_NEAR(c.fadeIn, s.nestedHitObjects()[1]->timeFadeIn, 1e-2);
    }
}

TEST_CASE("DA: toString") {
    Mod da = Mod::make(ModId::DifficultyAdjust);
    CHECK_EQ(std::string("DA"), da.toString());
    da.cs = 4.f;
    da.ar = 9.f;
    da.od = 8.f;
    da.hp = 6.f;
    CHECK_EQ(std::string("DA (CS4.0, AR9.0, OD8.0, HP6.0)"), da.toString());
}

TEST_CASE("DA: compatibility with difficulty-adjusting mods") {
    Mod da = Mod::difficultyAdjust(4.f, 9.f, 7.f);
    for (ModId id : {ModId::HardRock, ModId::Easy, ModId::ReallyEasy}) CHECK(da.isCompatibleWith(Mod::make(id)));
    da.hp = 6.f;
    for (ModId id : {ModId::HardRock, ModId::Easy, ModId::ReallyEasy}) CHECK(!Mod::make(id).isCompatibleWith(da));
}

// --- ModReplayV6Test.kt -------------------------------------------------------------

TEST_CASE("RV6: old object stacking") {
    Beatmap b(GameMode::Droid);
    b.hitObjects.add(std::make_unique<HitCircle>(0.0, Vector2(0.f), true, 0));
    b.hitObjects.add(std::make_unique<HitCircle>(75.0, Vector2(0.f), true, 0));

    auto playable = b.convert(GameMode::Droid, ModSet{ModId::ReplayV6});
    const auto& objs = playable->hitObjects.objects;
    CHECK_EQ(0, objs[0]->difficultyStackHeight());
    CHECK_EQ(1, objs[1]->difficultyStackHeight());
    CHECK_EQ(4.f, objs[0]->stackOffsetMultiplier());
    CHECK_EQ(4.f, objs[1]->stackOffsetMultiplier());
}

// --- ModFreezeFrameTest.kt ----------------------------------------------------------

TEST_CASE("FR: fade-in adjustment") {
    Beatmap b(GameMode::Droid);
    b.difficulty.setAR(10.f);
    b.hitObjects.add(std::make_unique<HitCircle>(0.0, Vector2(0.f), true, 0));
    b.hitObjects.add(std::make_unique<HitCircle>(100.0, Vector2(0.f), false, 0));
    b.hitObjects.add(std::make_unique<Slider>(
        200.0, Vector2(0.f), 3, SliderPath(SliderPathType::Linear, {Vector2(0.f), Vector2(200.f)}, 200.0), false, 0,
        std::vector<std::vector<HitSampleInfo>>{}));
    b.hitObjects.add(std::make_unique<Spinner>(20000.0, 25000.0, false));

    BeatmapProcessor processor(b);
    processor.preProcess();
    for (auto& o : b.hitObjects.objects) o->applyDefaults(b.controlPoints, b.difficulty, b.mode);
    processor.postProcess();

    me::applyToBeatmap(Mod::make(ModId::FreezeFrame), b);

    const auto& o = b.hitObjects.objects;
    const auto& slider = static_cast<const Slider&>(*o[2]);
    CHECK_NEAR(450.0, o[0]->timePreempt, 1e-3);
    CHECK_NEAR(550.0, o[1]->timePreempt, 1e-3);
    CHECK_NEAR(650.0, slider.timePreempt, 1e-3);
    REQUIRE(slider.nestedHitObjects().size() == 9);
    const auto& n = slider.nestedHitObjects();
    CHECK_NEAR(650.0, n[0]->timePreempt, 1e-3);
    CHECK(n[1]->kind() == HitObjectKind::SliderTick);
    CHECK_NEAR(797.0, n[1]->timePreempt, 1e-3);
    CHECK_NEAR(4650.0, n[2]->timePreempt, 1e-3);
    CHECK_NEAR(8200.0, n[4]->timePreempt, 1e-3);
    CHECK_NEAR(4000.0, n[6]->timePreempt, 1e-3);
    CHECK_NEAR(700.0, n[7]->timePreempt, 1e-3);
    CHECK_NEAR(450.0, o[3]->timePreempt, 1e-3);
}

// --- ModHiddenTest.kt / ModTraceableTest.kt ------------------------------------------

TEST_CASE("HD: object fade-in adjustment") {
    Beatmap b(GameMode::Standard);
    b.difficulty.setAR(5.f);
    auto circle = std::make_unique<HitCircle>(0.0, Vector2(0.f), true, 0);
    circle->applyDefaults(b.controlPoints, b.difficulty, b.mode);
    HitObject& c = b.hitObjects.add(std::move(circle));

    me::applyToBeatmap(Mod::make(ModId::Hidden), b);
    CHECK_NEAR(480.0, c.timeFadeIn, 1e-5);
}

TEST_CASE("HD/TC: first adjustable object skips spinners") {
    for (ModId id : {ModId::Hidden, ModId::Traceable}) {
        Beatmap b(GameMode::Standard);
        b.hitObjects.add(std::make_unique<Spinner>(0.0, 500.0, true));
        b.hitObjects.add(std::make_unique<HitCircle>(1000.0, Vector2(0.f), true, 0));
        const Mod m = Mod::make(id);
        me::applyToBeatmap(m, b);
        REQUIRE(m.firstObject != nullptr);
        CHECK(m.firstObject->kind() == HitObjectKind::Circle);
    }
}

// --- ModPreciseTest.kt ---------------------------------------------------------------

TEST_CASE("PR: hit window application (circle, slider head only, not spinner)") {
    const Mod pr = Mod::make(ModId::Precise);

    HitCircle c(0.0, Vector2(0.f), true, 0);
    c.applyDefaults(BeatmapControlPoints(), BeatmapDifficulty(), GameMode::Droid);
    me::applyToHitObject(pr, GameMode::Droid, c, kNone);
    CHECK(c.hitWindow.type == HitWindow::Type::PreciseDroid);
    CHECK_EQ(5.0, c.hitWindow.overallDifficulty);

    Slider s(0.0, Vector2(0.f), 0, SliderPath(SliderPathType::Linear, {Vector2(0.f), Vector2(100, 0)}, 100.0), true, 0, {});
    s.applyDefaults(BeatmapControlPoints(), BeatmapDifficulty(), GameMode::Droid);
    me::applyToHitObject(pr, GameMode::Droid, s, kNone);
    CHECK(s.hitWindow.type == HitWindow::Type::Empty);
    CHECK(s.head()->hitWindow.type == HitWindow::Type::PreciseDroid);
    CHECK_EQ(5.0, s.head()->hitWindow.overallDifficulty);

    Spinner sp(0.0, 1000.0, true);
    sp.applyDefaults(BeatmapControlPoints(), BeatmapDifficulty(), GameMode::Droid);
    me::applyToHitObject(pr, GameMode::Droid, sp, kNone);
    CHECK(sp.hitWindow.type == HitWindow::Type::Empty);
}

// --- Rate / time-ramp / toString tests -------------------------------------------------

TEST_CASE("Rate mods: track rate multipliers") {
    CHECK_EQ(1.5f, Mod::make(ModId::DoubleTime).trackRateMultiplier);
    CHECK_EQ(1.5f, Mod::make(ModId::NightCore).trackRateMultiplier);
    CHECK_EQ(0.75f, Mod::make(ModId::HalfTime).trackRateMultiplier);
    CHECK_EQ(1.3781248f, Mod::make(ModId::OldNightCore).trackRateMultiplier);
}

TEST_CASE("toString: CS, MR, time ramp") {
    CHECK_EQ(std::string("CS (1.25x)"), Mod::customSpeed(1.25f).toString());

    Mod mr = Mod::make(ModId::Mirror);
    mr.reflection = MirrorType::Horizontal;
    CHECK_EQ(std::string("MR (\xE2\x86\x94)"), mr.toString());
    mr.reflection = MirrorType::Vertical;
    CHECK_EQ(std::string("MR (\xE2\x86\x95)"), mr.toString());
    mr.reflection = MirrorType::Both;
    CHECK_EQ(std::string("MR (\xE2\x86\x94, \xE2\x86\x95)"), mr.toString());

    CHECK_EQ(std::string("WU (1.00x - 1.50x)"), Mod::make(ModId::WindUp).toString());
}

TEST_CASE("WU/WD: initial and final rate stay ordered") {
    Mod wu = Mod::make(ModId::WindUp);
    wu.setInitialRate(1.f);
    wu.setFinalRate(1.5f);
    CHECK(wu.initialRate < wu.finalRate);
    wu.setInitialRate(1.6f);
    CHECK(wu.initialRate < wu.finalRate);

    Mod wd = Mod::make(ModId::WindDown);
    wd.setInitialRate(1.f);
    wd.setFinalRate(0.75f);
    CHECK(wd.initialRate > wd.finalRate);
    wd.setInitialRate(0.7f);
    CHECK(wd.initialRate > wd.finalRate);
}

TEST_CASE("ModSet: incompatible mods are evicted (ModHashMap.put)") {
    ModSet s{ModId::DoubleTime};
    s.add(Mod::make(ModId::HalfTime));
    CHECK(!s.has(ModId::DoubleTime));
    CHECK(s.has(ModId::HalfTime));

    s.add(Mod::make(ModId::HardRock));
    s.add(Mod::make(ModId::Mirror));
    CHECK(!s.has(ModId::HardRock));
    CHECK(s.has(ModId::Mirror));
}

// --- ScoreMultiplierCalculatorTest.kt + formula checks ---------------------------------

TEST_CASE("Score multiplier: HalfTime + Custom Speed is clamped to 0.1") {
    ModSet s{ModId::HalfTime};
    s.add(Mod::customSpeed(0.5f));
    CHECK_NEAR(0.1, me::scoreMultiplier(s, nullptr), 1e-6);
}

TEST_CASE("Score multiplier: single mods (values from ScoreMultiplierCalculator.kt)") {
    CHECK_NEAR(1.0, me::scoreMultiplier(ModSet{}, nullptr), 1e-12);
    CHECK_NEAR(0.5, me::scoreMultiplier(ModSet{ModId::NoFail}, nullptr), 1e-12);
    CHECK_NEAR(0.8, me::scoreMultiplier(ModSet{ModId::Easy}, nullptr), 1e-12);
    CHECK_NEAR(1.04, me::scoreMultiplier(ModSet{ModId::HardRock}, nullptr), 1e-12);
    CHECK_NEAR(1.06, me::scoreMultiplier(ModSet{ModId::Hidden}, nullptr), 1e-12);
    CHECK_NEAR(1.2, me::scoreMultiplier(ModSet{ModId::Flashlight}, nullptr), 1e-12);
    CHECK_NEAR(1.23, me::scoreMultiplier(ModSet{ModId::DoubleTime}, nullptr), 1e-12);
    CHECK_NEAR(0.625, me::scoreMultiplier(ModSet{ModId::HalfTime}, nullptr), 1e-12);
    CHECK_NEAR(1.06, me::scoreMultiplier(ModSet{ModId::Precise}, nullptr), 1e-12);  // no difficulty

    const BeatmapDifficulty od5;  // OD 5 -> 1.02 + 0.08 * 0.25
    CHECK_NEAR(1.04, me::scoreMultiplier(ModSet{ModId::Precise}, &od5), 1e-12);

    // FL + FR combination: 1 + (1.2 - 1) / 2
    CHECK_NEAR(1.1, me::scoreMultiplier(ModSet{ModId::Flashlight, ModId::FreezeFrame}, nullptr), 1e-12);
}

// --- ModRandom ----------------------------------------------------------------------

TEST_CASE("RD: a seed always gives the same map, and objects stay in the playfield") {
    Beatmap b(GameMode::Droid);
    for (int i = 0; i < 40; ++i)
        b.hitObjects.add(std::make_unique<HitCircle>(i * 250.0, Vector2(50.f + (i % 8) * 55.f, 60.f + (i % 5) * 60.f), i % 4 == 0, 0));
    auto play = [&](int seed) {
        Mod rd = Mod::make(ModId::Random);
        rd.setSeed(seed);
        ModSet mods;
        mods.add(rd);
        std::vector<Vector2> out;
        const auto playable = b.convert(GameMode::Droid, mods);
        for (const auto& h : playable->hitObjects.objects) out.push_back(h->position());
        return out;
    };
    const auto a = play(1234), again = play(1234), other = play(99);
    CHECK_EQ(a.size(), again.size());
    bool same = true, differs = false;
    for (size_t i = 0; i < a.size(); ++i) {
        same = same && a[i] == again[i];
        differs = differs || a[i] != other[i];
        CHECK(a[i].x >= 0 && a[i].x <= 512 && a[i].y >= 0 && a[i].y <= 384);
    }
    CHECK(same);
    CHECK_EQ(size_t(40), a.size());
    CHECK(differs);
}
