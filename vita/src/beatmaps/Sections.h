#pragma once
// Ports of com.osudroid.beatmaps.sections.* (except control points and hit objects).

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "beatmaps/Constants.h"

namespace odv {

struct Color4 {
    int r = 255, g = 255, b = 255, a = 255;
};

struct ComboColor {
    int index;
    Color4 color;
};

struct BreakPeriod {
    float startTime;
    float endTime;
    float duration() const { return endTime - startTime; }
};

struct BeatmapGeneral {
    std::string audioFilename;
    int audioLeadIn = 0;
    int previewTime = -1;
    BeatmapCountdown countdown = BeatmapCountdown::Normal;
    SampleBank sampleBank = SampleBank::Normal;
    int sampleVolume = 100;
    float stackLeniency = 0.7f;
    bool letterboxInBreaks = false;
    int mode = 0;
    bool samplesMatchPlaybackRate = false;
    bool epilepsyWarning = false;
};

struct BeatmapMetadata {
    std::string title, titleUnicode, artist, artistUnicode, creator, version, source, tags;
    int beatmapId = -1;
    int beatmapSetId = -1;
};

struct BeatmapDifficulty {
    float difficultyCS = 5.f;
    float gameplayCS = 5.f;
    float od = 5.f;
    float hp = 5.f;
    double sliderMultiplier = 1.0;
    double sliderTickRate = 1.0;

    // AR falls back to OD when it was never specified (old beatmaps).
    float ar() const { return std::isnan(ar_) ? od : ar_; }
    void setAR(float v) { ar_ = v; }

    static double difficultyRange(double difficulty, double min, double mid, double max) {
        if (difficulty > 5) return mid + (max - mid) * (difficulty - 5) / 5;
        if (difficulty < 5) return mid + (mid - min) * (difficulty - 5) / 5;
        return mid;
    }

private:
    float ar_ = std::numeric_limits<float>::quiet_NaN();
};

struct BeatmapEvents {
    std::optional<std::string> backgroundFilename;
    std::optional<std::string> videoFilename;
    int videoStartTime = 0;
    std::vector<BreakPeriod> breaks;
    std::optional<Color4> backgroundColor;
};

struct BeatmapColor {
    std::vector<ComboColor> comboColors;
    std::optional<Color4> sliderBorderColor;
};

} // namespace odv
