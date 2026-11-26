#pragma once
// Ports of com.reco1l.andengine.text.UITextureText (layout of text drawn
// with one texture per character) and com.osudroid.ui.v2.SpriteFont (the
// skin number fonts: "<prefix>-0".."-9", "-comma" for '.', "-percent", "-x",
// "-d", "-p"), plus ResourceManager.getTextureWithPrefix's lookup rule.
//
// The skin's overlap values become the spacing: NumberedCirclePiece uses
// -hitCircleOverlap, HUDScoreCounter -scoreOverlap and HUDComboCounter
// -comboOverlap (set TextureTextStyle::spacing accordingly). HUDAccuracyCounter
// sets no spacing.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gfx/DrawList.h"

namespace odv::gfx {

enum class TextAlign { Left, Center, Right };

struct TextureTextStyle {
    float spacing = 0;
    float textureScaleX = 1, textureScaleY = 1;
    std::map<char, float> fixedCharWidths;  // optional fixed cell widths (unscaled)
    std::optional<std::string> measureText;  // content size measured from this string instead
    TextAlign align = TextAlign::Left;
};

struct GlyphQuad {
    char ch;
    TextureRegion region;
    float x, y, width, height;  // relative to the component's top-left
};

struct TextureTextLayout {
    float contentWidth = 0, contentHeight = 0;
    std::vector<GlyphQuad> glyphs;
};

TextureTextLayout layoutTextureText(const std::string& text, const std::map<char, TextureRegion>& characters,
                                    const TextureTextStyle& style);

void drawTextureText(SpriteBatch& batch, const TextureTextLayout& layout, float x, float y, Rgba8 color = {});

// SpriteFont's character set for a prefix. `lookup(name)` returns the texture
// for a full texture name such as "score-0" (getTextureWithPrefix: the skin's
// "<current prefix>-<name>", else the default "<default prefix>-<name>").
std::map<char, TextureRegion> spriteFontCharacters(
    const std::function<std::optional<TextureRegion>(const std::string& name)>& lookup, const std::string& currentPrefix,
    const std::string& defaultPrefix);

// getTextureWithPrefix's file name for a custom prefix: "<prefix>-<name>.png"
// with backslashes removed (prefixes like "fonts\num" in old skins).
std::string prefixedTextureFile(const std::string& prefix, const std::string& name);

} // namespace odv::gfx
