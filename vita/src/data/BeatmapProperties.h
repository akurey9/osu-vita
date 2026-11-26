#pragma once
// Per-beatmapset options (com.osudroid.data.BeatmapOptions, the BeatmapPropertiesFragment's data):
// favourite and a beatmap offset in ms (-250..250, added to the global offset). Keyed by the set's
// folder, stored in ux0:data/osudroid/properties.json.

#include <map>
#include <string>

#include "odv/platform/IFileSystem.h"

namespace odv::data {

struct BeatmapOptions {
    bool favorite = false;
    int offset = 0;  // ms
    bool isDefault() const { return !favorite && offset == 0; }
};

class BeatmapProperties {
public:
    static constexpr int kMinOffset = -250, kMaxOffset = 250;  // BeatmapPropertiesFragment's offset bounds

    bool load(IFileSystem& fs, const std::string& path);
    bool save(IFileSystem& fs, const std::string& path) const;

    BeatmapOptions get(const std::string& setDirectory) const;
    void set(const std::string& setDirectory, BeatmapOptions options);
    void remove(const std::string& setDirectory) { options_.erase(setDirectory); }
    bool isFavorite(const std::string& setDirectory) const { return get(setDirectory).favorite; }

    std::string serialize() const;
    void parse(const std::string& text);

private:
    std::map<std::string, BeatmapOptions> options_;
};

} // namespace odv::data
