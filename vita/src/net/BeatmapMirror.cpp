#include "net/BeatmapMirror.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

#include "net/Http.h"
#include "utils/Json.h"

namespace odv::net {

std::optional<RankedStatus> rankedStatusFromValue(int v) {
    switch (v) {
        case 1: return RankedStatus::Ranked;
        case 2: return RankedStatus::Approved;
        case 3: return RankedStatus::Qualified;
        case 4: return RankedStatus::Loved;
        case 0: return RankedStatus::Pending;
        case -1: return RankedStatus::WorkInProgress;
        case -2: return RankedStatus::Graveyard;
        default: return std::nullopt;
    }
}

const char* rankedStatusName(RankedStatus s) {
    switch (s) {
        case RankedStatus::Ranked: return "Ranked";
        case RankedStatus::Approved: return "Approved";
        case RankedStatus::Qualified: return "Qualified";
        case RankedStatus::Loved: return "Loved";
        case RankedStatus::Pending: return "Pending";
        case RankedStatus::WorkInProgress: return "WIP";
        case RankedStatus::Graveyard: return "Graveyard";
    }
    return "";
}

const char* mirrorName(Mirror m) { return m == Mirror::OsuDirect ? "osu.direct" : "Mino"; }
bool mirrorSupportsNoVideo(Mirror m) { return m == Mirror::OsuDirect; }

const char* sortTypeName(SortType s) {
    switch (s) {
        case SortType::Title: return "Title";
        case SortType::Artist: return "Artist";
        case SortType::BPM: return "BPM";
        case SortType::DifficultyRating: return "Difficulty";
        case SortType::HitLength: return "Hit Length";
        case SortType::PassCount: return "Pass Count";
        case SortType::PlayCount: return "Play Count";
        case SortType::TotalLength: return "Total Length";
        case SortType::FavouriteCount: return "Favourites";
        case SortType::LastUpdated: return "Last Updated";
        case SortType::RankedDate: return "Ranked Date";
        case SortType::SubmittedDate: return "Submitted Date";
    }
    return "";
}

namespace {

const char* sortApi(SortType s) {
    switch (s) {
        case SortType::Title: return "title";
        case SortType::Artist: return "artist";
        case SortType::BPM: return "beatmaps.bpm";
        case SortType::DifficultyRating: return "beatmaps.difficulty_rating";
        case SortType::HitLength: return "beatmaps.hit_length";
        case SortType::PassCount: return "beatmaps.passcount";
        case SortType::PlayCount: return "beatmaps.playcount";
        case SortType::TotalLength: return "beatmaps.total_length";
        case SortType::FavouriteCount: return "favourite_count";
        case SortType::LastUpdated: return "last_updated";
        case SortType::RankedDate: return "ranked_date";
        case SortType::SubmittedDate: return "submitted_date";
    }
    return "ranked_date";
}

const json::Value& need(const json::Value& o, const char* key) {
    const json::Value* v = o.get(key);
    if (!v) throw std::runtime_error(std::string("missing ") + key);
    return *v;
}
std::string str(const json::Value& o, const char* key) { return need(o, key).content(); }
double num(const json::Value& o, const char* key) { return std::strtod(need(o, key).content().c_str(), nullptr); }
int64_t integer(const json::Value& o, const char* key) { return std::strtoll(need(o, key).content().c_str(), nullptr, 10); }
std::string strOr(const json::Value& o, const char* key, const std::string& fallback) {
    const json::Value* v = o.get(key);
    return !v || v->isNull() ? fallback : v->content();
}

BeatmapSetModel parseSet(Mirror m, const json::Value& j) {
    BeatmapSetModel s;
    s.id = integer(j, "id");
    s.title = str(j, "title");
    s.titleUnicode = strOr(j, "title_unicode", s.title);
    s.artist = str(j, "artist");
    s.artistUnicode = strOr(j, "artist_unicode", s.artist);
    s.status = rankedStatusFromValue(static_cast<int>(integer(j, "ranked"))).value_or(RankedStatus::Pending);
    s.creator = str(j, "creator");
    if (m == Mirror::OsuDirect) {
        if (const json::Value* covers = j.get("covers"); covers && covers->isObject()) s.thumbnail = strOr(*covers, "card", "");
    } else {
        s.thumbnail = "https://assets.ppy.sh/beatmaps/" + std::to_string(s.id) + "/covers/card.jpg";
    }
    if (const json::Value* v = j.get("video")) s.hasVideo = v->booleanOrNull().value_or(false);
    const json::Value& maps = need(j, "beatmaps");
    if (!maps.isArray()) throw std::runtime_error("beatmaps is not an array");
    for (const json::Value& b : maps.items) {
        if (!b.isObject() || integer(b, "mode_int") != 0) continue;
        BeatmapModel bm;
        bm.id = integer(b, "id");
        bm.version = str(b, "version");
        bm.starRating = num(b, "difficulty_rating");
        bm.ar = num(b, "ar");
        bm.cs = num(b, "cs");
        bm.hp = num(b, "drain");
        bm.od = num(b, "accuracy");
        bm.bpm = num(b, "bpm");
        bm.lengthSec = integer(b, "hit_length");
        bm.circleCount = static_cast<int>(integer(b, "count_circles"));
        bm.sliderCount = static_cast<int>(integer(b, "count_sliders"));
        bm.spinnerCount = static_cast<int>(integer(b, "count_spinners"));
        s.beatmaps.push_back(std::move(bm));
    }
    std::stable_sort(s.beatmaps.begin(), s.beatmaps.end(),
                     [](const BeatmapModel& a, const BeatmapModel& b) { return a.starRating < b.starRating; });
    return s;
}

} // namespace

std::string searchUrl(Mirror m, const SearchQuery& q) {
    std::vector<std::pair<std::string, std::string>> p;
    p.emplace_back("sort", std::string(sortApi(q.sort)) + ":" + (q.descending ? "desc" : "asc"));
    if (q.status) p.emplace_back("status", std::to_string(static_cast<int>(*q.status)));
    p.emplace_back("mode", "0");
    p.emplace_back("query", q.query);
    if (m == Mirror::OsuDirect) {
        p.emplace_back("offset", std::to_string(q.offset));
        p.emplace_back("amount", std::to_string(q.limit));
        return "https://osu.direct/api/v2/search" + queryString(p);
    }
    p.emplace_back("limit", std::to_string(q.limit));
    p.emplace_back("offset", std::to_string(q.offset));
    return "https://catboy.best/api/v2/search" + queryString(p);
}

std::string downloadUrl(Mirror m, int64_t setId, bool withVideo) {
    if (m == Mirror::OsuDirect) return "https://osu.direct/api/d/" + std::to_string(setId) + (withVideo ? "" : "?noVideo=1");
    return "https://catboy.best/d/" + std::to_string(setId);
}

std::string previewUrl(Mirror m, int64_t beatmapId) {
    if (m == Mirror::OsuDirect) return "https://osu.direct/api/media/preview/" + std::to_string(beatmapId);
    return "https://catboy.best/preview/audio/" + std::to_string(beatmapId);
}

std::vector<BeatmapSetModel> parseSearchResponse(Mirror m, const std::string& text) {
    const json::Value root = json::parse(text);
    if (!root.isArray()) throw std::runtime_error("the search response is not an array");
    std::vector<BeatmapSetModel> out;
    for (const json::Value& j : root.items) {
        if (!j.isObject()) continue;
        try {
            BeatmapSetModel s = parseSet(m, j);
            if (!s.beatmaps.empty()) out.push_back(std::move(s));
        } catch (const std::exception&) {
            // One malformed set does not lose the page.
        }
    }
    return out;
}

std::string downloadFilename(const BeatmapSetModel& set, bool noVideo) {
    std::string name = std::to_string(set.id) + " " + set.artist + " - " + set.title;
    for (char& c : name)
        if (c == '"' || c == '*' || c == '/' || c == ':' || c == '<' || c == '>' || c == '?' || c == '\\' || c == '|') c = '_';
    if (noVideo) name += " [no video]";
    return name + ".osz";
}

} // namespace odv::net
