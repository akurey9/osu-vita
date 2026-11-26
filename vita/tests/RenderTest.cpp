// : sprite batching and the software reference renderer (pixel checks),
// the slider-body depth pass, atlas packing, texture-text layout, input
// mapping, the host file system, and offset calibration.

#include <cmath>
#include <filesystem>
#include <set>

#include "TestFramework.h"
#include "audio/AudioSource.h"
#include "game/OffsetCalibration.h"
#include "gfx/DrawList.h"
#include "gfx/SliderGeometry.h"
#include "gfx/SoftwareRenderer.h"
#include "gfx/TextureAtlas.h"
#include "gfx/TextureText.h"
#include "input/InputMapper.h"
#include "platform/host/HostFileSystem.h"

using namespace odv;
using namespace odv::gfx;

namespace {

Image checker(int w, int h) {
    Image img{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &img.rgba[(static_cast<size_t>(y) * w + x) * 4];
            p[0] = static_cast<uint8_t>(x * 40 + 10);
            p[1] = static_cast<uint8_t>(y * 40 + 10);
            p[2] = static_cast<uint8_t>((x + y) % 2 ? 255 : 0);
            p[3] = 255;
        }
    return img;
}

int countPixels(const SoftwareRenderer& r, Rgba8 c) {
    int n = 0;
    for (int y = 0; y < r.height(); ++y)
        for (int x = 0; x < r.width(); ++x)
            if (r.pixel(x, y) == c) ++n;
    return n;
}

} // namespace

// --- SpriteBatch ------------------------------------------------------------------------------------

TEST_CASE("SpriteBatch merges draws with the same state and splits on changes") {
    DrawList list;
    SpriteBatch b(list);
    TextureRegion t1{1, 0, 0, 1, 1, 8, 8}, t2{2, 0, 0, 1, 1, 8, 8};
    b.drawQuad(t1, 0, 0, 8, 8);
    b.drawQuad(t1, 10, 0, 8, 8);
    b.drawQuad(t2, 20, 0, 8, 8);
    b.setBlend(BlendMode::Additive);
    b.drawQuad(t2, 30, 0, 8, 8);
    b.clearDepth();
    b.drawQuad(t2, 40, 0, 8, 8);
    REQUIRE(list.batches.size() == size_t(4));
    CHECK_EQ(12u, list.batches[0].vertexCount);
    CHECK(list.batches[3].clearDepthBefore);
    CHECK(!list.batches[2].clearDepthBefore);
    CHECK_EQ(size_t(30), list.vertices.size());

    // Transforms compose: translate then scale.
    list.clear();
    b.pushTransform(Affine::translation(100, 50));
    b.pushTransform(Affine::scaling(2, 2));
    b.drawQuad(t1, 1, 1, 4, 4);
    b.popTransform();
    b.popTransform();
    CHECK_EQ(102.f, list.vertices[0].x);
    CHECK_EQ(52.f, list.vertices[0].y);
    CHECK_EQ(110.f, list.vertices[2].x);
}

// --- Software renderer ------------------------------------------------------------------------------

TEST_CASE("Rasteriser: exact coverage, shared edges drawn once") {
    SoftwareRenderer r(32, 32);
    r.clear(Rgba8{0, 0, 0, 255});
    DrawList list;
    SpriteBatch b(list);
    b.drawQuad(TextureRegion{}, 2, 3, 10, 10, Rgba8{255, 255, 255, 128});  // untextured, half alpha
    r.render(list);
    const Rgba8 half = r.pixel(5, 5);
    CHECK_EQ(100, countPixels(r, half));        // 10x10 pixels, no more, no less
    CHECK(half.r >= 127 && half.r <= 129);      // blended once, including on the diagonal
    CHECK(r.pixel(2, 3) == half);
    CHECK(r.pixel(11, 12) == half);
    CHECK(r.pixel(12, 12).r == 0);
}

TEST_CASE("Rasteriser: textures sample texel centres 1:1, flips and rotation") {
    SoftwareRenderer r(16, 16);
    const Image img = checker(4, 4);
    const TextureId tex = r.createTexture(img);
    TextureRegion region{tex, 0, 0, 1, 1, 4, 4};

    DrawList list;
    SpriteBatch b(list);
    b.drawQuad(region, 0, 0, 4, 4);
    SpriteBatch::QuadOptions flip;
    flip.flipX = true;
    b.drawQuad(region, 8, 0, 4, 4, Rgba8{}, flip);
    SpriteBatch::QuadOptions rot;
    rot.rotation = 3.14159265f / 2;
    rot.originX = 2;
    rot.originY = 2;
    b.drawQuad(region, 0, 8, 4, 4, Rgba8{}, rot);
    r.clear(Rgba8{0, 0, 0, 0});
    r.render(list);

    auto texel = [&](int x, int y) {
        const uint8_t* p = &img.rgba[(static_cast<size_t>(y) * 4 + x) * 4];
        return Rgba8{p[0], p[1], p[2], p[3]};
    };
    bool same = true, flipped = true, rotated = true;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            same = same && r.pixel(x, y) == texel(x, y);
            flipped = flipped && r.pixel(8 + x, y) == texel(3 - x, y);
            // 90 degrees clockwise on screen (y down): destination (x, y) shows source (y, 3 - x).
            rotated = rotated && r.pixel(x, 8 + y) == texel(y, 3 - x);
        }
    CHECK(same);
    CHECK(flipped);
    CHECK(rotated);
}

TEST_CASE("Rasteriser: blend modes and depth") {
    SoftwareRenderer r(4, 1);
    DrawList list;
    SpriteBatch b(list);
    b.setBlend(BlendMode::Additive);
    b.drawQuad(TextureRegion{}, 0, 0, 1, 1, Rgba8{100, 0, 0, 255});
    b.setBlend(BlendMode::Premultiplied);
    b.drawQuad(TextureRegion{}, 1, 0, 1, 1, Rgba8{100, 0, 0, 128});
    b.setBlend(BlendMode::Alpha);
    b.setDepth(DepthState{true, true});
    b.clearDepth();
    b.drawQuad(TextureRegion{}, 2, 0, 1, 1, Rgba8{255, 0, 0, 255});
    b.drawQuad(TextureRegion{}, 2, 0, 1, 1, Rgba8{0, 255, 0, 255});  // same depth: rejected (GL_LESS)
    r.clear(Rgba8{50, 50, 50, 255});
    r.render(list);
    CHECK_EQ(150, static_cast<int>(r.pixel(0, 0).r));            // 100 + 50
    CHECK_NEAR(100 + 50 * (1 - 128 / 255.0), r.pixel(1, 0).r, 1);  // premultiplied source
    CHECK(r.pixel(2, 0) == (Rgba8{255, 0, 0, 255}));
}

TEST_CASE("Slider body pass: every pixel is blended once, layers by distance") {
    LinePath path;
    path.add({20, 60});
    path.add({100, 60});
    path.add({100, 20});  // a corner, so triangles overlap at the join
    path.measure();
    SliderBodyStyle style;
    style.bodyWidth = 14;
    style.borderWidth = 3;
    const SliderBodyLayers layers = buildSliderBody(path, style, 0, path.maxLength());

    SliderBodyColors colors;
    colors.body = Rgba8{200, 0, 0, 128};
    colors.border = Rgba8{0, 0, 200, 128};
    SoftwareRenderer r(128, 96);
    r.clear(Rgba8{0, 0, 0, 255});
    DrawList list;
    SpriteBatch b(list);
    drawSliderBody(b, layers, colors, 1.f);
    r.render(list);

    // Only three colours can appear: background, body once-blended, border once-blended.
    std::set<uint32_t> seen;
    for (int y = 0; y < r.height(); ++y)
        for (int x = 0; x < r.width(); ++x) {
            const Rgba8 p = r.pixel(x, y);
            seen.insert((static_cast<uint32_t>(p.r) << 16) | (static_cast<uint32_t>(p.g) << 8) | p.b);
        }
    CHECK_EQ(size_t(3), seen.size());
    CHECK(r.pixel(60, 60).r > 90 && r.pixel(60, 60).b == 0);   // on the path: body
    CHECK(r.pixel(60, 72).b > 90 && r.pixel(60, 72).r == 0);   // 12 px out: border ring (11..14)
    CHECK(r.pixel(60, 76) == (Rgba8{0, 0, 0, 255}));           // outside
    CHECK(r.pixel(100, 60).r > 90);                            // the join itself, not darker
}

// --- Atlas -------------------------------------------------------------------------------------------

TEST_CASE("Atlas: packing without overlap, oversized pages, exact pixels") {
    std::vector<std::pair<int, int>> sizes = {{100, 50}, {30, 30}, {200, 10}, {64, 64}, {300, 300}, {1, 1}};
    const AtlasLayout layout = packAtlas(sizes, 256, 2);
    struct R {
        int page, x0, y0, x1, y1;
    };
    std::vector<R> rects;
    for (size_t i = 0; i < sizes.size(); ++i) {
        const auto& p = layout.placements[i];
        REQUIRE(p.page >= 0);
        const auto& ps = layout.pageSizes[p.page];
        CHECK(p.x - 2 >= 0 && p.y - 2 >= 0 && p.x + sizes[i].first + 2 <= ps.first && p.y + sizes[i].second + 2 <= ps.second);
        rects.push_back({p.page, p.x - 2, p.y - 2, p.x + sizes[i].first + 2, p.y + sizes[i].second + 2});
    }
    for (size_t i = 0; i < rects.size(); ++i)
        for (size_t j = i + 1; j < rects.size(); ++j) {
            const R& a = rects[i];
            const R& c = rects[j];
            const bool overlap = a.page == c.page && a.x0 < c.x1 && c.x0 < a.x1 && a.y0 < c.y1 && c.y0 < a.y1;
            CHECK(!overlap);
        }
    CHECK_EQ(304, layout.pageSizes[layout.placements[4].page].first);  // oversized: its own page

    // Compose and draw an entry 1:1: identical to the source image (padding stops bleeding).
    const Image a = checker(4, 4), c = checker(3, 5);
    AtlasPages pages = buildAtlas({&a, &c}, 64, 2);
    SoftwareRenderer r(8, 8);
    std::vector<TextureId> ids;
    for (const Image& p : pages.pages) ids.push_back(r.createTexture(p));
    TextureRegion region = pages.regions[1];
    region.texture = ids[region.texture - 1];
    DrawList list;
    SpriteBatch b(list);
    b.drawQuad(region, 0, 0, 3, 5);
    r.clear(Rgba8{0, 0, 0, 0});
    r.render(list);
    bool same = true;
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 3; ++x) {
            const uint8_t* s = &c.rgba[(static_cast<size_t>(y) * 3 + x) * 4];
            same = same && r.pixel(x, y) == (Rgba8{s[0], s[1], s[2], s[3]});
        }
    CHECK(same);
}

// --- Texture text --------------------------------------------------------------------------------------

TEST_CASE("Texture text: UITextureText layout rules") {
    std::map<char, TextureRegion> chars;
    chars['1'] = TextureRegion{1, 0, 0, 1, 1, 10, 20};
    chars['2'] = TextureRegion{1, 0, 0, 1, 1, 16, 22};
    TextureTextStyle style;
    style.spacing = 2;
    auto l = layoutTextureText("12?1", chars, style);  // '?' has no texture: skipped
    REQUIRE(l.glyphs.size() == size_t(3));
    CHECK_EQ(10 + 2 + 16 + 2 + 10.f, l.contentWidth);
    CHECK_EQ(22.f, l.contentHeight);
    CHECK_EQ(12.f, l.glyphs[1].x);
    CHECK_EQ(30.f, l.glyphs[2].x);

    // Fixed cells centre the glyph; measureText widens the box; right alignment.
    style.fixedCharWidths['1'] = 16;
    style.measureText = std::string("222");
    style.align = TextAlign::Right;
    l = layoutTextureText("1", chars, style);
    CHECK_EQ(16 * 3 + 2 * 2.f, l.contentWidth);
    CHECK_EQ(l.contentWidth - 16 + 3, l.glyphs[0].x);  // cell starts at width - 16, glyph centred (+3)

    // Upstream subtracts the trailing spacing even for empty text.
    TextureTextStyle s2;
    s2.spacing = 5;
    CHECK_EQ(-5.f, layoutTextureText("", chars, s2).contentWidth);
}

TEST_CASE("Sprite fonts: skin prefix with default fallback") {
    auto lookup = [](const std::string& name) -> std::optional<TextureRegion> {
        if (name == "fonts/num-1" || name.rfind("default-", 0) == 0) return TextureRegion{1, 0, 0, 1, 1, 8, 8};
        return std::nullopt;
    };
    const auto chars = spriteFontCharacters(lookup, "fonts/num", "default");
    CHECK_EQ(size_t(15), chars.size());  // 0-9 . % x d p, all resolved via fallback
    // Backslashes are removed, not converted (customName.replace("\\", "")).
    CHECK_EQ(std::string("fontsnum-0.png"), prefixedTextureFile("fonts\\num", "0"));
}

// --- Input -----------------------------------------------------------------------------------------------

TEST_CASE("Input: panel mapping, stable finger ids, releases and button edges") {
    using namespace odv::input;
    CHECK_EQ(0.f, InputMapper::toScreen(kFrontPanel, 0, 0).x);
    CHECK_EQ(959.f, InputMapper::toScreen(kFrontPanel, 1919, 1087).x);
    CHECK_EQ(543.f, InputMapper::toScreen(kFrontPanel, 1919, 1087).y);
    CHECK_EQ(0.f, InputMapper::toScreen(kBackPanel, 0, 108).y);

    InputMapper m;
    InputFrame f;
    RawSample s;
    s.front = {{5, 960, 544}};
    s.buttons = static_cast<uint32_t>(Button::Cross);
    m.process(s, f);
    REQUIRE(f.touchCount == 1);
    const int32_t id = f.touches[0].id;
    CHECK(f.touches[0].down);
    CHECK(m.actionPressed(f, Action::Confirm));

    s.front = {{5, 970, 544}, {9, 100, 100}};
    m.process(s, f);
    REQUIRE(f.touchCount == 2);
    CHECK_EQ(id, f.touches[0].id);  // same finger keeps its id
    CHECK(f.touches[1].id != id);
    CHECK(!m.actionPressed(f, Action::Confirm));  // held, not newly pressed
    CHECK(m.actionHeld(f, Action::Confirm));

    s.front = {{9, 100, 100}};
    s.back = {{1, 500, 500}};  // back panel off by default
    m.process(s, f);
    REQUIRE(f.touchCount == 2);
    CHECK(f.touches[1].id == id && !f.touches[1].down);  // one release report for the lifted finger
    m.process(s, f);
    CHECK_EQ(1, f.touchCount);
}

TEST_CASE("Input: every touch sample becomes timed events, so a tap between two frames is not lost") {
    using namespace odv::input;
    InputMapper m;
    InputFrame f;
    RawSample s;
    m.process(s, f);
    // Within one frame: a finger goes down, moves, and lifts (three panel samples).
    m.appendTouchSample({{7, 960, 544}}, 1000, f);
    m.appendTouchSample({{7, 980, 544}}, 17666, f);
    m.appendTouchSample({}, 34333, f);
    REQUIRE(f.touchEventCount == 3);
    CHECK(f.touchEvents[0].kind == TouchEvent::Kind::Down);
    CHECK(f.touchEvents[1].kind == TouchEvent::Kind::Move);
    CHECK(f.touchEvents[2].kind == TouchEvent::Kind::Up);
    CHECK_EQ(f.touchEvents[0].id, f.touchEvents[2].id);
    CHECK_EQ(uint64_t(1000), f.touchEvents[0].timestampMicros);
    CHECK_EQ(uint64_t(34333), f.touchEvents[2].timestampMicros);
    CHECK_EQ(InputMapper::toScreen(kFrontPanel, 980, 544).x, f.touchEvents[1].screen.x);
    // The next frame starts empty; a second finger gets a new id while the first is held.
    m.process(s, f);
    CHECK_EQ(0, f.touchEventCount);
    m.appendTouchSample({{8, 100, 100}}, 50000, f);
    m.appendTouchSample({{8, 100, 100}, {9, 1800, 900}}, 66000, f);
    REQUIRE(f.touchEventCount == 3);
    CHECK(f.touchEvents[2].kind == TouchEvent::Kind::Down);
    CHECK(f.touchEvents[2].id != f.touchEvents[0].id);
}

// --- Host file system -----------------------------------------------------------------------------------

TEST_CASE("HostFileSystem: Vita layout, read/write, list, rename, remove") {
    const std::string root = (std::filesystem::temp_directory_path() / "odv_fs_test").string();
    std::filesystem::remove_all(root);
    HostFileSystem fs(root);
    CHECK(fs.ensureLayout() == Status::Ok);
    CHECK(fs.exists(paths::kSongs));
    CHECK(fs.exists(paths::kReplays));

    const std::vector<uint8_t> data = {1, 2, 3, 4, 5};
    CHECK(writeWholeFile(fs, "ux0:data/osudroid/Replays/a.odr", data) == Status::Ok);
    auto back = readWholeFile(fs, "ux0:data/osudroid/Replays/a.odr");
    REQUIRE(back.has_value());
    CHECK(*back == data);
    CHECK(fs.rename("ux0:data/osudroid/Replays/a.odr", "ux0:data/osudroid/Replays/b.odr") == Status::Ok);
    CHECK(!fs.exists("ux0:data/osudroid/Replays/a.odr"));

    int files = 0;
    fs.listDir(paths::kReplays, [](const DirEntry& e, void* u) {
        if (!e.isDir && e.size == 5) ++*static_cast<int*>(u);
        return true;
    }, &files);
    CHECK_EQ(1, files);
    CHECK(fs.remove(paths::kRoot) == Status::Ok);
    CHECK(!fs.exists(paths::kSongs));
    CHECK(!readWholeFile(fs, "ux0:missing").has_value());
    CHECK(fs.freeSpaceBytes() > 0);
    std::filesystem::remove_all(root);
}

// --- Offset calibration ------------------------------------------------------------------------------------

TEST_CASE("Calibration: consistent late taps suggest a negative offset") {
    game::OffsetCalibration cal(120.f, 1.0, 16);
    CHECK(!cal.suggestedOffsetMs().has_value());
    // 30 ms late with +/-8 ms jitter (one frame of tap quantisation).
    for (int i = 0; i < 16; ++i) {
        const double jitter = ((i * 7) % 5 - 2) * 0.004;
        CHECK(cal.addTap(1.0 + i * 0.5 + 0.030 + jitter).has_value());
    }
    CHECK(cal.complete());
    CHECK_NEAR(0.030, cal.medianError(), 0.005);
    REQUIRE(cal.suggestedOffsetMs().has_value());
    CHECK_NEAR(-30, *cal.suggestedOffsetMs(), 5);

    CHECK(!cal.addTap(3.25).has_value());  // between beats: rejected
    CHECK(!cal.addTap(0.2).has_value());   // before the first beat

    game::OffsetCalibration messy(120.f, 1.0, 4);
    for (double e : {-0.12, 0.1, -0.09, 0.11}) messy.addTap(2.0 + e);
    CHECK(messy.complete());
    CHECK(!messy.suggestedOffsetMs().has_value());  // too inconsistent
}

TEST_CASE("Calibration: metronome clicks start exactly on the beats, and the screen draws") {
    const auto wav = game::makeMetronomeWav(120.f, 1.0, 3.0, 48000);
    auto decoder = audio::openDecoder(wav);
    REQUIRE(decoder != nullptr);
    const auto sound = audio::decodeAll(*decoder);
    auto firstNonZeroFrom = [&](size_t from) {
        for (size_t i = from; i < sound->frameCount(); ++i)
            if (sound->frames[2 * i] != 0.f || sound->frames[2 * i + 1] != 0.f) return i;
        return sound->frameCount();
    };
    // sin(0) = 0 at the onset, so the first non-zero sample is the one after the beat.
    CHECK_EQ(size_t(48000 + 1), firstNonZeroFrom(0));
    CHECK_EQ(size_t(72000 + 1), firstNonZeroFrom(60000));

    game::OffsetCalibration cal;
    cal.addTap(1.51);
    DrawList list;
    SpriteBatch b(list);
    game::drawCalibration(b, cal, 1.0);
    SoftwareRenderer r(960, 544);
    r.clear(Rgba8{0, 0, 0, 255});
    r.render(list);
    CHECK(r.pixel(480, static_cast<int>(544 * 0.4f) - 95).r > 0);  // the ring, at full pulse on the beat
    CHECK(r.pixel(10, 10) == (Rgba8{0, 0, 0, 255}));
}
