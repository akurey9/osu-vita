#include "skin/Skin.h"

#include <cstdlib>
#include <limits>
#include <stdexcept>

#include "math/JavaNumbers.h"
#include "math/KotlinCompat.h"
#include "skin/SkinIni.h"

namespace odv::skin {

// ---------------------------------------------------------------------------
// SkinColor
// ---------------------------------------------------------------------------

SkinColor SkinColor::rgb(int r, int g, int b, int a) {
    const uint32_t packed = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
                            (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
    return SkinColor{static_cast<int64_t>(static_cast<int32_t>(packed))};
}

SkinColor SkinColor::fromHexRGB(const std::string& valueIn) {
    // removePrefix("#") then String.toLong(16).
    std::string v = !valueIn.empty() && valueIn[0] == '#' ? valueIn.substr(1) : valueIn;
    if (v.empty()) throw std::invalid_argument("empty colour");
    size_t i = 0;
    bool neg = false;
    if (v[0] == '+' || v[0] == '-') {
        neg = v[0] == '-';
        if (v.size() == 1) throw std::invalid_argument("bad colour");
        i = 1;
    }
    uint64_t mag = 0;
    for (; i < v.size(); ++i) {
        const char c = v[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else throw std::invalid_argument("bad colour " + valueIn);
        mag = mag * 16 + static_cast<uint64_t>(d);
        if (mag > (neg ? 0x8000000000000000ULL : 0x7FFFFFFFFFFFFFFFULL)) throw std::invalid_argument("colour overflow");
    }
    const int64_t parsed = neg ? static_cast<int64_t>(0 - mag) : static_cast<int64_t>(mag);
    // .or(0xFF000000).toInt(), then the Int constructor widens with sign extension.
    const uint64_t withAlpha = static_cast<uint64_t>(parsed) | 0xFF000000ULL;
    return SkinColor{static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(withAlpha)))};
}

// ---------------------------------------------------------------------------
// org.json (Android) accessors
// ---------------------------------------------------------------------------

namespace jsonopt {

namespace {

bool isIntegerLiteral(const std::string& s) {
    return s.find_first_of(".eE") == std::string::npos;
}

// Java (int) cast of a double: truncation, NaN -> 0, saturation.
int doubleToInt(double v) { return kt::toInt(v); }

std::optional<double> parseJavaDouble(const std::string& s) {
    // Double.parseDouble trims whitespace; accept the same decimal grammar as toFloatOrNull.
    size_t b = 0, e = s.size();
    while (b < e && static_cast<unsigned char>(s[b]) <= 0x20) ++b;
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= 0x20) --e;
    const std::string t = s.substr(b, e - b);
    if (!jvm::toFloatOrNull(t)) return std::nullopt;  // grammar check only
    std::string clean = t;
    if (!clean.empty() && (clean.back() == 'f' || clean.back() == 'F' || clean.back() == 'd' || clean.back() == 'D') &&
        clean.find("Infinity") == std::string::npos)
        clean.pop_back();
    if (clean == "NaN" || clean == "+NaN" || clean == "-NaN") return std::numeric_limits<double>::quiet_NaN();
    return std::strtod(clean.c_str(), nullptr);
}

} // namespace

bool has(const json::Value& o, const std::string& key) { return o.isObject() && o.get(key) != nullptr; }

bool isNull(const json::Value& o, const std::string& key) {
    const json::Value* v = o.isObject() ? o.get(key) : nullptr;
    return !v || v->isNull();
}

int optInt(const json::Value& o, const std::string& key, int fallback) {
    const json::Value* v = o.isObject() ? o.get(key) : nullptr;
    if (!v) return fallback;
    if (v->type == json::Value::Type::Number) {
        if (isIntegerLiteral(v->text)) {
            if (auto l = jvm::toLongOrNull(v->text)) return static_cast<int32_t>(static_cast<uint32_t>(*l));  // Long.intValue
        }
        return doubleToInt(std::strtod(v->text.c_str(), nullptr));
    }
    if (v->type == json::Value::Type::String) {
        if (auto d = parseJavaDouble(v->text)) return doubleToInt(*d);
    }
    return fallback;
}

double optDouble(const json::Value& o, const std::string& key, double fallback) {
    const json::Value* v = o.isObject() ? o.get(key) : nullptr;
    if (!v) return fallback;
    if (v->type == json::Value::Type::Number) return std::strtod(v->text.c_str(), nullptr);
    if (v->type == json::Value::Type::String) {
        if (auto d = parseJavaDouble(v->text)) return *d;
    }
    return fallback;
}

bool optBoolean(const json::Value& o, const std::string& key, bool fallback) {
    const json::Value* v = o.isObject() ? o.get(key) : nullptr;
    if (!v) return fallback;
    if (v->type == json::Value::Type::Bool) return v->text == "true";
    if (v->type == json::Value::Type::String) {
        if (auto b = v->booleanOrNull()) return *b;  // equalsIgnoreCase("true"/"false")
    }
    return fallback;
}

std::string optString(const json::Value& o, const std::string& key, const std::string& fallback) {
    const json::Value* v = o.isObject() ? o.get(key) : nullptr;
    if (!v) return fallback;
    switch (v->type) {
        case json::Value::Type::String: return v->text;
        case json::Value::Type::Null: return "null";  // JSONObject.NULL.toString()
        case json::Value::Type::Bool: return v->text;
        case json::Value::Type::Number:
            // String.valueOf(Integer/Long) or Double.toString.
            if (isIntegerLiteral(v->text)) {
                if (auto l = jvm::toLongOrNull(v->text)) return std::to_string(*l);
            }
            return jvm::doubleToString(std::strtod(v->text.c_str(), nullptr));
        default: return json::write(*v);
    }
}

} // namespace jsonopt

// ---------------------------------------------------------------------------
// SkinData / SkinLayout / Skin
// ---------------------------------------------------------------------------

void ColorSkinData::setFromJson(const json::Value& data) {
    const std::string hex = jsonopt::isNull(data, tag) ? "" : jsonopt::optString(data, tag, "");
    if (hex.empty()) {
        currentValue = defaultValue;
        return;
    }
    try {
        currentValue = SkinColor::fromHexRGB(hex);
    } catch (const std::invalid_argument&) {
        currentValue = defaultValue;
    }
}

SkinLayout SkinLayout::load(const json::Value& object) {
    SkinLayout l;
    l.property = object;
    l.width = static_cast<float>(jsonopt::optDouble(object, "w", -1));
    l.height = static_cast<float>(jsonopt::optDouble(object, "h", -1));
    l.xPosition = static_cast<float>(jsonopt::optDouble(object, "x", NAN));
    l.yPosition = static_cast<float>(jsonopt::optDouble(object, "y", NAN));
    l.scale = static_cast<float>(jsonopt::optDouble(object, "scale", -1));
    return l;
}

namespace {

// SkinJsonReader.load: the section, or an empty object.
json::Value section(const json::Value& root, const char* tag) {
    const json::Value* v = root.isObject() ? root.get(tag) : nullptr;
    return v && v->isObject() ? *v : json::Value::object();
}

} // namespace

void Skin::load(const json::Value& root) {
    *this = Skin{};  // OsuSkin.reset() plus every setting re-read below

    {
        const json::Value data = section(root, "ComboColor");
        forceOverrideComboColor.setFromJson(data);
        comboColors.clear();
        const json::Value* array = data.get("colors");
        if (array && array->isArray() && !array->items.empty()) {
            for (const auto& item : array->items) {
                json::Value holder = json::Value::object();
                holder.set("c", item);
                const std::string hex = jsonopt::optString(holder, "c", "#FFFFFF");
                try {
                    comboColors.push_back(SkinColor::fromHexRGB(hex));
                } catch (const std::invalid_argument&) {
                }
            }
        }
        if (comboColors.empty()) comboColors.push_back(SkinColor::fromHexRGB("#FFFFFF"));
    }
    {
        const json::Value data = section(root, "Slider");
        sliderBodyWidth.setFromJson(data);
        sliderBorderWidth.setFromJson(data);
        sliderBodyBaseAlpha.setFromJson(data);
        sliderHintWidth.setFromJson(data);
        sliderHintShowMinLength.setFromJson(data);
        sliderHintAlpha.setFromJson(data);
        sliderBallFlip.setFromJson(data);
        sliderFollowComboColor.setFromJson(data);
        sliderHintEnable.setFromJson(data);
        sliderBodyColor.setFromJson(data);
        sliderBorderColor.setFromJson(data);
        sliderHintColor.setFromJson(data);
    }
    {
        const json::Value data = section(root, "Utils");
        limitComboTextLength.setFromJson(data);
        disableKiai.setFromJson(data);
        comboTextScale.setFromJson(data);
        animationFramerate.setFromJson(data);
        layeredHitSounds.setFromJson(data);
        spinnerFrequencyModulate.setFromJson(data);
    }
    {
        const json::Value data = section(root, "Layout");
        useNewLayout.setFromJson(data);
        for (const auto& [name, value] : data.members) {
            if (name == useNewLayout.tag) continue;
            if (value.isObject()) layouts[name] = SkinLayout::load(value);
        }
    }
    {
        const json::Value data = section(root, "Color");
        for (const auto& [name, value] : data.members) {
            (void)value;
            try {
                colors[name] = SkinColor::fromHexRGB(jsonopt::optString(data, name, ""));
            } catch (const std::invalid_argument&) {
            }
        }
    }
    {
        const json::Value data = section(root, "Cursor");
        rotateCursor.setFromJson(data);
        rotateCursorTrail.setFromJson(data);
    }
    {
        const json::Value data = section(root, "Fonts");
        hitCirclePrefix.setFromJson(data);
        hitCircleOverlap.setFromJson(data);
        scorePrefix.setFromJson(data);
        scoreOverlap.setFromJson(data);
        comboPrefix.setFromJson(data);
        comboOverlap.setFromJson(data);
    }
    {
        const json::Value data = section(root, "Theme");
        try {
            themeAccent = SkinColor::fromHexRGB(jsonopt::optString(data, "accentColor", "#C2CAFF"));
        } catch (const std::invalid_argument&) {
            // Kotlin lets this exception escape skin loading; keep the default instead.
        }
    }
}

SkinColor Skin::color(const std::string& name, SkinColor fallback) const {
    auto it = colors.find(name);
    return it == colors.end() ? fallback : it->second;
}

const SkinLayout* Skin::layout(const std::string& name) const {
    auto it = layouts.find(name);
    return it == layouts.end() ? nullptr : &it->second;
}

json::Value resolveSkinJson(const std::optional<std::string>& skinJsonText, const std::optional<std::string>& skinIniText) {
    if (skinJsonText) {
        json::Value result;
        bool parsed = false;
        try {
            result = json::parse(*skinJsonText);
            parsed = result.isObject();
            if (parsed && skinIniText) {
                // Backfill skin.ini-derived keys the JSON lacks.
                mergeMissing(result, convertToJson(IniReader(*skinIniText)));
            }
        } catch (const std::exception&) {
        }
        return parsed ? result : json::Value::object();
    }
    if (skinIniText) {
        try {
            return convertToJson(IniReader(*skinIniText));
        } catch (const std::exception&) {
        }
    }
    return json::Value::object();
}

} // namespace odv::skin
