#pragma once
// Resources the legacy UI scenes use besides the skin: ResourceManager's
// fonts (xs 16, smallFont 21, middleFont 24, font 28, CaptionFont 35,
// bigFont 36; baked from Nunito, see tools/bake_font.py) and textures that
// live in the assets root rather than assets/gfx ("songselect-top").

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gfx/BitmapFont.h"
#include "odv/platform/IRenderer.h"

namespace odv::ui {

class UiResources {
public:
    // Reads a file relative to the assets root ("fonts/nunito-28.json", "songselect-top.png").
    using Reader = std::function<std::optional<std::vector<uint8_t>>(const std::string& relativePath)>;

    // Loads every font size and the extra textures. Returns false if a font is missing.
    // `trace` (optional) is told each file as it loads, for start-up diagnostics.
    bool load(const Reader& read, IRenderBackend& backend, const std::function<void(const std::string&)>& trace = {});
    void unload(IRenderBackend& backend);
    // The selected language's extra characters: fonts/<code>/nunito-<size>.{json,png} when they exist
    // (Chinese, Japanese, Korean, Thai, Arabic, Greek); other languages only drop the previous ones.
    void setLanguage(const std::string& code, const Reader& read, IRenderBackend& backend);

    const gfx::BitmapFont& font(int size) const;  // nearest loaded size
    const gfx::BitmapFont& xs() const { return font(16); }
    const gfx::BitmapFont& smallFont() const { return font(21); }
    const gfx::BitmapFont& middleFont() const { return font(24); }
    const gfx::BitmapFont& mainFont() const { return font(28); }   // "font"
    const gfx::BitmapFont& captionFont() const { return font(35); }
    const gfx::BitmapFont& bigFont() const { return font(36); }

    gfx::TextureRegion texture(const std::string& name) const;

private:
    std::map<int, std::unique_ptr<gfx::BitmapFont>> fonts_;
    std::map<std::string, gfx::TextureRegion> textures_;
};

} // namespace odv::ui
