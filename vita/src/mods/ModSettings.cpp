#include "mods/ModSettings.h"

#include <cmath>
#include <limits>
#include <stdexcept>

#include "math/JavaNumbers.h"
#include "math/KotlinCompat.h"

namespace odv {

// ---------------------------------------------------------------------------
// ModSetting processing (RangeConstrainedModSetting / NumberModSetting /
// FloatModSetting .processValue)
// ---------------------------------------------------------------------------

namespace {

struct FloatSpec {
    float defaultValue, minValue, maxValue, step;
    int precision;  // -1: no rounding
};

// FloatModSetting rounds its constructor arguments by `precision`.
FloatSpec makeSpec(float def, float min, float max, float step, int precision) {
    if (precision < 0) return {def, min, max, step, precision};
    return {jvm::preciseRoundBy(def, precision), jvm::preciseRoundBy(min, precision),
            jvm::preciseRoundBy(max, precision), jvm::preciseRoundBy(step, precision), precision};
}

// snapToStep for Float: round((value - minValue) / step) * step + minValue,
// kotlin.math.round being Math.rint (half to even).
float snapToStep(float value, float minValue, float step) {
    const float steps = (value - minValue) / step;
    const float rounded = static_cast<float>(std::nearbyint(static_cast<double>(steps)));
    return rounded * step + minValue;
}

// snapToStep for Int: (round((value - minValue) / step.toFloat()) * step + minValue).roundToInt()
int snapToStep(int value, int minValue, int step) {
    const int32_t diff = static_cast<int32_t>(static_cast<uint32_t>(value) - static_cast<uint32_t>(minValue));
    const float steps = static_cast<float>(diff) / static_cast<float>(step);
    const float rounded = static_cast<float>(std::nearbyint(static_cast<double>(steps)));
    const float snapped = rounded * static_cast<float>(step) + static_cast<float>(minValue);
    return kt::roundToInt(static_cast<double>(snapped));
}

float processFloat(float v, const FloatSpec& s) {
    v = kt::coerceIn(v, s.minValue, s.maxValue);
    if (s.step > 0) v = snapToStep(v, s.minValue, s.step);
    if (s.precision >= 0) v = jvm::preciseRoundBy(v, s.precision);
    return v;
}

std::optional<float> processFloat(std::optional<float> v, const FloatSpec& s) {
    if (!v) return std::nullopt;
    return processFloat(*v, s);
}

int processInt(int v, int min, int max, int step) {
    v = kt::coerceIn(v, min, max);
    if (step > 0) v = snapToStep(v, min, step);
    return v;
}

const FloatSpec kRate = makeSpec(1.f, 0.5f, 2.f, 0.05f, 2);
constexpr float kFollowDelay = 0.12f;  // ModFlashlight.DEFAULT_FOLLOW_DELAY
const FloatSpec kFollowDelaySpec = makeSpec(kFollowDelay, kFollowDelay, kFollowDelay * 10, kFollowDelay, 2);
const FloatSpec kSizeMultiplier = makeSpec(1.f, 0.5f, 2.f, 0.1f, 1);
const FloatSpec kDaCs = makeSpec(0.f, 0.f, 15.f, 0.1f, 1);
const FloatSpec kDaAr = makeSpec(0.f, 0.f, 12.5f, 0.1f, 1);
const FloatSpec kDaOd = makeSpec(0.f, 0.f, 11.f, 0.1f, 1);
const FloatSpec kDaHp = makeSpec(0.f, 0.f, 11.f, 0.1f, 1);
const FloatSpec kAdScale = makeSpec(3.f, 1.5f, 10.f, 0.1f, 1);
const FloatSpec kAngleSharpness = makeSpec(7.f, 1.f, 10.f, 0.1f, 1);
const FloatSpec kWuInitial = makeSpec(1.f, 0.5f, 1.95f, 0.05f, 2);
const FloatSpec kWuFinal = makeSpec(1.5f, 0.55f, 2.f, 0.05f, 2);
const FloatSpec kWdInitial = makeSpec(1.f, 0.55f, 2.f, 0.05f, 2);
const FloatSpec kWdFinal = makeSpec(0.75f, 0.5f, 1.95f, 0.05f, 2);

constexpr int kAnimationStyleCount = 13;  // ModApproachDifferent.AnimationStyle
constexpr int kMirrorTypeCount = 3;
constexpr int kMuteComboMax = 500;
constexpr int kMuteComboDefault = 100;

const FloatSpec& initialSpec(ModId id) { return id == ModId::WindUp ? kWuInitial : kWdInitial; }
const FloatSpec& finalSpec(ModId id) { return id == ModId::WindUp ? kWuFinal : kWdFinal; }

} // namespace

// ---------------------------------------------------------------------------
// Mod setters
// ---------------------------------------------------------------------------

void Mod::setInitialRate(float v) {
    if (!isTimeRamp()) return;
    initialRate = processFloat(v, initialSpec(id));
    // ModWindUp.onInitialRateChange / ModWindDown.onInitialRateChange
    if (id == ModId::WindUp ? initialRate >= finalRate : initialRate <= finalRate) {
        setFinalRate(id == ModId::WindUp ? initialRate + finalSpec(id).step : initialRate - finalSpec(id).step);
    }
}

void Mod::setFinalRate(float v) {
    if (!isTimeRamp()) return;
    finalRate = processFloat(v, finalSpec(id));
    if (id == ModId::WindUp ? finalRate <= initialRate : finalRate >= initialRate) {
        setInitialRate(id == ModId::WindUp ? finalRate - initialSpec(id).step : finalRate + initialSpec(id).step);
    }
}

void Mod::setTrackRateMultiplier(float v) {
    if (id == ModId::CustomSpeed) trackRateMultiplier = processFloat(v, kRate);
}

void Mod::setFollowDelay(float v) { followDelay = processFloat(v, kFollowDelaySpec); }
void Mod::setSizeMultiplier(float v) { sizeMultiplier = processFloat(v, kSizeMultiplier); }

void Mod::setDifficulty(std::optional<float> c, std::optional<float> a, std::optional<float> o,
                        std::optional<float> h) {
    cs = processFloat(c, kDaCs);
    ar = processFloat(a, kDaAr);
    od = processFloat(o, kDaOd);
    hp = processFloat(h, kDaHp);
}

void Mod::setScale(float v) { scale = processFloat(v, kAdScale); }

void Mod::setInverseMuting(bool v) {
    inverseMuting = v;
    // The minimum of muteComboCount follows inverseMuting; changing it re-applies the value.
    muteComboCount = processInt(muteComboCount, v ? 1 : 0, kMuteComboMax, 1);
}

void Mod::setMuteComboCount(int v) { muteComboCount = processInt(v, inverseMuting ? 1 : 0, kMuteComboMax, 1); }

void Mod::setSeed(std::optional<int> v) {
    seed = v ? std::optional<int>(processInt(*v, 0, std::numeric_limits<int>::max(), 1)) : std::nullopt;
}

void Mod::setAngleSharpness(float v) { angleSharpness = processFloat(v, kAngleSharpness); }

bool Mod::isRelevant() const {
    if (isRateAdjust()) return trackRateMultiplier != 1.f;
    switch (id) {
        case ModId::ApproachDifferent: return scale != 3.f || style != 0;
        case ModId::DifficultyAdjust: return cs || ar || od || hp;  // requiresConfiguration
        default: return true;
    }
}

// ---------------------------------------------------------------------------
// APIMod JSON
// ---------------------------------------------------------------------------

namespace mod_settings {

namespace {

struct AcronymEntry {
    const char* acronym;
    ModId id;
};

// allModsInstances (no Old Night Core).
const AcronymEntry kAcronyms[] = {
    {"AD", ModId::ApproachDifferent}, {"AT", ModId::Autoplay},     {"AP", ModId::Autopilot},
    {"CS", ModId::CustomSpeed},       {"DA", ModId::DifficultyAdjust}, {"DT", ModId::DoubleTime},
    {"EZ", ModId::Easy},              {"FL", ModId::Flashlight},   {"FR", ModId::FreezeFrame},
    {"HT", ModId::HalfTime},          {"HR", ModId::HardRock},     {"HD", ModId::Hidden},
    {"MR", ModId::Mirror},            {"MU", ModId::Muted},        {"NC", ModId::NightCore},
    {"NF", ModId::NoFail},            {"PF", ModId::Perfect},      {"PR", ModId::Precise},
    {"RD", ModId::Random},            {"RE", ModId::ReallyEasy},   {"RX", ModId::Relax},
    {"RV6", ModId::ReplayV6},         {"V2", ModId::ScoreV2},      {"SC", ModId::SmallCircle},
    {"SD", ModId::SuddenDeath},       {"SY", ModId::Synesthesia},  {"TC", ModId::Traceable},
    {"WD", ModId::WindDown},          {"WU", ModId::WindUp},
};

json::Value num(float v) { return json::Value::number(jvm::floatToString(v)); }
json::Value num(int v) { return json::Value::number(std::to_string(v)); }

// `json[key]?.jsonPrimitive`: nullptr when absent; throws for arrays/objects.
const json::Value* primitive(const json::Value& settings, const char* key) {
    const json::Value* e = settings.get(key);
    if (e && !e->isPrimitive()) throw std::invalid_argument(std::string("Setting '") + key + "' is not a primitive");
    return e;
}

float loadFloat(const json::Value& s, const char* key, float defaultValue) {
    const json::Value* e = primitive(s, key);
    std::optional<float> v = e ? e->floatOrNull() : std::nullopt;
    return v ? *v : defaultValue;
}

bool loadBool(const json::Value& s, const char* key, bool defaultValue) {
    const json::Value* e = primitive(s, key);
    std::optional<bool> v = e ? e->booleanOrNull() : std::nullopt;
    return v ? *v : defaultValue;
}

int loadInt(const json::Value& s, const char* key, int defaultValue) {
    const json::Value* e = primitive(s, key);
    std::optional<int32_t> v = e ? e->intOrNull() : std::nullopt;
    return v ? *v : defaultValue;
}

int loadEnum(const json::Value& s, const char* key, int defaultOrdinal, int count) {
    const int i = loadInt(s, key, defaultOrdinal);
    if (i < 0 || i >= count) throw std::invalid_argument(std::string("Enum index out of range for '") + key + "'");
    return i;
}

// NullableNumberModSetting.load: JsonNull -> null, absent/unparseable -> default (null).
std::optional<float> loadNullableFloat(const json::Value& s, const char* key) {
    const json::Value* e = s.get(key);
    if (!e || e->isNull()) return std::nullopt;
    if (!e->isPrimitive()) throw std::invalid_argument(std::string("Setting '") + key + "' is not a primitive");
    return e->floatOrNull();
}

// DifficultyAdjustModSetting.load also accepts {"adjusted": x, "original": y}.
std::optional<float> loadDifficulty(const json::Value& s, const char* key) {
    const json::Value* e = s.get(key);
    if (e && e->isObject()) {
        const json::Value* adjusted = e->get("adjusted");
        if (!adjusted || adjusted->isNull()) return std::nullopt;
        if (!adjusted->isPrimitive()) throw std::invalid_argument("'adjusted' is not a primitive");
        return adjusted->floatOrNull();
    }
    return loadNullableFloat(s, key);
}

std::optional<int> loadNullableInt(const json::Value& s, const char* key) {
    const json::Value* e = s.get(key);
    if (!e || e->isNull()) return std::nullopt;
    if (!e->isPrimitive()) throw std::invalid_argument(std::string("Setting '") + key + "' is not a primitive");
    return e->intOrNull();
}

// Mod.copySettings: every setting is loaded (absent keys reset to the default),
// in ModSetting order.
void copySettings(Mod& m, const json::Value& s) {
    switch (m.id) {
        case ModId::CustomSpeed: m.setTrackRateMultiplier(loadFloat(s, "rateMultiplier", kRate.defaultValue)); break;
        case ModId::DifficultyAdjust:
            m.setDifficulty(loadDifficulty(s, "cs"), loadDifficulty(s, "ar"), loadDifficulty(s, "od"),
                            loadDifficulty(s, "hp"));
            break;
        case ModId::Flashlight:
            m.setFollowDelay(loadFloat(s, "areaFollowDelay", kFollowDelaySpec.defaultValue));
            m.setSizeMultiplier(loadFloat(s, "sizeMultiplier", kSizeMultiplier.defaultValue));
            m.comboBasedSize = loadBool(s, "comboBasedSize", true);
            break;
        case ModId::Hidden: m.onlyFadeApproachCircles = loadBool(s, "onlyFadeApproachCircles", false); break;
        case ModId::Mirror:
            m.reflection = static_cast<MirrorType>(loadEnum(s, "flippedAxes", 0, kMirrorTypeCount));
            break;
        case ModId::Muted:
            m.affectsHitSounds = loadBool(s, "affectsHitSounds", true);
            m.enableMetronome = loadBool(s, "enableMetronome", true);
            m.setInverseMuting(loadBool(s, "inverseMuting", false));
            m.setMuteComboCount(loadInt(s, "muteComboCount", kMuteComboDefault));
            break;
        case ModId::Random: {
            m.setSeed(loadNullableInt(s, "seed"));
            m.setAngleSharpness(loadFloat(s, "angleSharpness", kAngleSharpness.defaultValue));
            break;
        }
        case ModId::ApproachDifferent:
            m.setScale(loadFloat(s, "scale", kAdScale.defaultValue));
            m.style = loadEnum(s, "style", 1, kAnimationStyleCount);
            break;
        case ModId::WindUp:
        case ModId::WindDown:
            m.setInitialRate(loadFloat(s, "initialRate", initialSpec(m.id).defaultValue));
            m.setFinalRate(loadFloat(s, "finalRate", finalSpec(m.id).defaultValue));
            break;
        default: break;
    }
}

// Settings that differ from their defaults, in ModSetting order (Mod.toAPIMod).
json::Value nonDefaultSettings(const Mod& m) {
    json::Value s = json::Value::object();
    auto putFloat = [&](const char* key, float v, float def) {
        if (!kt::floatEq(v, def)) s.set(key, num(v));
    };
    switch (m.id) {
        case ModId::CustomSpeed: putFloat("rateMultiplier", m.trackRateMultiplier, kRate.defaultValue); break;
        case ModId::DifficultyAdjust:
            if (m.cs) s.set("cs", num(*m.cs));
            if (m.ar) s.set("ar", num(*m.ar));
            if (m.od) s.set("od", num(*m.od));
            if (m.hp) s.set("hp", num(*m.hp));
            break;
        case ModId::Flashlight:
            putFloat("areaFollowDelay", m.followDelay, kFollowDelaySpec.defaultValue);
            putFloat("sizeMultiplier", m.sizeMultiplier, kSizeMultiplier.defaultValue);
            if (!m.comboBasedSize) s.set("comboBasedSize", json::Value::boolean(false));
            break;
        case ModId::Hidden:
            if (m.onlyFadeApproachCircles) s.set("onlyFadeApproachCircles", json::Value::boolean(true));
            break;
        case ModId::Mirror:
            if (m.reflection != MirrorType::Horizontal) s.set("flippedAxes", num(static_cast<int>(m.reflection)));
            break;
        case ModId::Muted:
            if (!m.affectsHitSounds) s.set("affectsHitSounds", json::Value::boolean(false));
            if (!m.enableMetronome) s.set("enableMetronome", json::Value::boolean(false));
            if (m.inverseMuting) s.set("inverseMuting", json::Value::boolean(true));
            if (m.muteComboCount != kMuteComboDefault) s.set("muteComboCount", num(m.muteComboCount));
            break;
        case ModId::Random:
            if (m.seed) s.set("seed", num(*m.seed));
            putFloat("angleSharpness", m.angleSharpness, kAngleSharpness.defaultValue);
            break;
        case ModId::ApproachDifferent:
            putFloat("scale", m.scale, kAdScale.defaultValue);
            if (m.style != 1) s.set("style", num(m.style));
            break;
        case ModId::WindUp:
        case ModId::WindDown:
            putFloat("initialRate", m.initialRate, initialSpec(m.id).defaultValue);
            putFloat("finalRate", m.finalRate, finalSpec(m.id).defaultValue);
            break;
        default: break;
    }
    return s;
}

} // namespace

std::optional<ModId> idFromAcronym(const std::string& acronym) {
    for (const auto& e : kAcronyms)
        if (acronym == e.acronym) return e.id;
    return std::nullopt;
}

json::Value toAPIMod(const Mod& mod) {
    json::Value v = json::Value::object();
    v.set("acronym", json::Value::string(mod.acronym()));
    json::Value s = nonDefaultSettings(mod);
    if (!s.members.empty()) v.set("settings", std::move(s));
    return v;
}

std::optional<Mod> fromAPIMod(const json::Value& apiMod) {
    if (!apiMod.isObject()) throw std::invalid_argument("APIMod must be a JSON object");
    const json::Value* acronym = apiMod.get("acronym");
    if (!acronym || acronym->type != json::Value::Type::String) throw std::invalid_argument("APIMod has no acronym");

    const auto id = idFromAcronym(acronym->text);
    if (!id) return std::nullopt;

    Mod mod = Mod::make(*id);
    const json::Value* settings = apiMod.get("settings");
    if (settings && !settings->isNull()) {
        if (!settings->isObject()) throw std::invalid_argument("APIMod settings must be a JSON object");
        copySettings(mod, *settings);
    }
    return mod;
}

std::string serialize(const ModSet& mods, bool includeNonUserPlayable, bool includeIrrelevantMods) {
    json::Value list = json::Value::array();
    for (const Mod& m : mods.all()) {
        if ((includeNonUserPlayable || m.isUserPlayable()) && (includeIrrelevantMods || m.isRelevant())) {
            list.items.push_back(toAPIMod(m));
        }
    }
    return json::write(list);
}

ModSet deserialize(const std::string& str) {
    ModSet mods;
    if (str.empty()) return mods;

    const json::Value list = json::parse(str);
    if (!list.isArray()) throw std::invalid_argument("Serialized mods must be a JSON array");
    for (const auto& item : list.items) {
        if (auto m = fromAPIMod(item)) mods.add(*m);
    }
    return mods;
}

} // namespace mod_settings

// ---------------------------------------------------------------------------
// LegacyModConverter
// ---------------------------------------------------------------------------

namespace legacy_mods {

namespace {

struct GameModEntry {
    const char* name;
    GameMod mod;
    ModId id;
};

const GameModEntry kGameMods[] = {
    {"MOD_NOFAIL", GameMod::NoFail, ModId::NoFail},
    {"MOD_AUTO", GameMod::Auto, ModId::Autoplay},
    {"MOD_EASY", GameMod::Easy, ModId::Easy},
    {"MOD_HARDROCK", GameMod::HardRock, ModId::HardRock},
    {"MOD_HIDDEN", GameMod::Hidden, ModId::Hidden},
    {"MOD_TRACEABLE", GameMod::Traceable, ModId::Traceable},
    {"MOD_RELAX", GameMod::Relax, ModId::Relax},
    {"MOD_AUTOPILOT", GameMod::Autopilot, ModId::Autopilot},
    {"MOD_DOUBLETIME", GameMod::DoubleTime, ModId::DoubleTime},
    {"MOD_NIGHTCORE", GameMod::NightCore, ModId::NightCore},
    {"MOD_HALFTIME", GameMod::HalfTime, ModId::HalfTime},
    {"MOD_SUDDENDEATH", GameMod::SuddenDeath, ModId::SuddenDeath},
    {"MOD_PERFECT", GameMod::Perfect, ModId::Perfect},
    {"MOD_FLASHLIGHT", GameMod::Flashlight, ModId::Flashlight},
    {"MOD_PRECISE", GameMod::Precise, ModId::Precise},
    {"MOD_SMALLCIRCLE", GameMod::SmallCircle, ModId::SmallCircle},
    {"MOD_REALLYEASY", GameMod::ReallyEasy, ModId::ReallyEasy},
    {"MOD_SCOREV2", GameMod::ScoreV2, ModId::ScoreV2},
};

struct CharEntry {
    char c;
    ModId id;
};

const CharEntry kLegacyChars[] = {
    {'a', ModId::Autoplay}, {'b', ModId::Traceable},  {'c', ModId::NightCore},  {'d', ModId::DoubleTime},
    {'e', ModId::Easy},     {'f', ModId::Perfect},    {'h', ModId::Hidden},     {'i', ModId::Flashlight},
    {'l', ModId::ReallyEasy}, {'m', ModId::SmallCircle}, {'n', ModId::NoFail},  {'p', ModId::Autopilot},
    {'r', ModId::HardRock}, {'s', ModId::Precise},    {'t', ModId::HalfTime},   {'u', ModId::SuddenDeath},
    {'v', ModId::ScoreV2},  {'x', ModId::Relax},
};

// IMigratableMod.migrate (only ModSmallCircle implements it).
Mod migrated(const Mod& m, const BeatmapDifficulty* difficulty) {
    if (difficulty && m.id == ModId::SmallCircle) return Mod::difficultyAdjust(difficulty->gameplayCS + 4);
    return m;
}

// String.toFloatWithCommaSeparator: plain parse, then a comma decimal separator.
float toFloatWithCommaSeparator(const std::string& s) {
    if (auto v = jvm::toFloatOrNull(s)) return *v;
    std::string t = s;
    for (char& c : t)
        if (c == ',') c = '.';
    if (auto v = jvm::toFloatOrNull(t)) return *v;
    throw std::invalid_argument("Invalid number in legacy mod string: " + s);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t i = s.find(sep, start);
        parts.push_back(s.substr(start, i == std::string::npos ? std::string::npos : i - start));
        if (i == std::string::npos) return parts;
        start = i + 1;
    }
}

void parseExtraModString(ModSet& mods, const std::string& str) {
    std::optional<float> cs, ar, od, hp;

    for (const std::string& s : split(str, '|')) {
        auto startsWith = [&](const char* p) { return s.rfind(p, 0) == 0; };
        if (!s.empty() && s[0] == 'x' && s.size() == 5) {
            mods.add(Mod::customSpeed(toFloatWithCommaSeparator(s.substr(1))));
        } else if (startsWith("CS")) {
            cs = toFloatWithCommaSeparator(s.substr(2));
        } else if (startsWith("AR")) {
            ar = toFloatWithCommaSeparator(s.substr(2));
        } else if (startsWith("OD")) {
            od = toFloatWithCommaSeparator(s.substr(2));
        } else if (startsWith("HP")) {
            hp = toFloatWithCommaSeparator(s.substr(2));
        } else if (startsWith("FLD")) {
            const float followDelay = toFloatWithCommaSeparator(s.substr(3));
            if (!mods.has(ModId::Flashlight)) mods.add(Mod::make(ModId::Flashlight));
            mods.find(ModId::Flashlight)->setFollowDelay(followDelay);
        }
    }

    if (cs || ar || od || hp) mods.add(Mod::difficultyAdjust(cs, ar, od, hp));
}

} // namespace

std::optional<GameMod> gameModFromName(const std::string& name) {
    for (const auto& e : kGameMods)
        if (name == e.name) return e.mod;
    return std::nullopt;
}

ModSet convert(const std::vector<GameMod>& mods, const std::string& extraModString, const BeatmapDifficulty* difficulty) {
    ModSet result;
    // EnumSet iterates in ordinal order.
    for (const auto& e : kGameMods) {
        bool present = false;
        for (GameMod g : mods) present = present || g == e.mod;
        if (present) result.add(migrated(Mod::make(e.id), difficulty));
    }
    parseExtraModString(result, extraModString);
    return result;
}

ModSet convert(const std::string& str, const BeatmapDifficulty* difficulty) {
    ModSet result;
    if (str.empty()) return result;

    const size_t bar = str.find('|');
    const std::string chars = str.substr(0, bar);
    for (char c : chars) {
        for (const auto& e : kLegacyChars) {
            if (e.c == c) {
                result.add(migrated(Mod::make(e.id), difficulty));
                break;
            }
        }
    }
    parseExtraModString(result, bar == std::string::npos ? "" : str.substr(bar + 1));
    return result;
}

void migrate(ModSet& mods, const BeatmapDifficulty& originalDifficulty) {
    if (const Mod* sc = mods.find(ModId::SmallCircle)) {
        Mod replacement = migrated(*sc, &originalDifficulty);
        mods.remove(ModId::SmallCircle);
        mods.add(replacement);
    }
}

} // namespace legacy_mods

} // namespace odv
