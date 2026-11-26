#pragma once
// Runtime skin textures (the loading half of ResourceManager): reads the
// files SkinResources selected, decodes them, packs them into atlas pages,
// uploads the pages through the render backend, and answers texture lookups
// by name, including animation frames ("hit300-0".."-n", "sliderb0".."n").
//
// A missing texture yields an invalid region (BlankTextureRegion): drawing
// code skips it, as AndEngine draws nothing for a blank region.

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "gfx/DrawList.h"
#include "gfx/Image.h"
#include "odv/platform/IRenderer.h"
#include "skin/SkinTextures.h"

namespace odv::skin {

class SkinTextureCache {
public:
    // Reads a file's bytes: skin files by path, default assets by "gfx/<name>".
    using FileReader = std::function<std::optional<std::vector<uint8_t>>(const AssetEntry& entry)>;

    struct LoadOptions {
        int pageSize = 2048;
        // Every texture is stored at this scale (still drawn at its original size). The Vita's screen is
        // 0.75 of osu!droid's 1280-wide virtual screen, so 0.75 there loses nothing visible.
        float scale = 1.f;
        // Images no larger than this on both sides keep their full resolution whatever `scale` says: the
        // gameplay sprites (circles, numbers, cursor, ...) are drawn scaled up and need every pixel, while
        // the large screen-sized ones lose nothing at the screen's scale. 0: `scale` applies to all.
        int fullResolutionSide = 0;
        // Decoded images are packed and uploaded in batches of at most this many bytes, so a large custom
        // skin never needs all its pixels in memory at once.
        size_t batchBytes = static_cast<size_t>(-1);
        // Runs job(0..count-1), in parallel if the platform can (the image decodes); empty: in order here.
        std::function<void(size_t count, const std::function<void(size_t)>& job)> parallelFor;
    };
    // Decodes and uploads every texture in `resources` (files that fail to decode, or that do not fit in
    // memory, are left out).
    void load(const SkinResources& resources, const FileReader& read, IRenderBackend& backend, const LoadOptions& options);
    void load(const SkinResources& resources, const FileReader& read, IRenderBackend& backend, int pageSize = 2048) {
        LoadOptions o;
        o.pageSize = pageSize;
        load(resources, read, backend, o);
    }
    size_t pixelBytes() const { return pixelBytes_; }  // texture memory the pages take
    void unload(IRenderBackend& backend);

    // ResourceManager.getTexture: an invalid region when not loaded (then the fallback's, if any).
    gfx::TextureRegion texture(const std::string& name) const;
    bool has(const std::string& name) const { return regions_.count(name) != 0 || (fallback_ && fallback_->has(name)); }
    // Beatmap skins (BeatmapSkinManager): a cache of a beatmap folder's images over the skin's.
    void setFallback(const SkinTextureCache* fallback) { fallback_ = fallback; }
    bool hasOwn(const std::string& name) const { return regions_.count(name) != 0; }
    // The texture came from the skin's own folder (not the default skin's fallback).
    bool fromSkinFolder(const std::string& name) const {
        if (regions_.count(name)) return fromSkin_.count(name) != 0;
        return fallback_ && fallback_->fromSkinFolder(name);
    }
    // The share of the image's pixels that are at least half opaque (0..1); 1 when unknown.
    float opaqueFraction(const std::string& name) const {
        auto it = opaque_.find(name);
        if (it != opaque_.end()) return it->second;
        return fallback_ ? fallback_->opaqueFraction(name) : 1.f;
    }
    // The image is fully transparent (or 1 px), as skins ship to hide an element (sliderendcircle).
    bool isBlank(const std::string& name) const {
        if (regions_.count(name)) return blank_.count(name) != 0;
        return fallback_ && fallback_->isBlank(name);
    }

    // UIAnimatedSprite frames: "<name>-0", "<name>-1", ... or "<name>0", ... (whichever exists),
    // falling back to the single texture "<name>".
    std::vector<gfx::TextureRegion> frames(const std::string& name) const;

    int loadedCount() const { return static_cast<int>(regions_.size()); }
    static constexpr int kMaxTextureSide = 1024;
    int failedCount() const { return failed_; }

private:
    std::map<std::string, gfx::TextureRegion> regions_;
    std::vector<gfx::TextureId> pages_;
    int failed_ = 0;
    size_t pixelBytes_ = 0;
    const SkinTextureCache* fallback_ = nullptr;
    std::set<std::string> blank_, fromSkin_;
    std::map<std::string, float> opaque_;
};

} // namespace odv::skin
