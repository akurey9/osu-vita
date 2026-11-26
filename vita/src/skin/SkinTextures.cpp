#include "skin/SkinTextures.h"

#include <algorithm>

namespace odv::skin {

namespace {

const std::vector<std::string> kOptionalTextures = {"scorebar-marker", "scorebar-ki", "scorebar-kidanger",
                                                    "scorebar-kidanger2"};

bool startsWith(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
bool endsWith(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

bool anyPrefix(const std::vector<std::string>& prefixes, const std::string& s) {
    return std::any_of(prefixes.begin(), prefixes.end(), [&](const std::string& p) { return startsWith(s, p); });
}

std::string stripExtension(const std::string& name) { return name.substr(0, name.size() - 4); }

void countFrame(std::map<std::string, int>& counts, const std::string& filename) {
    const FrameName f = parseFrameName(filename);
    if (f.frameIndex < 0) return;
    int& c = counts[f.textureName];
    c = std::max(c, f.frameIndex + 1);
}

} // namespace

const std::vector<std::string>& animatableTexturePrefixes() {
    static const std::vector<std::string> prefixes = {
        "followpoint-", "hit0-", "hit100-", "hit100k-", "hit300-", "hit300g-", "hit300k-",
        "hit50-", "menu-back-", "play-skip-", "scorebar-colour-", "sliderb", "sliderfollowcircle-",
    };
    return prefixes;
}

FrameName parseFrameName(const std::string& filename) {
    // ^(prefix1|prefix2|...)(\d+)$, alternatives tried in order.
    for (const std::string& p : animatableTexturePrefixes()) {
        if (!startsWith(filename, p) || filename.size() == p.size()) continue;
        const std::string digits = filename.substr(p.size());
        if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
        if (digits.size() > 9) continue;  // Integer.parseInt would overflow
        FrameName f;
        f.textureName = endsWith(p, "-") ? p.substr(0, p.size() - 1) : p;
        f.frameIndex = std::stoi(digits);
        return f;
    }
    return FrameName{filename, -1};
}

int SkinResources::frameCount(const std::string& textureName) const {
    auto it = frameCounts.find(textureName);
    return it == frameCounts.end() ? -1 : it->second;
}

const AssetEntry* SkinResources::texture(const std::string& name) const {
    auto it = textures.find(name);
    return it == textures.end() ? nullptr : &it->second;
}

SkinResources resolveSkinResources(const std::vector<SkinFile>& skinFiles, const std::vector<std::string>& defaultTextureAssets,
                                   const std::vector<std::string>& defaultSoundAssets, const SkinResolveOptions& options) {
    SkinResources r;

    // availableFiles
    std::map<std::string, const SkinFile*> available;
    std::map<std::string, AssetEntry> transparent;
    for (const SkinFile& f : skinFiles) {
        if (startsWith(f.name, "comboburst") && (endsWith(f.name, ".wav") || endsWith(f.name, ".mp3"))) continue;
        if (f.name.size() < 5 || f.size == 0) continue;
        const std::string key = stripExtension(f.name);
        if (options.convertedFromSkinIni &&
            (key == "selection-mods" || key == "selection-random" || key == "selection-options") && options.isBlankImage &&
            options.isBlankImage(f))
            continue;  // SkinConverter.ensureTexture deletes these
        available[key] = &f;

        if (key == "hitcircle") {
            available.emplace("sliderstartcircle", &f);
            available.emplace("sliderendcircle", &f);
        }
        if (key == "hitcircleoverlay") {
            available.emplace("sliderstartcircleoverlay", &f);
            available.emplace("sliderendcircleoverlay", &f);
        }
    }
    if (options.convertedFromSkinIni) {
        // ensureOptionalTexture writes 1x1 transparent PNGs when these are missing.
        for (const char* name : {"sliderendcircle", "sliderendcircleoverlay"}) {
            if (!available.count(name)) transparent[name] = AssetEntry{AssetSource::Transparent, ""};
        }
    }
    // A real slider*circle file always wins over the hitcircle alias: it either came
    // first (emplace above keeps it) or replaced the alias when listed later.

    std::vector<std::string> animatable;
    for (const auto& [key, file] : available) {
        (void)file;
        if (anyPrefix(animatableTexturePrefixes(), key)) animatable.push_back(key);
    }

    auto lookup = [&](const std::string& key) -> const AssetEntry* {
        auto t = transparent.find(key);
        return t == transparent.end() ? nullptr : &t->second;
    };

    for (const std::string& asset : defaultTextureAssets) {
        if (asset.size() < 5) continue;
        const std::string textureName = stripExtension(asset);

        // Animated textures come from the skin when it has any frame of them.
        bool skip = false;
        for (const std::string& p : animatableTexturePrefixes()) {
            if (startsWith(textureName, p) &&
                std::any_of(animatable.begin(), animatable.end(), [&](const std::string& f) { return startsWith(f, p); })) {
                skip = true;
                break;
            }
        }
        if (skip) continue;

        auto it = available.find(textureName);
        if (it != available.end()) {
            r.textures[textureName] = AssetEntry{AssetSource::SkinFile, it->second->path};
        } else if (const AssetEntry* t = lookup(textureName)) {
            r.textures[textureName] = *t;
        } else if (!options.isDefaultSkin && anyPrefix(kOptionalTextures, textureName)) {
            r.textures.erase(textureName);
        } else {
            r.textures[textureName] = AssetEntry{AssetSource::Default, "gfx/" + asset};
            countFrame(r.frameCounts, textureName);
        }
    }
    // Transparent stand-ins for names that are not default assets.
    for (const auto& [name, entry] : transparent) r.textures.emplace(name, entry);

    if (available.count("scorebar-kidanger")) {
        r.textures["scorebar-kidanger"] = AssetEntry{AssetSource::SkinFile, available["scorebar-kidanger"]->path};
        const char* second = available.count("scorebar-kidanger2") ? "scorebar-kidanger2" : "scorebar-kidanger";
        r.textures["scorebar-kidanger2"] = AssetEntry{AssetSource::SkinFile, available[second]->path};
    }

    if (available.count("comboburst")) r.textures["comboburst"] = AssetEntry{AssetSource::SkinFile, available["comboburst"]->path};
    else r.textures.erase("comboburst");
    for (int i = 0; i < 10; ++i) {
        const std::string name = "comboburst-" + std::to_string(i);
        if (available.count(name)) r.textures[name] = AssetEntry{AssetSource::SkinFile, available[name]->path};
        else r.textures.erase(name);
    }

    for (const std::string& name : animatable) {
        r.textures[name] = AssetEntry{AssetSource::SkinFile, available[name]->path};
        countFrame(r.frameCounts, name);
    }

    for (const std::string& asset : defaultSoundAssets) {
        if (asset.size() < 5) continue;
        const std::string name = stripExtension(asset);
        auto it = available.find(name);
        r.sounds[name] = it != available.end() ? AssetEntry{AssetSource::SkinFile, it->second->path}
                                               : AssetEntry{AssetSource::Default, "sfx/" + asset};
    }
    // Combo burst sounds are loaded straight from the folder when present.
    for (const SkinFile& f : skinFiles) {
        if (f.size == 0) continue;
        if (f.name == "comboburst.wav") r.sounds["comboburst"] = AssetEntry{AssetSource::SkinFile, f.path};
        for (int i = 0; i < 10; ++i) {
            if (f.name == "comboburst-" + std::to_string(i) + ".wav")
                r.sounds["comboburst-" + std::to_string(i)] = AssetEntry{AssetSource::SkinFile, f.path};
        }
    }
    return r;
}

} // namespace odv::skin
