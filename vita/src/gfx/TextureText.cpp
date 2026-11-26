#include "gfx/TextureText.h"

#include <algorithm>

namespace odv::gfx {

namespace {

float cellWidth(char ch, const TextureRegion& r, const TextureTextStyle& s) {
    auto it = s.fixedCharWidths.find(ch);
    return (it != s.fixedCharWidths.end() ? it->second : static_cast<float>(r.width)) * s.textureScaleX;
}

} // namespace

TextureTextLayout layoutTextureText(const std::string& text, const std::map<char, TextureRegion>& characters,
                                    const TextureTextStyle& style) {
    TextureTextLayout layout;

    // Width of the rendered characters (missing characters are skipped).
    std::vector<std::pair<char, const TextureRegion*>> regions;
    float textContentWidth = 0;
    for (char ch : text) {
        auto it = characters.find(ch);
        if (it == characters.end()) continue;
        regions.emplace_back(ch, &it->second);
        textContentWidth += cellWidth(ch, it->second, style) + style.spacing;
    }
    if (!regions.empty()) textContentWidth -= style.spacing;

    // Content size, from measureText when set. As upstream, the trailing spacing is
    // subtracted even when nothing was measured.
    for (char ch : style.measureText ? *style.measureText : text) {
        auto it = characters.find(ch);
        if (it == characters.end()) continue;
        layout.contentWidth += cellWidth(ch, it->second, style) + style.spacing;
        layout.contentHeight = std::max(layout.contentHeight, static_cast<float>(it->second.height) * style.textureScaleY);
    }
    layout.contentWidth -= style.spacing;

    const float alignFactor = style.align == TextAlign::Left ? 0.f : style.align == TextAlign::Center ? 0.5f : 1.f;
    float offsetX = alignFactor * (layout.contentWidth - textContentWidth);
    for (const auto& [ch, region] : regions) {
        const float w = static_cast<float>(region->width) * style.textureScaleX;
        const float h = static_cast<float>(region->height) * style.textureScaleY;
        const float cell = cellWidth(ch, *region, style);
        // Glyphs are centred in their cell and top-aligned.
        layout.glyphs.push_back(GlyphQuad{ch, *region, offsetX + (cell - w) / 2.f, 0.f, w, h});
        offsetX += cell + style.spacing;
    }
    return layout;
}

void drawTextureText(SpriteBatch& batch, const TextureTextLayout& layout, float x, float y, Rgba8 color) {
    for (const GlyphQuad& g : layout.glyphs) batch.drawQuad(g.region, x + g.x, y + g.y, g.width, g.height, color);
}

std::map<char, TextureRegion> spriteFontCharacters(
    const std::function<std::optional<TextureRegion>(const std::string& name)>& lookup, const std::string& currentPrefix,
    const std::string& defaultPrefix) {
    std::map<char, TextureRegion> chars;
    auto add = [&](char ch, const std::string& name) {
        std::optional<TextureRegion> r = lookup(currentPrefix + "-" + name);
        if (!r || !r->valid()) r = lookup(defaultPrefix + "-" + name);
        if (r && r->valid()) chars[ch] = *r;
    };
    for (int i = 0; i <= 9; ++i) add(static_cast<char>('0' + i), std::to_string(i));
    add('.', "comma");
    add('%', "percent");
    add('x', "x");
    add('d', "d");
    add('p', "p");
    return chars;
}

std::string prefixedTextureFile(const std::string& prefix, const std::string& name) {
    std::string s = prefix + "-" + name;
    s.erase(std::remove(s.begin(), s.end(), '\\'), s.end());
    return s + ".png";
}

} // namespace odv::gfx
