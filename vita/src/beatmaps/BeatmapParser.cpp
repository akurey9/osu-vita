#include "beatmaps/BeatmapParser.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

#include "beatmaps/BeatmapProcessor.h"
#include "beatmaps/KotlinParse.h"
#include "math/Precision.h"
#include "utils/Md5.h"

namespace odv {
namespace {

constexpr int FIRST_LAZER_VERSION = 128;
constexpr int MAX_PARSE_LIMIT = std::numeric_limits<int32_t>::max();

// Thrown for a single malformed line; the line is skipped (Kotlin logs and continues).
struct LineError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// Line reader matching okio readUtf8Line(): splits on '\n', strips one '\r'.
// ---------------------------------------------------------------------------
class LineReader {
public:
    explicit LineReader(FILE* f) : f_(f) {}

    bool next(std::string& line) {
        line.clear();
        for (;;) {
            if (pos_ == len_) {
                len_ = std::fread(buf_, 1, sizeof(buf_), f_);
                pos_ = 0;
                if (len_ == 0) {
                    if (line.empty() && !hadData_) return false;
                    hadData_ = false;
                    return finish(line);
                }
            }
            hadData_ = true;
            const char* start = buf_ + pos_;
            const char* nl = static_cast<const char*>(std::memchr(start, '\n', len_ - pos_));
            if (nl) {
                line.append(start, nl - start);
                pos_ += (nl - start) + 1;
                hadData_ = false;
                return finish(line);
            }
            line.append(start, len_ - pos_);
            pos_ = len_;
        }
    }

private:
    static bool finish(std::string& line) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    }

    FILE* f_;
    char buf_[8192];
    size_t pos_ = 0;
    size_t len_ = 0;
    bool hadData_ = false;
};

// ---------------------------------------------------------------------------
// Number parsing with BeatmapSectionParser limits
// ---------------------------------------------------------------------------
int parseInt(const std::string& s, int limit = MAX_PARSE_LIMIT) {
    int v = kt::toInt(s);
    if (v < -limit) throw LineError("Value is too low");
    if (v > limit) throw LineError("Value is too high");
    return v;
}

float parseFloat(const std::string& s, bool allowNaN = false) {
    const float limit = static_cast<float>(MAX_PARSE_LIMIT);
    float v = kt::toFloat(s);
    if (v < -limit) throw LineError("Value is too low");
    if (v > limit) throw LineError("Value is too high");
    if (!allowNaN && std::isnan(v)) throw LineError("Not a number");
    return v;
}

double parseDouble(const std::string& s, bool allowNaN = false) {
    const double limit = static_cast<double>(MAX_PARSE_LIMIT);
    double v = kt::toDouble(s);
    if (v < -limit) throw LineError("Value is too low");
    if (v > limit) throw LineError("Value is too high");
    if (!allowNaN && std::isnan(v)) throw LineError("Not a number");
    return v;
}

// BeatmapKeyValueSectionParser.splitProperty
std::optional<std::pair<std::string, std::string>> splitProperty(const std::string& line) {
    auto s = kt::splitDrop(line, ':');
    if (s.empty()) return std::nullopt;

    std::string value;
    for (size_t i = 1; i < s.size(); ++i) {
        if (i > 1) value += ':';
        value += s[i];
    }
    return std::make_pair(kt::trimJava(s[0]), kt::trimJava(value));
}

std::pair<std::string, std::string> requireProperty(const std::string& line, const char* what) {
    auto p = splitProperty(line);
    if (!p) throw LineError(std::string("Malformed ") + what + " property: " + line);
    return *p;
}

// ---------------------------------------------------------------------------
// Header
// ---------------------------------------------------------------------------
int getFormatVersion(const std::string& head) {
    static const std::string marker = "osu file format v";

    // Equivalent of the regex `osu file format v(\d+)`: marker followed by a digit.
    bool found = false;
    for (size_t p = head.find(marker); p != std::string::npos; p = head.find(marker, p + 1)) {
        size_t d = p + marker.size();
        if (d < head.size() && head[d] >= '0' && head[d] <= '9') {
            found = true;
            break;
        }
    }
    if (!found) throw BeatmapParseError("Invalid format version");

    size_t at = head.find("file format v");
    auto v = kt::toIntOrNull(head.substr(at + 13));
    if (!v) throw BeatmapParseError("Invalid format version");
    return *v;
}

// ---------------------------------------------------------------------------
// Sections
// ---------------------------------------------------------------------------
void parseGeneral(Beatmap& b, const std::string& line) {
    auto [key, value] = requireProperty(line, "general");
    auto& g = b.general;

    if (key == "AudioFilename") g.audioFilename = value;
    else if (key == "AudioLeadIn") g.audioLeadIn = parseInt(value);
    else if (key == "PreviewTime") g.previewTime = b.getOffsetTime(parseInt(value));
    else if (key == "Countdown") g.countdown = parseCountdown(value);
    else if (key == "SampleSet") g.sampleBank = parseSampleBank(value);
    else if (key == "SampleVolume") g.sampleVolume = parseInt(value);
    else if (key == "StackLeniency") g.stackLeniency = parseFloat(value);
    else if (key == "LetterboxInBreaks") g.letterboxInBreaks = value == "1";
    else if (key == "EpilepsyWarning") g.epilepsyWarning = value == "1";
    else if (key == "Mode") g.mode = parseInt(value);
    else if (key == "SamplesMatchPlaybackRate") g.samplesMatchPlaybackRate = value == "1";
}

void parseMetadata(Beatmap& b, const std::string& line) {
    auto [key, value] = requireProperty(line, "metadata");
    auto& m = b.metadata;

    if (key == "Title") m.title = value;
    else if (key == "TitleUnicode") m.titleUnicode = value;
    else if (key == "Artist") m.artist = value;
    else if (key == "ArtistUnicode") m.artistUnicode = value;
    else if (key == "Creator") m.creator = value;
    else if (key == "Version") m.version = value;
    else if (key == "Source") m.source = value;
    else if (key == "Tags") m.tags = value;
    else if (key == "BeatmapID") m.beatmapId = parseInt(value);
    else if (key == "BeatmapSetID") m.beatmapSetId = parseInt(value);
}

void parseDifficulty(Beatmap& b, const std::string& line) {
    auto [key, value] = requireProperty(line, "difficulty");
    auto& d = b.difficulty;

    if (key == "CircleSize") {
        float v = kt::coerceIn(parseFloat(value), 0.f, 10.f);
        d.difficultyCS = v;
        d.gameplayCS = v;
    } else if (key == "OverallDifficulty") d.od = kt::coerceIn(parseFloat(value), 0.f, 10.f);
    else if (key == "ApproachRate") d.setAR(kt::coerceIn(parseFloat(value), 0.f, 10.f));
    else if (key == "HPDrainRate") d.hp = kt::coerceIn(parseFloat(value), 0.f, 10.f);
    else if (key == "SliderMultiplier") d.sliderMultiplier = kt::coerceIn(parseDouble(value), 0.4, 3.6);
    else if (key == "SliderTickRate") d.sliderTickRate = kt::coerceIn(parseDouble(value), 0.5, 8.0);
}

void parseColors(Beatmap& b, const std::string& line) {
    auto [key, value] = requireProperty(line, "color");
    auto s = kt::splitDrop(value, ',');

    if (s.size() != 3 && s.size() != 4) {
        throw LineError("Color specified in incorrect format (should be R,G,B or R,G,B,A)");
    }

    Color4 color{parseInt(s[0]), parseInt(s[1]), parseInt(s[2]), 255};

    if (kt::startsWith(key, "Combo")) {
        auto& combos = b.colors.comboColors;
        auto idx = kt::toIntOrNull(key.substr(5));
        combos.push_back({idx ? *idx : static_cast<int>(combos.size()) + 1, color});
        std::stable_sort(combos.begin(), combos.end(),
                         [](const ComboColor& x, const ComboColor& y) { return x.index < y.index; });
    }

    if (kt::startsWith(key, "SliderBorder")) b.colors.sliderBorderColor = color;
}

// Events split on `\s*,\s*`. The line is already trimmed, so trimming every
// piece is equivalent.
std::vector<std::string> splitEvents(const std::string& line) {
    auto parts = kt::split(line, ',');
    for (auto& p : parts) {
        size_t bgn = p.find_first_not_of(" \t\n\x0B\f\r");
        size_t end = p.find_last_not_of(" \t\n\x0B\f\r");
        p = bgn == std::string::npos ? std::string() : p.substr(bgn, end - bgn + 1);
    }
    return kt::dropLastEmpty(std::move(parts));
}

std::string cleanFilename(std::string path) {
    // Kotlin: replace("\\\\", "\\") then trim '"'.
    std::string out;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '\\' && i + 1 < path.size() && path[i + 1] == '\\') {
            out += '\\';
            ++i;
        } else {
            out += path[i];
        }
    }
    size_t b = out.find_first_not_of('"');
    if (b == std::string::npos) return {};
    size_t e = out.find_last_not_of('"');
    return out.substr(b, e - b + 1);
}

void parseEvents(Beatmap& b, const std::string& line) {
    auto it = splitEvents(line);
    auto& ev = b.events;

    if (it.size() >= 3) {
        if (kt::startsWith(line, "0,0")) ev.backgroundFilename = cleanFilename(it[2]);

        if (kt::startsWith(line, "2") || kt::startsWith(line, "Break")) {
            int start = b.getOffsetTime(parseInt(it[1]));
            int end = std::max(start, b.getOffsetTime(parseInt(it[2])));
            ev.breaks.push_back({static_cast<float>(start), static_cast<float>(end)});
        }

        if (kt::startsWith(line, "1") || kt::startsWith(line, "Video")) {
            ev.videoStartTime = parseInt(it[1]);
            ev.videoFilename = cleanFilename(it[2]);
        }
    }

    if (it.size() >= 5 && kt::startsWith(line, "3")) {
        ev.backgroundColor = Color4{parseInt(it[2]), parseInt(it[3]), parseInt(it[4]), 255};
    }
}

void parseControlPoint(Beatmap& b, const std::string& line) {
    auto it = kt::splitDrop(line, ',');
    if (it.size() < 2) throw LineError("Malformed timing point");

    const double time = b.getOffsetTime(parseDouble(kt::trimJava(it[0])));
    // NaN beat length is allowed: some maps use it to disable slider ticks.
    const double msPerBeat = parseDouble(kt::trimJava(it[1]), true);

    const int timeSignature = it.size() > 2 ? parseInt(it[2]) : 4;
    if (timeSignature < 1) throw LineError("The numerator of a time signature must be positive");

    SampleBank sampleSet = it.size() > 3 ? parseSampleBank(parseInt(it[3])) : b.general.sampleBank;
    const int customSampleBank = it.size() > 4 ? parseInt(it[4]) : 0;
    const int sampleVolume = it.size() > 5 ? parseInt(it[5]) : b.general.sampleVolume;
    const bool timingChange = it.size() > 6 ? it[6] == "1" : true;
    const bool isKiai = it.size() > 7 ? (parseInt(it[7]) & 1) != 0 : false;

    if (sampleSet == SampleBank::None) sampleSet = SampleBank::Normal;

    auto& cps = b.controlPoints;
    if (timingChange) {
        if (std::isnan(msPerBeat)) throw LineError("Beat length cannot be NaN in a timing control point");
        cps.timing.add(TimingControlPoint(time, msPerBeat, timeSignature));
    }

    // With NaN msPerBeat the comparison is false, so the multiplier stays 1.
    cps.difficulty.add(DifficultyControlPoint(
        time, msPerBeat < 0 ? kt::coerceIn(100 / -msPerBeat, 0.1, 10.0) : 1.0, !std::isnan(msPerBeat)));
    cps.effect.add(EffectControlPoint(time, isKiai));
    cps.sample.add(SampleControlPoint(time, sampleSet, sampleVolume, customSampleBank));
}

// --- Hit objects -------------------------------------------------------------

struct SampleBankInfo {
    std::string filename;
    SampleBank normal = SampleBank::None;
    SampleBank add = SampleBank::None;
    int volume = 0;
    int customSampleBank = 0;
};

namespace hit_sound {
constexpr int None = 0;
constexpr int Normal = 1;
constexpr int Whistle = 1 << 1;
constexpr int Finish = 1 << 2;
constexpr int Clap = 1 << 3;
} // namespace hit_sound

std::vector<HitSampleInfo> convertSoundType(int soundType, const SampleBankInfo& bank) {
    std::vector<HitSampleInfo> out;

    if (!bank.filename.empty()) {
        out.push_back(HitSampleInfo::makeFile(bank.filename, bank.volume));
    } else {
        // Without the Normal flag the normal sample is still attached, as a layered sample.
        // None counts as a normal non-layered sample.
        const bool layered = soundType != hit_sound::None && (soundType & hit_sound::Normal) == 0;
        out.push_back(HitSampleInfo::makeBank(HitSampleInfo::HIT_NORMAL, bank.normal, bank.customSampleBank,
                                              bank.volume, layered));
    }

    auto addBank = [&](const char* name) {
        out.push_back(HitSampleInfo::makeBank(name, bank.add, bank.customSampleBank, bank.volume));
    };

    if (soundType & hit_sound::Finish) addBank(HitSampleInfo::HIT_FINISH);
    if (soundType & hit_sound::Whistle) addBank(HitSampleInfo::HIT_WHISTLE);
    if (soundType & hit_sound::Clap) addBank(HitSampleInfo::HIT_CLAP);
    return out;
}

void readCustomSampleBanks(SampleBankInfo& info, const std::string* str, bool banksOnly = false) {
    if (!str || str->empty()) return;

    // Note: no dropLastWhile here, matching Kotlin.
    auto s = kt::split(*str, ':');
    info.normal = parseSampleBank(parseInt(s.at(0)));
    SampleBank add = parseSampleBank(parseInt(s.at(1)));
    info.add = add != SampleBank::None ? add : info.normal;

    if (banksOnly) return;

    if (s.size() > 2) info.customSampleBank = parseInt(s[2]);
    if (s.size() > 3) info.volume = std::max(0, parseInt(s[3]));
    if (s.size() > 4) info.filename = s[4];
}

Vector2 parseCoordinates(int formatVersion, const std::string& xs, const std::string& ys) {
    float x = parseFloat(xs);
    float y = parseFloat(ys);
    return formatVersion >= FIRST_LAZER_VERSION ? Vector2(x, y) : Vector2(kt::toInt(x), kt::toInt(y));
}

const std::string* getOrNull(const std::vector<std::string>& v, size_t i) { return i < v.size() ? &v[i] : nullptr; }

bool lastIsSpinner(const Beatmap& b) {
    return !b.hitObjects.empty() && b.hitObjects.objects.back()->kind() == HitObjectKind::Spinner;
}

std::unique_ptr<HitObject> createSlider(const std::vector<std::string>& pars, Beatmap& b, double time,
                                        Vector2 startPosition, bool isNewCombo, int comboOffset, int soundType,
                                        SampleBankInfo& bankInfo) {
    if (pars.size() < 8) throw LineError("Malformed slider");

    int repeatCount = parseInt(pars[6]);
    const double rawLength = std::max(0.0, parseDouble(pars[7]));
    if (repeatCount > 9000) throw LineError("Repeat count is way too high");

    // osu!stable treated the first span as a repeat.
    repeatCount = std::max(0, repeatCount - 1);

    auto curvePointsData = kt::splitDrop(pars[5], '|');
    SliderPathType sliderType = parseSliderPathType(curvePointsData.at(0).at(0));

    std::vector<Vector2> curvePoints{Vector2(0.f)};
    for (size_t i = 1; i < curvePointsData.size(); ++i) {
        auto xy = kt::splitDrop(curvePointsData[i], ':');
        curvePoints.push_back(parseCoordinates(b.formatVersion, xy.at(0), xy.at(1)) - startPosition);
    }

    // Catmull sliders whose first control point is the slider position get a duplicate (0, 0).
    if (sliderType == SliderPathType::Catmull && curvePoints.size() >= 2 && curvePoints[0] == curvePoints[1]) {
        curvePoints.erase(curvePoints.begin());
    }

    // Edge-case rules to match osu!stable.
    if (sliderType == SliderPathType::PerfectCurve) {
        auto& c = curvePoints;
        if (b.formatVersion < FIRST_LAZER_VERSION) {
            if (c.size() != 3) {
                sliderType = SliderPathType::Bezier;
            } else if (precision::almostEquals(
                           0.f, (c[1].y - c[0].y) * (c[2].x - c[0].x) - (c[1].x - c[0].x) * (c[2].y - c[0].y))) {
                // Co-linear perfect curves become linear in osu!stable.
                sliderType = SliderPathType::Linear;
            }
        } else if (c.size() > 3) {
            sliderType = SliderPathType::Bezier;
        }
    }

    SliderPath path(sliderType, std::move(curvePoints), rawLength);

    readCustomSampleBanks(bankInfo, getOrNull(pars, 10), true);

    // One node for each repeat + the start and end nodes.
    const int nodes = repeatCount + 2;
    std::vector<SampleBankInfo> nodeBankInfo(nodes, bankInfo);

    if (const std::string* setsStr = getOrNull(pars, 9)) {
        auto sets = kt::split(*setsStr, '|');
        for (int i = 0; i < std::min(static_cast<int>(sets.size()), nodes); ++i) {
            readCustomSampleBanks(nodeBankInfo[i], &sets[i]);
        }
    }

    std::vector<int> nodeSoundTypes(nodes, soundType);
    if (const std::string* addsStr = getOrNull(pars, 8)) {
        auto adds = kt::split(*addsStr, '|');
        for (int i = 0; i < std::min(static_cast<int>(adds.size()), nodes); ++i) {
            nodeSoundTypes[i] = parseInt(adds[i]);
        }
    }

    std::vector<std::vector<HitSampleInfo>> nodeSamples;
    nodeSamples.reserve(nodes);
    for (int i = 0; i < nodes; ++i) nodeSamples.push_back(convertSoundType(nodeSoundTypes[i], nodeBankInfo[i]));

    const DifficultyControlPoint& dp = b.controlPoints.difficulty.controlPointAt(time);

    auto slider = std::make_unique<Slider>(time, startPosition, repeatCount, std::move(path),
                                           b.hitObjects.empty() || lastIsSpinner(b) || isNewCombo, comboOffset,
                                           std::move(nodeSamples));

    if (!dp.generateTicks) slider->tickDistanceMultiplier = std::numeric_limits<double>::infinity();
    // Before v8, speed multipliers don't adjust how many ticks are generated over the same distance.
    else if (b.formatVersion < 8) slider->tickDistanceMultiplier = 1 / dp.speedMultiplier;
    else slider->tickDistanceMultiplier = 1.0;

    return slider;
}

void parseHitObject(Beatmap& b, const std::string& line) {
    auto it = kt::splitDrop(line, ',');
    if (it.size() < 4) throw LineError("Malformed hit object");

    const double time = b.getOffsetTime(parseDouble(it[2]));
    const int type = parseInt(it[3]);

    int tempType = type;
    const int comboOffset = (tempType & hit_object_type::ComboColorOffset) >> 4;
    tempType &= ~hit_object_type::ComboColorOffset;
    const bool isNewCombo = (tempType & hit_object_type::NewCombo) != 0;

    Vector2 position = parseCoordinates(b.formatVersion, it[0], it[1]);
    position.x = kt::coerceIn(position.x, 0.f, 512.f);
    // The Y position caps at 512 (not 384) in osu!stable.
    position.y = kt::coerceIn(position.y, 0.f, 512.f);

    const int soundType = parseInt(it.at(4));
    SampleBankInfo bankInfo;
    std::unique_ptr<HitObject> obj;

    // HitObjectType.valueOf(type % 16): unknown values map to Spinner, 4 (NewCombo alone) is invalid.
    switch (type % 16) {
        case hit_object_type::Normal:
        case hit_object_type::NormalNewCombo: {
            bool nc = b.hitObjects.empty() || isNewCombo;
            obj = std::make_unique<HitCircle>(time, position, b.hitObjects.empty() || lastIsSpinner(b) || nc,
                                              comboOffset);
            readCustomSampleBanks(bankInfo, getOrNull(it, 5));
            break;
        }
        case hit_object_type::Slider:
        case hit_object_type::SliderNewCombo:
            obj = createSlider(it, b, time, position, b.hitObjects.empty() || isNewCombo, comboOffset, soundType,
                               bankInfo);
            break;
        case hit_object_type::NewCombo: throw LineError("Malformed hit object");
        default:
            obj = std::make_unique<Spinner>(time, static_cast<double>(b.getOffsetTime(parseInt(it.at(5)))), isNewCombo);
            readCustomSampleBanks(bankInfo, getOrNull(it, 6));
            break;
    }

    auto samples = convertSoundType(soundType, bankInfo);
    obj->samples.insert(obj->samples.end(), samples.begin(), samples.end());
    b.hitObjects.add(std::move(obj));
}

} // namespace

// ---------------------------------------------------------------------------

std::unique_ptr<Beatmap> BeatmapParser::parse(bool withHitObjects, GameMode mode) {
    malformedLines_ = 0;

    FILE* f = std::fopen(path_.c_str(), "rb");
    if (!f) throw BeatmapParseError("Cannot open file: " + path_);

    struct Closer {
        FILE* f;
        ~Closer() { std::fclose(f); }
    } closer{f};

    LineReader reader(f);
    std::string line;

    if (!reader.next(line)) throw BeatmapParseError("Empty file");
    const int formatVersion = getFormatVersion(line);

    auto beatmap = std::make_unique<Beatmap>(mode);
    beatmap->md5 = precomputedMd5_.empty() ? Md5::ofFile(path_) : precomputedMd5_;
    beatmap->filePath = path_;
    beatmap->formatVersion = formatVersion;

    std::optional<BeatmapSection> section;

    while (reader.next(line)) {
        if (beatmap->general.mode != 0) throw BeatmapParseError("Not an osu!standard beatmap");

        // Space and underscore comments (storyboard lines) are skipped before trimming.
        if (kt::startsWith(line, " ") || kt::startsWith(line, "_")) continue;

        std::string l = kt::trimJava(line);
        if (kt::startsWith(l, "//") || l.empty()) continue;

        if (l.front() == '[' && l.back() == ']') {
            section = parseBeatmapSection(l.substr(1, l.size() - 2));
            // HitObjects is always last; stop early if they are not needed.
            if (section == BeatmapSection::HitObjects && !withHitObjects) break;
            continue;
        }

        if (!section) continue;

        try {
            switch (*section) {
                case BeatmapSection::General: parseGeneral(*beatmap, l); break;
                case BeatmapSection::Metadata: parseMetadata(*beatmap, l); break;
                case BeatmapSection::Difficulty: parseDifficulty(*beatmap, l); break;
                case BeatmapSection::Events: parseEvents(*beatmap, l); break;
                case BeatmapSection::TimingPoints: parseControlPoint(*beatmap, l); break;
                case BeatmapSection::Colors: parseColors(*beatmap, l); break;
                case BeatmapSection::HitObjects: parseHitObject(*beatmap, l); break;
                default: break;
            }
        } catch (const std::exception&) {
            // Kotlin logs "Unable to parse line" and keeps going.
            ++malformedLines_;
        }
    }

    BeatmapProcessor processor(*beatmap);
    processor.preProcess();

    for (auto& obj : beatmap->hitObjects.objects) {
        obj->applyDefaults(beatmap->controlPoints, beatmap->difficulty, mode);
        obj->applySamples(beatmap->controlPoints);
    }

    processor.postProcess();
    return beatmap;
}

} // namespace odv
