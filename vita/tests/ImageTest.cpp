// PNG decoding, checked against PIL (an independent decoder): every PNG of
// the default skin (assets/gfx) and synthetic images covering 1/2/4/16-bit
// depths, tRNS colour keys and Adam7 interlacing, written by a separate
// Python encoder (tests/fixtures/images). Reference = MD5 of PIL's RGBA bytes.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "TestFramework.h"
#include "gfx/Image.h"
#include "utils/Md5.h"

using namespace odv;

namespace {

std::string testsDir() {
    std::string f = __FILE__;
    const size_t slash = f.find_last_of("/\\");
    return slash == std::string::npos ? "." : f.substr(0, slash);
}

std::vector<uint8_t> readBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct Reference {
    std::string name;
    int width, height;
    std::string md5;
};

std::vector<Reference> readReferences(const std::string& path) {
    std::vector<Reference> refs;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        Reference r;
        if (ss >> r.name >> r.width >> r.height >> r.md5) refs.push_back(r);
    }
    return refs;
}

std::string md5Of(const std::vector<uint8_t>& bytes) {
    Md5 m;
    m.update(bytes.data(), bytes.size());
    return m.hexDigest();
}

int checkAll(const std::vector<Reference>& refs, const std::string& dir) {
    int matched = 0;
    for (const auto& r : refs) {
        const auto bytes = readBytes(dir + "/" + r.name);
        try {
            const gfx::Image img = gfx::decodePng(bytes);
            const bool ok = img.width == r.width && img.height == r.height && md5Of(img.rgba) == r.md5;
            if (ok) ++matched;
            else std::printf("    mismatch: %s\n", r.name.c_str());
        } catch (const gfx::ImageError& e) {
            std::printf("    failed: %s (%s)\n", r.name.c_str(), e.what());
        }
    }
    return matched;
}

} // namespace

TEST_CASE("PNG: every default skin PNG decodes exactly like PIL") {
    const auto refs = readReferences(testsDir() + "/fixtures/images/default_skin_rgba_md5.txt");
    REQUIRE(refs.size() == size_t(162));
    const int matched = checkAll(refs, odvtest::resourceDir() + "/../../../assets/gfx");
    CHECK_EQ(static_cast<int>(refs.size()), matched);
}

TEST_CASE("PNG: bit depths, colour keys and interlacing match PIL") {
    const auto refs = readReferences(testsDir() + "/fixtures/images/synthetic_rgba_md5.txt");
    REQUIRE(refs.size() == size_t(8));
    CHECK_EQ(8, checkAll(refs, testsDir() + "/fixtures/images"));
}

TEST_CASE("Images: format detection, errors and blank detection") {
    const auto jpeg = readBytes(odvtest::resourceDir() + "/../../../assets/gfx/loading-background.png");
    CHECK(gfx::detectImageFormat(jpeg) == gfx::ImageFormat::Jpeg);  // a JPEG with a .png name
    bool threw = false;
    try {
        gfx::decodeImage(std::vector<uint8_t>{1, 2, 3, 4});
    } catch (const gfx::ImageError&) {
        threw = true;
    }
    CHECK(threw);

    auto png = readBytes(testsDir() + "/fixtures/images/gray1.png");
    png.resize(png.size() / 2);
    threw = false;
    try {
        gfx::decodePng(png);
    } catch (const gfx::ImageError&) {
        threw = true;
    }
    CHECK(threw);

    gfx::Image onePixel{1, 1, {255, 255, 255, 255}};
    CHECK(gfx::isBlankImage(onePixel));
    gfx::Image clear{2, 2, std::vector<uint8_t>(16, 0)};
    CHECK(gfx::isBlankImage(clear));
    clear.rgba[7] = 1;
    CHECK(!gfx::isBlankImage(clear));
}

// --- JPEG (stb_image) against PIL (libjpeg) ---------------------------------------------------------
// JPEG decoders may round the IDCT and chroma upsampling differently, so these compare
// with a tolerance instead of exactly. References: tests/fixtures/images/*.pil.rgba, written by PIL.

namespace {

struct Diff {
    double mean = 0;
    int max = 0;
};

Diff compareRgb(const gfx::Image& img, const std::vector<uint8_t>& ref) {
    Diff d;
    long long sum = 0;
    size_t n = 0;
    for (size_t i = 0; i < ref.size() && i < img.rgba.size(); ++i) {
        if (i % 4 == 3) continue;  // alpha is always 255
        const int diff = std::abs(static_cast<int>(img.rgba[i]) - static_cast<int>(ref[i]));
        sum += diff;
        d.max = std::max(d.max, diff);
        ++n;
    }
    d.mean = n ? static_cast<double>(sum) / static_cast<double>(n) : 1e9;
    return d;
}

} // namespace

TEST_CASE("JPEG: baseline, progressive, 4:4:4 and grayscale decode close to PIL") {
    REQUIRE(gfx::hasJpegSupport());
    for (const char* name : {"photo_baseline_420", "photo_progressive_420", "photo_baseline_444", "photo_gray"}) {
        const std::string dir = testsDir() + "/fixtures/images/";
        const gfx::Image img = gfx::decodeImage(readBytes(dir + name + ".jpg"));
        CHECK_EQ(64, img.width);
        CHECK_EQ(48, img.height);
        const Diff d = compareRgb(img, readBytes(dir + name + ".pil.rgba"));
        std::printf("    %s: mean |diff| %.3f, max %d\n", name, d.mean, d.max);
        // Measured against PIL: mean <= 0.08, max 2 levels.
        CHECK(d.mean < 0.5);
        CHECK(d.max <= 4);
    }
}

TEST_CASE("JPEG: the default skin's loading-background decodes close to PIL") {
    REQUIRE(gfx::hasJpegSupport());
    const gfx::Image img = gfx::decodeImage(readBytes(odvtest::resourceDir() + "/../../../assets/gfx/loading-background.png"));
    std::ifstream in(testsDir() + "/fixtures/images/loading_background_pil.txt");
    int w = 0, h = 0;
    double mean[3] = {};
    in >> w >> h >> mean[0] >> mean[1] >> mean[2];
    CHECK_EQ(w, img.width);
    CHECK_EQ(h, img.height);
    double sums[3] = {};
    for (size_t i = 0; i < img.rgba.size(); i += 4)
        for (int c = 0; c < 3; ++c) sums[c] += img.rgba[i + c];
    for (int c = 0; c < 3; ++c) CHECK_NEAR(mean[c], sums[c] / (static_cast<double>(w) * h), 0.5);
    int x, y, r, g, b, samples = 0;
    while (in >> x >> y >> r >> g >> b) {
        const uint8_t* p = &img.rgba[(static_cast<size_t>(y) * w + x) * 4];
        CHECK(std::abs(p[0] - r) <= 8 && std::abs(p[1] - g) <= 8 && std::abs(p[2] - b) <= 8);
        ++samples;
    }
    CHECK_EQ(49, samples);
}
