// The beatmap downloader's portable parts: URLs, the HTTP/1.1 response parser, the mirrors' requests and
// responses, and the listing scene's requests. (The Vita's HTTPS transport needs hardware and a network.)

#include <string>
#include <vector>

#include "TestFramework.h"
#include "gfx/SoftwareRenderer.h"
#include "net/BeatmapMirror.h"
#include "net/Http.h"
#include "ui/BeatmapListingScene.h"
#include "ui/UiResources.h"

using namespace odv;

TEST_CASE("Net: URL parsing, redirects and encoding") {
    auto u = net::Url::parse("https://osu.direct/api/v2/search?query=a%20b");
    REQUIRE(u.has_value());
    CHECK_EQ(std::string("osu.direct"), u->host);
    CHECK_EQ(443, u->port);
    CHECK_EQ(std::string("/api/v2/search?query=a%20b"), u->target);
    auto p = net::Url::parse("http://Example.com:8080");
    REQUIRE(p.has_value());
    CHECK_EQ(std::string("example.com"), p->host);
    CHECK_EQ(8080, p->port);
    CHECK_EQ(std::string("/"), p->target);
    CHECK(!net::Url::parse("ftp://x").has_value());
    CHECK(!net::Url::parse("no scheme").has_value());
    CHECK_EQ(std::string("https://cdn.example/d/1.osz"), u->resolve("https://cdn.example/d/1.osz")->toString());
    CHECK_EQ(std::string("https://osu.direct/files/x"), u->resolve("/files/x")->toString());
    CHECK_EQ(std::string("https://osu.direct/api/v2/other"), u->resolve("other")->toString());
    CHECK_EQ(std::string("a%20b%26c%3D%E2%98%85"), net::urlEncode("a b&c=\xE2\x98\x85"));
    CHECK_EQ(std::string("?x=1&q=hi%20there"), net::queryString({{"x", "1"}, {"q", "hi there"}}));
    const std::string req = net::buildGetRequest(*u, {{"User-Agent", "UA"}});
    CHECK(req.rfind("GET /api/v2/search?query=a%20b HTTP/1.1\r\nHost: osu.direct\r\n", 0) == 0);
    CHECK(req.find("User-Agent: UA\r\n") != std::string::npos);
    CHECK(req.size() >= 4 && req.compare(req.size() - 4, 4, "\r\n\r\n") == 0);
}

TEST_CASE("Net: response parser with Content-Length, chunked bodies split anywhere, and redirects") {
    auto feedInPieces = [](net::ResponseParser& p, const std::string& s, size_t piece) {
        for (size_t i = 0; i < s.size(); i += piece) {
            const size_t n = std::min(piece, s.size() - i);
            if (!p.feed(reinterpret_cast<const uint8_t*>(s.data() + i), n)) return false;
        }
        return true;
    };
    for (size_t piece : {size_t(1), size_t(3), size_t(7), size_t(1000)}) {
        std::string body;
        net::ResponseParser p([&](const uint8_t* d, size_t n) {
            body.append(reinterpret_cast<const char*>(d), n);
            return true;
        });
        CHECK(feedInPieces(p, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nX-A: b\r\n\r\nhelloEXTRA", piece));
        CHECK(p.complete());
        CHECK_EQ(200, p.status());
        CHECK_EQ(std::string("hello"), body);
        CHECK(p.header("x-a") == std::optional<std::string>("b"));
    }
    for (size_t piece : {size_t(1), size_t(2), size_t(5), size_t(1000)}) {
        std::string body;
        net::ResponseParser p([&](const uint8_t* d, size_t n) {
            body.append(reinterpret_cast<const char*>(d), n);
            return true;
        });
        CHECK(feedInPieces(p, "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                              "4\r\nWiki\r\n5;ext=1\r\npedia\r\nE\r\n in\r\n\r\nchunks.\r\n0\r\nTrailer: x\r\n\r\n", piece));
        CHECK(p.complete());
        CHECK_EQ(std::string("Wikipedia in\r\n\r\nchunks."), body);
    }
    {
        net::ResponseParser p(nullptr);
        CHECK(p.feed(reinterpret_cast<const uint8_t*>("HTTP/1.1 302 Found\r\nLocation: /next\r\nContent-Length: 0\r\n\r\n"), 59));
        CHECK_EQ(302, p.status());
        CHECK(p.header("location") == std::optional<std::string>("/next"));
        CHECK(p.complete());
    }
    {
        // No length: the body runs to the end of the connection.
        std::string body;
        net::ResponseParser p([&](const uint8_t* d, size_t n) {
            body.append(reinterpret_cast<const char*>(d), n);
            return true;
        });
        const std::string s = "HTTP/1.0 200 OK\r\n\r\nall of it";
        CHECK(p.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
        CHECK(!p.complete());
        p.finishAtEof();
        CHECK(p.complete());
        CHECK_EQ(std::string("all of it"), body);
    }
    {
        net::ResponseParser p(nullptr);
        const std::string s = "garbage\r\n";
        CHECK(!p.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
    }
}

namespace {
const char* kSearchJson = R"([
 {"id": 1234, "title": "Song", "title_unicode": null, "artist": "Artist", "artist_unicode": "アーティスト",
  "creator": "Mapper", "ranked": 1, "video": true, "covers": {"card": "https://assets.example/card.jpg"},
  "beatmaps": [
   {"id": 2, "mode_int": 0, "version": "Hard", "difficulty_rating": 4.5, "ar": 8, "cs": 4, "drain": 6, "accuracy": 7,
    "bpm": 180, "hit_length": 95, "count_circles": 300, "count_sliders": 120, "count_spinners": 1},
   {"id": 3, "mode_int": 1, "version": "Taiko", "difficulty_rating": 3, "ar": 5, "cs": 5, "drain": 5, "accuracy": 5,
    "bpm": 180, "hit_length": 95, "count_circles": 1, "count_sliders": 0, "count_spinners": 0},
   {"id": 4, "mode_int": 0, "version": "Easy", "difficulty_rating": 1.5, "ar": 3, "cs": 3, "drain": 3, "accuracy": 3,
    "bpm": 180, "hit_length": 95, "count_circles": 100, "count_sliders": 40, "count_spinners": 1}
  ]},
 {"id": 99, "title": "Taiko only", "artist": "X", "creator": "Y", "ranked": -2, "video": false,
  "beatmaps": [{"id": 5, "mode_int": 1, "version": "Oni", "difficulty_rating": 5, "ar": 5, "cs": 5, "drain": 5,
   "accuracy": 5, "bpm": 100, "hit_length": 60, "count_circles": 1, "count_sliders": 0, "count_spinners": 0}]},
 {"broken": true}
])";
}

TEST_CASE("Net: mirror search URLs, response parsing, download names") {
    net::SearchQuery q;
    q.query = "freedom dive";
    q.status = net::RankedStatus::Ranked;
    CHECK_EQ(std::string("https://osu.direct/api/v2/search?sort=ranked_date%3Adesc&status=1&mode=0&query=freedom%20dive"
                         "&offset=0&amount=50"),
             net::searchUrl(net::Mirror::OsuDirect, q));
    q.status.reset();
    q.sort = net::SortType::DifficultyRating;
    q.descending = false;
    q.offset = 50;
    CHECK_EQ(std::string("https://catboy.best/api/v2/search?sort=beatmaps.difficulty_rating%3Aasc&mode=0&query=freedom%20dive"
                         "&limit=50&offset=50"),
             net::searchUrl(net::Mirror::Catboy, q));
    CHECK_EQ(std::string("https://osu.direct/api/d/1234?noVideo=1"), net::downloadUrl(net::Mirror::OsuDirect, 1234, false));
    CHECK_EQ(std::string("https://osu.direct/api/d/1234"), net::downloadUrl(net::Mirror::OsuDirect, 1234, true));
    CHECK_EQ(std::string("https://catboy.best/d/1234"), net::downloadUrl(net::Mirror::Catboy, 1234, false));
    CHECK_EQ(std::string("https://catboy.best/preview/audio/2"), net::previewUrl(net::Mirror::Catboy, 2));

    const auto sets = net::parseSearchResponse(net::Mirror::OsuDirect, kSearchJson);
    REQUIRE(sets.size() == size_t(1));  // the taiko-only set and the broken one are dropped
    const net::BeatmapSetModel& s = sets[0];
    CHECK_EQ(int64_t(1234), s.id);
    CHECK_EQ(std::string("Song"), s.titleUnicode);  // null falls back to the title
    CHECK(s.status == net::RankedStatus::Ranked);
    CHECK(s.hasVideo);
    CHECK_EQ(std::string("https://assets.example/card.jpg"), s.thumbnail);
    REQUIRE(s.beatmaps.size() == size_t(2));
    CHECK_EQ(std::string("Easy"), s.beatmaps[0].version);  // by star rating
    CHECK_EQ(300, s.beatmaps[1].circleCount);
    const auto catboy = net::parseSearchResponse(net::Mirror::Catboy, kSearchJson);
    REQUIRE(catboy.size() == size_t(1));
    CHECK_EQ(std::string("https://assets.ppy.sh/beatmaps/1234/covers/card.jpg"), catboy[0].thumbnail);

    net::BeatmapSetModel named;
    named.id = 7;
    named.artist = "A/B";
    named.title = "Why? <Live>";
    CHECK_EQ(std::string("7 A_B - Why_ _Live_ [no video].osz"), net::downloadFilename(named, true));
    bool threw = false;
    try {
        net::parseSearchResponse(net::Mirror::OsuDirect, "{\"error\": 1}");
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

TEST_CASE("Beatmap listing: search, results, paging, mirror and filters, preview, download, cancel") {
    gfx::SoftwareRenderer out(1280, 725);
    ui::UiResources ui;  // no fonts needed for the logic below
    ui::BeatmapListingScene scene(ui);
    auto first = scene.takeSearchRequest();
    REQUIRE(first.has_value());  // the listing opens with a search
    CHECK(!first->append);
    CHECK(first->query.sort == net::SortType::RankedDate);
    CHECK(scene.loading());

    auto sets = net::parseSearchResponse(net::Mirror::OsuDirect, kSearchJson);
    std::vector<net::BeatmapSetModel> page;
    for (int i = 0; i < 30; ++i) {
        net::BeatmapSetModel s = sets[0];
        s.id = 1000 + i;
        page.push_back(s);
    }
    scene.setResults(first->generation - 1, page, false);  // an older search is ignored
    CHECK(scene.results().empty());
    scene.setResults(first->generation, page, false);
    CHECK_EQ(size_t(30), scene.results().size());
    CHECK_EQ(0, scene.selected());
    CHECK(!scene.loading());

    // Scrolling to the end asks for the next page with the next offset.
    for (int i = 0; i < 40; ++i) scene.press(ui::BeatmapListingScene::Button::Down);
    scene.update(0.016f);
    auto next = scene.takeSearchRequest();
    REQUIRE(next.has_value());
    CHECK(next->append);
    CHECK_EQ(50, next->query.offset);
    scene.setResults(next->generation, {page.front()}, true);  // a repeat is not added twice
    CHECK_EQ(size_t(30), scene.results().size());

    // The mirror, sort and status buttons start a new search.
    scene.press(ui::BeatmapListingScene::Button::Mirror);
    auto byMirror = scene.takeSearchRequest();
    REQUIRE(byMirror.has_value());
    CHECK(byMirror->mirror == net::Mirror::Catboy);
    CHECK(scene.results().empty());
    scene.press(ui::BeatmapListingScene::Button::Status);
    auto byStatus = scene.takeSearchRequest();
    REQUIRE(byStatus.has_value());
    CHECK(byStatus->query.status == std::optional<net::RankedStatus>(net::RankedStatus::Ranked));
    scene.setQuery("camellia");
    auto byQuery = scene.takeSearchRequest();
    REQUIRE(byQuery.has_value());
    CHECK_EQ(std::string("camellia"), byQuery->query.query);
    scene.setSearchError(byQuery->generation, "Not connected to a network");
    CHECK(!scene.loading());

    scene.press(ui::BeatmapListingScene::Button::Mirror);  // back to osu.direct
    auto again = scene.takeSearchRequest();
    scene.setResults(again->generation, page, false);
    // Preview toggles the hardest difficulty's audio.
    scene.press(ui::BeatmapListingScene::Button::Preview);
    auto preview = scene.takePreviewRequest();
    REQUIRE(preview.has_value());
    CHECK_EQ(int64_t(2), preview->beatmapId);
    scene.setPreviewPlaying(2);
    scene.press(ui::BeatmapListingScene::Button::Preview);
    CHECK_EQ(int64_t(0), scene.takePreviewRequest()->beatmapId);
    // Square: without video (the set has one and osu.direct can leave it out).
    scene.press(ui::BeatmapListingScene::Button::DownloadNoVideo);
    auto dl = scene.takeDownloadRequest();
    REQUIRE(dl.has_value());
    CHECK(!dl->withVideo);
    CHECK(dl->url.find("noVideo=1") != std::string::npos);
    CHECK(dl->filename.find("[no video].osz") != std::string::npos);
    CHECK(scene.downloading());
    scene.press(ui::BeatmapListingScene::Button::Download);  // one download at a time
    CHECK(!scene.takeDownloadRequest().has_value());
    scene.press(ui::BeatmapListingScene::Button::Back);  // Circle cancels the download first
    CHECK(scene.takeCancelDownloadRequest());
    CHECK(!scene.takeBackRequest());
    scene.setDownloadState(ui::BeatmapListingScene::DownloadPhase::Failed, 0, "Download cancelled");
    CHECK(!scene.downloading());
    scene.press(ui::BeatmapListingScene::Button::Back);
    CHECK(scene.takeBackRequest());
    // Cover images of the visible cards are asked once.
    const auto thumbs = scene.takeThumbnailRequests();
    CHECK(!thumbs.empty());
    CHECK(scene.takeThumbnailRequests().empty());
}
