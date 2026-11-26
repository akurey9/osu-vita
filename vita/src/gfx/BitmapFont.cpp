#include "gfx/BitmapFont.h"

#include <algorithm>
#include <stdexcept>

#include "utils/Json.h"

namespace odv::gfx {

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0xFFFD;
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
        }
        if (len > 1) {
            if (i + len > s.size()) {
                len = 1;
            } else {
                cp = c & (0x7F >> len);
                bool ok = true;
                for (size_t k = 1; k < len; ++k) {
                    const auto cc = static_cast<uint8_t>(s[i + k]);
                    if ((cc & 0xC0) != 0x80) {
                        ok = false;
                        break;
                    }
                    cp = (cp << 6) | (cc & 0x3F);
                }
                if (!ok) {
                    cp = 0xFFFD;
                    len = 1;
                }
            }
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

void BitmapFont::parse(const std::string& metricsJson, int page) {
    const json::Value root = json::parse(metricsJson);
    auto intOf = [&](const char* key) {
        const json::Value* v = root.get(key);
        if (!v || !v->intOrNull()) throw std::runtime_error(std::string("font metrics: missing ") + key);
        return *v->intOrNull();
    };
    if (page == 0) {
        size_ = intOf("size");
        lineHeight_ = intOf("lineHeight");
        pageW_ = intOf("width");
        pageH_ = intOf("height");
    }
    const json::Value* glyphs = root.get("glyphs");
    if (!glyphs || !glyphs->isObject()) throw std::runtime_error("font metrics: missing glyphs");
    for (const auto& [key, v] : glyphs->members) {
        if (!v.isArray() || v.items.size() != 7) continue;
        Glyph g;
        g.x = v.items[0].intOrNull().value_or(0);
        g.y = v.items[1].intOrNull().value_or(0);
        g.w = v.items[2].intOrNull().value_or(0);
        g.h = v.items[3].intOrNull().value_or(0);
        g.xoff = v.items[4].floatOrNull().value_or(0);
        g.yoff = v.items[5].floatOrNull().value_or(0);
        g.advance = v.items[6].floatOrNull().value_or(0);
        g.page = page;
        const uint32_t cp = static_cast<uint32_t>(std::stoul(key));
        if (page > 0 && glyphs_.count(cp) && glyphs_[cp].page == 0) continue;  // the base atlas wins
        glyphs_[cp] = g;
    }
}

BitmapFont::BitmapFont(const std::string& metricsJson) { parse(metricsJson); }

BitmapFont::BitmapFont(const std::string& metricsJson, const Image& page, IRenderBackend& backend) {
    parse(metricsJson);
    pageW_ = page.width;
    pageH_ = page.height;
    texture_ = backend.createTexture(page);
}

void BitmapFont::release(IRenderBackend& backend) {
    clearSupplements(backend);
    if (texture_ != kNoTexture) backend.destroyTexture(texture_);
    texture_ = kNoTexture;
}

void BitmapFont::addSupplement(const std::string& metricsJson, const Image& page, IRenderBackend& backend) {
    Page p;
    p.w = page.width;
    p.h = page.height;
    p.texture = backend.createTexture(page);
    supplements_.push_back(p);
    parse(metricsJson, static_cast<int>(supplements_.size()));
}

void BitmapFont::clearSupplements(IRenderBackend& backend) {
    for (const Page& p : supplements_)
        if (p.texture != kNoTexture) backend.destroyTexture(p.texture);
    supplements_.clear();
    for (auto it = glyphs_.begin(); it != glyphs_.end();) {
        if (it->second.page > 0) it = glyphs_.erase(it);
        else ++it;
    }
}

const BitmapFont::Glyph* BitmapFont::glyph(uint32_t codepoint) const {
    auto it = glyphs_.find(codepoint);
    return it == glyphs_.end() ? nullptr : &it->second;
}

BitmapFont::Layout BitmapFont::measure(const std::string& utf8) const {
    Layout layout;
    float line = 0;
    for (uint32_t cp : decodeUtf8(utf8)) {
        if (cp == '\n') {
            layout.lineWidths.push_back(line);
            line = 0;
            continue;
        }
        if (const Glyph* g = glyph(cp)) line += g->advance;
    }
    layout.lineWidths.push_back(line);
    for (float w : layout.lineWidths) layout.width = std::max(layout.width, w);
    layout.height = static_cast<float>(layout.lineWidths.size()) * static_cast<float>(lineHeight_);
    return layout;
}

void BitmapFont::draw(SpriteBatch& b, const std::string& utf8, float x, float y, Rgba8 color, float scale) const {
    float penX = 0, penY = 0;
    for (uint32_t cp : decodeUtf8(utf8)) {
        if (cp == '\n') {
            penX = 0;
            penY += static_cast<float>(lineHeight_);
            continue;
        }
        const Glyph* g = glyph(cp);
        if (!g) continue;
        if (g->w > 0 && g->h > 0) {
            TextureRegion r;
            float pw = static_cast<float>(pageW_), ph = static_cast<float>(pageH_);
            r.texture = texture_;
            if (g->page > 0 && g->page <= static_cast<int>(supplements_.size())) {
                const Page& p = supplements_[static_cast<size_t>(g->page - 1)];
                r.texture = p.texture;
                pw = static_cast<float>(p.w);
                ph = static_cast<float>(p.h);
            }
            r.u0 = static_cast<float>(g->x) / pw;
            r.v0 = static_cast<float>(g->y) / ph;
            r.u1 = static_cast<float>(g->x + g->w) / pw;
            r.v1 = static_cast<float>(g->y + g->h) / ph;
            r.width = g->w;
            r.height = g->h;
            b.drawQuad(r, x + (penX + g->xoff) * scale, y + (penY + g->yoff) * scale, g->w * scale, g->h * scale, color);
        }
        penX += g->advance;
    }
}

std::string BitmapFont::ellipsize(const std::string& utf8, float maxWidth) const {
    if (measure(utf8).width <= maxWidth) return utf8;
    const std::vector<uint32_t> cps = decodeUtf8(utf8);
    const float dots = measure("...").width;
    // Arabic text is stored in visual order (right to left), so its beginning is the right end: keep that and
    // put the dots on the left.
    bool rtl = false;
    for (uint32_t cp : cps)
        if ((cp >= 0xFB50 && cp <= 0xFEFF) || (cp >= 0x0600 && cp <= 0x06FF)) { rtl = true; break; }
    auto advance = [&](uint32_t cp) {
        const Glyph* g = glyph(cp);
        return g ? g->advance : 0.f;
    };
    size_t from = 0, to = 0;  // kept range [from, to)
    float width = 0;
    if (rtl) {
        from = cps.size();
        while (from > 0 && width + advance(cps[from - 1]) + dots <= maxWidth) width += advance(cps[--from]);
        to = cps.size();
    } else {
        while (to < cps.size() && width + advance(cps[to]) + dots <= maxWidth) width += advance(cps[to++]);
    }
    // Re-encode the kept code points.
    std::string out;
    for (size_t i = from; i < to; ++i) {
        const uint32_t cp = cps[i];
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    return rtl ? "..." + out : out + "...";
}

bool BitmapFont::covers(const std::string& utf8) const {
    for (uint32_t cp : decodeUtf8(utf8)) {
        if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r') continue;
        if (!glyph(cp)) return false;
    }
    return true;
}

} // namespace odv::gfx