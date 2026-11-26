// Gameplay presentation: the default skin loaded through
// SkinTextureCache, a GameplaySession at osu!droid's virtual resolution
// (1280x725) drawn by GameplayRenderer into the software rasteriser, with
// pixel checks on circles, follow points, sliders, effects and the HUD.
// Frames are also written as PNGs (960x544, as the Vita shows them) to
// vita/tests/screenshots for a visual check.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"
#include "game/GameplayAudio.h"
#include "game/GameplayRenderer.h"
#include "gfx/Easing.h"
#include "gfx/Image.h"
#include "gfx/SoftwareRenderer.h"
#include "skin/Skin.h"
#include "skin/SkinTextureCache.h"
#include "skin/SkinTextures.h"
#include "utils/Zip.h"

using namespace odv;
using namespace odv::game;

namespace {

std::string repoRoot() { return odvtest::resourceDir() + "/../../.."; }

std::optional<std::vector<uint8_t>> readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> assetNames(const std::string& folder) {
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator(repoRoot() + "/assets/" + folder))
        if (e.is_regular_file()) names.push_back(e.path().filename().string());
    return names;
}

std::optional<std::vector<uint8_t>> readAsset(const skin::AssetEntry& entry) { return readFile(repoRoot() + "/assets/" + entry.path); }

// The default skin: every assets/gfx and assets/sfx file as a default asset.
struct DefaultSkin {
    skin::Skin skin;
    skin::SkinResources resources;
    skin::SkinTextureCache textures;

    explicit DefaultSkin(IRenderBackend& backend) {
        skin.load(skin::resolveSkinJson(std::nullopt, std::nullopt));
        skin::SkinResolveOptions opt;
        opt.isDefaultSkin = true;
        resources = skin::resolveSkinResources({}, assetNames("gfx"), assetNames("sfx"), opt);
        textures.load(resources, readAsset, backend);
    }
};

// Minimal PNG writer (RGBA8, filter 0, zlib-wrapped stored/deflate stream).
void writePng(const std::string& path, int w, int h, const std::vector<uint8_t>& rgba) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 4 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + static_cast<ptrdiff_t>(y) * w * 4, rgba.begin() + static_cast<ptrdiff_t>(y + 1) * w * 4);
    }
    uint32_t a = 1, b = 0;  // adler32
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    const std::vector<uint8_t> d = zip::deflate(raw);
    z.insert(z.end(), d.begin(), d.end());
    const uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) z.push_back(static_cast<uint8_t>(adler >> s));

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto be32 = [](std::vector<uint8_t>& v, uint32_t x) {
        for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<uint8_t>(x >> s));
    };
    auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
        be32(out, static_cast<uint32_t>(data.size()));
        std::vector<uint8_t> body(type, type + 4);
        body.insert(body.end(), data.begin(), data.end());
        out.insert(out.end(), body.begin(), body.end());
        be32(out, zip::crc32(body.data(), body.size()));
    };
    std::vector<uint8_t> ihdr;
    be32(ihdr, static_cast<uint32_t>(w));
    be32(ihdr, static_cast<uint32_t>(h));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

std::vector<uint8_t> toRgba8(const gfx::SoftwareRenderer& r) {
    std::vector<uint8_t> px(static_cast<size_t>(r.width()) * r.height() * 4);
    for (int y = 0; y < r.height(); ++y)
        for (int x = 0; x < r.width(); ++x) {
            const gfx::Rgba8 c = r.pixel(x, y);
            uint8_t* p = &px[(static_cast<size_t>(y) * r.width() + x) * 4];
            p[0] = c.r;
            p[1] = c.g;
            p[2] = c.b;
            p[3] = 255;
        }
    return px;
}

int brightness(gfx::Rgba8 c) { return std::max({c.r, c.g, c.b}); }

// Brightest pixel in a square around (x, y).
gfx::Rgba8 brightestAround(const gfx::SoftwareRenderer& r, float x, float y, int radius) {
    gfx::Rgba8 best{0, 0, 0, 255};
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx) {
            const int px = static_cast<int>(x) + dx, py = static_cast<int>(y) + dy;
            if (px < 0 || py < 0 || px >= r.width() || py >= r.height()) continue;
            const gfx::Rgba8 c = r.pixel(px, py);
            if (brightness(c) > brightness(best)) best = c;
        }
    return best;
}

std::unique_ptr<Beatmap> mapFromText(const std::string& text, const char* fileName) {
    const std::string path = (std::filesystem::temp_directory_path() / fileName).string();
    {
        std::ofstream out(path, std::ios::binary);
        out << text;
    }
    return BeatmapParser(path).parse(true, GameMode::Droid);
}

std::unique_ptr<Beatmap> tinyRenderMap() {
    const char* text =
        "osu file format v14\n\n[General]\nMode: 0\n\n[Difficulty]\nHPDrainRate:5\nCircleSize:4\nOverallDifficulty:5\n"
        "ApproachRate:9\nSliderMultiplier:1.4\nSliderTickRate:1\n\n[TimingPoints]\n0,500,4,2,0,100,1,0\n\n[HitObjects]\n"
        "100,100,2000,1,0,0:0:0:0:\n400,100,3000,1,0,0:0:0:0:\n200,300,4000,2,0,L|400:300,1,140\n";
    const std::string path = (std::filesystem::temp_directory_path() / "odv_render_map.osu").string();
    {
        std::ofstream out(path, std::ios::binary);
        out << text;
    }
    return BeatmapParser(path).parse(true, GameMode::Droid);
}

// Drives a session and renderer at 60 fps, recording (not rasterising) every
// frame so animation state advances; stop() decides when to return.
struct Harness {
    GameplaySession& session;
    GameplayRenderer& renderer;
    float clock;
    int64_t frameMs = 1000;
    GameplayAudio* audio = nullptr;

    void advanceTo(float t) {
        gfx::DrawList scratch;
        while (clock < t) {
            session.frame(1.f / 60, clock, frameMs);
            if (audio) audio->update();
            scratch.clear();
            gfx::SpriteBatch b(scratch);
            renderer.draw(b);
            clock += 1.f / 60;
            frameMs += 16;
        }
    }
    void rasterise(gfx::SoftwareRenderer& out, float scale = 1.f) {
        gfx::DrawList list;
        gfx::SpriteBatch b(list);
        if (scale != 1.f) b.pushTransform(gfx::Affine::scaling(scale, scale));
        renderer.draw(b);
        out.beginFrame(gfx::Rgba8{0, 0, 0, 255});
        out.submit(list);
    }
};

} // namespace

TEST_CASE("Gameplay render: virtual resolution and combo colours") {
    const VirtualResolution v = virtualResolution(960, 544);
    CHECK_EQ(1280, v.width);
    CHECK_EQ(725, v.height);  // (int) (544 * 1280f / 960)
    CHECK_NEAR(0.75f, v.scaleToScreen, 1e-6f);

    auto map = tinyRenderMap();
    REQUIRE(map != nullptr);
    skin::Skin sk;
    sk.load(skin::resolveSkinJson(std::nullopt, std::nullopt));
    std::vector<gfx::Rgba8> c = comboColorsFor(*map, sk);
    REQUIRE(c.size() == size_t(4));  // no beatmap colours: Config's defaults
    CHECK(c[0] == (gfx::Rgba8{0x00, 0xCA, 0x00, 255}));
    CHECK(c[3] == (gfx::Rgba8{0xFF, 0xC0, 0x00, 255}));

    map->colors.comboColors.push_back(ComboColor{0, Color4{10, 20, 30, 255}});
    c = comboColorsFor(*map, sk);
    REQUIRE(c.size() == size_t(1));
    CHECK(c[0] == (gfx::Rgba8{10, 20, 30, 255}));
}

TEST_CASE("Gameplay render: default skin textures load through the cache") {
    gfx::SoftwareRenderer backend(16, 16);
    DefaultSkin d(backend);
    CHECK(d.textures.loadedCount() > 150);
    CHECK_EQ(0, d.textures.failedCount());
    CHECK_EQ(128, d.textures.texture("hitcircle").width);
    CHECK_EQ(10, static_cast<int>(d.textures.frames("sliderb").size()));  // sliderb0..9
    CHECK_EQ(1, static_cast<int>(d.textures.frames("hitcircle").size()));
    CHECK(!d.textures.texture("no-such-texture").valid());
}

TEST_CASE("Gameplay render: circles, follow points, effects, slider and HUD on the default skin") {
    gfx::SoftwareRenderer out(1280, 725);
    DefaultSkin d(out);
    auto map = tinyRenderMap();
    REQUIRE(map != nullptr);

    GameplayConfig cfg;
    cfg.resWidth = 1280;
    cfg.resHeight = 725;
    GameplaySession session(*map, ModSet{ModId::Autoplay}, cfg);
    GameplayVisualConfig visuals;
    visuals.backgroundBrightness = 0;  // a fully dimmed background keeps empty areas black for the checks
    GameplayRenderer renderer(session, d.skin, d.textures, visuals);
    std::vector<JudgementEvent> events;
    session.onJudgement = [&](const JudgementEvent& e) {
        events.push_back(e);
        renderer.onJudgement(e);
    };
    const auto& objs = session.playableBeatmap().hitObjects.objects;
    const Vector2 c1 = session.toScreen(objs[0]->gameplayStackedPosition());
    Harness h{session, renderer, 0.f};

    // Mid-approach of the first circle (AR 9: 600 ms preempt): the piece is drawn, tinted with
    // comboColors[comboIndexWithOffsets % 4] = [1 % 4], the blue default (#127CFF), and dimmed
    // (195/255) before the miss window. Sampled left of the "1" digit.
    h.advanceTo(1.7f);
    h.rasterise(out);
    {
        const float radius = static_cast<float>(session.screenRadius(*objs[0]));
        const gfx::Rgba8 body = out.pixel(static_cast<int>(c1.x - radius * 0.5f), static_cast<int>(c1.y));
        CHECK(body.b > body.r + 60);
        CHECK(body.b > body.g + 20);
        CHECK(body.b < 230);  // dimmed: at most 255 * 195/255 before blending
        // Nothing at the second circle yet (it appears at 2.4 s).
        const Vector2 c2 = session.toScreen(objs[1]->gameplayStackedPosition());
        CHECK_EQ(0, brightness(brightestAround(out, c2.x, c2.y, 4)));
        // HUD: health bar background top-left, score digits top-right.
        CHECK(brightness(brightestAround(out, 40, 12, 6)) > 0);
        CHECK(brightness(brightestAround(out, 1280 - 30, 22, 8)) > 0);
        writePng(repoRoot() + "/vita/tests/screenshots/m26b_approach_1280.png", out.width(), out.height(), toRgba8(out));
    }

    // Autoplay hits the circle at 2.0 s: the piece is gone; two burst sprites and the judgement remain.
    h.advanceTo(2.1f);
    REQUIRE(!events.empty());
    CHECK(events.front().kind == JudgementEvent::Kind::Circle);
    CHECK_EQ(300, events.front().score);
    CHECK(events.front().scoreName == "hit300");
    CHECK_NEAR(c1.x, events.front().position.x, 1e-3f);
    h.rasterise(out);
    CHECK_EQ(size_t(3), renderer.activeEffectCount());

    // Follow points from circle 1 to circle 2: the point at d = 144 (fraction 0.48) is fully
    // faded in at 2.4 s (fade-in 1.68 s, fade-out 2.48 s).
    h.advanceTo(2.4f);
    h.rasterise(out);
    {
        const Vector2 c2 = session.toScreen(objs[1]->gameplayStackedPosition());
        const float f = 144.f / 300.f;
        const float x = c1.x + (c2.x - c1.x) * f, y = c1.y + (c2.y - c1.y) * f;
        CHECK(brightness(brightestAround(out, x, y, 6)) > 60);
        // Between follow points the screen stays dark (spacing 32 osu!px).
        CHECK(brightness(brightestAround(out, c1.x + (c2.x - c1.x) * (160.f / 300.f), y, 1)) < 40);
    }

    // The slider's body is fully snaked in a third into its approach (3.4 + 0.2 s).
    h.advanceTo(3.75f);
    h.rasterise(out);
    {
        const auto& sl = static_cast<const Slider&>(*objs[2]);
        const Vector2 mid = session.toScreen(sl.gameplayStackedPosition() + sl.curvePositionAt(0.5));
        CHECK(brightness(out.pixel(static_cast<int>(mid.x), static_cast<int>(mid.y))) > 20);
        writePng(repoRoot() + "/vita/tests/screenshots/m26b_slider_1280.png", out.width(), out.height(), toRgba8(out));
    }

    // During the slide the ball sits on the path; at the end the session finishes with 300s.
    h.advanceTo(4.2f);
    h.rasterise(out);
    {
        const auto& sl = static_cast<const Slider&>(*objs[2]);
        const double p = (4.2 * 1000 - sl.startTime) / sl.duration();
        const Vector2 ball = session.toScreen(sl.gameplayStackedPosition() + sl.curvePositionAt(std::min(1.0, p)));
        CHECK(brightness(brightestAround(out, ball.x, ball.y, 3)) > 100);
    }
    while (!session.finished() && h.clock < 20.f) h.advanceTo(h.clock + 0.5f);
    CHECK(session.finished());
    CHECK_NEAR(1.f, session.statistics().getAccuracy(), 1e-6f);
}

TEST_CASE("Gameplay render: Love Letter on Autoplay, screenshots at the Vita's resolution") {
    gfx::SoftwareRenderer out(960, 544);
    DefaultSkin d(out);
    auto map = BeatmapParser(odvtest::beatmapPath("YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]"))
                   .parse(true, GameMode::Droid);
    REQUIRE(map != nullptr);
    const VirtualResolution vr = virtualResolution(960, 544);
    GameplayConfig cfg;
    cfg.resWidth = vr.width;
    cfg.resHeight = vr.height;
    GameplaySession session(*map, ModSet{ModId::Autoplay}, cfg);
    GameplayRenderer renderer(session, d.skin, d.textures);
    int judgements = 0;
    session.onJudgement = [&](const JudgementEvent& e) {
        ++judgements;
        renderer.onJudgement(e);
    };
    const float first = static_cast<float>(session.playableBeatmap().hitObjects.objects.front()->startTime / 1000);
    Harness h{session, renderer, first - 2};

    int shot = 0;
    for (float t : {first + 0.5f, first + 8.f, first + 20.f}) {
        h.advanceTo(t);
        h.rasterise(out, vr.scaleToScreen);
        // Something besides the HUD is on screen mid-map.
        int lit = 0;
        for (int y = 100; y < 500; y += 4)
            for (int x = 100; x < 860; x += 4) lit += brightness(out.pixel(x, y)) > 30;
        CHECK(lit > 50);
        writePng(repoRoot() + "/vita/tests/screenshots/m26b_loveletter_" + std::to_string(++shot) + ".png", out.width(),
                 out.height(), toRgba8(out));
    }
    CHECK(judgements > 10);
    CHECK_EQ(0, session.statistics().misses());

    // The PNG writer round-trips through the decoder: the last screenshot is exactly the last frame.
    const auto bytes = readFile(repoRoot() + "/vita/tests/screenshots/m26b_loveletter_3.png");
    REQUIRE(bytes.has_value());
    const gfx::Image back = gfx::decodePng(*bytes);
    CHECK_EQ(960, back.width);
    CHECK_EQ(544, back.height);
    CHECK(back.rgba == toRgba8(out));
}

// --- gaps: easing, animation frames, skip, fade-outs, Hidden, kiai, breaks, sounds ------------

TEST_CASE("Gameplay render: easings, animation frames and the skip point") {
    using gfx::Easing;
    CHECK_NEAR(-0.0876975f, gfx::interpolate(Easing::InBack, 0.5f), 1e-6f);
    CHECK_NEAR(0.765625f, gfx::interpolate(Easing::OutBounce, 0.5f), 1e-6f);
    CHECK_NEAR(0.1171875f, gfx::interpolate(Easing::InOutBounce, 0.25f), 1e-6f);
    CHECK_NEAR(0.5f, gfx::interpolate(Easing::InOutCubic, 0.5f), 1e-6f);
    CHECK(gfx::approachDifferentEasing(1) == Easing::InBack);  // Gravity, the default style
    CHECK(gfx::approachDifferentEasing(0) == Easing::None);

    // fps <= 0: one cycle per second (10 frames -> 10 fps).
    CHECK_EQ(size_t(5), animationFrame(10, 0.55f, 0, true));
    CHECK_EQ(size_t(2), animationFrame(10, 1.25f, 0, true));   // looped
    CHECK_EQ(size_t(9), animationFrame(10, 1.25f, 0, false));  // held on the last frame
    CHECK_EQ(size_t(2), animationFrame(3, 0.04f, 60, true));
    CHECK_EQ(size_t(0), animationFrame(3, 0.06f, 60, true));
    CHECK_EQ(size_t(0), animationFrame(1, 5.f, 60, true));

    auto tiny = tinyRenderMap();
    REQUIRE(tiny != nullptr);
    CHECK_NEAR(-1.f, gameplaySkipTime(*tiny, false), 1e-6f);  // 2 - max(2, 0.6) - 1: no skip button
    auto late = mapFromText(
        "osu file format v14\n\n[General]\nCountdown: 1\n\n[Difficulty]\nHPDrainRate:5\nCircleSize:4\nOverallDifficulty:5\n"
        "ApproachRate:9\nSliderMultiplier:1.4\nSliderTickRate:1\n\n[TimingPoints]\n0,500,4,2,0,100,1,0\n\n[HitObjects]\n"
        "100,100,10000,1,0,0:0:0:0:\n",
        "odv_late_map.osu");
    REQUIRE(late != nullptr);
    CHECK_NEAR(7.f, gameplaySkipTime(*late, false), 1e-6f);
    CHECK_NEAR(4.f, gameplaySkipTime(*late, true), 1e-6f);  // the countdown (3 s at normal speed) comes first
    CHECK(isSkipPress({1200, 700}, 1280, 725));
    CHECK(!isSkipPress({900, 500}, 1280, 725));
}

namespace {

struct RenderRun {
    gfx::SoftwareRenderer out{1280, 725};
    DefaultSkin d{out};
    std::unique_ptr<Beatmap> map;
    std::unique_ptr<GameplaySession> session;
    std::unique_ptr<GameplayRenderer> renderer;
    std::unique_ptr<Harness> h;

    RenderRun(std::unique_ptr<Beatmap> m, ModSet mods, GameplayVisualConfig visuals = {}) : map(std::move(m)) {
        GameplayConfig cfg;
        cfg.resWidth = 1280;
        cfg.resHeight = 725;
        session = std::make_unique<GameplaySession>(*map, mods, cfg);
        visuals.backgroundBrightness = 0;  // a black background for pixel checks
        renderer = std::make_unique<GameplayRenderer>(*session, d.skin, d.textures, visuals);
        session->onJudgement = [this](const JudgementEvent& e) { renderer->onJudgement(e); };
        h = std::make_unique<Harness>(Harness{*session, *renderer, 0.f});
    }
    void frameAt(float t) {
        h->advanceTo(t);
        h->rasterise(out);
    }
};

std::shared_ptr<const std::vector<uint8_t>> monoWav(size_t samples) {
    std::vector<uint8_t> b;
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    auto u16 = [&](uint16_t v) {
        b.push_back(static_cast<uint8_t>(v));
        b.push_back(static_cast<uint8_t>(v >> 8));
    };
    for (char c : std::string("RIFF")) b.push_back(static_cast<uint8_t>(c));
    u32(static_cast<uint32_t>(36 + samples * 2));
    for (char c : std::string("WAVEfmt ")) b.push_back(static_cast<uint8_t>(c));
    u32(16);
    u16(1);
    u16(1);
    u32(44100);
    u32(88200);
    u16(2);
    u16(16);
    for (char c : std::string("data")) b.push_back(static_cast<uint8_t>(c));
    u32(static_cast<uint32_t>(samples * 2));
    for (size_t i = 0; i < samples; ++i) u16(static_cast<uint16_t>((i % 50) * 400));
    return std::make_shared<const std::vector<uint8_t>>(std::move(b));
}

} // namespace

TEST_CASE("Gameplay render: fade-outs after removal, Hidden and kiai") {
    {
        // Autoplay ends the slider at 4.5 s: its follow circle shrinks and fades for 0.2 s afterwards.
        RenderRun r(tinyRenderMap(), ModSet{ModId::Autoplay});
        r.frameAt(4.45f);
        CHECK_EQ(size_t(0), r.renderer->activeFadeOutCount());
        r.frameAt(4.56f);
        CHECK(r.renderer->activeFadeOutCount() >= size_t(1));
        r.frameAt(4.9f);
        CHECK_EQ(size_t(0), r.renderer->activeFadeOutCount());
    }

    // Hidden: no approach circle, and the circle fades out 0.3 x preempt after its fade-in.
    RenderRun plain(tinyRenderMap(), ModSet{});
    RenderRun hidden(tinyRenderMap(), ModSet{ModId::Hidden});
    const auto& objs = plain.session->playableBeatmap().hitObjects.objects;
    const Vector2 c1 = plain.session->toScreen(objs[0]->gameplayStackedPosition());
    const float s = plain.session->screenScale(*objs[0]);
    const float radius = static_cast<float>(plain.session->screenRadius(*objs[0]));
    // At 1.7 s the approach circle is at twice the circle's scale (3x -> 1x over the preempt).
    const float ringX = c1.x - plain.d.textures.texture("approachcircle").width / 2.f * 2 * s * 0.97f;
    plain.frameAt(1.7f);
    hidden.frameAt(1.7f);
    CHECK(brightness(brightestAround(plain.out, ringX, c1.y, 6)) > 40);
    CHECK_EQ(0, brightness(brightestAround(hidden.out, ringX, c1.y, 6)));
    plain.frameAt(1.85f);
    hidden.frameAt(1.85f);  // fade-in ends at 1.64 s (0.4 x preempt), the fade-out over 0.18 s at 1.82 s
    const int bx = static_cast<int>(c1.x - radius * 0.5f), by = static_cast<int>(c1.y);
    CHECK(brightness(plain.out.pixel(bx, by)) > 60);
    CHECK_EQ(0, brightness(hidden.out.pixel(bx, by)));

    // Kiai: just after the beat at 2.0 s (the last processed frame is ~2.033 s; the circle is
    // opaque, undimmed and not yet missed) the circle's blue moves about halfway to white.
    RenderRun kiai(mapFromText("osu file format v14\n\n[General]\nMode: 0\n\n[Difficulty]\nHPDrainRate:5\nCircleSize:4\n"
                               "OverallDifficulty:5\nApproachRate:9\nSliderMultiplier:1.4\nSliderTickRate:1\n\n[TimingPoints]\n"
                               "0,500,4,2,0,100,1,1\n\n[HitObjects]\n100,100,2000,1,0,0:0:0:0:\n400,100,3000,1,0,0:0:0:0:\n",
                               "odv_kiai_map.osu"),
                   ModSet{});
    RenderRun normal(tinyRenderMap(), ModSet{});
    kiai.frameAt(2.04f);
    normal.frameAt(2.04f);
    const gfx::Rgba8 k = kiai.out.pixel(bx, by);
    const gfx::Rgba8 n = normal.out.pixel(bx, by);
    CHECK(k.r > n.r + 40);
}

TEST_CASE("Gameplay render: break arrows, pass/fail, rank and hidden health bar") {
    GameplayVisualConfig visuals;
    visuals.noChangeDimInBreaks = true;  // keep the background black for pixel checks
    RenderRun r(mapFromText("osu file format v14\n\n[General]\nMode: 0\n\n[Events]\n2,4000,11000\n\n[Difficulty]\n"
                            "HPDrainRate:5\nCircleSize:4\nOverallDifficulty:5\nApproachRate:9\nSliderMultiplier:1.4\n"
                            "SliderTickRate:1\n\n[TimingPoints]\n0,500,4,2,0,100,1,0\n\n[HitObjects]\n"
                            "100,100,2000,1,0,0:0:0:0:\n400,100,3000,1,0,0:0:0:0:\n300,200,12000,1,0,0:0:0:0:\n",
                            "odv_break_map.osu"),
                ModSet{ModId::Autoplay}, visuals);
    REQUIRE(r.map->events.breaks.size() == size_t(1));

    r.frameAt(3.5f);  // before the break: the health bar shows
    CHECK(brightness(brightestAround(r.out, 40, 12, 6)) > 0);

    // Halfway through (7 s break: (7 - 1) / 2 = 3 s in) the pass/fail sprite shows at the centre;
    // the health bar is hidden and the small rank sits left of the score.
    r.frameAt(7.1f);
    CHECK(r.session->inBreak());
    CHECK(brightness(brightestAround(r.out, 640, 362, 40)) > 60);
    CHECK_EQ(0, brightness(brightestAround(r.out, 40, 12, 6)));
    const float markX = 1280 - r.d.textures.texture("score-0").width * 11.f;
    CHECK(brightness(brightestAround(r.out, markX + 12, 20, 10)) > 0);

    // Warning arrows: none before the last second, blinking during it.
    const gfx::TextureRegion arrow = r.d.textures.texture("play-warningarrow");
    REQUIRE(arrow.valid());
    const float ax = 64 + arrow.width / 2.f, ay = 72 + arrow.height / 2.f;
    r.frameAt(9.5f);
    CHECK_EQ(0, brightness(brightestAround(r.out, ax, ay, arrow.height / 3)));
    int brightest = 0;
    for (float t = 10.1f; t < 10.9f; t += 0.05f) {
        r.frameAt(t);
        brightest = std::max(brightest, brightness(brightestAround(r.out, ax, ay, arrow.height / 3)));
    }
    CHECK(brightest > 60);
}

TEST_CASE("Gameplay sounds: skin and beatmap sound banks, hit samples and slide loops") {
    gfx::SoftwareRenderer backend(16, 16);
    DefaultSkin d(backend);
    GameplaySoundBank bank;
    bank.loadSkinSounds(d.resources, readAsset);
    CHECK_EQ(assetNames("sfx").size(), bank.skinSoundCount());  // every default sound decodes
    CHECK(bank.sound("soft-hitnormal") != nullptr);

    CHECK(bank.addBeatmapSound("soft-hitnormal2.wav", monoWav(550)));  // 1144 bytes
    CHECK(!bank.addBeatmapSound("custom.wav", monoWav(550)));          // not a known sound name
    CHECK(!bank.addBeatmapSound("soft-hitclap3.wav", monoWav(100)));   // under 1 KB
    CHECK(!bank.addBeatmapSound("soft-hitclap.txt", monoWav(550)));
    CHECK(bank.customSound("soft-hitnormal2") != nullptr);
    CHECK(bank.sound("soft-hitnormal2") == nullptr);  // beatmap sounds only through getCustomSound
    CHECK_EQ(size_t(1), bank.beatmapSoundCount());

    // Autoplay on the small map (soft bank): two circles, the slider head and its tail.
    gfx::SoftwareRenderer out(1280, 725);
    DefaultSkin skin(out);
    auto map = tinyRenderMap();
    GameplayConfig cfg;
    cfg.resWidth = 1280;
    cfg.resHeight = 725;
    GameplaySession session(*map, ModSet{ModId::Autoplay}, cfg);
    GameplayRenderer renderer(session, skin.skin, skin.textures);
    audio::Mixer mixer(48000);
    GameplayAudio sounds(session, skin.skin, bank, mixer);
    session.onJudgement = [&](const JudgementEvent& e) {
        renderer.onJudgement(e);
        sounds.onJudgement(e);
    };
    Harness h{session, renderer, 0.f};
    h.audio = &sounds;
    h.advanceTo(2.05f);
    REQUIRE(!sounds.playedLog.empty());
    CHECK(sounds.playedLog.front() == "soft-hitnormal");
    h.advanceTo(4.25f);
    CHECK(sounds.playingLoopCount() >= size_t(1));  // soft-sliderslide while the slider is tracked
    h.advanceTo(6.f);
    CHECK_EQ(size_t(0), sounds.playingLoopCount());
    CHECK_EQ(4, static_cast<int>(std::count(sounds.playedLog.begin(), sounds.playedLog.end(), std::string("soft-hitnormal"))));
}

TEST_CASE("Gameplay render: the fail wind-down fades and drops the playfield") {
    RenderRun normal(tinyRenderMap(), ModSet{});
    RenderRun failing(tinyRenderMap(), ModSet{});
    const auto& objs = normal.session->playableBeatmap().hitObjects.objects;
    const Vector2 c1 = normal.session->toScreen(objs[0]->gameplayStackedPosition());
    const float radius = static_cast<float>(normal.session->screenRadius(*objs[0]));
    normal.frameAt(1.85f);
    failing.h->advanceTo(1.85f);
    failing.renderer->setFailTicks(60);  // one second in: alpha 1 - 0.42, y x 1.01^60
    failing.h->rasterise(failing.out);
    const int bx = static_cast<int>(c1.x - radius * 0.5f), by = static_cast<int>(c1.y);
    CHECK(brightness(normal.out.pixel(bx, by)) > 60);
    CHECK(brightness(failing.out.pixel(bx, by)) < brightness(normal.out.pixel(bx, by)) / 2);
    // The circle is now 1.01^60 - 1 = 81.7% of its height further down, faded.
    const float droppedY = c1.y * std::pow(1.01f, 60.f);
    CHECK(brightness(brightestAround(failing.out, c1.x, droppedY, 10)) > 20);
    CHECK(brightness(brightestAround(failing.out, c1.x, droppedY, 10)) < brightness(brightestAround(normal.out, c1.x, c1.y, 10)));
}
