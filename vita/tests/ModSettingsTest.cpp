// Mod settings processing, APIMod JSON, Java number formatting, and a port of
// LegacyModConverterTest.kt (expected values copied from the Kotlin test).

#include "TestFramework.h"
#include "math/JavaNumbers.h"
#include "mods/ModSettings.h"

using namespace odv;

// --- Java number formatting ---------------------------------------------------------

TEST_CASE("Float.toString matches Java for typical values") {
    CHECK_EQ(std::string("1.0"), jvm::floatToString(1.f));
    CHECK_EQ(std::string("0.75"), jvm::floatToString(0.75f));
    CHECK_EQ(std::string("1.25"), jvm::floatToString(1.25f));
    CHECK_EQ(std::string("0.1"), jvm::floatToString(0.1f));
    CHECK_EQ(std::string("0.3"), jvm::floatToString(0.3f));
    CHECK_EQ(std::string("100.0"), jvm::floatToString(100.f));
    CHECK_EQ(std::string("1234567.0"), jvm::floatToString(1234567.f));
    CHECK_EQ(std::string("1.0E7"), jvm::floatToString(1e7f));
    CHECK_EQ(std::string("1.6777216E7"), jvm::floatToString(16777216.f));
    CHECK_EQ(std::string("0.001"), jvm::floatToString(0.001f));
    CHECK_EQ(std::string("1.0E-4"), jvm::floatToString(1e-4f));
    CHECK_EQ(std::string("0.8333333"), jvm::floatToString(50.f / 60.f));
    CHECK_EQ(std::string("-0.0"), jvm::floatToString(-0.f));
    CHECK_EQ(std::string("NaN"), jvm::floatToString(std::nanf("")));
    CHECK_EQ(std::string("-Infinity"), jvm::floatToString(-INFINITY));
}

TEST_CASE("preciseRoundBy rounds the decimal string half-up") {
    CHECK_EQ(1.01f, jvm::preciseRoundBy(1.005f, 2));  // "1.005" -> 1.01 (binary value is below 1.005)
    CHECK_EQ(0.13f, jvm::preciseRoundBy(0.125f, 2));
    CHECK_EQ(2.68f, jvm::preciseRoundBy(2.675f, 2));
    CHECK_EQ(0.33f, jvm::preciseRoundBy(1.f / 3, 2));
    CHECK_EQ(-1.5f, jvm::preciseRoundBy(-1.45f, 1));
    CHECK_EQ(10.f, jvm::preciseRoundBy(9.96f, 1));
    CHECK_EQ(0.f, jvm::preciseRoundBy(0.004f, 2));
    CHECK_EQ(0.01f, jvm::preciseRoundBy(0.005f, 2));
}

TEST_CASE("Kotlin toFloatOrNull / toIntOrNull grammar") {
    CHECK(jvm::toFloatOrNull("1.5") == 1.5f);
    CHECK(jvm::toFloatOrNull(" 2.5f ") == 2.5f);
    CHECK(jvm::toFloatOrNull("1e2") == 100.f);
    CHECK(jvm::toFloatOrNull(".5") == 0.5f);
    CHECK(!jvm::toFloatOrNull("1,5"));
    CHECK(!jvm::toFloatOrNull("abc"));
    CHECK(!jvm::toFloatOrNull(""));
    CHECK(jvm::toIntOrNull("-42") == -42);
    CHECK(jvm::toIntOrNull("+7") == 7);
    CHECK(!jvm::toIntOrNull("1.0"));
    CHECK(!jvm::toIntOrNull("2147483648"));
    CHECK(jvm::toIntOrNull("-2147483648") == INT32_MIN);
}

// --- Setting processing ---------------------------------------------------------------

TEST_CASE("Settings snap to their step and round to their precision") {
    CHECK_EQ(1.25f, Mod::customSpeed(1.23f).trackRateMultiplier);
    CHECK_EQ(2.f, Mod::customSpeed(3.f).trackRateMultiplier);
    CHECK_EQ(1.1f, Mod::customSpeed(1.1f).trackRateMultiplier);

    Mod da = Mod::difficultyAdjust(4.04f, 9.96f, std::nullopt, 20.f);
    CHECK_EQ(4.f, *da.cs);
    CHECK_EQ(10.f, *da.ar);
    CHECK(!da.od);
    CHECK_EQ(11.f, *da.hp);

    Mod fl = Mod::make(ModId::Flashlight);
    fl.setFollowDelay(0.3f);  // step 0.12 from 0.12: 1.5 steps -> 2 (half-even) -> 0.36
    CHECK_EQ(0.36f, fl.followDelay);
    // (1.55f - 0.5f) / 0.1f is 10.499999 in float, so Kotlin snaps 1.55 down to 1.5.
    fl.setSizeMultiplier(1.55f);
    CHECK_EQ(1.5f, fl.sizeMultiplier);

    // Integer settings snap through a float, as Kotlin does: large seeds lose precision.
    Mod rd = Mod::make(ModId::Random);
    rd.setSeed(123456789);
    CHECK_EQ(123456792, *rd.seed);
    rd.setSeed(-5);
    CHECK_EQ(0, *rd.seed);
}

TEST_CASE("Muted: inverse muting raises the combo count minimum") {
    Mod mu = Mod::make(ModId::Muted);
    mu.setMuteComboCount(0);
    CHECK_EQ(0, mu.muteComboCount);
    mu.setInverseMuting(true);
    CHECK_EQ(1, mu.muteComboCount);
    mu.setMuteComboCount(600);
    CHECK_EQ(500, mu.muteComboCount);
}

TEST_CASE("Relevance and user-playability") {
    CHECK(!Mod::customSpeed(1.f).isRelevant());
    CHECK(Mod::customSpeed(1.5f).isRelevant());
    CHECK(Mod::make(ModId::DoubleTime).isRelevant());
    CHECK(!Mod::make(ModId::DifficultyAdjust).isRelevant());
    CHECK(Mod::difficultyAdjust(5.f).isRelevant());
    CHECK(Mod::make(ModId::ApproachDifferent).isRelevant());  // default style is Gravity, not Linear
    Mod ad = Mod::make(ModId::ApproachDifferent);
    ad.style = 0;
    CHECK(!ad.isRelevant());
    CHECK(!Mod::make(ModId::ReplayV6).isUserPlayable());
}

// --- APIMod JSON ------------------------------------------------------------------------

TEST_CASE("Serialize: acronyms, non-default settings only, filters") {
    CHECK_EQ(std::string("[]"), mod_settings::serialize(ModSet{}));
    CHECK_EQ(std::string(R"([{"acronym":"DT"},{"acronym":"HD"}])"),
             mod_settings::serialize(ModSet{ModId::Hidden, ModId::DoubleTime}));
    CHECK_EQ(std::string(R"([{"acronym":"CS","settings":{"rateMultiplier":1.25}}])"),
             mod_settings::serialize(ModSet{Mod::customSpeed(1.25f)}));
    CHECK_EQ(std::string(R"([{"acronym":"DA","settings":{"cs":4.0,"od":8.5}}])"),
             mod_settings::serialize(ModSet{Mod::difficultyAdjust(4.f, std::nullopt, 8.5f)}));

    ModSet withV6{ModId::Hidden, ModId::ReplayV6};
    CHECK_EQ(std::string(R"([{"acronym":"HD"},{"acronym":"RV6"}])"), mod_settings::serialize(withV6));
    CHECK_EQ(std::string(R"([{"acronym":"HD"}])"), mod_settings::serialize(withV6, false));

    // Irrelevant mods are dropped unless asked for.
    ModSet irrelevant{Mod::customSpeed(1.f), Mod::make(ModId::DifficultyAdjust)};
    CHECK_EQ(std::string("[]"), mod_settings::serialize(irrelevant));
    CHECK_EQ(std::string(R"([{"acronym":"CS"},{"acronym":"DA"}])"), mod_settings::serialize(irrelevant, true, true));
}

TEST_CASE("Serialize/deserialize round trip keeps every setting") {
    Mod fl = Mod::make(ModId::Flashlight);
    fl.setFollowDelay(0.24f);
    fl.setSizeMultiplier(1.5f);
    fl.comboBasedSize = false;
    Mod mr = Mod::make(ModId::Mirror);
    mr.reflection = MirrorType::Vertical;
    Mod wu = Mod::make(ModId::WindUp);
    wu.setInitialRate(1.2f);
    wu.setFinalRate(1.8f);
    Mod mu = Mod::make(ModId::Muted);
    mu.setInverseMuting(true);
    mu.setMuteComboCount(250);
    mu.enableMetronome = false;
    Mod rd = Mod::make(ModId::Random);
    rd.setSeed(1234);
    rd.setAngleSharpness(3.5f);
    Mod hd = Mod::make(ModId::Hidden);
    hd.onlyFadeApproachCircles = true;

    ModSet original{fl, mr, wu, mu, rd, hd, Mod::difficultyAdjust(std::nullopt, 9.5f), Mod::customSpeed(0.85f)};
    const std::string json = mod_settings::serialize(original);
    const ModSet back = mod_settings::deserialize(json);

    REQUIRE(back.all().size() == original.all().size());
    CHECK_EQ(json, mod_settings::serialize(back));

    const Mod* f = back.find(ModId::Flashlight);
    REQUIRE(f != nullptr);
    CHECK_EQ(0.24f, f->followDelay);
    CHECK_EQ(1.5f, f->sizeMultiplier);
    CHECK(!f->comboBasedSize);
    CHECK(back.find(ModId::Mirror)->reflection == MirrorType::Vertical);
    CHECK_EQ(1.2f, back.find(ModId::WindUp)->initialRate);
    CHECK_EQ(1.8f, back.find(ModId::WindUp)->finalRate);
    CHECK_EQ(250, back.find(ModId::Muted)->muteComboCount);
    CHECK(back.find(ModId::Muted)->inverseMuting);
    CHECK(!back.find(ModId::Muted)->enableMetronome);
    CHECK_EQ(1234, *back.find(ModId::Random)->seed);
    CHECK_EQ(3.5f, back.find(ModId::Random)->angleSharpness);
    CHECK(back.find(ModId::Hidden)->onlyFadeApproachCircles);
    CHECK_EQ(9.5f, *back.find(ModId::DifficultyAdjust)->ar);
    CHECK_EQ(0.85f, back.find(ModId::CustomSpeed)->trackRateMultiplier);
}

TEST_CASE("Deserialize: Kotlin accessor leniency and legacy DA format") {
    // JsonPrimitive.floatOrNull also reads quoted numbers.
    ModSet q = mod_settings::deserialize(R"([{"acronym":"CS","settings":{"rateMultiplier":"1.5"}}])");
    CHECK_EQ(1.5f, q.find(ModId::CustomSpeed)->trackRateMultiplier);

    // Unparseable -> default.
    ModSet bad = mod_settings::deserialize(R"([{"acronym":"CS","settings":{"rateMultiplier":"fast"}}])");
    CHECK_EQ(1.f, bad.find(ModId::CustomSpeed)->trackRateMultiplier);

    // {"adjusted": x, "original": y} object format still found in some replays.
    ModSet da = mod_settings::deserialize(R"([{"acronym":"DA","settings":{"cs":{"adjusted":7.0,"original":4.0},"hp":null}}])");
    CHECK_EQ(7.f, *da.find(ModId::DifficultyAdjust)->cs);
    CHECK(!da.find(ModId::DifficultyAdjust)->hp);

    // Unknown acronyms are skipped; incompatible mods evict each other as they load.
    ModSet mixed = mod_settings::deserialize(R"([{"acronym":"XX"},{"acronym":"HR"},{"acronym":"MR"}])");
    CHECK_EQ(size_t(1), mixed.all().size());
    CHECK(mixed.has(ModId::Mirror));

    CHECK(mod_settings::deserialize("").empty());

    bool threw = false;
    try {
        mod_settings::deserialize(R"([{"acronym":"MR","settings":{"flippedAxes":7}}])");
    } catch (const std::invalid_argument&) {
        threw = true;  // entries[7] throws IndexOutOfBounds in Kotlin
    }
    CHECK(threw);
}

TEST_CASE("Deserialize: Wind Up settings load in order with their cross-checks") {
    // initialRate 1.9 >= default final 1.5 -> final becomes 1.95; then final 1.5 <=
    // initial 1.9 -> initial becomes 1.45. Kotlin ends at 1.45x - 1.5x.
    ModSet wu = mod_settings::deserialize(R"([{"acronym":"WU","settings":{"initialRate":1.9,"finalRate":1.5}}])");
    CHECK_EQ(1.45f, wu.find(ModId::WindUp)->initialRate);
    CHECK_EQ(1.5f, wu.find(ModId::WindUp)->finalRate);
}

TEST_CASE("Old Night Core serialises as NC and loads back as Night Core") {
    const std::string json = mod_settings::serialize(ModSet{ModId::OldNightCore});
    CHECK_EQ(std::string(R"([{"acronym":"NC"}])"), json);
    ModSet back = mod_settings::deserialize(json);
    CHECK(back.has(ModId::NightCore));
    CHECK_EQ(1.5f, back.find(ModId::NightCore)->trackRateMultiplier);
}

// --- LegacyModConverterTest.kt ------------------------------------------------------------

TEST_CASE("LegacyModConverter: GameMod conversion") {
    using legacy_mods::GameMod;
    ModSet map = legacy_mods::convert({GameMod::DoubleTime, GameMod::Traceable, GameMod::Easy}, "");
    CHECK_EQ(size_t(3), map.all().size());
    CHECK(map.has(ModId::DoubleTime));
    CHECK(map.has(ModId::Traceable));
    CHECK(map.has(ModId::Easy));
}

TEST_CASE("LegacyModConverter: GameMod conversion with extra string") {
    using legacy_mods::GameMod;
    ModSet map = legacy_mods::convert({GameMod::DoubleTime, GameMod::Traceable, GameMod::NoFail},
                                      "x1.10|FLD0.24|CS2.5|AR7.6|OD10.0|HP5.0");
    CHECK_EQ(size_t(6), map.all().size());
    CHECK(map.has(ModId::DoubleTime));
    CHECK(map.has(ModId::Traceable));
    CHECK(map.has(ModId::NoFail));

    REQUIRE(map.find(ModId::CustomSpeed) != nullptr);
    CHECK_EQ(1.1f, map.find(ModId::CustomSpeed)->trackRateMultiplier);
    REQUIRE(map.find(ModId::Flashlight) != nullptr);
    CHECK_EQ(0.24f, map.find(ModId::Flashlight)->followDelay);
    const Mod* da = map.find(ModId::DifficultyAdjust);
    REQUIRE(da != nullptr);
    CHECK_EQ(2.5f, *da->cs);
    CHECK_EQ(7.6f, *da->ar);
    CHECK_EQ(10.0f, *da->od);
    CHECK_EQ(5.0f, *da->hp);
}

TEST_CASE("LegacyModConverter: mod string conversion") {
    ModSet m = legacy_mods::convert("rhd");
    CHECK_EQ(size_t(3), m.all().size());
    CHECK(m.has(ModId::DoubleTime));
    CHECK(m.has(ModId::HardRock));
    CHECK(m.has(ModId::Hidden));
}

TEST_CASE("LegacyModConverter: mod string with only extra mod string") {
    ModSet m = legacy_mods::convert("|x1.25");
    CHECK_EQ(size_t(1), m.all().size());
    REQUIRE(m.find(ModId::CustomSpeed) != nullptr);
    CHECK_EQ(1.25f, m.find(ModId::CustomSpeed)->trackRateMultiplier);
}

TEST_CASE("LegacyModConverter: mod string conversion without migration") {
    ModSet m = legacy_mods::convert("rhdm");
    CHECK_EQ(size_t(4), m.all().size());
    CHECK(m.has(ModId::DoubleTime));
    CHECK(m.has(ModId::HardRock));
    CHECK(m.has(ModId::Hidden));
    CHECK(m.has(ModId::SmallCircle));
}

TEST_CASE("LegacyModConverter: mod string conversion with migration") {
    BeatmapDifficulty difficulty;
    difficulty.difficultyCS = difficulty.gameplayCS = 4.f;
    ModSet m = legacy_mods::convert("hdm", &difficulty);
    CHECK_EQ(size_t(3), m.all().size());
    CHECK(m.has(ModId::DoubleTime));
    CHECK(m.has(ModId::Hidden));
    REQUIRE(m.find(ModId::DifficultyAdjust) != nullptr);
    CHECK_EQ(8.f, *m.find(ModId::DifficultyAdjust)->cs);
}

TEST_CASE("LegacyModConverter: comma decimal separator") {
    ModSet m = legacy_mods::convert("|AR9,5");
    REQUIRE(m.find(ModId::DifficultyAdjust) != nullptr);
    CHECK_EQ(9.5f, *m.find(ModId::DifficultyAdjust)->ar);
}
