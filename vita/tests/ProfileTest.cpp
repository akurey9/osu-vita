// osu!vita profiles: the profile store, per-profile statistics (weighted pp and accuracy), scores' pp
// field, the FTP server's portable helpers, the profile screen's requests and the picture thumbnail.

#include <cmath>
#include <string>
#include <vector>

#include "TestFramework.h"
#include "data/Profiles.h"
#include "gfx/Image.h"
#include "net/FtpUtil.h"
#include "ui/I18n.h"
#include "ui/ModMenuScene.h"
#include "ui/ProfileScene.h"
#include "skin/SkinTextureCache.h"
#include "ui/UiResources.h"
#include "utils/Json.h"

using namespace odv;

namespace {
data::ScoreInfo makeScore(const std::string& md5, int64_t score, std::optional<double> pp, int h300, int h100, int misses) {
    data::ScoreInfo s;
    s.beatmapMD5 = md5;
    s.score = score;
    s.pp = pp;
    s.hit300 = h300;
    s.hit100 = h100;
    s.misses = misses;
    s.mark = "A";
    return s;
}
} // namespace

TEST_CASE("Profiles: store, names, ids, active profile, JSON round trip") {
    data::ProfileStore store;
    REQUIRE(store.profiles().size() == 1u);
    CHECK_EQ(0, store.activeId());
    CHECK_EQ(std::string("Player"), store.active().name);
    CHECK_EQ(std::string("ux0:data/osudroid/scores.json"), data::ProfileStore::scoresPath(0));
    CHECK_EQ(std::string("ux0:data/osudroid/profiles/3/scores.json"), data::ProfileStore::scoresPath(3));

    CHECK_EQ(std::string("Player"), data::ProfileStore::cleanName("   "));
    CHECK_EQ(std::string("abc"), data::ProfileStore::cleanName("  abc \t"));
    CHECK_EQ(std::string(20, 'x'), data::ProfileStore::cleanName(std::string(30, 'x')));
    // Never cut inside a UTF-8 character: 19 ASCII + "é" (2 bytes) is 21 bytes -> the "é" goes.
    CHECK_EQ(std::string(19, 'a'), data::ProfileStore::cleanName(std::string(19, 'a') + "\xC3\xA9"));

    const auto a = store.add("Alice");
    const auto b = store.add("Bob");
    REQUIRE(a.has_value() && b.has_value());
    CHECK_EQ(1, *a);
    CHECK_EQ(2, *b);
    CHECK(store.setActive(*b));
    CHECK(!store.setActive(42));
    CHECK(store.rename(*a, "Alicia"));
    CHECK(store.setPicture(*a, "me.png"));
    CHECK(!store.setPicture(*a, "../x.png"));  // file names only
    CHECK(!store.setPicture(*a, "a/b.png"));
    CHECK_EQ(std::string("me.png"), store.find(*a)->picture);

    data::ProfileStore copy;
    copy.parse(store.serialize());
    REQUIRE(copy.profiles().size() == 3u);
    CHECK_EQ(*b, copy.activeId());
    CHECK_EQ(std::string("Alicia"), copy.find(*a)->name);
    CHECK_EQ(std::string("me.png"), copy.find(*a)->picture);

    // Removing: never the last one; removing the active one activates the first other.
    CHECK(copy.remove(*b));
    CHECK_EQ(0, copy.activeId());
    CHECK(copy.remove(0));
    CHECK_EQ(*a, copy.activeId());
    CHECK(!copy.remove(*a));
    // A new id is always above every existing one.
    CHECK_EQ(*a + 1, *copy.add("Carol"));

    // Damaged or odd files: duplicate ids dropped, bad pictures cleared, unknown active falls back.
    data::ProfileStore odd;
    odd.parse(R"({"active":9,"profiles":[{"id":4,"name":"x","picture":"../../evil"},{"id":4,"name":"dup"},{"name":"noid"}]})");
    REQUIRE(odd.profiles().size() == 1u);
    CHECK_EQ(4, odd.activeId());
    CHECK(odd.active().picture.empty());
    data::ProfileStore empty;
    empty.parse("{}");
    CHECK_EQ(1u, empty.profiles().size());
    CHECK_EQ(0, empty.activeId());
    data::ProfileStore broken;
    bool threw = false;
    try {
        broken.parse("{not json");
    } catch (const json::ParseError&) {
        threw = true;
    }
    CHECK(threw);
    for (int i = 0; i < 20; ++i) broken.add("p");
    CHECK_EQ(data::ProfileStore::kMaxProfiles, broken.profiles().size());
}

TEST_CASE("Profiles: weighted pp and accuracy, one score per beatmap") {
    const auto empty = data::computeProfileStats({});
    CHECK_EQ(0.0, empty.pp);
    CHECK_EQ(1.0, empty.accuracy);
    CHECK_EQ(0, empty.plays);

    std::vector<data::ScoreInfo> scores;
    scores.push_back(makeScore("a", 1000, 100.0, 100, 0, 0));  // 100%
    scores.push_back(makeScore("a", 2000, 50.0, 50, 50, 0));   // same beatmap, less pp: ignored for totals
    scores.push_back(makeScore("b", 500, 200.0, 60, 30, 10));
    scores.push_back(makeScore("c", 300, std::nullopt, 10, 0, 10));  // pp unknown: counts as 0
    const auto st = data::computeProfileStats(scores);
    CHECK_EQ(4, st.plays);
    CHECK_EQ(3, st.beatmaps);
    CHECK_EQ(3800, static_cast<int>(st.totalScore));
    // Best first: b (200), a (100), c (0).
    CHECK(std::abs(st.pp - (200.0 + 100.0 * 0.95)) < 1e-9);
    const double accB = (60 * 6.0 + 30 * 2.0) / (6.0 * 100), accA = 1.0, accC = 10 * 6.0 / (6.0 * 20);
    const double expected = (accB + accA * 0.95 + accC * 0.95 * 0.95) / (1 + 0.95 + 0.95 * 0.95);
    CHECK(std::abs(st.accuracy - expected) < 1e-6);
}

TEST_CASE("Scores: pp is stored under \"pp\" and read back; setPp") {
    data::ScoreInfo s = makeScore("m", 123, 87.654, 10, 1, 0);
    s.playerName = "x";
    const json::Value v = s.toJson();
    REQUIRE(v.get("pp") != nullptr);
    const data::ScoreInfo back = data::ScoreInfo::fromJson(v);
    REQUIRE(back.pp.has_value());
    CHECK(std::abs(*back.pp - 87.654) < 1e-3);
    data::ScoreInfo none = makeScore("m", 1, std::nullopt, 1, 0, 0);
    CHECK(none.toJson().get("pp") == nullptr);
    CHECK(!data::ScoreInfo::fromJson(none.toJson()).pp.has_value());

    data::ScoreDatabase db;
    const int64_t id = db.insertScore(none);
    CHECK(db.setPp(id, 12.5));
    CHECK(!db.setPp(id + 100, 1));
    REQUIRE(db.all().size() == 1u);
    CHECK(db.all()[0].pp.has_value());
    db.clear();
    CHECK_EQ(0u, db.size());
}

TEST_CASE("FTP helpers: commands, sandboxed paths, listing lines, PORT and PASV") {
    const auto c = net::parseFtpCommand("stor My Picture.png\r\n");
    CHECK_EQ(std::string("STOR"), c.verb);
    CHECK_EQ(std::string("My Picture.png"), c.arg);
    CHECK_EQ(std::string("PWD"), net::parseFtpCommand("PWD").verb);
    CHECK(net::parseFtpCommand("PWD").arg.empty());

    CHECK_EQ(std::string("/"), net::ftpResolve("/", ""));
    CHECK_EQ(std::string("/a.png"), net::ftpResolve("/", "a.png"));
    CHECK_EQ(std::string("/sub/a.png"), net::ftpResolve("/sub", "a.png"));
    CHECK_EQ(std::string("/a.png"), net::ftpResolve("/sub", "/a.png"));
    CHECK_EQ(std::string("/"), net::ftpResolve("/sub", ".."));
    CHECK_EQ(std::string("/"), net::ftpResolve("/", "../../.."));
    CHECK_EQ(std::string("/etc"), net::ftpResolve("/", "../../etc"));  // never above the shared folder
    CHECK_EQ(std::string("/x/y"), net::ftpResolve("/", "x\\.\\y"));
    CHECK_EQ(std::string("ux0:data/osudroid/Profile Pictures"), net::ftpRealPath("ux0:data/osudroid/Profile Pictures/", "/"));
    CHECK_EQ(std::string("ux0:data/osudroid/Profile Pictures/a.png"),
             net::ftpRealPath("ux0:data/osudroid/Profile Pictures/", "/a.png"));

    CHECK_EQ(std::string("-rw-rw-rw- 1 vita vita 1234 Nov 05 09:07 a b.png\r\n"), net::ftpListLine("a b.png", false, 1234, 2026, 11, 5, 9, 7));
    CHECK_EQ(0u, net::ftpListLine("dir", true, 0, 2026, 1, 1, 0, 0).find("drwx"));

    uint32_t ip = 0;
    uint16_t port = 0;
    CHECK(net::parseFtpPortArgument("192,168,1,20,4,210", ip, port));
    CHECK_EQ(0xC0A80114u, ip);
    CHECK_EQ(1234, static_cast<int>(port));
    CHECK(!net::parseFtpPortArgument("192,168,1,20,4", ip, port));
    CHECK(!net::parseFtpPortArgument("300,1,1,1,1,1", ip, port));
    CHECK(!net::parseFtpPortArgument("1,1,1,1,0,0", ip, port));
    CHECK_EQ(std::string("227 Entering Passive Mode (192,168,1,20,4,210)\r\n"), net::ftpPasvReply(0xC0A80114u, 1234));
}

TEST_CASE("Profile screen: selection, buttons, delete confirmation, picker and thumbnails") {
    ui::UiResources uiRes;  // logic only: nothing is drawn
    ui::ProfileScene scene(uiRes);
    std::vector<ui::ProfileScene::ProfileView> views(3);
    for (int i = 0; i < 3; ++i) {
        views[static_cast<size_t>(i)].id = i * 10;
        views[static_cast<size_t>(i)].name = "P" + std::to_string(i);
    }
    views[1].active = true;
    scene.setProfiles(views);
    CHECK_EQ(10, scene.selectedId());  // the active profile is shown first

    using B = ui::ProfileScene::Button;
    using K = ui::ProfileScene::Request::Kind;
    scene.press(B::Down);
    CHECK_EQ(20, scene.selectedId());
    scene.press(B::Down);  // stays on the last
    CHECK_EQ(20, scene.selectedId());
    scene.press(B::Confirm);
    scene.press(B::Rename);
    auto reqs = scene.takeRequests();
    REQUIRE(reqs.size() == 2u);
    CHECK(reqs[0].kind == K::Activate);
    CHECK_EQ(20, reqs[0].profileId);
    CHECK(reqs[1].kind == K::Rename);

    // Delete needs a second press within 3 s.
    scene.press(B::Delete);
    CHECK(scene.takeRequests().empty());
    scene.update(3.5f);
    scene.press(B::Delete);
    CHECK(scene.takeRequests().empty());
    scene.update(1.f);
    scene.press(B::Delete);
    reqs = scene.takeRequests();
    REQUIRE(reqs.size() == 1u);
    CHECK(reqs[0].kind == K::Delete);
    CHECK_EQ(20, reqs[0].profileId);

    // The list keeps the selection by id when it is refreshed.
    views[1].active = false;
    views[2].active = true;
    scene.setProfiles(views);
    CHECK_EQ(20, scene.selectedId());

    // Touch: a profile card, then the "New profile" card, then an action button.
    const auto card0 = scene.profileCard(0);
    scene.touchDown(Vector2(card0.x + 20, card0.y + 20));
    scene.touchUp(Vector2(card0.x + 20, card0.y + 20));
    CHECK_EQ(0, scene.selectedId());
    const auto newCard = scene.profileCard(3);
    scene.touchDown(Vector2(newCard.x + 20, newCard.y + 20));
    scene.touchUp(Vector2(newCard.x + 20, newCard.y + 20));
    const auto pic = scene.actionButton(2);
    scene.touchDown(Vector2(pic.x + 5, pic.y + 5));
    scene.touchUp(Vector2(pic.x + 5, pic.y + 5));
    reqs = scene.takeRequests();
    REQUIRE(reqs.size() == 2u);
    CHECK(reqs[0].kind == K::New);
    CHECK(reqs[1].kind == K::OpenPicker);
    CHECK_EQ(0, reqs[1].profileId);

    // The picker: thumbnails asked once for the visible cells, picking, removing, closing.
    std::vector<ui::ProfileScene::PictureView> pics;
    for (int i = 0; i < 23; ++i) pics.push_back({"ux0:p/" + std::to_string(i) + ".png", std::to_string(i) + ".png", i > 20, {}});
    scene.setPictures(pics);
    CHECK(scene.pickerOpen());
    const auto asked = scene.takeThumbnailRequests();
    CHECK(!asked.empty());
    CHECK(asked.size() < pics.size());  // only what is near the screen
    CHECK(scene.takeThumbnailRequests().empty());
    gfx::TextureRegion r;
    r.texture = 5;
    r.width = r.height = 200;
    scene.setPictureThumbnail(0, r);
    CHECK(scene.pictures()[0].thumbnail.valid());
    scene.press(B::Right);
    scene.press(B::Down);
    scene.press(B::Confirm);  // index 1 + 5 columns = 6
    reqs = scene.takeRequests();
    REQUIRE(reqs.size() == 1u);
    CHECK(reqs[0].kind == K::SetPicture);
    CHECK_EQ(std::string("ux0:p/6.png"), reqs[0].path);
    const auto cell = scene.pictureCell(2);
    scene.touchDown(Vector2(cell.x + 50, cell.y + 50));
    scene.touchUp(Vector2(cell.x + 50, cell.y + 50));
    reqs = scene.takeRequests();
    REQUIRE(reqs.size() == 1u);
    CHECK_EQ(std::string("ux0:p/2.png"), reqs[0].path);
    const auto rm = scene.pickerRemoveButton();
    scene.touchDown(Vector2(rm.x + 5, rm.y + 5));
    scene.touchUp(Vector2(rm.x + 5, rm.y + 5));
    reqs = scene.takeRequests();
    REQUIRE(reqs.size() == 1u);
    CHECK(reqs[0].kind == K::RemovePicture);
    scene.press(B::Back);
    CHECK(!scene.pickerOpen());
    CHECK(!scene.takeBackRequest());  // Circle closed the picker only
    scene.press(B::Back);
    CHECK(scene.takeBackRequest());
}

TEST_CASE("Images: square thumbnails crop the centre and shrink") {
    gfx::Image wide;
    wide.width = 40;
    wide.height = 20;
    wide.rgba.assign(40 * 20 * 4, 0);
    for (int y = 0; y < 20; ++y)
        for (int x = 10; x < 30; ++x) wide.rgba[(static_cast<size_t>(y) * 40 + x) * 4] = 255;  // the centre square is red
    const gfx::Image sq = gfx::squareThumbnail(wide, 64);
    CHECK_EQ(20, sq.width);
    CHECK_EQ(20, sq.height);
    bool allRed = true;
    for (size_t i = 0; i < sq.rgba.size(); i += 4) allRed = allRed && sq.rgba[i] == 255;
    CHECK(allRed);
    const gfx::Image small = gfx::squareThumbnail(wide, 8);
    CHECK_EQ(8, small.width);
    CHECK_EQ(8, small.height);
    CHECK_EQ(0, gfx::squareThumbnail(gfx::Image{}, 8).width);
}

TEST_CASE("Images: area downscale weights colour by alpha and handles fractional scales") {
    // An opaque red pixel next to a transparent black one: the average is red at half alpha, not dark red.
    gfx::Image img;
    img.width = 2;
    img.height = 1;
    img.rgba = {255, 0, 0, 255, 0, 0, 0, 0};
    const gfx::Image one = gfx::downscaleToFit(img, 1, 1);
    REQUIRE(one.width == 1 && one.height == 1);
    CHECK_EQ(255, static_cast<int>(one.rgba[0]));
    CHECK_EQ(0, static_cast<int>(one.rgba[1]));
    CHECK(std::abs(static_cast<int>(one.rgba[3]) - 128) <= 1);
    // 4 -> 3 columns (0.75): a 0/255 ramp gives the exact area averages.
    gfx::Image ramp;
    ramp.width = 4;
    ramp.height = 1;
    ramp.rgba = {0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    const gfx::Image r3 = gfx::downscaleToFit(ramp, 3, 1);
    REQUIRE(r3.width == 3);
    CHECK_EQ(0, static_cast<int>(r3.rgba[0]));                          // [0, 1.33): black
    CHECK(std::abs(static_cast<int>(r3.rgba[4]) - 128) <= 1);           // [1.33, 2.67): half and half
    CHECK_EQ(255, static_cast<int>(r3.rgba[8]));                        // [2.67, 4): white
    CHECK_EQ(255, static_cast<int>(r3.rgba[11]));
}

TEST_CASE("Images: alpha bleeding colours transparent edge pixels without showing them") {
    gfx::Image img;
    img.width = 3;
    img.height = 1;
    img.rgba = {0, 0, 0, 0, 200, 100, 50, 255, 0, 0, 0, 0};
    gfx::bleedTransparentEdges(img);
    CHECK_EQ(200, static_cast<int>(img.rgba[0]));
    CHECK_EQ(100, static_cast<int>(img.rgba[1]));
    CHECK_EQ(0, static_cast<int>(img.rgba[3]));  // still invisible
    CHECK_EQ(200, static_cast<int>(img.rgba[8]));
    CHECK_EQ(255, static_cast<int>(img.rgba[7]));
    gfx::Image clear;
    clear.width = clear.height = 2;
    clear.rgba.assign(16, 0);
    gfx::bleedTransparentEdges(clear);  // nothing visible: nothing to spread
    for (uint8_t c : clear.rgba) CHECK_EQ(0, static_cast<int>(c));
}

TEST_CASE("Mod menu customization: Custom Speed, Difficulty Adjust and Flashlight settings") {
    ModSet mods;
    skin::SkinTextureCache tex;
    ui::UiResources uiRes;
    ui::ModMenuScene menu(mods, tex, uiRes);
    using S = ui::ModMenuScene::Setting;
    CHECK(!menu.canCustomize());
    menu.toggle(ModId::CustomSpeed);
    REQUIRE(mods.has(ModId::CustomSpeed));
    CHECK(menu.canCustomize());
    menu.adjustSetting(S::Speed, 5);
    CHECK(std::abs(mods.find(ModId::CustomSpeed)->trackRateMultiplier - 1.25f) < 1e-4f);
    CHECK_EQ(std::string("1.25x"), menu.settingValue(S::Speed));
    menu.adjustSetting(S::Speed, 100);  // clamped
    CHECK(std::abs(mods.find(ModId::CustomSpeed)->trackRateMultiplier - 2.f) < 1e-4f);
    CHECK(std::abs(mods.rate() - 2.f) < 1e-4f);

    menu.toggle(ModId::DifficultyAdjust);
    REQUIRE(mods.has(ModId::DifficultyAdjust));
    CHECK_EQ(std::string("Default"), menu.settingValue(S::Ar));
    menu.toggleSetting(S::Ar);  // overridden, starting from the beatmap's (5 without one)
    CHECK_EQ(std::string("5.0"), menu.settingValue(S::Ar));
    menu.adjustSetting(S::Ar, 30);
    CHECK_EQ(std::string("8.0"), menu.settingValue(S::Ar));
    REQUIRE(mods.find(ModId::DifficultyAdjust)->ar.has_value());
    CHECK(std::abs(*mods.find(ModId::DifficultyAdjust)->ar - 8.f) < 1e-4f);
    menu.toggleSetting(S::Ar);
    CHECK(!mods.find(ModId::DifficultyAdjust)->ar.has_value());

    menu.toggle(ModId::Flashlight);
    REQUIRE(mods.has(ModId::Flashlight));
    menu.adjustSetting(S::FlashlightSize, 3);
    CHECK(std::abs(mods.find(ModId::Flashlight)->sizeMultiplier - 1.3f) < 1e-4f);
    menu.toggleSetting(S::FlashlightCombo);
    CHECK(!mods.find(ModId::Flashlight)->comboBasedSize);
    const auto rows = menu.settings();
    CHECK_EQ(7u, rows.size());
    menu.openCustomize();
    CHECK(menu.customizeOpen());
    menu.press(ui::ModMenuScene::Button::Back);
    CHECK(!menu.customizeOpen());
    CHECK(menu.takeModsChanged());
}

TEST_CASE("Languages: tables replace English text, missing entries and English stay as they are") {
    using namespace odv::i18n;
    CHECK_EQ(19u, languages().size());
    CHECK_EQ(0, languageIndex("en"));
    CHECK_EQ(0, languageIndex("xx"));
    CHECK_EQ(std::string("es"), std::string(languages()[static_cast<size_t>(languageIndex("es"))].code));
    setTable("es", R"({"Settings": "Ajustes", "{cross} Use": "{cross} Usar"})");
    CHECK_EQ(std::string("es"), currentLanguage());
    CHECK_EQ(std::string("Ajustes"), tr("Settings"));
    CHECK_EQ(std::string("{cross} Usar"), tr("{cross} Use"));
    CHECK_EQ(std::string("Untranslated"), tr("Untranslated"));
    setTable("es", "{not json");
    CHECK_EQ(std::string("Settings"), tr("Settings"));
    setLanguage("en", nullptr);
    CHECK_EQ(std::string("en"), currentLanguage());
    CHECK_EQ(std::string("Settings"), tr("Settings"));
}
