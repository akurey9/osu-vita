// Port of SkinDataTest.kt (expected values copied from the Kotlin test), plus
// skin.ini parsing/conversion, the skin.json/skin.ini choice, and texture
// resolution (no Kotlin tests for those).

#include "TestFramework.h"
#include "skin/Skin.h"
#include "skin/SkinIni.h"
#include "skin/SkinTextures.h"

using namespace odv;
using namespace odv::skin;

namespace {
json::Value obj(const std::string& text) { return json::parse(text); }
}

// --- SkinDataTest.kt ------------------------------------------------------------------------------

TEST_CASE("IntegerSkinData: defaults and setFromJson") {
    IntegerSkinData a("testTag", 42);
    CHECK_EQ(42, a.currentValue);
    CHECK(a.isDefault());
    IntegerSkinData b("testTag");
    CHECK_EQ(0, b.currentValue);

    IntegerSkinData c("testTag", 10);
    c.setFromJson(obj(R"({"testTag":100})"));
    CHECK_EQ(100, c.currentValue);
    CHECK(!c.isDefault());
    c.setFromJson(obj("{}"));
    CHECK_EQ(10, c.currentValue);
    CHECK(c.isDefault());

    IntegerSkinData d("testTag");
    d.setFromJson(obj(R"({"testTag":-50})"));
    CHECK_EQ(-50, d.currentValue);

    IntegerSkinData e("testTag", 0);
    e.setFromJson(obj(R"({"testTag":5})"));
    CHECK_EQ(5, e.currentValue);
    e.setFromJson(obj(R"({"testTag":15})"));
    CHECK_EQ(15, e.currentValue);
}

TEST_CASE("FloatSkinData: defaults and setFromJson") {
    FloatSkinData a("testTag", 3.14f);
    CHECK_EQ(3.14f, a.currentValue);
    CHECK(a.isDefault());
    FloatSkinData b("testTag");
    CHECK_EQ(0.f, b.currentValue);

    FloatSkinData c("testTag", 1.f);
    c.setFromJson(obj(R"({"testTag":2.5})"));
    CHECK_EQ(2.5f, c.currentValue);
    CHECK(!c.isDefault());
    c.setFromJson(obj(R"({"testTag":10})"));  // integer converts to float
    CHECK_EQ(10.f, c.currentValue);
    c.setFromJson(obj("{}"));
    CHECK_EQ(1.f, c.currentValue);
    c.setFromJson(obj(R"({"testTag":-1.5})"));
    CHECK_EQ(-1.5f, c.currentValue);
    c.setFromJson(obj(R"({"testTag":0})"));
    CHECK_EQ(0.f, c.currentValue);
}

TEST_CASE("BooleanSkinData: defaults and setFromJson") {
    CHECK(BooleanSkinData("t", true).currentValue);
    CHECK(!BooleanSkinData("t", false).currentValue);
    CHECK(!BooleanSkinData("t").currentValue);
    BooleanSkinData b("testTag", false);
    b.setFromJson(obj(R"({"testTag":true})"));
    CHECK(b.currentValue);
    CHECK(!b.isDefault());
    b.setFromJson(obj(R"({"testTag":false})"));
    CHECK(!b.currentValue);
    BooleanSkinData m("testTag", true);
    m.setFromJson(obj("{}"));
    CHECK(m.currentValue);
    CHECK(m.isDefault());
}

TEST_CASE("StringSkinData: defaults and setFromJson") {
    const StringSkinData empty("t"), withDefault("t", "default");
    CHECK_EQ(std::string(""), empty.currentValue);
    CHECK_EQ(std::string("default"), withDefault.currentValue);
    StringSkinData s("testTag", "initial");
    s.setFromJson(obj(R"({"testTag":"newValue"})"));
    CHECK_EQ(std::string("newValue"), s.currentValue);
    CHECK(!s.isDefault());
    s.setFromJson(obj(R"({"testTag":""})"));
    CHECK_EQ(std::string(""), s.currentValue);
    s.setFromJson(obj("{}"));
    CHECK_EQ(std::string("initial"), s.currentValue);
    s.setFromJson(obj(R"x({"testTag":"!@#$%^&*()"})x"));
    CHECK_EQ(std::string("!@#$%^&*()"), s.currentValue);
    s.setFromJson(obj(R"({"testTag":"Hello 世界 🎮"})"));
    CHECK_EQ(std::string("Hello \xE4\xB8\x96\xE7\x95\x8C \xF0\x9F\x8E\xAE"), s.currentValue);
    s.setFromJson(obj(R"({"testTag":"  spaces  "})"));
    CHECK_EQ(std::string("  spaces  "), s.currentValue);
    StringSkinData n("test");
    n.setFromJson(obj(R"({"test":"12345"})"));
    CHECK_EQ(std::string("12345"), n.currentValue);
}

TEST_CASE("ColorSkinData: hex parsing and fallbacks") {
    ColorSkinData none("testTag");
    CHECK(!none.currentValue.has_value());
    CHECK(none.isDefault());

    const SkinColor red = SkinColor::rgb(255, 0, 0);
    ColorSkinData custom("testTag", red);
    CHECK(*custom.currentValue == red);

    auto expect = [](const char* hex, int r, int g, int b) {
        ColorSkinData c("testTag", SkinColor::rgb(0, 0, 0));
        c.setFromJson(json::parse(std::string(R"({"testTag":")") + hex + "\"}"));
        REQUIRE(c.currentValue.has_value());
        CHECK_EQ(r, c.currentValue->red());
        CHECK_EQ(g, c.currentValue->green());
        CHECK_EQ(b, c.currentValue->blue());
        CHECK_EQ(255, c.currentValue->alpha());
    };
    expect("FF0000", 255, 0, 0);
    expect("#00FF00", 0, 255, 0);
    expect("000000", 0, 0, 0);
    expect("FFFFFF", 255, 255, 255);
    expect("0000FF", 0, 0, 255);
    expect("808080", 128, 128, 128);
    expect("FFFF00", 255, 255, 0);
    expect("ff00ff", 255, 0, 255);
    expect("#FfAaBb", 255, 170, 187);

    const SkinColor grey = SkinColor::rgb(100, 100, 100);
    ColorSkinData revert("testTag", grey);
    revert.setFromJson(obj(R"({"testTag":"FF0000"})"));
    CHECK(!revert.isDefault());
    revert.setFromJson(obj(R"({"testTag":""})"));
    CHECK(*revert.currentValue == grey);
    revert.setFromJson(obj(R"({"testTag":"0000FF"})"));
    revert.setFromJson(obj("{}"));
    CHECK(revert.isDefault());
    revert.setFromJson(obj(R"({"testTag":"FFFFFF"})"));
    revert.setFromJson(obj(R"({"testTag":null})"));
    CHECK(revert.isDefault());

    ColorSkinData invalid("testTag", SkinColor::rgb(200, 200, 200));
    invalid.setFromJson(obj(R"({"testTag":"INVALIDHEX"})"));
    CHECK(invalid.isDefault());
}

TEST_CASE("SkinData: tags, isDefault, extreme ints") {
    const IntegerSkinData intData("intTag", 10);
    const ColorSkinData colorData("colorTag");
    CHECK_EQ(std::string("intTag"), intData.tag);
    CHECK_EQ(std::string("colorTag"), colorData.tag);
    IntegerSkinData i("test", 42);
    i.currentValue = 43;
    CHECK(!i.isDefault());
    i.currentValue = 42;
    CHECK(i.isDefault());
    IntegerSkinData x("test", INT32_MIN);
    CHECK_EQ(INT32_MIN, x.currentValue);
    x.setFromJson(obj(R"({"test":2147483647})"));
    CHECK_EQ(INT32_MAX, x.currentValue);
}

// --- org.json leniency ------------------------------------------------------------------------------

TEST_CASE("org.json opt* accessors coerce like Android's JSONObject") {
    const auto o = obj(R"({"s":"12.7","b":"TRUE","n":3.9,"l":4294967297,"x":null,"arr":[1,2]})");
    CHECK_EQ(12, jsonopt::optInt(o, "s", 0));       // (int) Double.parseDouble("12.7")
    CHECK_EQ(3, jsonopt::optInt(o, "n", 0));        // Double.intValue
    CHECK_EQ(1, jsonopt::optInt(o, "l", 0));        // Long.intValue wraps
    CHECK_EQ(7, jsonopt::optInt(o, "x", 7));        // null -> fallback
    CHECK(jsonopt::optBoolean(o, "b", false));      // "TRUE" equalsIgnoreCase
    CHECK_NEAR(12.7, jsonopt::optDouble(o, "s", 0), 1e-12);
    CHECK_EQ(std::string("3.9"), jsonopt::optString(o, "n", ""));
    CHECK_EQ(std::string("null"), jsonopt::optString(o, "x", "fb"));
    CHECK_EQ(std::string("[1,2]"), jsonopt::optString(o, "arr", ""));
    CHECK(jsonopt::isNull(o, "x"));
    CHECK(jsonopt::isNull(o, "missing"));
}

// --- skin.ini ------------------------------------------------------------------------------------------

namespace {
const char* kSkinIni =
    "\xEF\xBB\xBF[General]\r\n"
    "Name: Test Skin\r\n"
    "CursorRotate: 0\r\n"
    "SliderBallFlip: 1\r\n"
    "AnimationFramerate: 30\r\n"
    "// a comment\r\n"
    "[Colours]\r\n"
    "Combo1: 255,0,0\r\n"
    "Combo2 : 0, 255, 0 // green\r\n"
    "Combo4: 0,0,255\r\n"
    "SliderBorder: 255,255,255\r\n"
    "SliderTrackOverride: 250,10,20\r\n"
    "SongSelectActiveText: 1,2,3\r\n"
    "[Fonts]\r\n"
    "HitCirclePrefix: fonts/num\r\n"
    "HitCircleOverlap: 3\r\n"
    "Weird-Key: ignored\r\n";
} // namespace

TEST_CASE("IniReader types values like SkinIniReader.parseObject") {
    IniReader ini(kSkinIni);
    CHECK(std::get<std::string>(*ini.get("General", "Name")) == "Test Skin");
    CHECK(std::get<bool>(*ini.get("General", "CursorRotate")) == false);
    CHECK(std::get<int>(*ini.get("General", "AnimationFramerate")) == 30);
    CHECK(ini.getInts("Colours", "Combo1") != nullptr);
    CHECK(ini.get("Colours", "Combo2") == nullptr);  // "Combo2 " has a space: not a valid key
    CHECK(ini.get("Fonts", "Weird-Key") == nullptr);
    CHECK(std::get<int>(*ini.get("Fonts", "HitCircleOverlap")) == 3);

    IniReader numbers("[S]\nA: 1.5\nB: -7\nC: 1,2 // x\nD: 99999999999\nE: 0 // zero\n");
    CHECK(std::get<float>(*numbers.get("S", "A")) == 1.5f);
    CHECK(std::get<int>(*numbers.get("S", "B")) == -7);
    CHECK(std::get<std::vector<int>>(*numbers.get("S", "C")) == std::vector<int>({1, 2}));
    CHECK(std::get<std::string>(*numbers.get("S", "D")) == "99999999999");  // toIntOrNull fails: raw string
    // "0 // zero" is not exactly "0", so it is an Integer (0), not a Boolean.
    CHECK(std::get<int>(*numbers.get("S", "E")) == 0);
    CHECK(numbers.getBool("S", "E") == false);
}

TEST_CASE("skin.ini converts to osu!droid's skin.json structure") {
    const json::Value j = convertToJson(IniReader(kSkinIni));
    Skin s;
    s.load(j);

    CHECK(!s.rotateCursor.currentValue);
    CHECK(s.rotateCursorTrail.currentValue);
    REQUIRE(s.comboColors.size() == size_t(2));  // Combo1 and Combo4 (Combo2 has an invalid key)
    CHECK(s.comboColors[0] == SkinColor::rgb(255, 0, 0));
    CHECK(s.comboColors[1] == SkinColor::rgb(0, 0, 255));
    CHECK(s.forceOverrideComboColor.currentValue);

    REQUIRE(s.sliderBodyColor.currentValue.has_value());
    CHECK(*s.sliderBodyColor.currentValue == SkinColor::rgb(250, 10, 20));
    CHECK(*s.sliderHintColor.currentValue == SkinColor::rgb(255, 25, 35));  // +15, capped at 255
    CHECK(s.sliderHintEnable.currentValue);
    CHECK_EQ(25.f, s.sliderHintWidth.currentValue);
    CHECK_EQ(1.f, s.sliderBodyBaseAlpha.currentValue);
    CHECK(!s.sliderFollowComboColor.currentValue);
    CHECK(s.isForceOverrideSliderBorderColor());

    CHECK(s.color("MenuItemSelectedTextColor", SkinColor{}) == SkinColor::rgb(1, 2, 3));
    CHECK(s.color("MenuItemDefaultTextColor", SkinColor{}) == SkinColor::rgb(0, 0, 0));
    CHECK(s.color("MenuItemDefaultColor", SkinColor{}) == SkinColor::fromHexRGB("#EB4999"));

    CHECK_EQ(std::string("fonts/num"), s.hitCirclePrefix.currentValue);
    CHECK_EQ(3.f, s.hitCircleOverlap.currentValue);
    CHECK_EQ(std::string("score"), s.scorePrefix.currentValue);
    CHECK_EQ(30.f, s.animationFramerate.currentValue);
    CHECK_EQ(0.8f, s.comboTextScale.currentValue);
    CHECK(s.useNewLayout.currentValue);
    REQUIRE(s.layout("ModsButton") != nullptr);
    CHECK_EQ(-16.f, s.layout("ModsButton")->yPosition);
    CHECK(std::isnan(s.layout("ModsButton")->xPosition));
    CHECK_EQ(-1.f, s.layout("ModsButton")->scale);

    // Defaults when the skin has nothing.
    Skin d;
    d.load(json::Value::object());
    CHECK_EQ(61.f, d.sliderBodyWidth.currentValue);
    CHECK_EQ(5.2f, d.sliderBorderWidth.currentValue);
    REQUIRE(d.comboColors.size() == size_t(1));
    CHECK(d.comboColors[0] == SkinColor::rgb(255, 255, 255));
    CHECK(!d.sliderBorderColor.currentValue.has_value());
}

TEST_CASE("A colour with fewer than three components fails the conversion, as in Kotlin") {
    bool threw = false;
    try {
        convertToJson(IniReader("[Colours]\nCombo1: 255,0\n"));
    } catch (const IniError&) {
        threw = true;
    }
    CHECK(threw);
    // ResourceManager catches it, and the skin falls back to defaults.
    Skin s;
    s.load(resolveSkinJson(std::nullopt, std::string("[Colours]\nCombo1: 255,0\n")));
    CHECK(s.comboColors.size() == size_t(1));
}

TEST_CASE("skin.json wins; skin.ini only fills missing keys") {
    const std::string skinJson = R"({"ComboColor":{"colors":["#123456"],"forceOverride":false},"Slider":{"sliderBodyWidth":70}})";
    Skin s;
    s.load(resolveSkinJson(skinJson, std::string(kSkinIni)));
    REQUIRE(s.comboColors.size() == size_t(1));
    CHECK(s.comboColors[0] == SkinColor::fromHexRGB("#123456"));
    CHECK(!s.forceOverrideComboColor.currentValue);
    CHECK_EQ(70.f, s.sliderBodyWidth.currentValue);
    CHECK(*s.sliderBodyColor.currentValue == SkinColor::rgb(250, 10, 20));  // merged in from skin.ini
    CHECK(!s.rotateCursor.currentValue);

    Skin bad;
    bad.load(resolveSkinJson(std::string("{not json"), std::string(kSkinIni)));
    CHECK(bad.rotateCursor.currentValue);  // malformed skin.json: defaults (skin.ini is not used)
}

// --- Texture resolution ----------------------------------------------------------------------------------

TEST_CASE("Skin textures: overrides, aliases, optional, animated and frame counts") {
    const std::vector<std::string> gfx = {"hitcircle.png", "hitcircleoverlay.png", "sliderstartcircle.png",
                                          "approachcircle.png", "hit300-0.png", "hit300.png", "sliderb0.png",
                                          "scorebar-ki.png", "scorebar-marker.png", "play-skip-0.png"};
    const std::vector<std::string> sfx = {"normal-hitnormal.wav", "combobreak.wav"};
    std::vector<SkinFile> files = {
        {"hitcircle.png", "/s/hitcircle.png", 10},
        {"hit300-0.png", "/s/hit300-0.png", 10},
        {"hit300-1.png", "/s/hit300-1.png", 10},
        {"hit300-2.png", "/s/hit300-2.png", 10},
        {"sliderb0.png", "/s/sliderb0.png", 10},
        {"sliderb1.png", "/s/sliderb1.png", 10},
        {"approachcircle.png", "/s/approachcircle.png", 0},  // empty: ignored
        {"normal-hitnormal.wav", "/s/normal-hitnormal.wav", 10},
        {"comboburst.wav", "/s/comboburst.wav", 10},
        {"comboburst-3.png", "/s/comboburst-3.png", 10},
        {"hitcircle@2x.png", "/s/hitcircle@2x.png", 10},
    };

    SkinResolveOptions opt;
    SkinResources r = resolveSkinResources(files, gfx, sfx, opt);

    CHECK_EQ(std::string("/s/hitcircle.png"), r.texture("hitcircle")->path);
    CHECK_EQ(std::string("/s/hitcircle.png"), r.texture("sliderstartcircle")->path);  // alias
    CHECK(r.texture("hitcircleoverlay")->source == AssetSource::Default);
    CHECK_EQ(std::string("gfx/approachcircle.png"), r.texture("approachcircle")->path);  // 0-byte file ignored
    CHECK(r.texture("scorebar-ki") == nullptr);  // optional, missing from a non-default skin
    CHECK_EQ(std::string("/s/hit300-2.png"), r.texture("hit300-2")->path);
    CHECK_EQ(3, r.frameCount("hit300"));
    CHECK_EQ(2, r.frameCount("sliderb"));
    CHECK_EQ(1, r.frameCount("play-skip"));  // default asset frame
    CHECK_EQ(-1, r.frameCount("hitcircle"));
    CHECK(r.texture("comboburst-3") != nullptr);
    CHECK(r.texture("comboburst") == nullptr);
    CHECK(r.texture("hitcircle@2x") == nullptr);  // not a default asset name
    CHECK_EQ(std::string("/s/normal-hitnormal.wav"), r.sounds["normal-hitnormal"].path);
    CHECK_EQ(std::string("sfx/combobreak.wav"), r.sounds["combobreak"].path);
    CHECK_EQ(std::string("/s/comboburst.wav"), r.sounds["comboburst"].path);

    opt.isDefaultSkin = true;
    SkinResources d = resolveSkinResources({}, gfx, sfx, opt);
    CHECK(d.texture("scorebar-ki") != nullptr);  // the default skin keeps optional textures

    // A real sliderstartcircle beats the alias whatever the listing order.
    files.insert(files.begin(), SkinFile{"sliderstartcircle.png", "/s/sliderstartcircle.png", 10});
    opt.isDefaultSkin = false;
    SkinResources real = resolveSkinResources(files, gfx, sfx, opt);
    CHECK_EQ(std::string("/s/sliderstartcircle.png"), real.texture("sliderstartcircle")->path);
}

TEST_CASE("Skin textures: converted skin.ini adds transparent slider ends and drops blank buttons") {
    std::vector<SkinFile> files = {{"selection-mods.png", "/s/selection-mods.png", 10},
                                   {"selection-random.png", "/s/selection-random.png", 10}};
    SkinResolveOptions opt;
    opt.convertedFromSkinIni = true;
    opt.isBlankImage = [](const SkinFile& f) { return f.name == "selection-mods.png"; };
    const std::vector<std::string> gfx = {"selection-mods.png", "selection-random.png", "sliderendcircle.png"};
    SkinResources r = resolveSkinResources(files, gfx, {}, opt);
    CHECK(r.texture("selection-mods")->source == AssetSource::Default);  // blank file dropped
    CHECK(r.texture("selection-random")->source == AssetSource::SkinFile);
    CHECK(r.texture("sliderendcircle")->source == AssetSource::Transparent);
    CHECK(r.texture("sliderendcircleoverlay")->source == AssetSource::Transparent);
}

TEST_CASE("Frame names parse like ResourceManager's regex") {
    CHECK_EQ(std::string("menu-back"), parseFrameName("menu-back-12").textureName);
    CHECK_EQ(12, parseFrameName("menu-back-12").frameIndex);
    CHECK_EQ(std::string("hit100k"), parseFrameName("hit100k-0").textureName);
    CHECK_EQ(std::string("sliderb"), parseFrameName("sliderb7").textureName);
    CHECK_EQ(-1, parseFrameName("sliderb").frameIndex);
    CHECK_EQ(-1, parseFrameName("hit300").frameIndex);
    CHECK_EQ(-1, parseFrameName("hit300-x").frameIndex);
}
