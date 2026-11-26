#include "skin/SkinIni.h"

#include <algorithm>
#include <cstdio>

#include "math/JavaNumbers.h"

namespace odv::skin {

namespace {

std::string trim(const std::string& s) {
    // Kotlin trim(): Char.isWhitespace (ASCII whitespace covers skin files).
    size_t b = 0, e = s.size();
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; };
    while (b < e && ws(s[b])) ++b;
    while (e > b && ws(s[e - 1])) --e;
    return s.substr(b, e - b);
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// ^-?\d+$
bool isInteger(const std::string& s) {
    size_t i = s.size() > 0 && s[0] == '-' ? 1 : 0;
    if (i >= s.size()) return false;
    for (; i < s.size(); ++i)
        if (!isDigit(s[i])) return false;
    return true;
}

// ^-?\d+\.\d+$
bool isDecimal(const std::string& s) {
    size_t i = s.size() > 0 && s[0] == '-' ? 1 : 0;
    size_t start = i;
    while (i < s.size() && isDigit(s[i])) ++i;
    if (i == start || i >= s.size() || s[i] != '.') return false;
    size_t frac = ++i;
    while (i < s.size() && isDigit(s[i])) ++i;
    return i > frac && i == s.size();
}

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// ^\d+(?:\s*,\s*\d+)*$
bool isIntArray(const std::string& s) {
    size_t i = 0;
    auto digits = [&] {
        size_t start = i;
        while (i < s.size() && isDigit(s[i])) ++i;
        return i > start;
    };
    if (!digits()) return false;
    while (i < s.size()) {
        while (i < s.size() && isSpace(s[i])) ++i;
        if (i >= s.size() || s[i] != ',') return false;
        ++i;
        while (i < s.size() && isSpace(s[i])) ++i;
        if (!digits()) return false;
    }
    return true;
}

IniValue parseObject(const std::string& input) {
    const std::string value = trim(input);
    const size_t comment = value.find("//");
    const std::string sanitized = trim(comment == std::string::npos ? value : value.substr(0, comment));

    if (value == "0" || value == "1") return value == "1";

    if (isInteger(sanitized)) {
        if (auto v = jvm::toIntOrNull(sanitized)) return *v;
        return value;
    }
    if (isDecimal(sanitized)) {
        if (auto v = jvm::toFloatOrNull(sanitized)) return *v;
        return value;
    }
    if (isIntArray(sanitized)) {
        std::vector<int> ints;
        size_t start = 0;
        for (;;) {
            const size_t comma = sanitized.find(',', start);
            const std::string part = trim(sanitized.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
            if (auto v = jvm::toIntOrNull(part)) ints.push_back(*v);
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        if (!ints.empty()) return ints;
        return value;
    }
    return value;
}

// ^[a-zA-Z0-9]+$
bool isCommand(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || isDigit(c))) return false;
    return true;
}

json::Value num(int v) { return json::Value::number(std::to_string(v)); }
json::Value num(float v) { return json::Value::number(jvm::floatToString(v)); }

// JSONObject.put(key, value) for a raw IniValue (Kotlin passes the Any through).
json::Value toJson(const IniValue& v) {
    if (auto b = std::get_if<bool>(&v)) return json::Value::boolean(*b);
    if (auto i = std::get_if<int>(&v)) return num(*i);
    if (auto f = std::get_if<float>(&v)) return num(*f);
    if (auto s = std::get_if<std::string>(&v)) return json::Value::string(*s);
    json::Value arr = json::Value::array();
    for (int x : std::get<std::vector<int>>(v)) arr.items.push_back(num(x));
    return arr;
}

// convertToHex: "#RRGGBB" from the first three ints ("%02X", so values above 255 print three digits).
std::optional<std::string> convertToHex(const std::vector<int>* ints) {
    if (!ints || ints->empty()) return std::nullopt;
    if (ints->size() < 3) throw IniError("colour needs three components");  // ArrayIndexOutOfBounds in Kotlin
    char buf[64];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", static_cast<unsigned>((*ints)[0]), static_cast<unsigned>((*ints)[1]),
                  static_cast<unsigned>((*ints)[2]));
    return std::string(buf);
}

} // namespace

IniReader::IniReader(const std::string& textIn) {
    std::string text = textIn;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);

    std::map<std::string, IniValue>* current = nullptr;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = trim(text.substr(pos, nl - pos));
        pos = nl + 1;

        if (line.empty() || line.rfind("//", 0) == 0) continue;
        if (line.front() == '[' && line.back() == ']' && line.size() >= 2) {
            current = &map_[line.substr(1, line.size() - 2)];
            continue;
        }
        const size_t colon = line.find(':');
        const std::string command = colon == std::string::npos ? line : line.substr(0, colon);
        if (!isCommand(command)) continue;
        // substringAfter(':') returns the whole line when there is no colon.
        const std::string value = colon == std::string::npos ? line : line.substr(colon + 1);
        if (current) (*current)[command] = parseObject(value);
    }
}

const IniValue* IniReader::get(const std::string& section, const std::string& key) const {
    auto s = map_.find(section);
    if (s == map_.end()) return nullptr;
    auto k = s->second.find(key);
    return k == s->second.end() ? nullptr : &k->second;
}

std::optional<bool> IniReader::getBool(const std::string& section, const std::string& key) const {
    const IniValue* v = get(section, key);
    if (!v) return std::nullopt;
    if (auto b = std::get_if<bool>(v)) return *b;
    if (auto i = std::get_if<int>(v)) {
        if (*i == 0) return false;
        if (*i == 1) return true;
    }
    return std::nullopt;
}

const std::vector<int>* IniReader::getInts(const std::string& section, const std::string& key) const {
    const IniValue* v = get(section, key);
    return v ? std::get_if<std::vector<int>>(v) : nullptr;
}

json::Value convertToJson(const IniReader& ini) {
    using json::Value;
    Value root = Value::object();
    auto notFalse = [&](const char* section, const char* key) {
        auto b = ini.getBool(section, key);
        return Value::boolean(!(b && !*b));  // `get<Boolean>(...) != false`
    };
    auto rawOr = [&](const char* section, const char* key, Value fallback) {
        const IniValue* v = ini.get(section, key);
        return v ? toJson(*v) : fallback;
    };

    Value cursor = Value::object();
    cursor.set("rotateCursor", notFalse("General", "CursorRotate"));
    cursor.set("rotateCursorTrail", notFalse("General", "CursorTrailRotate"));
    root.set("Cursor", cursor);

    Value combo = Value::object();
    Value colors = Value::array();
    for (int i = 0; i < 8; ++i) {
        const auto* ints = ini.getInts("Colours", "Combo" + std::to_string(i + 1));
        if (!ints) continue;
        if (auto hex = convertToHex(ints)) colors.items.push_back(Value::string(*hex));
    }
    if (!colors.items.empty()) {
        combo.set("colors", colors);
        combo.set("forceOverride", Value::boolean(true));
    }
    root.set("ComboColor", combo);

    Value slider = Value::object();
    if (const auto* track = ini.getInts("Colours", "SliderTrackOverride")) {
        std::vector<int> hint(track->size());
        for (size_t i = 0; i < track->size(); ++i) hint[i] = std::min(255, (*track)[i] + 15);
        if (auto hex = convertToHex(&hint)) {
            slider.set("sliderHintColor", Value::string(*hex));
            slider.set("sliderHintAlpha", num(1.f));
            slider.set("sliderHintWidth", num(25.f));
            slider.set("sliderHintEnable", Value::boolean(true));
            slider.set("sliderHintShowMinLength", num(1.f));
        }
        if (auto hex = convertToHex(track)) {
            slider.set("sliderBodyColor", Value::string(*hex));
            slider.set("sliderBodyBaseAlpha", num(1.f));
            slider.set("sliderFollowComboColor", Value::boolean(false));
        }
    }
    // JSONObject.put(key, null) removes the key, so a missing border colour leaves no entry.
    if (auto hex = convertToHex(ini.getInts("Colours", "SliderBorder"))) slider.set("sliderBorderColor", Value::string(*hex));
    root.set("Slider", slider);

    Value color = Value::object();
    auto hexOr = [&](const char* key, const char* fallback) {
        auto hex = convertToHex(ini.getInts("Colours", key));
        return Value::string(hex ? *hex : fallback);
    };
    color.set("MenuItemSelectedTextColor", hexOr("SongSelectActiveText", "#FFFFFF"));
    color.set("MenuItemDefaultTextColor", hexOr("SongSelectInactiveText", "#000000"));
    color.set("MenuItemDefaultColor", Value::string("#EB4999"));  // osu! stable's inactive colour
    root.set("Color", color);

    Value fonts = Value::object();
    fonts.set("hitCirclePrefix", rawOr("Fonts", "HitCirclePrefix", Value::string("default")));
    fonts.set("hitCircleOverlap", rawOr("Fonts", "HitCircleOverlap", num(-2)));
    fonts.set("scorePrefix", rawOr("Fonts", "ScorePrefix", Value::string("score")));
    fonts.set("scoreOverlap", rawOr("Fonts", "ScoreOverlap", num(0)));
    fonts.set("comboPrefix", rawOr("Fonts", "ComboPrefix", Value::string("score")));
    fonts.set("comboOverlap", rawOr("Fonts", "ComboOverlap", num(0)));
    root.set("Fonts", fonts);

    Value utils = Value::object();
    utils.set("comboTextScale", num(0.8f));
    utils.set("animationFramerate", rawOr("General", "AnimationFramerate", num(-1.f)));
    utils.set("layeredHitSounds", notFalse("General", "LayeredHitSounds"));
    utils.set("sliderBallFlip", notFalse("General", "SliderBallFlip"));
    utils.set("spinnerFrequencyModulate", notFalse("General", "SpinnerFrequencyModulate"));
    root.set("Utils", utils);

    Value layout = Value::object();
    layout.set("useNewLayout", Value::boolean(true));
    Value back = Value::object();
    back.set("scaleWhenHold", Value::boolean(false));
    layout.set("BackButton", back);
    // osu!droid's default skin cuts these buttons at the bottom; osu! skins are offset 16 px down to match.
    for (const char* name : {"ModsButton", "OptionsButton", "RandomButton"}) {
        Value b = Value::object();
        b.set("y", num(-16));
        layout.set(name, b);
    }
    root.set("Layout", layout);
    return root;
}

void mergeMissing(json::Value& target, const json::Value& source) {
    for (const auto& [key, sourceValue] : source.members) {
        json::Value* existing = nullptr;
        for (auto& m : target.members)
            if (m.first == key) existing = &m.second;
        if (!existing) {
            target.members.emplace_back(key, sourceValue);
            continue;
        }
        if (sourceValue.isObject() && existing->isObject()) mergeMissing(*existing, sourceValue);
    }
}

} // namespace odv::skin
