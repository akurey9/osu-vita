#pragma once
// Image decoding for skins and backgrounds.
//
// PNG is decoded here (all colour types and bit depths, tRNS, Adam7
// interlacing), reusing the DEFLATE decoder from utils/Zip. JPEG (most
// beatmap backgrounds, and one default-skin file that is a JPEG named .png)
// goes through stb_image (gfx/JpegDecoder.cpp). Formats are detected from the
// file contents, not the extension.

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace odv::gfx {

struct ImageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4, straight (non-premultiplied) alpha, top row first
};

enum class ImageFormat { Unknown, Png, Jpeg };
ImageFormat detectImageFormat(const std::vector<uint8_t>& data);

// Throws ImageError for malformed or unsupported data.
Image decodePng(const std::vector<uint8_t>& data);
Image decodeJpeg(const std::vector<uint8_t>& data);  // baseline and progressive, any subsampling
bool hasJpegSupport();
Image decodeImage(const std::vector<uint8_t>& data);

// SkinConverter.ensureTexture's test: 1 px wide or high, or fully transparent.
bool isBlankImage(const Image& image);

// Shrinks `image` (box filter, aspect kept) so it fits within maxWidth x maxHeight; smaller images are
// returned unchanged. Used for beatmap backgrounds, which can be 4K for a 960x544 screen.
Image downscaleToFit(Image image, int maxWidth, int maxHeight);
// Alpha bleeding: fully transparent pixels next to visible ones take their neighbours' average colour
// (still fully transparent), `passes` pixels deep. Textures use straight alpha with bilinear filtering, so
// the colour of transparent pixels (black in many PNGs) otherwise bleeds into soft edges as dark halos
// (glows, combo bursts, hit lighting).
void bleedTransparentEdges(Image& image, int passes = 1);
// The centred square of an image, shrunk to at most `size` x `size` (profile pictures).
Image squareThumbnail(const Image& image, int size);

} // namespace odv::gfx
