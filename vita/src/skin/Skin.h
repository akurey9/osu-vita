#pragma once
// Ports of com.osudroid.ui.skinning.SkinData (typed skin settings read from
// skin.json with org.json's lenient opt* accessors), ru.nsu.ccfit.zuev.skins.
// {OsuSkin, SkinJsonReader, SkinLayout}, and the skin.json / skin.ini choice
// made by ResourceManager.loadCustomSkin.
//
// Not ported yet: the HUD editor layout (HUDSkinData, the "HUD" array) and
// the UI theme beyond its accent colour; both come with the UI.

#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "utils/Json.h"

namespace odv::skin {

// com.reco1l.framework.Color4 (ARGB packed into a sign-extended Long, as Kotlin stores it).
struct SkinColor {
    int64_t hex = static_cast<int64_t>(static_cast<int32_t>(0xFF000000u));

    static SkinColor rgb(int r, int g, int b, int a = 255);
    // Color4(value, HexComposition.RRGGBB): optional '#', then Kotlin toLong(16). Throws std::invalid_argument.
    static SkinColor fromHexRGB(const std::string& value);

    int alpha() const { return static_cast<int>((static_cast<uint64_t>(hex) >> 24) & 0xFF); }
    int red() const { return static_cast<int>((hex >> 16) & 0xFF); }
    int green() const { return static_cast<int>((hex >> 8) & 0xFF); }
    int blue() const { return static_cast<int>(hex & 0xFF); }
    bool operator==(const SkinColor& o) const { return hex == o.hex; }
    bool operator!=(const SkinColor& o) const { return hex != o.hex; }
};

// org.json (Android) accessors used by SkinData and SkinJsonReader.
namespace jsonopt {
bool has(const json::Value& o, const std::string& key);
bool isNull(const json::Value& o, const std::string& key);  // missing or JSON null
int optInt(const json::Value& o, const std::string& key, int fallback);
double optDouble(const json::Value& o, const std::string& key, double fallback);
bool optBoolean(const json::Value& o, const std::string& key, bool fallback);
std::string optString(const json::Value& o, const std::string& key, const std::string& fallback);
} // namespace jsonopt

template <typename T>
struct SkinData {
    std::string tag;
    T defaultValue;
    T currentValue;
    SkinData(std::string t, T def) : tag(std::move(t)), defaultValue(def), currentValue(def) {}
    bool isDefault() const { return currentValue == defaultValue; }
};

struct IntegerSkinData : SkinData<int> {
    explicit IntegerSkinData(std::string tag, int def = 0) : SkinData(std::move(tag), def) {}
    void setFromJson(const json::Value& data) { currentValue = jsonopt::optInt(data, tag, defaultValue); }
};

struct FloatSkinData : SkinData<float> {
    explicit FloatSkinData(std::string tag, float def = 0.f) : SkinData(std::move(tag), def) {}
    void setFromJson(const json::Value& data) {
        currentValue = static_cast<float>(jsonopt::optDouble(data, tag, static_cast<double>(defaultValue)));
    }
    // Float equality as Kotlin's boxed comparison (NaN equals NaN).
    bool isDefault() const {
        return currentValue == defaultValue || (std::isnan(currentValue) && std::isnan(defaultValue));
    }
};

struct BooleanSkinData : SkinData<bool> {
    explicit BooleanSkinData(std::string tag, bool def = false) : SkinData(std::move(tag), def) {}
    void setFromJson(const json::Value& data) { currentValue = jsonopt::optBoolean(data, tag, defaultValue); }
};

struct StringSkinData : SkinData<std::string> {
    explicit StringSkinData(std::string tag, std::string def = "") : SkinData(std::move(tag), std::move(def)) {}
    void setFromJson(const json::Value& data) { currentValue = jsonopt::optString(data, tag, defaultValue); }
};

struct ColorSkinData : SkinData<std::optional<SkinColor>> {
    explicit ColorSkinData(std::string tag, std::optional<SkinColor> def = std::nullopt)
        : SkinData(std::move(tag), def) {}
    void setFromJson(const json::Value& data);
};

// SkinLayout.load: w/h/scale default to -1, x/y to NaN (optDouble without a fallback).
struct SkinLayout {
    float width = -1, height = -1, xPosition = NAN, yPosition = NAN, scale = -1;
    json::Value property;
    static SkinLayout load(const json::Value& object);
};

// OsuSkin: every setting with its default, filled by load().
struct Skin {
    FloatSkinData animationFramerate{"animationFramerate", -1};
    FloatSkinData comboTextScale{"comboTextScale", 1.f};
    FloatSkinData sliderHintWidth{"sliderHintWidth", 3.f};
    FloatSkinData sliderBodyWidth{"sliderBodyWidth", 61.f};
    FloatSkinData sliderBorderWidth{"sliderBorderWidth", 5.2f};
    FloatSkinData sliderBodyBaseAlpha{"sliderBodyBaseAlpha", 0.7f};
    FloatSkinData sliderHintAlpha{"sliderHintAlpha", 0.3f};
    FloatSkinData sliderHintShowMinLength{"sliderHintShowMinLength", 300.f};
    FloatSkinData hitCircleOverlap{"hitCircleOverlap", -2};
    BooleanSkinData limitComboTextLength{"limitComboTextLength"};
    BooleanSkinData disableKiai{"disableKiai"};
    BooleanSkinData sliderHintEnable{"sliderHintEnable"};
    BooleanSkinData sliderFollowComboColor{"sliderFollowComboColor", true};
    BooleanSkinData useNewLayout{"useNewLayout"};
    BooleanSkinData forceOverrideComboColor{"forceOverride"};
    BooleanSkinData rotateCursor{"rotateCursor", true};
    BooleanSkinData rotateCursorTrail{"rotateCursorTrail", true};
    BooleanSkinData layeredHitSounds{"layeredHitSounds", true};
    BooleanSkinData sliderBallFlip{"sliderBallFlip", true};
    BooleanSkinData spinnerFrequencyModulate{"spinnerFrequencyModulate", true};
    ColorSkinData sliderBorderColor{"sliderBorderColor"};
    ColorSkinData sliderBodyColor{"sliderBodyColor"};
    ColorSkinData sliderHintColor{"sliderHintColor", SkinColor::fromHexRGB("#FFFFFF")};
    StringSkinData hitCirclePrefix{"hitCirclePrefix", "default"};
    StringSkinData scorePrefix{"scorePrefix", "score"};
    FloatSkinData scoreOverlap{"scoreOverlap", 0};
    StringSkinData comboPrefix{"comboPrefix", "score"};
    FloatSkinData comboOverlap{"comboOverlap", 0};

    std::vector<SkinColor> comboColors;           // never empty after load()
    std::map<std::string, SkinLayout> layouts;
    std::map<std::string, SkinColor> colors;      // the "Color" section
    SkinColor themeAccent = SkinColor::fromHexRGB("#C2CAFF");

    // SkinJsonReader.supplyJson after OsuSkin.reset().
    void load(const json::Value& skinJson);

    bool isForceOverrideSliderBorderColor() const { return !sliderBorderColor.isDefault(); }
    SkinColor color(const std::string& name, SkinColor fallback) const;
    const SkinLayout* layout(const std::string& name) const;
};

// ResourceManager.loadCustomSkin's choice of settings: skin.json (with
// skin.ini keys merged in where missing), else converted skin.ini, else
// defaults. Malformed files are ignored, as the Kotlin code catches and logs.
json::Value resolveSkinJson(const std::optional<std::string>& skinJsonText, const std::optional<std::string>& skinIniText);

} // namespace odv::skin
