#pragma once
// UI text from atlases baked by tools/bake_font.py: the Vita's stand-in
// for AndEngine's Font/Text (legacy scenes: song select, results).
//
// Layout follows AndEngine Text: lines split on '\n', each line drawn from the
// left with per-character advances (no kerning), line height = ascent +
// descent, text height = lines x line height. Characters missing from the
// atlas take no space (Android would draw them from a fallback font; the
// atlas has Latin-1 and a few punctuation marks only).

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gfx/DrawList.h"
#include "gfx/Image.h"
#include "odv/platform/IRenderer.h"

namespace odv::gfx {

class BitmapFont {
public:
    struct Glyph {
        int x = 0, y = 0, w = 0, h = 0;
        float xoff = 0, yoff = 0, advance = 0;
        int page = 0;  // 0: the base atlas; 1+: supplement pages (a language's extra characters)
    };

    // Parses the JSON metrics; `page` is the decoded PNG. Throws std::runtime_error on bad metrics.
    BitmapFont(const std::string& metricsJson, const Image& page, IRenderBackend& backend);
    // For layout-only use (tests): no texture.
    explicit BitmapFont(const std::string& metricsJson);

    int size() const { return size_; }
    float lineHeight() const { return static_cast<float>(lineHeight_); }
    const Glyph* glyph(uint32_t codepoint) const;

    struct Layout {
        float width = 0, height = 0;
        std::vector<float> lineWidths;
    };
    Layout measure(const std::string& utf8) const;
    // Draws with the top-left of the text at (x, y).
    void draw(SpriteBatch& b, const std::string& utf8, float x, float y, Rgba8 color = {}, float scale = 1.f) const;
    // Shortens `utf8` with "..." so it fits `maxWidth` (ChangeableText has a character cap upstream;
    // the Vita's narrower screen needs width-based trimming for long titles).
    std::string ellipsize(const std::string& utf8, float maxWidth) const;
    // Whether every character of `utf8` (besides whitespace) is in the atlas.
    bool covers(const std::string& utf8) const;

    void release(IRenderBackend& backend);

    // A language's extra characters (Chinese, Japanese, ...): another baked atlas whose glyphs are added
    // on a page of their own; clearSupplements() drops them again (a language change).
    void addSupplement(const std::string& metricsJson, const Image& page, IRenderBackend& backend);
    void clearSupplements(IRenderBackend& backend);

private:
    int size_ = 0, lineHeight_ = 0, pageW_ = 1, pageH_ = 1;
    TextureId texture_ = kNoTexture;
    std::map<uint32_t, Glyph> glyphs_;
    struct Page {
        TextureId texture = kNoTexture;
        int w = 1, h = 1;
    };
    std::vector<Page> supplements_;  // page i + 1

    void parse(const std::string& metricsJson, int page = 0);
};

// UTF-8 to code points (invalid bytes become U+FFFD).
std::vector<uint32_t> decodeUtf8(const std::string& s);

} // namespace odv::gfx
