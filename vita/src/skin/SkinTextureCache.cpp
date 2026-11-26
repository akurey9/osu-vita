#include "skin/SkinTextureCache.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "gfx/Image.h"
#include "gfx/TextureAtlas.h"

namespace odv::skin {

void SkinTextureCache::load(const SkinResources& resources, const FileReader& read, IRenderBackend& backend,
                            const LoadOptions& options) {
    unload(backend);

    struct Pending {
        std::string name;
        gfx::Image image;
        int drawWidth, drawHeight;  // the size each texture is drawn at (before any shrinking)
    };
    std::vector<Pending> batch;
    size_t batchBytes = 0;

    // Packs the batch into atlas pages, uploads them and frees the pixels.
    auto flush = [&]() {
        if (batch.empty()) return;
        std::vector<const gfx::Image*> ptrs;
        ptrs.reserve(batch.size());
        for (const Pending& p : batch) ptrs.push_back(&p.image);
        gfx::AtlasPages atlas;
        try {
            atlas = gfx::buildAtlas(ptrs, options.pageSize, 2);
        } catch (const std::bad_alloc&) {
            failed_ += static_cast<int>(batch.size());
            batch.clear();
            batchBytes = 0;
            return;
        }
        ptrs.clear();
        // The source images are in the pages now: free them before uploading.
        std::vector<std::string> names;
        std::vector<std::pair<int, int>> sizes;
        names.reserve(batch.size());
        for (Pending& p : batch) {
            names.push_back(std::move(p.name));
            sizes.emplace_back(p.drawWidth, p.drawHeight);
        }
        std::vector<Pending>().swap(batch);
        batchBytes = 0;

        const size_t firstPage = pages_.size();
        for (gfx::Image& page : atlas.pages) {
            pages_.push_back(backend.createTexture(page));
            pixelBytes_ += page.rgba.size();
            std::vector<uint8_t>().swap(page.rgba);  // each page's CPU copy goes once it is uploaded
        }
        for (size_t i = 0; i < names.size() && i < atlas.regions.size(); ++i) {
            gfx::TextureRegion r = atlas.regions[i];
            if (!r.valid()) continue;
            const size_t page = firstPage + (r.texture - 1);
            if (page >= pages_.size() || pages_[page] == gfx::kNoTexture) continue;
            r.texture = pages_[page];
            r.width = sizes[i].first;
            r.height = sizes[i].second;
            regions_[names[i]] = r;
        }
    };

    // Decoding is the slow part of a skin load: images are decoded in groups, in parallel when the
    // platform offers it (options.parallelFor), and then added to the batches in their original order, so
    // the packing is the same as a sequential load.
    struct Decoded {
        const std::string* name = nullptr;
        bool ok = false, outOfMemory = false, blank = false, fromSkin = false;
        float opaque = 1.f;
        gfx::Image image;
        int drawW = 1, drawH = 1;
    };
    std::vector<std::pair<const std::string*, const AssetEntry*>> entries;
    entries.reserve(resources.textures.size());
    for (const auto& [name, entry] : resources.textures) entries.emplace_back(&name, &entry);

    auto decodeOne = [&](const std::string& name, const AssetEntry& entry, Decoded& d) {
        d.name = &name;
        try {
            gfx::Image img;
            if (entry.source == AssetSource::Transparent) {
                img = gfx::Image{1, 1, {0, 0, 0, 0}};
            } else {
                auto bytes = read(entry);
                if (!bytes) return;
                img = gfx::decodeImage(*bytes);
            }
            d.drawW = img.width;
            d.drawH = img.height;
            d.blank = gfx::isBlankImage(img);
            if (!img.rgba.empty()) {
                size_t solid = 0;
                for (size_t i = 3; i < img.rgba.size(); i += 4) solid += img.rgba[i] >= 128;
                d.opaque = static_cast<float>(solid) / static_cast<float>(img.rgba.size() / 4);
            }
            d.fromSkin = entry.source == AssetSource::SkinFile;
            // Memory: anything over kMaxTextureSide, and everything by the platform's scale, is stored
            // smaller; it is still drawn at its original size.
            int maxW = kMaxTextureSide, maxH = kMaxTextureSide;
            const bool keepFull = options.fullResolutionSide > 0 && img.width <= options.fullResolutionSide &&
                                  img.height <= options.fullResolutionSide;
            if (options.scale < 1.f && !keepFull && img.width > 2 && img.height > 2) {
                maxW = std::min(maxW, std::max(1, static_cast<int>(std::lround(img.width * options.scale))));
                maxH = std::min(maxH, std::max(1, static_cast<int>(std::lround(img.height * options.scale))));
            }
            if (img.width > maxW || img.height > maxH) img = gfx::downscaleToFit(std::move(img), maxW, maxH);
            gfx::bleedTransparentEdges(img);  // no dark halos around soft edges when filtered
            d.image = std::move(img);
            d.ok = true;
        } catch (const std::bad_alloc&) {
            d.outOfMemory = true;
        } catch (const std::exception&) {
            // A damaged image is left out.
        }
    };

    constexpr size_t kGroup = 12;  // images decoded at once (bounded memory)
    for (size_t start = 0; start < entries.size(); start += kGroup) {
        const size_t count = std::min(kGroup, entries.size() - start);
        std::vector<Decoded> group(count);
        auto job = [&](size_t i) { decodeOne(*entries[start + i].first, *entries[start + i].second, group[i]); };
        if (options.parallelFor) options.parallelFor(count, job);
        else for (size_t i = 0; i < count; ++i) job(i);
        for (Decoded& d : group) {
            if (!d.ok) {
                ++failed_;
                if (d.outOfMemory) flush();  // pack what is decoded so far and carry on
                continue;
            }
            const std::string& name = *d.name;
            if (d.blank) blank_.insert(name);
            if (d.fromSkin) fromSkin_.insert(name);
            opaque_[name] = d.opaque;
            const size_t bytes = d.image.rgba.size();
            if (!batch.empty() && batchBytes + bytes > options.batchBytes) flush();
            batchBytes += bytes;
            batch.push_back(Pending{name, std::move(d.image), d.drawW, d.drawH});
        }
    }
    flush();
}

void SkinTextureCache::unload(IRenderBackend& backend) {
    for (gfx::TextureId id : pages_) backend.destroyTexture(id);
    pages_.clear();
    regions_.clear();
    blank_.clear();
    fromSkin_.clear();
    opaque_.clear();
    failed_ = 0;
    pixelBytes_ = 0;
}

gfx::TextureRegion SkinTextureCache::texture(const std::string& name) const {
    auto it = regions_.find(name);
    if (it != regions_.end()) return it->second;
    return fallback_ ? fallback_->texture(name) : gfx::TextureRegion{};
}

std::vector<gfx::TextureRegion> SkinTextureCache::frames(const std::string& name) const {
    // A beatmap skin overrides an animation as a whole: its own frames (or single image) first.
    if (fallback_ && !hasOwn(name) && !hasOwn(name + "-0") && !hasOwn(name + "0")) return fallback_->frames(name);
    std::vector<gfx::TextureRegion> out;
    for (const char* sep : {"-", ""}) {
        for (int i = 0;; ++i) {
            auto it = regions_.find(name + sep + std::to_string(i));
            if (it == regions_.end()) break;
            out.push_back(it->second);
        }
        if (!out.empty()) return out;
    }
    const gfx::TextureRegion single = texture(name);
    if (single.valid()) out.push_back(single);
    return out;
}

} // namespace odv::skin
