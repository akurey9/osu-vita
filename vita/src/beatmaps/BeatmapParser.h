#pragma once
// Port of com.osudroid.beatmaps.parser.BeatmapParser and parser.sections.*.
//
// Error model matches Kotlin: a malformed line is skipped (and counted);
// a bad header, unreadable file or non-osu!standard beatmap throws
// BeatmapParseError and nothing is returned.

#include <memory>
#include <stdexcept>
#include <string>

#include "beatmaps/Beatmap.h"

namespace odv {

struct BeatmapParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class BeatmapParser {
public:
    explicit BeatmapParser(std::string path, std::string precomputedMd5 = {})
        : path_(std::move(path)), precomputedMd5_(std::move(precomputedMd5)) {}

    // Throws BeatmapParseError.
    std::unique_ptr<Beatmap> parse(bool withHitObjects, GameMode mode = GameMode::Standard);

    // Lines that Kotlin would log as "Unable to parse line" and skip.
    int malformedLineCount() const { return malformedLines_; }

private:
    std::string path_;
    std::string precomputedMd5_;
    int malformedLines_ = 0;
};

} // namespace odv
