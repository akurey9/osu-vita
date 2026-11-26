#include "ui/ButtonHints.h"

#include <cstring>

namespace odv::ui {

const char* const kButtonImageNames[12] = {"buttons/cross", "buttons/circle", "buttons/square", "buttons/triangle",
                                           "buttons/l",     "buttons/r",      "buttons/start",  "buttons/select",
                                           "buttons/up",    "buttons/down",   "buttons/left",   "buttons/right"};

namespace {

const char* const kTokens[12] = {"cross", "circle", "square", "triangle", "l", "r", "start", "select", "up", "down", "left", "right"};
const char* const kFallback[12] = {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "START", "SELECT", "Up", "Down", "Left", "Right"};

// L and R are written as text ("L1", "R1"), never as images.
gfx::TextureRegion imageFor(const UiResources& ui, int t) {
    if (t == 4 || t == 5) return {};
    return ui.texture(kButtonImageNames[t]);
}

// Walks the text: plain runs go to `text`, tokens to `glyph` (with their index).
template <typename Text, typename Glyph>
void walk(const std::string& s, Text text, Glyph glyph) {
    size_t i = 0;
    std::string run;
    while (i < s.size()) {
        if (s[i] == '{') {
            const size_t end = s.find('}', i);
            if (end != std::string::npos) {
                const std::string name = s.substr(i + 1, end - i - 1);
                int found = -1;
                for (int t = 0; t < 12; ++t)
                    if (name == kTokens[t]) found = t;
                if (found >= 0) {
                    if (!run.empty()) text(run);
                    run.clear();
                    glyph(found);
                    i = end + 1;
                    continue;
                }
            }
        }
        run += s[i++];
    }
    if (!run.empty()) text(run);
}

float glyphWidth(const gfx::TextureRegion& r, float height) {
    return r.valid() ? r.width * height / static_cast<float>(r.height) : 0;
}

} // namespace

float measureHint(const UiResources& ui, const gfx::BitmapFont& font, const std::string& text) {
    float w = 0;
    const float gh = font.lineHeight() * 1.05f;
    walk(
        text, [&](const std::string& run) { w += font.measure(run).width; },
        [&](int t) {
            const gfx::TextureRegion r = imageFor(ui, t);
            w += r.valid() ? glyphWidth(r, gh) + 2 : font.measure(kFallback[t]).width;
        });
    return w;
}

float drawHint(gfx::SpriteBatch& b, const UiResources& ui, const gfx::BitmapFont& font, const std::string& text, float x, float y,
               gfx::Rgba8 color) {
    const float start = x;
    const float gh = font.lineHeight() * 1.05f;
    walk(
        text,
        [&](const std::string& run) {
            font.draw(b, run, x, y, color);
            x += font.measure(run).width;
        },
        [&](int t) {
            const gfx::TextureRegion r = imageFor(ui, t);
            if (r.valid()) {
                const float gw = glyphWidth(r, gh);
                b.drawQuad(r, x + 1, y + (font.lineHeight() - gh) / 2, gw, gh, gfx::Rgba8{255, 255, 255, color.a});
                x += gw + 2;
            } else {
                font.draw(b, kFallback[t], x, y, color);
                x += font.measure(kFallback[t]).width;
            }
        });
    return x - start;
}

} // namespace odv::ui
