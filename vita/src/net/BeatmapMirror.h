#pragma once
// The beatmap listing's mirrors (com.osudroid.beatmaplisting): osu.direct and catboy.best (Mino).
// Request URLs for search, download and audio preview, and the search response parsed into
// BeatmapSetModel / BeatmapModel (osu!standard difficulties only, sorted by star rating).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace odv::net {

// ru.nsu.ccfit.zuev.osu.RankedStatus, with the API values.
enum class RankedStatus { Ranked = 1, Approved = 2, Qualified = 3, Loved = 4, Pending = 0, WorkInProgress = -1, Graveyard = -2 };
std::optional<RankedStatus> rankedStatusFromValue(int value);
const char* rankedStatusName(RankedStatus s);

struct BeatmapModel {
    int64_t id = 0;
    std::string version;
    double starRating = 0, ar = 0, cs = 0, hp = 0, od = 0, bpm = 0;
    int64_t lengthSec = 0;
    int circleCount = 0, sliderCount = 0, spinnerCount = 0;
};

struct BeatmapSetModel {
    int64_t id = 0;
    std::string title, titleUnicode, artist, artistUnicode, creator;
    RankedStatus status = RankedStatus::Pending;
    std::string thumbnail;  // the card cover image
    bool hasVideo = false;
    std::vector<BeatmapModel> beatmaps;
};

enum class Mirror { OsuDirect, Catboy };
const char* mirrorName(Mirror m);  // BeatmapMirror.description
bool mirrorSupportsNoVideo(Mirror m);

// BeatmapMirrorSearchRequestModel.SortType / OrderType.
enum class SortType {
    Title, Artist, BPM, DifficultyRating, HitLength, PassCount, PlayCount, TotalLength, FavouriteCount, LastUpdated,
    RankedDate, SubmittedDate
};
const char* sortTypeName(SortType s);
constexpr int kSortTypeCount = 12;

struct SearchQuery {
    std::string query;
    int offset = 0;
    int limit = 50;
    SortType sort = SortType::RankedDate;
    bool descending = true;
    std::optional<RankedStatus> status;  // null: any
};

std::string searchUrl(Mirror m, const SearchQuery& q);
std::string downloadUrl(Mirror m, int64_t setId, bool withVideo);
std::string previewUrl(Mirror m, int64_t beatmapId);

// The search response (a JSON array of sets). Sets without an osu!standard difficulty are dropped.
// Throws on malformed JSON.
std::vector<BeatmapSetModel> parseSearchResponse(Mirror m, const std::string& json);

// BeatmapListing's file name: "<id> <artist> - <title>", FAT32-illegal characters as "_", plus
// " [no video]" for no-video downloads, with ".osz".
std::string downloadFilename(const BeatmapSetModel& set, bool noVideo);

} // namespace odv::net
