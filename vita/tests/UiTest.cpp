// : baked UI fonts, the song select and results scenes on the default
// skin (with screenshots), and saving a play (replay file + score row).

#include <functional>
#include <thread>
#include <atomic>
#include <filesystem>
#include <fstream>

#include "TestFramework.h"
#include "content/BeatmapImporter.h"
#include "data/BeatmapLibrary.h"
#include "data/ScoreDatabase.h"
#include "gfx/BitmapFont.h"
#include "gfx/Image.h"
#include "gfx/SoftwareRenderer.h"
#include "platform/host/HostFileSystem.h"
#include "replay/Replay.h"
#include "skin/Skin.h"
#include "skin/SkinTextureCache.h"
#include "skin/SkinTextures.h"
#include "beatmaps/BeatmapParser.h"
#include "game/GameplaySession.h"
#include "ui/MainMenuScene.h"
#include "ui/ModMenuScene.h"
#include "ui/SettingsScene.h"
#include "data/Settings.h"
#include "data/BeatmapProperties.h"
#include "game/GameplayRenderer.h"
#include "ui/PauseMenu.h"
#include "ui/ResultsScene.h"
#include "ui/SongSelectScene.h"
#include "ui/UiResources.h"
#include "utils/Zip.h"

using namespace odv;

namespace {

std::string repo() { return odvtest::resourceDir() + "/../../.."; }

std::optional<std::vector<uint8_t>> readPath(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Fonts are baked into vita/assets; other UI textures come from the repository's assets root.
std::optional<std::vector<uint8_t>> readUiAsset(const std::string& relative) {
    if (auto b = readPath(repo() + "/vita/assets/" + relative)) return b;
    return readPath(repo() + "/assets/" + relative);
}

struct Skin {
    skin::Skin skin;
    skin::SkinTextureCache textures;
    ui::UiResources ui;
    explicit Skin(IRenderBackend& backend) {
        skin.load(skin::resolveSkinJson(std::nullopt, std::nullopt));
        std::vector<std::string> names;
        for (const auto& e : std::filesystem::directory_iterator(repo() + "/assets/gfx"))
            if (e.is_regular_file()) names.push_back(e.path().filename().string());
        skin::SkinResolveOptions opt;
        opt.isDefaultSkin = true;
        textures.load(skin::resolveSkinResources({}, names, {}, opt),
                      [](const skin::AssetEntry& e) { return readPath(repo() + "/assets/" + e.path); }, backend);
        ui.load(readUiAsset, backend);
    }
};

void writePng(const std::string& path, const gfx::SoftwareRenderer& r) {
    std::vector<uint8_t> raw;
    for (int y = 0; y < r.height(); ++y) {
        raw.push_back(0);
        for (int x = 0; x < r.width(); ++x) {
            const gfx::Rgba8 c = r.pixel(x, y);
            raw.insert(raw.end(), {c.r, c.g, c.b, 255});
        }
    }
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    const auto d = zip::deflate(raw);
    z.insert(z.end(), d.begin(), d.end());
    for (int s = 24; s >= 0; s -= 8) z.push_back(static_cast<uint8_t>(((b << 16) | a) >> s));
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
    be32(ihdr, static_cast<uint32_t>(r.width()));
    be32(ihdr, static_cast<uint32_t>(r.height()));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

int brightness(gfx::Rgba8 c) { return std::max({c.r, c.g, c.b}); }

struct Library {
    std::string root;
    HostFileSystem fs;
    data::BeatmapLibrary lib;
    Library() : root((std::filesystem::temp_directory_path() / "odv_ui_test").string()), fs(root),
                lib(paths::kSongs, [this](const std::string& p) { return fs.resolve(p.c_str()); }) {
        std::filesystem::remove_all(root);
        fs.ensureLayout();
        const auto osz = readPath(repo() + "/vita/tests/fixtures/osz/123 Test Artist - Test Title [no video].osz");
        const std::string archive = std::string(paths::kImport) + "set.osz";
        writeWholeFile(fs, archive.c_str(), *osz);
        content::importBeatmapset(fs, archive, paths::kSongs);
        lib.scan(fs, 1700000000000LL);
    }
    ~Library() { std::filesystem::remove_all(root); }
};

} // namespace

TEST_CASE("UI fonts: baked metrics, layout, UTF-8 and ellipsis") {
    const auto metrics = readUiAsset("fonts/nunito-28.json");
    REQUIRE(metrics.has_value());
    const gfx::BitmapFont font(std::string(metrics->begin(), metrics->end()));
    CHECK_EQ(28, font.size());
    CHECK_NEAR(39.f, font.lineHeight(), 0.f);  // ascent 29 + descent 10
    const gfx::BitmapFont::Glyph* a = font.glyph('A');
    REQUIRE(a != nullptr);
    CHECK_NEAR(a->advance, font.measure("A").width, 1e-6f);
    CHECK_NEAR(2 * a->advance, font.measure("AA").width, 1e-5f);
    const auto two = font.measure("AA\nA");
    CHECK_NEAR(78.f, two.height, 0.f);
    CHECK_NEAR(2 * a->advance, two.width, 1e-5f);
    CHECK(font.glyph(0xE9) != nullptr);  // Latin-1 é
    const auto cps = gfx::decodeUtf8("\xC3\xA9" "a\xE2\x80\xA6" "\xFF");
    REQUIRE(cps.size() == size_t(4));
    CHECK_EQ(uint32_t(0xE9), cps[0]);
    CHECK_EQ(uint32_t('a'), cps[1]);
    CHECK_EQ(uint32_t(0x2026), cps[2]);
    CHECK_EQ(uint32_t(0xFFFD), cps[3]);
    const std::string longText = "A very long beatmap title that does not fit";
    const std::string cut = font.ellipsize(longText, 200);
    CHECK(font.measure(cut).width <= 200.f);
    CHECK(cut.size() > 3 && cut.compare(cut.size() - 3, 3, "...") == 0);
    CHECK_EQ(std::string("short"), font.ellipsize("short", 1000));
}

TEST_CASE("Song select: list, info texts, requests, buttons and touch") {
    Library l;
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    data::ScoreDatabase scores;
    ui::SongSelectScene scene(l.lib, scores, s.skin, s.textures, s.ui);
    REQUIRE(scene.setCount() == size_t(1));
    REQUIRE(scene.selectedBeatmap().has_value());

    // The set's difficulties are sorted by star rating: Easy (AR 5) first.
    const data::BeatmapInfo& easy = l.lib.beatmaps()[*scene.selectedBeatmap()];
    CHECK_EQ(std::string("Easy"), easy.version);
    CHECK(easy.droidStarRating.has_value());  // calculated on selection
    CHECK_EQ(std::string("Test Artist - Test Title [Easy]"), scene.metadataText());
    CHECK_EQ(std::string("Length: 00:21 BPM: 120-240 (120) Max Combo: 6"), scene.lengthText());
    CHECK_EQ(std::string("Circles: 3 Sliders: 1 Spinners: 1 (MapId: 123)"), scene.hitObjectsText());
    CHECK_EQ(std::string("AR: 5.0 OD: 7.0 CS: 4.0 HP: 5.0 Stars: "), scene.difficultyText().substr(0, 39));
    CHECK_EQ(std::string("01:01:01"), ui::SongSelectScene::formatLength(3661000));
    CHECK_EQ(std::string("180"), ui::SongSelectScene::formatBpm(180.2f, 180.4f, 180.3f));

    auto music = scene.takeMusicRequest();
    REQUIRE(music.has_value());
    CHECK_EQ(1234, music->previewTime);
    CHECK(music->audioPath.size() > 9 && music->audioPath.compare(music->audioPath.size() - 9, 9, "audio.mp3") == 0);
    auto bg = scene.takeBackgroundRequest();
    REQUIRE(bg.has_value());
    CHECK(bg->size() > 10 && bg->compare(bg->size() - 10, 10, "sub/bg.jpg") == 0);
    CHECK(!scene.takeBackgroundRequest().has_value());  // taken once

    // Buttons: Down selects Hard (same audio: no new music request), Confirm plays it.
    scene.press(ui::SongSelectScene::Button::Down);
    const size_t hard = *scene.selectedBeatmap();
    CHECK_EQ(std::string("Hard"), l.lib.beatmaps()[hard].version);
    CHECK(!scene.takeMusicRequest().has_value());
    CHECK(!scene.takeStartRequest().has_value());
    scene.press(ui::SongSelectScene::Button::Confirm);
    CHECK(scene.takeStartRequest() == std::optional<size_t>(hard));
    const auto sounds = scene.takeSounds();
    CHECK(std::find(sounds.begin(), sounds.end(), "menuhit") != sounds.end());

    // Touch: once unfolded, tapping Easy selects it and tapping it again plays it.
    scene.update(1.f);
    scene.update(0.f);  // layout with the unfolded heights
    const Vector2 easyPos = scene.difficultyPosition(0);
    const Vector2 tap{easyPos.x + 300, easyPos.y + 60};
    scene.touchDown(tap);
    scene.touchUp(tap);
    CHECK_EQ(std::string("Easy"), l.lib.beatmaps()[*scene.selectedBeatmap()].version);
    scene.touchDown(tap);
    scene.touchUp(tap);
    CHECK(scene.takeStartRequest() == scene.selectedBeatmap());
    // A drag is not a tap.
    scene.touchDown(tap);
    scene.touchMove({tap.x, tap.y + 120});
    scene.touchUp({tap.x, tap.y + 120});
    CHECK(!scene.takeStartRequest().has_value());
    // The back button (menu-back, bottom-left).
    scene.touchDown({30, 700});
    scene.touchUp({30, 700});
    CHECK(scene.takeBackRequest());

    // Screenshot with the beatmap background missing (black, as it is not a real JPEG).
    gfx::DrawList list;
    gfx::SpriteBatch batch(list);
    scene.update(0.5f);
    scene.draw(batch);
    out.beginFrame(gfx::Rgba8{0, 0, 0, 255});
    out.submit(list);
    // The info text is drawn at the top-left (white glyphs on the dark background).
    int lit = 0;
    for (int x = 70; x < 400; ++x)
        for (int y = 8; y < 30; ++y) lit += brightness(out.pixel(x, y)) > 200;
    CHECK(lit > 100);
    writePng(repo() + "/vita/tests/screenshots/m26c_songselect.png", out);
}

TEST_CASE("Results and saving a play: texts, rank animation, buttons, replay file and score row") {
    Library l;
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);

    Replay replay(true);
    const data::BeatmapInfo& beatmap = l.lib.beatmaps().front();
    replay.setBeatmap(beatmap.artist + " - " + beatmap.title, beatmap.version, beatmap.md5);
    StatisticV2 stat;
    stat.playerName = "vita player";
    stat.mods = ModSet{ModId::Hidden};
    for (int i = 0; i < 5; ++i) stat.registerHit(300, false, false);
    stat.registerHit(100, false, false);
    replay.setObjectCount(6);

    data::ScoreDatabase db;
    const data::SavedPlay saved = data::savePlay(l.fs, db, &replay, stat, beatmap.filename, beatmap.md5, 1700000000123LL);
    CHECK_EQ(data::replayFilenameFor(beatmap.filename, 1700000000123LL), saved.replayFilename);
    REQUIRE(saved.scoreId.has_value());
    CHECK(l.fs.exists((std::string(paths::kReplays) + saved.replayFilename).c_str()));
    const auto board = db.leaderboard(beatmap.md5, BeatmapDifficulty{});
    REQUIRE(board.size() == size_t(1));
    CHECK_EQ(saved.replayFilename, board[0].replayFilename);
    CHECK_EQ(stat.getMark(), board[0].mark);
    CHECK_EQ(int64_t(1700000000123LL), board[0].time);
    // The saved .odr loads back with the same statistics.
    Replay loaded;
    loaded.load(*readWholeFile(l.fs, (std::string(paths::kReplays) + saved.replayFilename).c_str()), saved.replayFilename, true);
    REQUIRE(loaded.stat.has_value());
    CHECK_EQ(stat.hit300(), loaded.stat->hit300());

    // Autoplay plays are not stored.
    StatisticV2 autoStat = stat;
    autoStat.mods = ModSet{ModId::Autoplay};
    autoStat.time = 0;
    const data::SavedPlay autoSaved = data::savePlay(l.fs, db, &replay, autoStat, beatmap.filename, beatmap.md5, 1700000000999LL);
    CHECK(!autoSaved.scoreId.has_value());
    CHECK_EQ(size_t(1), db.size());

    ui::ResultsScene results(stat, beatmap, true, s.skin, s.textures, s.ui);
    CHECK_EQ(std::string("Test Artist - Test Title [Easy]"), results.infoLine());
    CHECK_EQ(std::string("Beatmap by Someone"), results.mapperLine());
    CHECK_EQ(std::string("Played by vita player on 2023/11/14 22:13:20  osu!vita"), results.playerLine());
    CHECK_EQ(std::string("88.89%"), ui::ResultsScene::formatAccuracy((5 * 6.f + 2) / 36.f));
    CHECK_NEAR(2.f, results.markScale(), 1e-6f);
    CHECK_NEAR(0.f, results.markAlpha(), 1e-6f);
    results.update(1.f);
    CHECK_NEAR(1.5f, results.markScale(), 1e-6f);
    results.update(1.5f);
    CHECK_NEAR(1.f, results.markScale(), 1e-6f);
    CHECK_NEAR(1.f, results.markAlpha(), 1e-6f);

    gfx::DrawList list;
    gfx::SpriteBatch batch(list);
    results.draw(batch);
    out.beginFrame(gfx::Rgba8{0, 0, 0, 255});
    out.submit(list);
    writePng(repo() + "/vita/tests/screenshots/m26c_results.png", out);
    // The panel and score digits are drawn under the top bar.
    CHECK(brightness(out.pixel(300, 100 + 40)) > 0);

    // Buttons: back at the bottom-right, retry above it.
    const gfx::TextureRegion back = s.textures.texture("ranking-back");
    REQUIRE(back.valid());
    results.touchUp({1280 - back.width / 2.f - 10, 725 - back.height / 2.f - 10});
    CHECK(results.takeBackRequest());
    results.touchUp({1280 - back.width / 2.f - 10, 725 - back.height * 1.5f - 20});
    CHECK(results.takeRetryRequest());
    CHECK(!results.takeBackRequest());
}

// --- Pause/fail menus and the mod menu ------------------------------------------------------------

TEST_CASE("Pause menu: layout, fade, taps, buttons; fail menu: save once, no continue") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    ui::PauseMenu pause(false, false, s.textures);
    CHECK(!pause.itemVisible(0));  // save replay hidden when paused
    CHECK(pause.itemVisible(1));
    CHECK(pause.itemVisible(2));
    CHECK(pause.itemVisible(3));
    // A centred column of the visible items, 1 px apart (hidden ones take no space and are off-screen).
    const gfx::TextureRegion save = s.textures.texture("pause-save-replay"), cont = s.textures.texture("pause-continue"),
                             retry = s.textures.texture("pause-retry"), back = s.textures.texture("pause-back");
    REQUIRE(save.valid() && cont.valid() && retry.valid() && back.valid());
    const float overall = static_cast<float>(cont.height + retry.height + back.height) + 2;
    CHECK_NEAR((725 - overall) / 2, pause.itemPosition(1).y, 1e-4f);
    CHECK_NEAR(pause.itemPosition(1).y + cont.height + 1, pause.itemPosition(2).y, 1e-4f);
    CHECK(pause.itemPosition(0).y < -1000.f);
    const float maxWidth = static_cast<float>(std::max({cont.width, retry.width, back.width}));
    CHECK_NEAR((1280 - maxWidth) / 2 + (maxWidth - retry.width) / 2, pause.itemPosition(2).x, 1e-4f);
    // AlphaMenuAnimator's 1 s fade at 2.5x speed.
    CHECK_NEAR(0.f, pause.itemAlpha(), 1e-6f);
    pause.update(0.2f);
    CHECK_NEAR(0.5f, pause.itemAlpha(), 1e-6f);

    auto centre = [&](int i, const gfx::TextureRegion& r) {
        return Vector2(pause.itemPosition(i).x + r.width / 2.f, pause.itemPosition(i).y + r.height / 2.f);
    };
    // A drag off an item is not a tap.
    pause.touchDown(centre(1, cont));
    pause.touchMove({centre(1, cont).x + 80, centre(1, cont).y});
    pause.touchUp(centre(1, cont));
    CHECK(!pause.takeAction().has_value());
    // The hidden save-replay item does nothing while paused.
    pause.touchDown(centre(0, save));
    pause.touchUp(centre(0, save));
    CHECK(!pause.takeAction().has_value());
    pause.touchDown(centre(1, cont));
    pause.touchUp(centre(1, cont));
    CHECK(pause.takeAction() == std::optional<ui::PauseMenu::Action>(ui::PauseMenu::Action::Continue));
    const auto sounds = pause.takeSounds();
    REQUIRE(sounds.size() == size_t(1));
    CHECK_EQ(std::string("menuback"), sounds[0]);
    pause.press(ui::PauseMenu::Button::Start);
    CHECK(pause.takeAction() == std::optional<ui::PauseMenu::Action>(ui::PauseMenu::Action::Continue));
    // Buttons: Down twice from nothing highlights continue then retry.
    pause.press(ui::PauseMenu::Button::Down);
    pause.press(ui::PauseMenu::Button::Down);
    pause.press(ui::PauseMenu::Button::Confirm);
    CHECK(pause.takeAction() == std::optional<ui::PauseMenu::Action>(ui::PauseMenu::Action::Retry));

    // Screenshot over a black frame.
    pause.update(1.f);
    gfx::DrawList list;
    gfx::SpriteBatch batch(list);
    pause.draw(batch);
    out.beginFrame(gfx::Rgba8{0, 0, 0, 255});
    out.submit(list);
    writePng(repo() + "/vita/tests/screenshots/m26c_pause.png", out);

    ui::PauseMenu fail(true, false, s.textures);
    CHECK(fail.itemVisible(0));
    CHECK(!fail.itemVisible(1));
    // Save replay sits right above retry, like retry above back (no gap for the hidden continue).
    CHECK_NEAR(fail.itemPosition(0).y + save.height + 1, fail.itemPosition(2).y, 1e-4f);
    CHECK_NEAR(fail.itemPosition(2).y + retry.height + 1, fail.itemPosition(3).y, 1e-4f);
    auto failCentre = [&](int i, const gfx::TextureRegion& r) {
        return Vector2(fail.itemPosition(i).x + r.width / 2.f, fail.itemPosition(i).y + r.height / 2.f);
    };
    fail.press(ui::PauseMenu::Button::Start);  // no continue after a fail
    CHECK(!fail.takeAction().has_value());
    fail.touchDown(failCentre(1, cont));
    fail.touchUp(failCentre(1, cont));
    CHECK(!fail.takeAction().has_value());
    fail.touchDown(failCentre(0, save));
    fail.touchUp(failCentre(0, save));
    CHECK(fail.takeAction() == std::optional<ui::PauseMenu::Action>(ui::PauseMenu::Action::SaveReplay));
    fail.touchDown(failCentre(0, save));
    fail.touchUp(failCentre(0, save));
    CHECK(!fail.takeAction().has_value());  // saved once
    CHECK(fail.replaySaved());
    ui::PauseMenu watching(true, true, s.textures);
    CHECK(!watching.itemVisible(0));  // no saving while watching a replay
}

TEST_CASE("Mod menu: entries, compatibility, unavailable mods, ranked, badges, touch, song select info") {
    Library l;
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    CHECK_EQ(size_t(27), ui::modMenuEntries().size());  // allModsInstances minus Small Circle and Replay V6
    CHECK_EQ(std::string("selection-mod-doubletime"), ui::modIconTexture(ModId::DoubleTime));
    CHECK_EQ(std::string("selection-mod-relax2"), ui::modIconTexture(ModId::Autopilot));
    CHECK_EQ(std::string("selection-mod-approachdifferent"), ui::modIconTexture(ModId::ApproachDifferent));
    for (const ui::ModInfo& m : ui::modMenuEntries()) CHECK(s.textures.texture(ui::modIconTexture(m.id)).valid());

    ModSet mods;
    ui::ModMenuScene menu(mods, s.textures, s.ui);
    menu.toggle(ModId::DoubleTime);
    CHECK(mods.has(ModId::DoubleTime));
    CHECK(menu.isIncompatible(ModId::HalfTime));
    CHECK(menu.isIncompatible(ModId::NightCore));
    menu.toggle(ModId::HalfTime);  // evicts Double Time
    CHECK(mods.has(ModId::HalfTime));
    CHECK(!mods.has(ModId::DoubleTime));
    menu.toggle(ModId::Random);
    CHECK(mods.has(ModId::Random));
    menu.toggle(ModId::Random);
    menu.toggle(ModId::HalfTime);
    CHECK(mods.empty());
    const auto sounds = menu.takeSounds();
    CHECK_EQ(size_t(5), sounds.size());
    CHECK_EQ(std::string("check-off"), sounds.back());
    CHECK(menu.takeModsChanged());

    menu.toggle(ModId::Hidden);
    CHECK(menu.stats().ranked);
    menu.toggle(ModId::Relax);
    CHECK(!menu.stats().ranked);
    menu.clear();
    CHECK(mods.empty());

    // Badges for the Hard difficulty (AR 9, OD 7, HP 5, 120 BPM).
    const data::BeatmapInfo* hard = nullptr;
    for (const auto& b : l.lib.beatmaps())
        if (b.version == "Hard") hard = &b;
    REQUIRE(hard != nullptr);
    std::shared_ptr<const Beatmap> parsed =
        BeatmapParser(l.fs.resolve(l.lib.beatmapPath(*hard).c_str()), hard->md5).parse(true, GameMode::Droid);
    menu.setBeatmap(parsed);
    CHECK_NEAR(9.f, menu.stats().ar, 1e-5f);
    CHECK_NEAR(120.f, menu.stats().bpm, 1e-3f);
    const double baseStars = menu.stats().starRating;
    CHECK(baseStars > 0);
    menu.toggle(ModId::HardRock);
    CHECK_NEAR(10.f, menu.stats().ar, 1e-5f);  // 9 x 1.4, capped at 10
    CHECK_NEAR(9.8f, menu.stats().od, 1e-5f);
    CHECK_NEAR(7.f, menu.stats().hp, 1e-5f);
    CHECK_NEAR(1.04, menu.stats().scoreMultiplier, 1e-9);
    menu.toggle(ModId::HardRock);
    menu.toggle(ModId::DoubleTime);
    CHECK_NEAR(180.f, menu.stats().bpm, 1e-3f);
    CHECK_NEAR(5.f + (1200.f - 400.f) / 150.f, menu.stats().ar, 1e-3f);  // 600 ms preempt at 1.5x = 400 ms
    CHECK(menu.stats().starRating > baseStars);

    // Touch: tapping a toggle, Clear and Back.
    const Vector2 hr = menu.togglePosition(ModId::HardRock);
    const Vector2 hrTap{hr.x + 100, hr.y + 40};
    menu.touchDown(hrTap);
    menu.touchUp(hrTap);
    CHECK(mods.has(ModId::HardRock));
    // A horizontal drag scrolls the sections instead of toggling.
    menu.touchDown(hrTap);
    menu.touchMove({hrTap.x - 200, hrTap.y});
    menu.touchUp({hrTap.x - 200, hrTap.y});
    CHECK(mods.has(ModId::HardRock));
    CHECK(menu.togglePosition(ModId::HardRock).x < hr.x - 150);

    // Screenshot over song select.
    data::ScoreDatabase screenshotScores;
    ui::SongSelectScene scene(l.lib, screenshotScores, s.skin, s.textures, s.ui);
    gfx::DrawList list;
    gfx::SpriteBatch batch(list);
    scene.draw(batch);
    menu.draw(batch);
    out.beginFrame(gfx::Rgba8{0, 0, 0, 255});
    out.submit(list);
    writePng(repo() + "/vita/tests/screenshots/m26c_modmenu.png", out);

    menu.touchDown({70, 40});
    menu.touchUp({70, 40});
    CHECK(menu.takeBackRequest());

    // Song select's info with Double Time: 21 s / 1.5 = 14 s, BPM x 1.5, red length; AR 10.33.
    data::ScoreDatabase noScores;
    ui::SongSelectScene withMods(l.lib, noScores, s.skin, s.textures, s.ui);
    withMods.setMods(ModSet{ModId::DoubleTime});
    CHECK_EQ(std::string("Length: 00:14 BPM: 180-360 (180) Max Combo: 6"), withMods.lengthText());
    CHECK(withMods.lengthColor() == gfx::Rgba8::fromFloat(205 / 255.f, 85 / 255.f, 85 / 255.f, 1));
    CHECK_EQ(std::string("AR: 7.67 "), withMods.difficultyText().substr(0, 9));  // Easy: 1200 ms preempt / 1.5 = 800 ms
    withMods.setMods(ModSet{ModId::HalfTime});
    CHECK(withMods.lengthColor() == gfx::Rgba8::fromFloat(46 / 255.f, 139 / 255.f, 87 / 255.f, 1));
    // The selection-mods button next to the back button.
    const gfx::TextureRegion backTex = s.textures.texture("menu-back"), modsTex = s.textures.texture("selection-mods");
    withMods.touchDown({backTex.width + modsTex.width / 2.f, 725 - modsTex.height / 2.f});
    withMods.touchUp({backTex.width + modsTex.width / 2.f, 725 - modsTex.height / 2.f});
    CHECK(withMods.takeModMenuRequest());
}

TEST_CASE("Session: remaining objects become misses (saveFailedReplay)") {
    Library l;
    const data::BeatmapInfo& info = l.lib.beatmaps().front();
    auto parsed = BeatmapParser(l.fs.resolve(l.lib.beatmapPath(info).c_str()), info.md5).parse(true, GameMode::Droid);
    REQUIRE(parsed != nullptr);
    game::GameplaySession session(*parsed, ModSet{ModId::NoFail});
    for (float t = -1.f; t < 0.5f; t += 1.f / 60) session.frame(1.f / 60, t, 1000);
    CHECK_EQ(0, session.statistics().misses());
    session.registerRemainingMisses();
    CHECK_EQ(5, session.statistics().misses());  // 3 circles, the slider and the spinner
    REQUIRE(session.recordedReplay() != nullptr);
}

TEST_CASE("Main menu: beat pulse from the music position, logo tap, buttons, second menu, exit, hide after 10 s") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    REQUIRE(s.ui.texture("logo").valid());
    REQUIRE(s.ui.texture("play").valid());
    ui::MainMenuScene menu(s.textures, s.ui, "osu!vita");
    CHECK_NEAR(370.f, menu.logoX(), 1e-4f);  // (1280 - 540) / 2
    CHECK(!menu.menuShown());

    // The pulse follows the music: 1 -> 1.07 over 0.9 beat, back over 0.07 beat, from the timing point.
    menu.setTimingPoints({TimingControlPoint(100, 500, 4)});
    menu.update(0.016f, 100.0 + 2 * 500 + 225);
    CHECK_NEAR(1.035f, menu.logoScale(), 1e-5f);
    menu.update(0.016f, 100.0 + 460);
    CHECK_NEAR(1.05f, menu.logoScale(), 1e-5f);
    menu.update(0.016f, 100.0 + 490);
    CHECK_NEAR(1.f, menu.logoScale(), 1e-6f);
    menu.update(0.016f, 50.0);  // before the first timing point: its beats, counted backwards (phase 450)
    CHECK_NEAR(1.07f, menu.logoScale(), 1e-5f);

    // Tapping the logo shows the menu: the logo moves to W/3, the buttons slide in, then fade to 0.9.
    menu.touchDown({640, 362});
    menu.touchUp({640, 362});
    menu.update(0.01f, std::nullopt);
    CHECK(menu.menuShown());
    menu.update(0.3f, std::nullopt);
    CHECK_NEAR(1280.f / 3 - 270, menu.logoX(), 1e-3f);
    // The move and the fade run together (a modifier sequence without .then()): visible while moving in.
    // (The buttons' clock starts on the update that shows the menu: 0.3 s so far.)
    CHECK_NEAR(0.9f * gfx::interpolate(gfx::Easing::OutCubic, 0.3f / 0.5f), menu.buttonAlpha(), 1e-5f);
    menu.update(0.7f, std::nullopt);
    CHECK_NEAR(0.9f, menu.buttonAlpha(), 1e-5f);
    const float scale = 1280.f / 1024;
    CHECK_NEAR(586 * scale, menu.buttonSize(0).x, 1e-3f);
    CHECK_NEAR(398 + (586 - 586 * scale) / 2, menu.buttonPosition(0).x, 1e-3f);  // menuBarX = 370 + 540 - 512
    auto centre = [&](int i) { return Vector2(menu.buttonPosition(i).x + menu.buttonSize(i).x / 2, menu.buttonPosition(i).y + menu.buttonSize(i).y / 2); };

    // Play -> Solo / Multi / Back; Solo starts song select.
    menu.touchDown(centre(0));
    menu.touchUp(centre(0));
    CHECK(menu.secondMenu());
    const auto sounds = menu.takeSounds();
    REQUIRE(sounds.size() == size_t(1));
    CHECK_EQ(std::string("menuhit"), sounds[0]);
    menu.touchDown(centre(0));
    menu.touchUp(centre(0));
    CHECK(menu.takeAction() == std::optional<ui::MainMenuScene::Action>(ui::MainMenuScene::Action::Solo));
    menu.touchDown(centre(2));  // Back
    menu.touchUp(centre(2));
    CHECK(!menu.secondMenu());
    // Options opens the settings. Exit needs a second press.
    menu.touchDown(centre(1));
    menu.touchUp(centre(1));
    CHECK(menu.takeAction() == std::optional<ui::MainMenuScene::Action>(ui::MainMenuScene::Action::Options));
    menu.touchDown(centre(2));
    menu.touchUp(centre(2));
    CHECK(!menu.takeAction().has_value());
    menu.press(ui::MainMenuScene::Button::Down);
    menu.press(ui::MainMenuScene::Button::Down);
    menu.press(ui::MainMenuScene::Button::Down);
    menu.press(ui::MainMenuScene::Button::Confirm);  // focus on Exit
    CHECK(menu.takeAction() == std::optional<ui::MainMenuScene::Action>(ui::MainMenuScene::Action::Exit));

    // Left alone for 10 s the buttons slide out and fade, and the logo bounces back to the centre.
    gfx::DrawList list;
    {
        gfx::SpriteBatch b(list);
        menu.draw(b);
    }
    CHECK(!list.batches.empty());
    menu.update(10.1f, std::nullopt);
    menu.update(0.01f, std::nullopt);
    CHECK(!menu.menuShown());
    menu.update(0.3f, std::nullopt);
    CHECK(menu.buttonAlpha() < 0.9f * 0.13f);  // mostly faded (exponential out) while the logo returns
    menu.update(0.71f, std::nullopt);
    CHECK_NEAR(0.f, menu.buttonAlpha(), 1e-6f);  // detached after 1 s, when the logo's bounce ends
    menu.update(0.1f, std::nullopt);
    CHECK_NEAR(0.f, menu.buttonAlpha(), 1e-6f);
    CHECK_NEAR(370.f, menu.logoX(), 1e-4f);
}

TEST_CASE("Settings: defaults, round trip, clamping, unknown keys, bad lines") {
    data::Settings s;
    CHECK_EQ(25, s.backgroundBrightness);
    CHECK_EQ(50, s.cursorSize);
    CHECK_EQ(1, s.spinnerStyle);
    CHECK(s.showFps);
    CHECK_EQ(std::string("Guest"), s.playerName);
    s.playerName = "Some Player";
    s.skin = "My Skin";
    s.cursorSize = 120;
    s.bgmVolume = 40;
    s.useCustomColors = true;
    s.comboColors[2] = 0xFF9B4DFF;
    s.unknown["futureKey"] = "x";
    data::Settings t;
    t.parse(s.serialize());
    CHECK_EQ(std::string("Some Player"), t.playerName);
    CHECK_EQ(std::string("My Skin"), t.skin);
    CHECK_EQ(120, t.cursorSize);
    CHECK_EQ(40, t.bgmVolume);
    CHECK(t.useCustomColors);
    CHECK_EQ(0xFF9B4DFFu, t.comboColors[2]);
    CHECK_EQ(std::string("x"), t.unknown["futureKey"]);
    // Config's clamp table; garbage keeps the current value; a name is never empty; no path in a skin.
    data::Settings c;
    c.parse("cursorSize=9999\noffset=-2000\nbgbrightness=abc\nplayerName=   \nskinPath=../evil\nno equals sign\nfps=false\n");
    CHECK_EQ(300, c.cursorSize);
    CHECK_EQ(-750, c.offset);
    CHECK_EQ(25, c.backgroundBrightness);
    CHECK_EQ(std::string("Guest"), c.playerName);
    CHECK(c.skin.empty());
    CHECK(!c.showFps);
    // Android stores colours as signed ints.
    data::Settings a;
    a.parse("combo1=-16725504\n");
    CHECK_EQ(0xFF00CA00u, a.comboColors[0]);
}

TEST_CASE("Settings menu: sections, toggles, sliders, choices, colours, skins, actions, back") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin sk(out);
    data::Settings s;
    ui::SettingsScene scene(s, sk.ui, {"Alpha", "Beta"});
    REQUIRE(scene.sectionCount() == size_t(7));
    CHECK_EQ(std::string("General"), scene.sectionName(0));
    CHECK_EQ(std::string("Advanced"), scene.sectionName(6));
    CHECK(!scene.changed());

    // Gameplay: background brightness by Right/Left, after focusing it with Down.
    scene.press(ui::SettingsScene::Button::NextSection);
    CHECK_EQ(1, scene.section());
    scene.press(ui::SettingsScene::Button::Down);  // show first approach circle (headers are skipped)
    CHECK_EQ(std::string("Show First Approach Circle"), scene.itemTitle(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Confirm);
    CHECK(s.showFirstApproachCircle);
    CHECK(scene.changed());
    scene.press(ui::SettingsScene::Button::Down);
    CHECK_EQ(std::string("Background Dim"), scene.itemTitle(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Right);  // dims: the brightness goes down
    CHECK_EQ(24, s.backgroundBrightness);
    for (int i = 0; i < 200; ++i) scene.press(ui::SettingsScene::Button::Left);
    CHECK_EQ(100, s.backgroundBrightness);  // no dim at all, clamped

    // A single tap on a slider's bar changes nothing (the list scrolls over sliders); a double tap jumps
    // there; dragging the knob moves it.
    const size_t brightness = static_cast<size_t>(scene.focus());
    const float y = scene.itemY(brightness) - scene.scroll() + 112 * 0.8f;
    const float x0 = ui::SettingsScene::kListX + 24, x1 = ui::SettingsScene::kListRight - 150;
    const Vector2 mid(x0 + (x1 - x0) * 0.5f, y);
    scene.touchDown(mid);
    scene.touchUp(mid);
    CHECK_EQ(100, s.backgroundBrightness);
    scene.update(0.1f);
    scene.touchDown(mid);
    scene.touchUp(mid);
    CHECK_EQ(50, s.backgroundBrightness);
    scene.update(1.f);
    scene.touchDown(Vector2(mid.x + 5, y));  // on the knob
    scene.touchMove(Vector2(x0 + (x1 - x0) * 0.75f + 5, y));
    scene.touchUp(Vector2(x0 + (x1 - x0) * 0.75f + 5, y));
    CHECK_EQ(25, s.backgroundBrightness);  // 75% dim
    // A swipe that starts on the bar away from the knob scrolls instead.
    scene.update(1.f);
    scene.touchDown(Vector2(x0 + 10, y));
    scene.touchMove(Vector2(x0 + 10, y - 40));
    scene.touchUp(Vector2(x0 + 10, y - 40));
    CHECK_EQ(25, s.backgroundBrightness);

    // Graphics: the skin choice cycles Default -> Alpha -> Beta -> Default.
    scene.selectSection(2);
    scene.press(ui::SettingsScene::Button::Down);
    CHECK_EQ(std::string("Skin"), scene.itemTitle(static_cast<size_t>(scene.focus())));
    CHECK_EQ(std::string("Default"), scene.itemValueText(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Right);
    CHECK_EQ(std::string("Alpha"), s.skin);
    scene.press(ui::SettingsScene::Button::Right);
    CHECK_EQ(std::string("Beta"), s.skin);
    scene.press(ui::SettingsScene::Button::Right);
    CHECK(s.skin.empty());
    scene.press(ui::SettingsScene::Button::Left);
    CHECK_EQ(std::string("Beta"), s.skin);
    scene.press(ui::SettingsScene::Button::Down);  // spinner style
    scene.press(ui::SettingsScene::Button::Confirm);
    CHECK_EQ(0, s.spinnerStyle);

    // Gameplay colours: a palette choice.
    scene.selectSection(1);
    for (size_t i = 0; i < scene.itemCount(); ++i) {
        if (scene.itemTitle(i) != "Combo 3") continue;
        while (scene.focus() != static_cast<int>(i)) scene.press(ui::SettingsScene::Button::Down);
        CHECK_EQ(std::string("Red"), scene.itemValueText(i));
        scene.press(ui::SettingsScene::Button::Right);
        CHECK_EQ(std::string("Yellow"), scene.itemValueText(i));
    }

    // General: Active Profile picks a profile, Manage Profiles opens the profile screen, Language switches.
    scene.selectSection(0);
    scene.press(ui::SettingsScene::Button::Down);
    CHECK_EQ(std::string("Guest"), scene.itemValueText(static_cast<size_t>(scene.focus())));  // before the host sets them
    scene.setProfiles({"Alice", "Bob"}, 0);
    CHECK_EQ(std::string("Alice"), scene.itemValueText(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Right);
    CHECK(scene.takeAction() == std::optional<ui::SettingsScene::Action>(ui::SettingsScene::Action::SwitchProfile));
    CHECK_EQ(1, scene.selectedProfile());
    CHECK_EQ(std::string("Bob"), scene.itemValueText(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Down);
    CHECK_EQ(std::string("Manage Profiles"), scene.itemTitle(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Confirm);
    CHECK(scene.takeAction() == std::optional<ui::SettingsScene::Action>(ui::SettingsScene::Action::ManageProfiles));
    scene.press(ui::SettingsScene::Button::Down);
    CHECK_EQ(std::string("English"), scene.itemValueText(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Right);
    CHECK(scene.takeAction() == std::optional<ui::SettingsScene::Action>(ui::SettingsScene::Action::LanguageChanged));
    CHECK_EQ(std::string("es"), s.language);
    s.language = "en";

    // Audio: calibration is an action too.
    scene.selectSection(3);
    for (int i = 0; i < 4; ++i) scene.press(ui::SettingsScene::Button::Down);
    CHECK_EQ(std::string("Offset Calibration"), scene.itemTitle(static_cast<size_t>(scene.focus())));
    scene.press(ui::SettingsScene::Button::Confirm);
    CHECK(scene.takeAction() == std::optional<ui::SettingsScene::Action>(ui::SettingsScene::Action::Calibrate));

    // Every section draws; Circle asks to go back.
    for (size_t i = 0; i < scene.sectionCount(); ++i) {
        scene.selectSection(static_cast<int>(i));
        gfx::DrawList list;
        gfx::SpriteBatch b(list);
        scene.draw(b);
        CHECK(!list.batches.empty());
    }
    scene.press(ui::SettingsScene::Button::Back);
    CHECK(scene.takeBackRequest());
}

TEST_CASE("Playfield size: the zoom keeps a smaller playfield at its position, and touches map back") {
    game::GameplayVisualConfig v;
    CHECK_NEAR(100.f, game::screenToPlayfield(v, 1280, 725, Vector2(100.f, 50.f)).x, 1e-4f);  // identity at 100%
    v.playfieldSize = 0.5f;
    v.playfieldHorizontalPosition = 0.f;  // left
    v.playfieldVerticalPosition = 1.f;    // bottom
    const gfx::Affine m = game::playfieldTransform(v, 1280, 725);
    float x, y;
    m.apply(0, 0, x, y);
    CHECK_NEAR(0.f, x, 1e-4f);
    CHECK_NEAR(725.f / 2, y, 1e-4f);
    m.apply(1280, 725, x, y);
    CHECK_NEAR(640.f, x, 1e-4f);
    CHECK_NEAR(725.f, y, 1e-4f);
    const Vector2 back = game::screenToPlayfield(v, 1280, 725, Vector2(320.f, 543.75f));
    CHECK_NEAR(640.f, back.x, 1e-3f);
    CHECK_NEAR(362.5f, back.y, 1e-3f);
}

TEST_CASE("Song select scoreboard, saved scores, sort, search and random") {
    Library l;
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    data::ScoreDatabase scores;
    // Two local scores on the first difficulty (Easy, which song select opens on).
    std::string easyMd5;
    for (const auto& b : l.lib.beatmaps())
        if (b.version == "Easy") easyMd5 = b.md5;
    REQUIRE(!easyMd5.empty());
    data::ScoreInfo low, high;
    low.beatmapMD5 = high.beatmapMD5 = easyMd5;
    low.playerName = "Low";
    low.score = 1000;
    low.maxCombo = 3;
    low.mark = "B";
    low.hit300 = 2;
    low.hit100 = 1;
    low.replayFilename = "low.odr";
    high.playerName = "High";
    high.score = 1234567;
    high.maxCombo = 6;
    high.mark = "S";
    high.hit300 = 6;
    high.mods = "[]";
    scores.insertScore(low);
    scores.insertScore(high);

    ui::SongSelectScene scene(l.lib, scores, s.skin, s.textures, s.ui);
    REQUIRE(scene.scoreboardSize() == size_t(2));
    CHECK_EQ(std::string("#1 High\nScore: 1,234,567 (6x)"), scene.scoreboardTitle(0));
    CHECK_EQ(std::string("#2 Low\nScore: 1,000 (3x)"), scene.scoreboardTitle(1));
    CHECK(scene.scoreboardDetail(0).find("100.00%") != std::string::npos);
    CHECK(scene.scoreboardDetail(0).find("+1233567") != std::string::npos);  // the lead over #2

    // A tap on the second row opens that score; Square opens the best one.
    scene.update(1.f);
    const Vector2 row2(100.f, ui::SongSelectScene::kBoardTop + ui::SongSelectScene::kBoardStep * 1.5f);
    scene.touchDown(row2);
    scene.touchUp(row2);
    auto opened = scene.takeScoreRequest();
    REQUIRE(opened.has_value());
    CHECK_EQ(std::string("Low"), opened->playerName);
    scene.press(ui::SongSelectScene::Button::BestScore);
    opened = scene.takeScoreRequest();
    REQUIRE(opened.has_value());
    CHECK_EQ(std::string("High"), opened->playerName);

    // ScoreInfo.toStatisticV2: the results screen shows a saved score.
    const StatisticV2 st = data::toStatistic(*opened);
    CHECK_EQ(int64_t(1234567), st.getTotalScore());
    CHECK_EQ(6, st.hit300());
    CHECK_EQ(std::string("S"), st.getMark());
    CHECK_EQ(std::string("High"), st.playerName);

    // Search: words must all match; Back clears the search first.
    scene.setFilter("no such beatmap");
    CHECK_EQ(size_t(0), scene.setCount());
    scene.press(ui::SongSelectScene::Button::Back);
    CHECK(!scene.takeBackRequest());
    CHECK(scene.filter().empty());
    CHECK_EQ(size_t(1), scene.setCount());
    scene.setFilter("TEST artist");
    CHECK_EQ(size_t(1), scene.setCount());
    scene.press(ui::SongSelectScene::Button::Search);
    CHECK(scene.takeSearchRequest());

    // Sort orders cycle; random keeps a valid selection.
    CHECK(scene.sortOrder() == ui::SongSelectScene::SortOrder::Title);
    scene.press(ui::SongSelectScene::Button::NextSort);
    CHECK(scene.sortOrder() == ui::SongSelectScene::SortOrder::Artist);
    for (int i = 0; i < 6; ++i) scene.press(ui::SongSelectScene::Button::NextSort);
    CHECK(scene.sortOrder() == ui::SongSelectScene::SortOrder::Title);
    scene.press(ui::SongSelectScene::Button::Random);
    CHECK(scene.selectedBeatmap().has_value());
    gfx::DrawList list;
    gfx::SpriteBatch batch(list);
    scene.draw(batch);
    CHECK(!list.batches.empty());
}

TEST_CASE("Results: a saved score offers its replay instead of retry") {
    Library l;
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    StatisticV2 st;
    st.setHit300(5);
    ui::ResultsScene saved(st, l.lib.beatmaps().front(), false, s.skin, s.textures, s.ui);
    saved.press(ui::ResultsScene::Button::Retry);
    CHECK(!saved.takeReplayRequest());  // no replay file
    CHECK(!saved.takeRetryRequest());
    saved.setReplayAvailable(true);
    saved.press(ui::ResultsScene::Button::Retry);  // Cross
    CHECK(saved.takeReplayRequest());
    CHECK(!saved.takeRetryRequest());
    const gfx::TextureRegion back = s.textures.texture("ranking-back"), replay = s.textures.texture("ranking-replay");
    REQUIRE(back.valid() && replay.valid());
}

TEST_CASE("Beatmap properties: favourite and offset per set, clamping, round trip, damaged file") {
    data::BeatmapProperties p;
    CHECK(!p.isFavorite("123 Set"));
    p.set("123 Set", data::BeatmapOptions{true, 400});
    CHECK(p.isFavorite("123 Set"));
    CHECK_EQ(250, p.get("123 Set").offset);  // the fragment's bounds
    p.set("456 Other", data::BeatmapOptions{false, -30});
    data::BeatmapProperties q;
    q.parse(p.serialize());
    CHECK(q.isFavorite("123 Set"));
    CHECK_EQ(-30, q.get("456 Other").offset);
    q.set("456 Other", data::BeatmapOptions{});  // back to defaults: the row goes
    CHECK(q.serialize().find("456 Other") == std::string::npos);
    bool threw = false;
    try {
        q.parse("{not json");
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

TEST_CASE("Skin textures: batched loading at a scale keeps draw sizes; a beatmap skin falls back to the skin") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator(repo() + "/assets/gfx"))
        if (e.is_regular_file()) names.push_back(e.path().filename().string());
    skin::SkinResolveOptions opt;
    opt.isDefaultSkin = true;
    const auto res = skin::resolveSkinResources({}, names, {}, opt);
    skin::SkinTextureCache small;
    skin::SkinTextureCache::LoadOptions o;
    o.scale = 0.75f;
    o.batchBytes = 2u * 1024 * 1024;  // many small batches
    small.load(res, [](const skin::AssetEntry& e) { return readPath(repo() + "/assets/" + e.path); }, out, o);
    CHECK_EQ(s.textures.loadedCount(), small.loadedCount());
    CHECK(small.pixelBytes() < s.textures.pixelBytes());
    const gfx::TextureRegion a = s.textures.texture("hitcircle"), b = small.texture("hitcircle");
    REQUIRE(a.valid() && b.valid());
    CHECK_EQ(a.width, b.width);  // drawn at the same size
    CHECK_EQ(a.height, b.height);

    // Decoding on several threads (LoadOptions::parallelFor) packs exactly what a sequential load packs.
    skin::SkinTextureCache parallel;
    skin::SkinTextureCache::LoadOptions po = o;
    po.parallelFor = [](size_t count, const std::function<void(size_t)>& job) {
        std::atomic<size_t> next{0};
        auto run = [&]() {
            for (size_t i; (i = next.fetch_add(1)) < count;) job(count - 1 - i);  // out of order on purpose
        };
        std::thread t1(run), t2(run);
        run();
        t1.join();
        t2.join();
    };
    parallel.load(res, [](const skin::AssetEntry& e) { return readPath(repo() + "/assets/" + e.path); }, out, po);
    CHECK_EQ(small.loadedCount(), parallel.loadedCount());
    CHECK_EQ(small.failedCount(), parallel.failedCount());
    CHECK_EQ(small.pixelBytes(), parallel.pixelBytes());
    for (const auto& [name, entry] : res.textures) {
        const gfx::TextureRegion x = small.texture(name), y = parallel.texture(name);
        CHECK_EQ(x.valid(), y.valid());
        CHECK_EQ(x.width, y.width);
        CHECK_EQ(x.u0, y.u0);
        CHECK_EQ(x.v1, y.v1);
        CHECK_EQ(small.isBlank(name), parallel.isBlank(name));
    }
    parallel.unload(out);

    // An overlay with one image of its own: that one from the overlay, the rest from the skin.
    skin::SkinResources one;
    one.textures.emplace("hitcircle", res.textures.at("approachcircle"));
    skin::SkinTextureCache overlay;
    overlay.load(one, [](const skin::AssetEntry& e) { return readPath(repo() + "/assets/" + e.path); }, out);
    overlay.setFallback(&s.textures);
    CHECK(overlay.hasOwn("hitcircle"));
    CHECK(!overlay.hasOwn("hitcircleoverlay"));
    CHECK(overlay.has("hitcircleoverlay"));
    CHECK_EQ(s.textures.texture("approachcircle").width, overlay.texture("hitcircle").width);
    CHECK(overlay.texture("hitcircleoverlay").texture == s.textures.texture("hitcircleoverlay").texture);
    CHECK_EQ(s.textures.frames("hit300").size(), overlay.frames("hit300").size());
    overlay.unload(out);
    small.unload(out);
}

TEST_CASE("Song select properties: favourite, offset, favourites only, delete twice") {
    Library l;
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    data::ScoreDatabase scores;
    data::BeatmapProperties props;
    ui::SongSelectScene scene(l.lib, scores, s.skin, s.textures, s.ui);
    scene.setProperties(&props);
    scene.press(ui::SongSelectScene::Button::Properties);
    REQUIRE(scene.propertiesOpen());
    const std::string dir = l.lib.beatmaps()[*scene.selectedBeatmap()].setDirectory;
    scene.press(ui::SongSelectScene::Button::Confirm);  // favourite
    CHECK(props.isFavorite(dir));
    CHECK(scene.takePropertiesChanged());
    scene.press(ui::SongSelectScene::Button::Down);  // offset
    scene.press(ui::SongSelectScene::Button::Right);
    scene.press(ui::SongSelectScene::Button::Right);
    CHECK_EQ(2, props.get(dir).offset);
    scene.press(ui::SongSelectScene::Button::Down);  // favourites only: the favourite set stays
    scene.press(ui::SongSelectScene::Button::Confirm);
    CHECK(scene.favoritesOnly());
    CHECK_EQ(size_t(1), scene.setCount());
    scene.press(ui::SongSelectScene::Button::Properties);
    scene.press(ui::SongSelectScene::Button::Down);
    scene.press(ui::SongSelectScene::Button::Down);
    scene.press(ui::SongSelectScene::Button::Down);  // delete
    scene.press(ui::SongSelectScene::Button::Confirm);
    CHECK(!scene.takeDeleteRequest().has_value());  // a second press confirms
    gfx::DrawList list;
    gfx::SpriteBatch batch(list);
    scene.draw(batch);
    scene.press(ui::SongSelectScene::Button::Confirm);
    auto del = scene.takeDeleteRequest();
    REQUIRE(del.has_value());
    CHECK_EQ(dir, *del);
}

TEST_CASE("Skin textures: a transparent sliderendcircle is known as blank (slider ends are then not drawn)") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    skin::SkinResources res;
    res.textures.emplace("sliderendcircle", skin::AssetEntry{skin::AssetSource::Transparent, ""});
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator(repo() + "/assets/gfx"))
        if (e.is_regular_file()) names.push_back(e.path().filename().string());
    skin::SkinResolveOptions opt;
    opt.isDefaultSkin = true;
    const auto all = skin::resolveSkinResources({}, names, {}, opt);
    res.textures.emplace("hitcircle", all.textures.at("hitcircle"));
    skin::SkinTextureCache cache;
    cache.load(res, [](const skin::AssetEntry& e) { return readPath(repo() + "/assets/" + e.path); }, out);
    CHECK(cache.isBlank("sliderendcircle"));
    CHECK(!cache.isBlank("hitcircle"));
    cache.unload(out);
}
TEST_CASE("Main menu: the music player's buttons, now playing and progress") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin s(out);
    REQUIRE(s.ui.texture("music_play").valid());
    REQUIRE(s.ui.texture("music_np").valid());
    ui::MainMenuScene menu(s.textures, s.ui, "");
    using MA = ui::MainMenuScene::MusicAction;
    // MainScene's layout: x = W - 50 * (6 - i) + 35, y = 47, 40 x 40.
    CHECK_NEAR(1015.f, menu.musicButtonPosition(0).x, 1e-4f);
    CHECK_NEAR(1215.f, menu.musicButtonPosition(4).x, 1e-4f);
    auto tap = [&](int i) {
        const Vector2 p = menu.musicButtonPosition(i) + Vector2(20, 20);
        menu.touchDown(p);
        menu.touchUp(p);
        return menu.takeMusicAction();
    };
    CHECK(tap(1) == std::optional<MA>(MA::Play));
    CHECK(tap(2) == std::optional<MA>(MA::Pause));
    CHECK(tap(3) == std::optional<MA>(MA::Stop));
    CHECK(tap(4) == std::optional<MA>(MA::Next));
    // Previous / next ignore a second press within a second.
    CHECK(!tap(0).has_value());
    menu.update(1.1f, std::nullopt);
    CHECK(tap(0) == std::optional<MA>(MA::Prev));
    // A touch that slides off a button does nothing; the logo is not tapped through the buttons.
    menu.touchDown(menu.musicButtonPosition(1) + Vector2(20, 20));
    menu.touchUp(Vector2(640, 360));
    CHECK(!menu.takeMusicAction().has_value());
    CHECK(!menu.menuShown());

    menu.setNowPlaying("Artist - Title");
    menu.setMusicProgress(30000, 120000);
    CHECK_EQ(std::string("Artist - Title"), menu.nowPlaying());
    odv::gfx::DrawList list;
    odv::gfx::SpriteBatch batch(list);
    menu.draw(batch);  // draws without the textures failing
}

// --- In-game leaderboard ---------------------------------------------------------------

#include "game/HudLeaderboard.h"

TEST_CASE("HUD leaderboard: the play climbs, five rows, first score stays on top") {
    game::HudLeaderboard board;
    std::vector<game::HudLeaderboard::Entry> scores;
    for (int i = 0; i < 8; ++i) scores.push_back({"p" + std::to_string(i), 8000 - i * 1000, 100, 0});
    board.setBoard(scores, "me");
    CHECK_EQ(size_t(8), board.playerIndex());
    CHECK_EQ(9, board.entries()[8].rank);
    // Below fifth: the first, the three just above the play, then the play.
    auto rows = board.visibleRows();
    CHECK_EQ(size_t(5), rows.size());
    CHECK_EQ(size_t(0), rows[0]);
    CHECK_EQ(size_t(5), rows[1]);
    CHECK_EQ(size_t(8), rows[4]);
    board.update(4500, 50, 0);  // passes 4000..1000
    CHECK_EQ(size_t(4), board.playerIndex());
    CHECK_EQ(5, board.entries()[4].rank);
    CHECK_EQ(6, board.entries()[5].rank);
    rows = board.visibleRows();
    CHECK_EQ(size_t(5), rows.size());
    CHECK_EQ(size_t(4), rows[4]);
    board.update(8000, 60, 0);  // ties the best score: takes first
    CHECK_EQ(size_t(0), board.playerIndex());
    CHECK_EQ(1, board.entries()[0].rank);
    board.restart();
    CHECK_EQ(size_t(8), board.playerIndex());
    CHECK_EQ(std::string("1,234,567"), game::groupThousands(1234567));
    CHECK_EQ(std::string("999"), game::groupThousands(999));
}

TEST_CASE("Settings: a double tap on a description cut short shows it whole, and again hides it") {
    gfx::SoftwareRenderer out(1280, 725);
    Skin sk(out);
    data::Settings s;
    ui::SettingsScene scene(s, sk.ui, {"Alpha", "Beta"});
    bool found = false;
    for (int section = 0; section < static_cast<int>(scene.sectionCount()) && !found; ++section) {
        scene.selectSection(section);
        for (size_t i = 0; i + 1 < scene.itemCount() && !found; ++i) {
            const float height = scene.itemY(i + 1) - scene.itemY(i);
            if (scene.itemY(i) - scene.scroll() > 600) break;  // only rows on screen
            const Vector2 p(ui::SettingsScene::kListX + 30, scene.itemY(i) - scene.scroll() + 60);
            auto tap = [&] {
                scene.touchDown(p);
                scene.touchUp(p);
                scene.update(0.1f);
            };
            tap();
            tap();
            const float expanded = scene.itemY(i + 1) - scene.itemY(i);
            if (expanded <= height) continue;
            found = true;
            tap();
            tap();
            CHECK_EQ(height, scene.itemY(i + 1) - scene.itemY(i));
        }
    }
    CHECK(found);
}
