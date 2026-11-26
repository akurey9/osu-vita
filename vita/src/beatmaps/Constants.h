#pragma once
// Ports of com.osudroid.beatmaps.constants.* and related enums.

#include <optional>
#include <string>

namespace odv {

enum class GameMode { Droid, Standard };

enum class SampleBank { None, Normal, Soft, Drum };

inline const char* sampleBankPrefix(SampleBank b) {
    switch (b) {
        case SampleBank::Normal: return "normal";
        case SampleBank::Soft: return "soft";
        case SampleBank::Drum: return "drum";
        default: return "";
    }
}

inline SampleBank parseSampleBank(int v) {
    switch (v) {
        case 1: return SampleBank::Normal;
        case 2: return SampleBank::Soft;
        case 3: return SampleBank::Drum;
        default: return SampleBank::None;
    }
}

inline SampleBank parseSampleBank(const std::string& v) {
    if (v == "Normal") return SampleBank::Normal;
    if (v == "Soft") return SampleBank::Soft;
    if (v == "Drum") return SampleBank::Drum;
    return SampleBank::None;
}

enum class BeatmapCountdown { NoCountdown, Normal, Half, Twice };

inline float countdownSpeed(BeatmapCountdown c) {
    switch (c) {
        case BeatmapCountdown::NoCountdown: return 0.f;
        case BeatmapCountdown::Half: return 0.5f;
        case BeatmapCountdown::Twice: return 2.f;
        default: return 1.f;
    }
}

inline BeatmapCountdown parseCountdown(const std::string& v) {
    if (v == "0") return BeatmapCountdown::NoCountdown;
    if (v == "2") return BeatmapCountdown::Half;
    if (v == "3") return BeatmapCountdown::Twice;
    return BeatmapCountdown::Normal;
}

enum class BeatmapSection { General, Editor, Metadata, Difficulty, Events, TimingPoints, Colors, HitObjects };

inline std::optional<BeatmapSection> parseBeatmapSection(const std::string& v) {
    if (v == "General") return BeatmapSection::General;
    if (v == "Editor") return BeatmapSection::Editor;
    if (v == "Metadata") return BeatmapSection::Metadata;
    if (v == "Difficulty") return BeatmapSection::Difficulty;
    if (v == "Events") return BeatmapSection::Events;
    if (v == "TimingPoints") return BeatmapSection::TimingPoints;
    if (v == "Colours") return BeatmapSection::Colors;
    if (v == "HitObjects") return BeatmapSection::HitObjects;
    return std::nullopt;
}

namespace hit_object_type {
constexpr int Normal = 1;
constexpr int Slider = 2;
constexpr int NewCombo = 4;
constexpr int NormalNewCombo = 5;
constexpr int SliderNewCombo = 6;
constexpr int Spinner = 8;
constexpr int ComboColorOffset = (1 << 4) | (1 << 5) | (1 << 6);
} // namespace hit_object_type

enum class SliderPathType { Catmull, Bezier, Linear, PerfectCurve };

inline SliderPathType parseSliderPathType(char c) {
    switch (c) {
        case 'C': return SliderPathType::Catmull;
        case 'L': return SliderPathType::Linear;
        case 'P': return SliderPathType::PerfectCurve;
        default: return SliderPathType::Bezier;
    }
}

} // namespace odv
