#include "data/Settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <sstream>

namespace odv::data {

namespace {

struct Field {
    const char* key;
    std::function<std::string(const Settings&)> get;
    std::function<void(Settings&, const std::string&)> set;
};

int toInt(const std::string& v, int fallback) {
    char* end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    return end && end != v.c_str() ? static_cast<int>(n) : fallback;
}

bool toBool(const std::string& v, bool fallback) {
    if (v == "true" || v == "1") return true;
    if (v == "false" || v == "0") return false;
    return fallback;
}

#define ODV_BOOL(k, member) \
    Field{k, [](const Settings& s) { return std::string(s.member ? "true" : "false"); }, \
          [](Settings& s, const std::string& v) { s.member = toBool(v, s.member); }}
#define ODV_INT(k, member) \
    Field{k, [](const Settings& s) { return std::to_string(s.member); }, \
          [](Settings& s, const std::string& v) { s.member = toInt(v, s.member); }}
#define ODV_STR(k, member) \
    Field{k, [](const Settings& s) { return s.member; }, [](Settings& s, const std::string& v) { s.member = v; }}
#define ODV_COLOR(k, i) \
    Field{k, [](const Settings& s) { return std::to_string(static_cast<int64_t>(s.comboColors[i])); }, \
          [](Settings& s, const std::string& v) { \
              char* end = nullptr; \
              const long long n = std::strtoll(v.c_str(), &end, 10); \
              if (end && end != v.c_str()) s.comboColors[i] = static_cast<uint32_t>(n); \
          }}

const std::vector<Field>& fields() {
    static const std::vector<Field> f = {
        ODV_STR("playerName", playerName),
        ODV_STR("language", language),
        ODV_INT("difficultyAlgorithm", difficultyAlgorithm),
        ODV_INT("usbDevice", usbDevice),
        ODV_INT("transferMode", transferMode),
        ODV_INT("metronomeswitch", metronomeSwitch),
        ODV_BOOL("showfirstapproachcircle", showFirstApproachCircle),
        ODV_INT("bgbrightness", backgroundBrightness),
        ODV_BOOL("keepBackgroundAspectRatio", keepBackgroundAspectRatio),
        ODV_BOOL("enableVideo", enableVideo),
        ODV_INT("playfieldSize", playfieldSize),
        ODV_INT("playfieldHorizontalPosition", playfieldHorizontalPosition),
        ODV_INT("playfieldVerticalPosition", playfieldVerticalPosition),
        ODV_BOOL("displayPlayfieldBorder", displayPlayfieldBorder),
        ODV_BOOL("hideInGameUI", hideInGameUI),
        ODV_BOOL("showLeaderboard", showLeaderboard),
        ODV_BOOL("displayScoreStatistics", displayScoreStatistics),
        ODV_BOOL("useCustomColors", useCustomColors),
        ODV_COLOR("combo1", 0),
        ODV_COLOR("combo2", 1),
        ODV_COLOR("combo3", 2),
        ODV_COLOR("combo4", 3),
        ODV_STR("skinPath", skin),
        ODV_INT("spinnerstyle", spinnerStyle),
        ODV_BOOL("skin", useBeatmapSkins),
        ODV_BOOL("fps", showFps),
        ODV_BOOL("showcursor", showCursor),
        ODV_INT("cursorSize", cursorSize),
        ODV_BOOL("particles", particles),
        ODV_BOOL("dimHitObjects", dimHitObjects),
        ODV_BOOL("comboburst", comboBurst),
        ODV_BOOL("images", largeImages),
        ODV_BOOL("animateFollowCircle", animateFollowCircle),
        ODV_BOOL("animateComboText", animateComboText),
        ODV_INT("shakeIntensity", shakeIntensity),
        ODV_BOOL("snakingInSliders", snakingInSliders),
        ODV_BOOL("snakingOutSliders", snakingOutSliders),
        ODV_BOOL("noChangeDimInBreaks", noChangeDimInBreaks),
        ODV_BOOL("bursts", bursts),
        ODV_BOOL("hitlighting", hitLighting),
        ODV_INT("bgmvolume", bgmVolume),
        ODV_INT("soundvolume", soundVolume),
        ODV_INT("offset", offset),
        ODV_BOOL("shiftPitchInRateChange", shiftPitchInRateChange),
        ODV_BOOL("beatmapSounds", beatmapSounds),
        ODV_BOOL("musicpreview", musicPreview),
        ODV_BOOL("deleteosz", deleteOsz),
        ODV_BOOL("forceromanized", forceRomanized),
        ODV_BOOL("removeSliderLock", removeSliderLock),
        ODV_BOOL("fixFrameOffset", fixFrameOffset),
        ODV_BOOL("safebeatmapbg", safeBeatmapBg),
    };
    return f;
}

#undef ODV_BOOL
#undef ODV_INT
#undef ODV_STR
#undef ODV_COLOR

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

} // namespace

void Settings::clampAll() {
    // Config's clamp table (Config.java), plus the list preferences' value sets.
    difficultyAlgorithm = std::clamp(difficultyAlgorithm, 0, 1);
    usbDevice = std::clamp(usbDevice, 0, 2);
    transferMode = std::clamp(transferMode, 0, 1);
    metronomeSwitch = std::clamp(metronomeSwitch, 0, 2);
    backgroundBrightness = std::clamp(backgroundBrightness, 0, 100);
    playfieldSize = std::clamp(playfieldSize, 50, 100);
    playfieldHorizontalPosition = std::clamp(playfieldHorizontalPosition, 0, 100);
    playfieldVerticalPosition = std::clamp(playfieldVerticalPosition, 0, 100);
    spinnerStyle = std::clamp(spinnerStyle, 0, 1);
    cursorSize = std::clamp(cursorSize, 25, 300);
    shakeIntensity = std::clamp(shakeIntensity, 0, 100);
    bgmVolume = std::clamp(bgmVolume, 0, 100);
    soundVolume = std::clamp(soundVolume, 0, 100);
    offset = std::clamp(offset, -750, 750);
    // A name for the scoreboard: printable, at most 32 bytes, never empty.
    std::string name;
    for (char c : playerName)
        if (static_cast<unsigned char>(c) >= 0x20 && c != '=' && c != 0x7F) name += c;
    name = trim(name);
    if (name.size() > 32) name.resize(32);
    playerName = name.empty() ? "Guest" : name;
    // A skin is a folder name: no path separators.
    if (skin.find('/') != std::string::npos || skin.find('\\') != std::string::npos || skin == "." || skin == "..") skin.clear();
}

std::string Settings::serialize() const {
    std::string out = "# osu!vita settings\n";
    for (const Field& f : fields()) out += std::string(f.key) + "=" + f.get(*this) + "\n";
    for (const auto& [k, v] : unknown) out += k + "=" + v + "\n";
    return out;
}

void Settings::parse(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string value = line.substr(eq + 1);
        bool known = false;
        for (const Field& f : fields()) {
            if (key == f.key) {
                f.set(*this, key == "playerName" || key == "skinPath" ? value : trim(value));
                known = true;
                break;
            }
        }
        if (!known && !key.empty()) unknown[key] = value;
    }
    clampAll();
}

bool Settings::load(IFileSystem& fs, const char* path) {
    auto bytes = readWholeFile(fs, path);
    if (!bytes) return false;
    parse(std::string(bytes->begin(), bytes->end()));
    return true;
}

bool Settings::save(IFileSystem& fs, const char* path) const {
    const std::string text = serialize();
    const std::string tmp = std::string(path) + ".tmp";
    if (writeWholeFile(fs, tmp.c_str(), std::vector<uint8_t>(text.begin(), text.end())) != Status::Ok) return false;
    fs.remove(path);
    return fs.rename(tmp.c_str(), path) == Status::Ok;
}

} // namespace odv::data
