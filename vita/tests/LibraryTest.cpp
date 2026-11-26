// : .osz import (against an archive written by Python's zipfile), the
// beatmap library scan and JSON store, and the score database.

#include <filesystem>
#include <fstream>

#include "TestFramework.h"
#include "content/BeatmapImporter.h"
#include "content/ZipArchive.h"
#include "data/BeatmapLibrary.h"
#include "data/ScoreDatabase.h"
#include "mods/ModSettings.h"
#include "platform/host/HostFileSystem.h"

using namespace odv;

namespace {

const char* kFixture = "123 Test Artist - Test Title [no video].osz";

std::vector<uint8_t> fixtureBytes() {
    std::ifstream in(odvtest::resourceDir() + "/../../../vita/tests/fixtures/osz/" + kFixture, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct TempRoot {
    std::string root;
    HostFileSystem fs;
    explicit TempRoot(const char* name) : root((std::filesystem::temp_directory_path() / name).string()), fs(root) {
        std::filesystem::remove_all(root);
        fs.ensureLayout();
    }
    ~TempRoot() { std::filesystem::remove_all(root); }
};

} // namespace

TEST_CASE("Import: folder names, extraction, unsafe entries and archive cleanup") {
    CHECK_EQ(std::string("123 Test Artist - Test Title"), content::beatmapsetFolderName(kFixture));
    CHECK_EQ(std::string("Song [No Video] x"), content::beatmapsetFolderName("Song [No Video] x.osz"));
    CHECK_EQ(std::string("Song"), content::beatmapsetFolderName("Song [NO VIDEO].osz"));
    CHECK(content::safeEntryPath("../evil.txt").empty());
    CHECK(content::safeEntryPath("a/../../b").empty());
    CHECK(content::safeEntryPath("/abs").empty());
    CHECK(content::safeEntryPath("C:x").empty());
    CHECK_EQ(std::string("sub/bg.jpg"), content::safeEntryPath("sub\\bg.jpg"));

    TempRoot t("odv_import_test");
    const std::vector<uint8_t> osz = fixtureBytes();
    REQUIRE(!osz.empty());
    const std::string archive = std::string(paths::kImport) + kFixture;
    REQUIRE(writeWholeFile(t.fs, archive.c_str(), osz) == Status::Ok);

    const auto found = content::findBeatmapArchives(t.fs, {paths::kImport, paths::kSongs});
    REQUIRE(found.size() == size_t(1));
    CHECK_EQ(archive, found[0]);

    const content::ImportResult r = content::importBeatmapset(t.fs, archive, paths::kSongs);
    CHECK(r.ok);
    CHECK_EQ(std::string("123 Test Artist - Test Title"), r.folder);
    CHECK_EQ(4, r.filesWritten);  // two .osu, audio.mp3 (stored), sub/bg.jpg; the directory entry is not a file
    CHECK_EQ(1, r.entriesSkipped);  // ../evil.txt
    const std::string set = std::string(paths::kSongs) + r.folder + "/";
    auto audio = readWholeFile(t.fs, (set + "audio.mp3").c_str());
    REQUIRE(audio.has_value());
    CHECK_EQ(size_t(2048), audio->size());
    CHECK_EQ(uint8_t(255), (*audio)[255]);
    CHECK(t.fs.exists((set + "sub/bg.jpg").c_str()));
    CHECK(!t.fs.exists("ux0:data/osudroid/Songs/evil.txt"));
    CHECK(!t.fs.exists("ux0:data/osudroid/evil.txt"));
    CHECK(!t.fs.exists(archive.c_str()));  // DELETE_OSZ

    // A file that is not a ZIP is renamed to .badzip and leaves no folder.
    const std::string bad = std::string(paths::kImport) + "broken.osz";
    REQUIRE(writeWholeFile(t.fs, bad.c_str(), std::vector<uint8_t>(100, 7)) == Status::Ok);
    const content::ImportResult b = content::importBeatmapset(t.fs, bad, paths::kSongs);
    CHECK(!b.ok);
    CHECK(t.fs.exists("ux0:data/osudroid/import/broken.osz.badzip"));
    CHECK(!t.fs.exists("ux0:data/osudroid/Songs/broken"));
}

TEST_CASE("Library: scan, BeatmapInfo fields, sets, JSON round trip and difficulty") {
    TempRoot t("odv_library_test");
    const std::string archive = std::string(paths::kImport) + kFixture;
    REQUIRE(writeWholeFile(t.fs, archive.c_str(), fixtureBytes()) == Status::Ok);
    REQUIRE(content::importBeatmapset(t.fs, archive, paths::kSongs).ok);

    data::BeatmapLibrary lib(paths::kSongs, [&t](const std::string& p) { return t.fs.resolve(p.c_str()); });
    CHECK_EQ(2, lib.scan(t.fs, 1700000000000LL));
    CHECK_EQ(0, lib.scan(t.fs, 1700000000001LL));  // already imported
    REQUIRE(lib.beatmaps().size() == size_t(2));

    const data::BeatmapInfo* hard = nullptr;
    for (const auto& b : lib.beatmaps())
        if (b.version == "Hard") hard = &b;
    REQUIRE(hard != nullptr);
    CHECK_EQ(std::string("Test Artist - Test Title (Someone) [Hard].osu"), hard->filename);
    CHECK_EQ(std::string("123 Test Artist - Test Title"), hard->setDirectory);
    CHECK_EQ(32, static_cast<int>(hard->md5.size()));
    CHECK(hard->id.has_value() && *hard->id == 42);
    CHECK(hard->setId.has_value() && *hard->setId == 123);
    CHECK(hard->backgroundFilename.has_value() && *hard->backgroundFilename == "sub/bg.jpg");
    CHECK_EQ(std::string("audio.mp3"), hard->audioFilename);
    CHECK_NEAR(9.f, hard->approachRate, 1e-6f);
    CHECK_NEAR(7.f, hard->overallDifficulty, 1e-6f);
    CHECK_EQ(1234, hard->previewTime);
    CHECK_EQ(3, hard->hitCircleCount);
    CHECK_EQ(1, hard->sliderCount);
    CHECK_EQ(1, hard->spinnerCount);
    CHECK_EQ(6, hard->maxCombo);  // 3 circles + spinner + slider head and tail
    CHECK_EQ(int64_t(21000), hard->length);
    // 120 BPM for 20 s, 240 BPM for the last second: min 120, max 240, most common 120.
    CHECK_NEAR(120.f, hard->bpmMin, 1e-4f);
    CHECK_NEAR(240.f, hard->bpmMax, 1e-4f);
    CHECK_NEAR(120.f, hard->mostCommonBPM, 1e-4f);
    CHECK(hard->needsDifficultyCalculation());
    CHECK_EQ(std::string("123 Test Artist - Test Title"), hard->fullBeatmapsetName());
    CHECK_EQ(std::string("Test Artist - Test Title (Someone) [Hard]"), hard->fullBeatmapName());
    CHECK_EQ(int64_t(1700000000000LL), hard->dateImported);

    const auto sets = lib.sets();
    REQUIRE(sets.size() == size_t(1));
    CHECK_EQ(size_t(2), sets[0].beatmaps.size());
    CHECK(lib.findByMd5(hard->md5) == hard);

    // Difficulty on demand: both ratings set and positive.
    data::BeatmapInfo copy = *hard;
    CHECK(lib.calculateDifficulty(copy));
    REQUIRE(copy.droidStarRating.has_value());
    REQUIRE(copy.standardStarRating.has_value());
    CHECK(*copy.droidStarRating > 0);
    CHECK(*copy.standardStarRating > 0);
    CHECK_EQ(hard->setDirectory, copy.setDirectory);

    // JSON round trip.
    REQUIRE(lib.save(t.fs, paths::kLibrary));
    data::BeatmapLibrary back(paths::kSongs);
    REQUIRE(back.load(t.fs, paths::kLibrary));
    REQUIRE(back.beatmaps().size() == size_t(2));
    const data::BeatmapInfo* h2 = back.findByMd5(hard->md5);
    REQUIRE(h2 != nullptr);
    CHECK_EQ(hard->title, h2->title);
    CHECK_EQ(hard->filename, h2->filename);
    CHECK(h2->backgroundFilename == hard->backgroundFilename);
    CHECK_NEAR(hard->mostCommonBPM, h2->mostCommonBPM, 0.f);
    CHECK(!h2->droidStarRating.has_value());
    CHECK_EQ(hard->maxCombo, h2->maxCombo);

    // A removed folder leaves the library on the next scan.
    t.fs.remove("ux0:data/osudroid/Songs/123 Test Artist - Test Title");
    CHECK_EQ(0, lib.scan(t.fs, 0));
    CHECK(lib.beatmaps().empty());
}

TEST_CASE("Scores: JSON keys, leaderboard by effective score, replay names, persistence") {
    // fun ScoreInfo(json): the keys upstream reads.
    const json::Value v = json::parse(
        R"({"beatmapMD5":"abc","replayfile":"/sdcard/osu!droid/Scores/x.odr","playername":"me","mods":"[]","score":1000,)"
        R"("combo":50,"mark":"A","h300k":1,"h300":40,"h100k":0,"h100":5,"h50":1,"misses":2,"time":1700000000000,)"
        R"("sliderHeadHits":3,"sliderTickHits":-1})");
    const data::ScoreInfo s = data::ScoreInfo::fromJson(v);
    CHECK_EQ(std::string("x.odr"), s.replayFilename);  // FilenameUtils.getName
    CHECK_EQ(int64_t(0), s.id);
    CHECK(s.sliderHeadHits.has_value() && *s.sliderHeadHits == 3);
    CHECK(!s.sliderTickHits.has_value());
    CHECK(!s.sliderEndHits.has_value());
    CHECK_NEAR((40 * 6.f + 5 * 2.f + 1) / (6.f * 48), s.accuracy(), 1e-7f);
    const data::ScoreInfo again = data::ScoreInfo::fromJson(json::parse(json::write(s.toJson())));
    CHECK_EQ(s.score, again.score);
    CHECK_EQ(s.mark, again.mark);
    CHECK(!again.sliderTickHits.has_value());
    bool threw = false;
    try {
        data::ScoreInfo::fromJson(json::parse(R"({"beatmapMD5":"abc"})"));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);

    // Effective score: Hidden's 1.06 multiplier puts 1000 (HD) above 1050 (no mod).
    BeatmapDifficulty difficulty;
    data::ScoreDatabase db;
    data::ScoreInfo nomod = s, hidden = s;
    nomod.score = 1050;
    nomod.mods = mod_settings::serialize(ModSet{}, false);
    nomod.mark = "S";
    hidden.score = 1000;
    hidden.mods = mod_settings::serialize(ModSet{ModId::Hidden}, false);
    hidden.mark = "SH";
    CHECK_EQ(int64_t(1060), hidden.effectiveScore(difficulty));
    CHECK_EQ(int64_t(1), db.insertScore(nomod));
    CHECK_EQ(int64_t(2), db.insertScore(hidden));
    const auto board = db.leaderboard("abc", difficulty);
    REQUIRE(board.size() == size_t(2));
    CHECK_EQ(std::string("SH"), board[0].mark);
    CHECK(db.bestMark("abc", difficulty) == std::optional<std::string>("SH"));
    CHECK(db.leaderboard("other", difficulty).empty());

    // GameScene's replay name: md5(filename + time) + first three digits of the time.
    CHECK_EQ(std::string("718174f12cd2227ca40ee54d21586e28170.odr"), data::replayFilenameFor("map.osu", 1700000000123LL));

    TempRoot t("odv_scores_test");
    REQUIRE(db.save(t.fs, paths::kScores));
    data::ScoreDatabase loaded;
    REQUIRE(loaded.load(t.fs, paths::kScores));
    CHECK_EQ(size_t(2), loaded.size());
    CHECK_EQ(int64_t(3), loaded.insertScore(s));  // ids continue after the stored maximum
    CHECK(loaded.deleteScore(1));
    CHECK(!loaded.deleteScore(1));
}
