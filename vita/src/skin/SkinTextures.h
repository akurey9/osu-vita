#pragma once
// Port of the file-selection half of ResourceManager.loadCustomSkin: which
// file backs each texture and sound (skin folder or default asset), the
// hitcircle -> slider start/end aliases, optional and animated textures, and
// frame counts. Loading pixels is the renderer's job; this only decides.
//
// Kept as upstream:
//  - Names are matched exactly (case-sensitive) after dropping the last four
//    characters ("hitcircle.png" -> "hitcircle").
//  - "name@2x.png" registers as "name@2x" and is never used for "name";
//    ResourceManager only tries @2x when the plain file is missing, which the
//    folder listing never produces.
//  - Skin files that are neither default asset names nor animated frames
//    (and not comboburst / scorebar-kidanger) are ignored.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace odv::skin {

struct SkinFile {
    std::string name;  // file name, e.g. "hitcircle.png"
    std::string path;  // full path to open
    uint64_t size = 0;
};

enum class AssetSource {
    SkinFile,      // from the skin folder (`path`)
    Default,       // from the default skin assets (`path` = "gfx/<name>" or "sfx/<name>")
    Transparent,   // a 1x1 transparent texture (SkinConverter.ensureOptionalTexture)
};

struct AssetEntry {
    AssetSource source;
    std::string path;
};

struct SkinResources {
    std::map<std::string, AssetEntry> textures;
    std::map<std::string, AssetEntry> sounds;
    std::map<std::string, int> frameCounts;

    // ResourceManager.getFrameCount: -1 when the texture is not animated.
    int frameCount(const std::string& textureName) const;
    const AssetEntry* texture(const std::string& name) const;
};

struct SkinResolveOptions {
    bool isDefaultSkin = false;
    // The skin had no skin.json and its skin.ini was converted. Kotlin then
    // writes transparent sliderendcircle(.overlay) files when missing and
    // deletes blank selection-mods/random/options images; here that becomes
    // Transparent entries and ignored files, without touching the folder.
    bool convertedFromSkinIni = false;
    // Returns true for an image that is 1 px wide/high or fully transparent
    // (SkinConverter.ensureTexture). Only asked about the three selection-* files.
    std::function<bool(const SkinFile&)> isBlankImage;
};

SkinResources resolveSkinResources(const std::vector<SkinFile>& skinFiles, const std::vector<std::string>& defaultTextureAssets,
                                   const std::vector<std::string>& defaultSoundAssets, const SkinResolveOptions& options);

// ResourceManager.ANIMATABLE_TEXTURES and parseFrameIndex's regex.
const std::vector<std::string>& animatableTexturePrefixes();
// "hit300-2" -> {"hit300", 2}; "sliderb0" -> {"sliderb", 0}; non-animated -> index -1.
struct FrameName {
    std::string textureName;
    int frameIndex = -1;
};
FrameName parseFrameName(const std::string& filename);

} // namespace odv::skin
