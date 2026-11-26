#include "gfx/Image.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "utils/Zip.h"

#if defined(__vita__)
#include <zlib.h>  // VitaSDK's zlib: its optimised inflate decodes PNG data several times faster
#endif

namespace odv::gfx {

namespace {

uint32_t be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

int paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

struct Header {
    uint32_t width = 0, height = 0;
    int bitDepth = 0, colorType = 0, interlace = 0;
    int channels() const {
        switch (colorType) {
            case 0: return 1;
            case 2: return 3;
            case 3: return 1;
            case 4: return 2;
            case 6: return 4;
            default: return 0;
        }
    }
};

struct Palette {
    std::vector<uint8_t> rgb;    // 3 per entry
    std::vector<uint8_t> alpha;  // tRNS for palette images
    bool hasKey = false;
    uint16_t key[3] = {0, 0, 0};  // tRNS colour key (gray or RGB), in the image's bit depth
};

// Undo the per-scanline filters of one (sub)image in place; returns rows of `stride` bytes.
void unfilter(uint8_t* data, size_t height, size_t stride, size_t bpp) {
    std::vector<uint8_t> prior(stride, 0);
    for (size_t y = 0; y < height; ++y) {
        uint8_t* row = data + y * (stride + 1);
        const uint8_t filter = row[0];
        uint8_t* cur = row + 1;
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? cur[i - bpp] : 0;
            const int b = prior[i];
            const int c = i >= bpp ? prior[i - bpp] : 0;
            int add;
            switch (filter) {
                case 0: add = 0; break;
                case 1: add = a; break;
                case 2: add = b; break;
                case 3: add = (a + b) / 2; break;
                case 4: add = paeth(a, b, c); break;
                default: throw ImageError("invalid PNG filter type");
            }
            cur[i] = static_cast<uint8_t>(cur[i] + add);
        }
        std::memcpy(prior.data(), cur, stride);
    }
}

// Sample `index` of a row at `bitDepth` bits per sample.
uint16_t sampleAt(const uint8_t* row, size_t index, int bitDepth) {
    switch (bitDepth) {
        case 16: return static_cast<uint16_t>((row[index * 2] << 8) | row[index * 2 + 1]);
        case 8: return row[index];
        default: {
            const size_t bit = index * static_cast<size_t>(bitDepth);
            const int shift = 8 - bitDepth - static_cast<int>(bit % 8);
            return static_cast<uint16_t>((row[bit / 8] >> shift) & ((1 << bitDepth) - 1));
        }
    }
}

uint8_t to8(uint16_t v, int bitDepth) {
    switch (bitDepth) {
        case 16: return static_cast<uint8_t>(v >> 8);
        case 8: return static_cast<uint8_t>(v);
        default: return static_cast<uint8_t>(v * 255 / ((1 << bitDepth) - 1));
    }
}

// Convert one decoded scanline's pixel `x` to RGBA.
void pixelToRgba(const Header& h, const Palette& pal, const uint8_t* row, size_t x, uint8_t* out) {
    const int d = h.bitDepth;
    switch (h.colorType) {
        case 0: {
            const uint16_t g = sampleAt(row, x, d);
            const uint8_t v = to8(g, d);
            out[0] = out[1] = out[2] = v;
            out[3] = pal.hasKey && g == pal.key[0] ? 0 : 255;
            break;
        }
        case 2: {
            const uint16_t r = sampleAt(row, x * 3, d), g = sampleAt(row, x * 3 + 1, d), b = sampleAt(row, x * 3 + 2, d);
            out[0] = to8(r, d);
            out[1] = to8(g, d);
            out[2] = to8(b, d);
            out[3] = pal.hasKey && r == pal.key[0] && g == pal.key[1] && b == pal.key[2] ? 0 : 255;
            break;
        }
        case 3: {
            const uint16_t i = sampleAt(row, x, d);
            if (static_cast<size_t>(i) * 3 + 2 >= pal.rgb.size()) throw ImageError("PNG palette index out of range");
            out[0] = pal.rgb[i * 3];
            out[1] = pal.rgb[i * 3 + 1];
            out[2] = pal.rgb[i * 3 + 2];
            out[3] = i < pal.alpha.size() ? pal.alpha[i] : 255;
            break;
        }
        case 4: {
            const uint8_t v = to8(sampleAt(row, x * 2, d), d);
            out[0] = out[1] = out[2] = v;
            out[3] = to8(sampleAt(row, x * 2 + 1, d), d);
            break;
        }
        default: {
            for (int c = 0; c < 4; ++c) out[c] = to8(sampleAt(row, x * 4 + static_cast<size_t>(c), d), d);
            break;
        }
    }
}

} // namespace

ImageFormat detectImageFormat(const std::vector<uint8_t>& d) {
    static const uint8_t png[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (d.size() >= 8 && std::memcmp(d.data(), png, 8) == 0) return ImageFormat::Png;
    if (d.size() >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return ImageFormat::Jpeg;
    return ImageFormat::Unknown;
}

Image decodePng(const std::vector<uint8_t>& data) {
    if (detectImageFormat(data) != ImageFormat::Png) throw ImageError("not a PNG file");

    Header h;
    Palette pal;
    std::vector<uint8_t> idat;
    bool haveHeader = false, ended = false;
    size_t pos = 8;
    while (pos + 12 <= data.size() && !ended) {
        const uint32_t len = be32(&data[pos]);
        if (len > data.size() - pos - 12) throw ImageError("truncated PNG chunk");
        const uint8_t* type = &data[pos + 4];
        const uint8_t* body = &data[pos + 8];
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len < 13) throw ImageError("bad IHDR");
            h.width = be32(body);
            h.height = be32(body + 4);
            h.bitDepth = body[8];
            h.colorType = body[9];
            h.interlace = body[12];
            if (body[10] != 0 || body[11] != 0) throw ImageError("unsupported PNG compression/filter method");
            haveHeader = true;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            pal.rgb.assign(body, body + len);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            if (h.colorType == 3) {
                pal.alpha.assign(body, body + len);
            } else if (h.colorType == 0 && len >= 2) {
                pal.hasKey = true;
                pal.key[0] = static_cast<uint16_t>((body[0] << 8) | body[1]);
            } else if (h.colorType == 2 && len >= 6) {
                pal.hasKey = true;
                for (int c = 0; c < 3; ++c) pal.key[c] = static_cast<uint16_t>((body[c * 2] << 8) | body[c * 2 + 1]);
            }
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), body, body + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            ended = true;
        }
        pos += 12 + len;
    }

    if (!haveHeader || h.width == 0 || h.height == 0) throw ImageError("PNG without a valid header");
    if (h.width > 16384 || h.height > 16384) throw ImageError("PNG too large");
    const int ch = h.channels();
    const bool depthOk = (h.colorType == 0 && (h.bitDepth == 1 || h.bitDepth == 2 || h.bitDepth == 4 || h.bitDepth == 8 || h.bitDepth == 16)) ||
                         (h.colorType == 3 && (h.bitDepth == 1 || h.bitDepth == 2 || h.bitDepth == 4 || h.bitDepth == 8)) ||
                         ((h.colorType == 2 || h.colorType == 4 || h.colorType == 6) && (h.bitDepth == 8 || h.bitDepth == 16));
    if (ch == 0 || !depthOk || h.interlace > 1) throw ImageError("unsupported PNG format");
    if (h.colorType == 3 && pal.rgb.empty()) throw ImageError("palette PNG without PLTE");
    if (idat.size() < 2 || (idat[0] & 0x0F) != 8) throw ImageError("bad PNG zlib stream");

    const size_t bitsPerPixel = static_cast<size_t>(ch) * static_cast<size_t>(h.bitDepth);
    std::vector<uint8_t> raw;
#if defined(__vita__)
    // Skin loading is mostly PNG inflating: zlib's inflate (the IDAT stream is a zlib stream) into a buffer
    // of the exact size a non-interlaced image needs. Anything unusual falls back to zip::inflate.
    if (!h.interlace) {
        const size_t rowBytes = (static_cast<size_t>(h.width) * bitsPerPixel + 7) / 8;
        const size_t expected = static_cast<size_t>(h.height) * (rowBytes + 1);
        raw.resize(expected);
        uLongf got = static_cast<uLongf>(expected);
        if (uncompress(raw.data(), &got, idat.data(), static_cast<uLong>(idat.size())) != Z_OK || got != expected) raw.clear();
    }
#endif
    if (raw.empty()) {
        try {
            raw = zip::inflate(idat.data() + 2, idat.size() - 2);
        } catch (const zip::ZipError& e) {
            throw ImageError(std::string("PNG data: ") + e.what());
        }
    }

    const size_t bpp = std::max<size_t>(1, bitsPerPixel / 8);

    Image img;
    img.width = static_cast<int>(h.width);
    img.height = static_cast<int>(h.height);
    img.rgba.assign(static_cast<size_t>(h.width) * h.height * 4, 0);

    struct Pass {
        size_t x0, y0, dx, dy;
    };
    const Pass full[1] = {{0, 0, 1, 1}};
    const Pass adam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
    const Pass* passes = h.interlace ? adam7 : full;
    const int passCount = h.interlace ? 7 : 1;

    size_t offset = 0;
    for (int p = 0; p < passCount; ++p) {
        const Pass& ps = passes[p];
        const size_t pw = h.width > ps.x0 ? (h.width - ps.x0 + ps.dx - 1) / ps.dx : 0;
        const size_t ph = h.height > ps.y0 ? (h.height - ps.y0 + ps.dy - 1) / ps.dy : 0;
        if (pw == 0 || ph == 0) continue;
        const size_t stride = (pw * bitsPerPixel + 7) / 8;
        const size_t size = ph * (stride + 1);
        if (offset + size > raw.size()) throw ImageError("PNG data too short");
        uint8_t* sub = raw.data() + offset;
        unfilter(sub, ph, stride, bpp);
        for (size_t y = 0; y < ph; ++y) {
            const uint8_t* row = sub + y * (stride + 1) + 1;
            for (size_t x = 0; x < pw; ++x) {
                const size_t ox = ps.x0 + x * ps.dx, oy = ps.y0 + y * ps.dy;
                pixelToRgba(h, pal, row, x, &img.rgba[(oy * h.width + ox) * 4]);
            }
        }
        offset += size;
    }
    return img;
}

Image decodeImage(const std::vector<uint8_t>& data) {
    switch (detectImageFormat(data)) {
        case ImageFormat::Png: return decodePng(data);
        case ImageFormat::Jpeg: return decodeJpeg(data);
        default: throw ImageError("unknown image format");
    }
}

bool isBlankImage(const Image& image) {
    if (image.width <= 1 || image.height <= 1) return true;
    for (size_t i = 3; i < image.rgba.size(); i += 4)
        if (image.rgba[i] != 0) return false;
    return true;
}

Image downscaleToFit(Image image, int maxWidth, int maxHeight) {
    if (image.width <= 0 || image.height <= 0 || maxWidth <= 0 || maxHeight <= 0) return image;
    if (image.width <= maxWidth && image.height <= maxHeight) return image;
    const double scale = std::min(static_cast<double>(maxWidth) / image.width, static_cast<double>(maxHeight) / image.height);
    const int w = std::max(1, static_cast<int>(image.width * scale));
    const int h = std::max(1, static_cast<int>(image.height * scale));
    Image out;
    out.width = w;
    out.height = h;
    out.rgba.resize(static_cast<size_t>(w) * h * 4);
    // Area resampling: each output pixel is the exact area-weighted average of the source it covers
    // (fractional edge pixels included, so a 0.75 scale is smooth, not an uneven 1-or-2 pixel average), with
    // colour weighted by alpha, so transparent pixels' colour (often black) cannot darken the edges of
    // sprites. Row by row: two row buffers, whatever the image size.
    const double sxScale = static_cast<double>(image.width) / w, syScale = static_cast<double>(image.height) / h;
    struct Tap {
        int src;
        float weight;
    };
    std::vector<Tap> taps;
    std::vector<int> tapStart(static_cast<size_t>(w) + 1);
    for (int x = 0; x < w; ++x) {
        tapStart[static_cast<size_t>(x)] = static_cast<int>(taps.size());
        const double x0 = x * sxScale, x1 = (x + 1) * sxScale;
        for (int sx = static_cast<int>(x0); sx < image.width && sx < x1; ++sx) {
            const double wgt = std::min<double>(x1, sx + 1) - std::max<double>(x0, sx);
            if (wgt > 1e-6) taps.push_back({sx, static_cast<float>(wgt)});
        }
    }
    tapStart[static_cast<size_t>(w)] = static_cast<int>(taps.size());
    std::vector<float> row(static_cast<size_t>(w) * 4), acc(static_cast<size_t>(w) * 4);
    const float norm = static_cast<float>(1.0 / (sxScale * syScale));
    for (int y = 0; y < h; ++y) {
        std::fill(acc.begin(), acc.end(), 0.f);
        const double y0 = y * syScale, y1 = (y + 1) * syScale;
        for (int sy = static_cast<int>(y0); sy < image.height && sy < y1; ++sy) {
            const float wy = static_cast<float>(std::min<double>(y1, sy + 1) - std::max<double>(y0, sy));
            if (wy <= 1e-6f) continue;
            const uint8_t* src = &image.rgba[static_cast<size_t>(sy) * image.width * 4];
            for (int x = 0; x < w; ++x) {
                float r = 0, g = 0, b = 0, a = 0;
                for (int t = tapStart[static_cast<size_t>(x)]; t < tapStart[static_cast<size_t>(x) + 1]; ++t) {
                    const uint8_t* p = src + static_cast<size_t>(taps[static_cast<size_t>(t)].src) * 4;
                    const float wa = taps[static_cast<size_t>(t)].weight * p[3];
                    r += p[0] * wa;
                    g += p[1] * wa;
                    b += p[2] * wa;
                    a += wa;
                }
                float* o = &acc[static_cast<size_t>(x) * 4];
                o[0] += r * wy;
                o[1] += g * wy;
                o[2] += b * wy;
                o[3] += a * wy;
            }
        }
        uint8_t* dst = &out.rgba[static_cast<size_t>(y) * w * 4];
        for (int x = 0; x < w; ++x, dst += 4) {
            const float* o = &acc[static_cast<size_t>(x) * 4];
            const float alpha = o[3] * norm;  // 0..255
            if (o[3] <= 0) {
                dst[0] = dst[1] = dst[2] = dst[3] = 0;
                continue;
            }
            for (int c = 0; c < 3; ++c) dst[c] = static_cast<uint8_t>(std::min(255.f, o[c] / o[3] + 0.5f));
            dst[3] = static_cast<uint8_t>(std::min(255.f, alpha + 0.5f));
        }
    }
    return out;
}

Image squareThumbnail(const Image& image, int size) {
    if (image.width <= 0 || image.height <= 0 || size <= 0) return {};
    const int side = std::min(image.width, image.height);
    const int x0 = (image.width - side) / 2, y0 = (image.height - side) / 2;
    Image square;
    square.width = side;
    square.height = side;
    square.rgba.resize(static_cast<size_t>(side) * side * 4);
    for (int y = 0; y < side; ++y)
        std::memcpy(&square.rgba[static_cast<size_t>(y) * side * 4], &image.rgba[(static_cast<size_t>(y0 + y) * image.width + x0) * 4],
                    static_cast<size_t>(side) * 4);
    if (side > size) return downscaleToFit(std::move(square), size, size);
    return square;
}

void bleedTransparentEdges(Image& image, int passes) {
    const int w = image.width, h = image.height;
    if (w <= 0 || h <= 0 || image.rgba.size() < static_cast<size_t>(w) * h * 4) return;
    // known: the pixel has a colour worth spreading (visible, or filled by an earlier pass).
    std::vector<uint8_t> known(static_cast<size_t>(w) * h);
    bool anyHidden = false;
    for (size_t p = 0; p < known.size(); ++p) {
        known[p] = image.rgba[p * 4 + 3] != 0;
        anyHidden = anyHidden || !known[p];
    }
    if (!anyHidden) return;
    std::vector<uint32_t> fill;
    for (int pass = 0; pass < passes; ++pass) {
        fill.clear();
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t p = static_cast<size_t>(y) * w + x;
                if (known[p]) continue;
                unsigned r = 0, g = 0, b = 0, n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int yy = y + dy;
                    if (yy < 0 || yy >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx;
                        if (xx < 0 || xx >= w || (dx == 0 && dy == 0)) continue;
                        const size_t q = static_cast<size_t>(yy) * w + xx;
                        if (!known[q]) continue;
                        r += image.rgba[q * 4];
                        g += image.rgba[q * 4 + 1];
                        b += image.rgba[q * 4 + 2];
                        ++n;
                    }
                }
                if (n == 0) continue;
                image.rgba[p * 4] = static_cast<uint8_t>(r / n);
                image.rgba[p * 4 + 1] = static_cast<uint8_t>(g / n);
                image.rgba[p * 4 + 2] = static_cast<uint8_t>(b / n);
                fill.push_back(static_cast<uint32_t>(p));
            }
        }
        if (fill.empty()) break;
        for (uint32_t p : fill) known[p] = 1;  // after the pass, so each pass grows by one pixel
    }
}

} // namespace odv::gfx
