// JPEG decoding through stb_image (vita/third_party/stb_image.h, public
// domain; see third_party/README.md). Only the JPEG loader is compiled; PNG
// stays with gfx/Image.cpp. Without the header, JPEG reports unsupported.

#include <memory>

#include "gfx/Image.h"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif

#if defined(__has_include)
#if __has_include("stb_image.h")
#define ODV_HAVE_STB_IMAGE 1
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#if defined(__vita__) && defined(__ARM_NEON)
#define STBI_NEON  // NEON IDCT and colour conversion (the Cortex-A9 has it): about twice as fast
#endif
#include "stb_image.h"
#endif
#endif

#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace odv::gfx {

bool hasJpegSupport() {
#ifdef ODV_HAVE_STB_IMAGE
    return true;
#else
    return false;
#endif
}

Image decodeJpeg(const std::vector<uint8_t>& data) {
#ifdef ODV_HAVE_STB_IMAGE
    if (data.size() > static_cast<size_t>(0x7FFFFFFF)) throw ImageError("JPEG too large");
    int w = 0, h = 0, channels = 0;
    std::unique_ptr<stbi_uc, void (*)(void*)> pixels(
        stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &channels, 4), stbi_image_free);
    if (!pixels) throw ImageError(std::string("JPEG: ") + stbi_failure_reason());
    if (w > 16384 || h > 16384) throw ImageError("JPEG too large");
    Image img;
    img.width = w;
    img.height = h;
    img.rgba.assign(pixels.get(), pixels.get() + static_cast<size_t>(w) * h * 4);
    return img;
#else
    (void)data;
    throw ImageError("JPEG decoding is not available (stb_image.h not vendored)");
#endif
}

} // namespace odv::gfx
