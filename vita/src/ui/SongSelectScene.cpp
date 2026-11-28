#include "ui/ButtonHints.h"
#include "ui/I18n.h"
#include "ui/SongSelectScene.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>

#include "math/JavaNumbers.h"
#include "mods/ModEffects.h"
#include "mods/ModSettings.h"

namespace odv::ui {

using i18n::tr;

namespace {

constexpr float kPi = 3.14159265358979f;

gfx::Rgba8 rgbf(float r, float g, float b, float a = 1.f) { return gfx::Rgba8::fromFloat(r, g, b, a); }

// OsuSkin colour lookups with SongMenu's defaults.
gfx::Rgba8 skinColor(const skin::Skin& s, const char* name, gfx::Rgba8 fallback) {
    const skin::SkinColor def = skin::SkinColor::rgb(fallback.r, fallback.g, fallback.b);
    const skin::SkinColor c = s.color(name, def);
    return {static_cast<uint8_t>(c.red()), static_cast<uint8_t>(c.green()), static_cast<uint8_t>(c.blue()), 255};
}

// String.compareToIgnoreCase for the title sort (per character, case-folded).
int compareIgnoreCase(const std::string& a, const std::string& b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const int ca = std::tolower(static_cast<unsigned char>(a[i])), cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) return ca - cb;
    }
    return static_cast<int>(a.size()) - static_cast<int>(b.size());
}

// GameHelper.Round(value, 2)
float round2(double v) { return static_cast<float>(std::floor(v * 100.0 + 0.5) / 100.0); }

gfx::Rgba8 withAlphaOf(gfx::Rgba8 c, float a) {
    c.a = static_cast<uint8_t>(std::lround(std::clamp(a, 0.f, 1.f) * 255));
    return c;
}

// The right edge of songselect-top's dark band (as drawn: 184 high, at x = -1640) every 8 px down from
// the top, measured from assets/songselect-top.png: the info texts must stay left of it.
float bandEdgeAt(float y) {
    static const float kEdge[] = {3617, 3617, 3617, 3617, 3617, 3617, 3617, 936, 825, 764, 714, 677,
                                  646,  618,  593,  573,  552,  534,  517,  501,  486,  462};
    constexpr int n = static_cast<int>(sizeof(kEdge) / sizeof(kEdge[0]));
    const float f = std::clamp(y / 8.f, 0.f, static_cast<float>(n - 1));
    const int i = std::min(static_cast<int>(f), n - 2);
    return kEdge[i] + (kEdge[i + 1] - kEdge[i]) * (f - static_cast<float>(i));
}

// An info line: shrunk (never cut) so it ends before the band's edge at its lowest point.
void drawInBand(gfx::SpriteBatch& b, const gfx::BitmapFont& font, const std::string& text, float x, float y, gfx::Rgba8 color) {
    const float room = bandEdgeAt(y + font.lineHeight()) - x - 14;
    const float w = font.measure(text).width;
    const float scale = w > room && room > 0 ? std::max(0.6f, room / w) : 1.f;
    font.draw(b, text, x, y + font.lineHeight() * (1 - scale) / 2, color, scale);
}

void fillRect(gfx::SpriteBatch& b, float x, float y, float w, float h, gfx::Rgba8 c) {
    const float q[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
    b.drawTriangles(q, 6, c);
}

void drawRegion(gfx::SpriteBatch& b, const gfx::TextureRegion& r, float x, float y, gfx::Rgba8 c, float scale = 1.f) {
    if (!r.valid()) return;
    b.drawQuad(r, x, y, r.width * scale, r.height * scale, c);
}

} // namespace

std::string SongSelectScene::formatLength(int64_t lengthMs) {
    // SimpleDateFormat(length > 1 h ? "HH:mm:ss" : "mm:ss") in GMT.
    const int64_t total = lengthMs / 1000;
    char buf[32];
    if (lengthMs > 3600 * 1000)
        std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld", static_cast<long long>(total / 3600 % 24),
                      static_cast<long long>(total / 60 % 60), static_cast<long long>(total % 60));
    else
        std::snprintf(buf, sizeof buf, "%02lld:%02lld", static_cast<long long>(total / 60 % 60), static_cast<long long>(total % 60));
    return buf;
}

std::string SongSelectScene::formatBpm(float minBpm, float maxBpm, float commonBpm) {
    // Math.round(float) -> int
    auto round = [](float v) { return static_cast<int>(std::floor(v + 0.5f)); };
    const int mn = round(minBpm), mx = round(maxBpm), common = round(commonBpm);
    if (mn == mx) return std::to_string(common);
    return std::to_string(mn) + "-" + std::to_string(mx) + " (" + std::to_string(common) + ")";
}

SongSelectScene::SongSelectScene(data::BeatmapLibrary& library, const data::ScoreDatabase& scores, const skin::Skin& skin,
                                 const skin::SkinTextureCache& textures, const UiResources& ui, int resWidth, int resHeight)
    : library_(library), scores_(scores), skin_(skin), tex_(textures), ui_(ui), width_(static_cast<float>(resWidth)),
      height_(static_cast<float>(resHeight)) {
    const gfx::TextureRegion bg = tex_.texture("menu-button-background");
    // A custom skin's menu-button-background may be short: rows never get shorter than their text needs.
    rowHeight_ = std::max(kMinRowHeight, static_cast<float>(bg.valid() ? bg.height : 127));
    bgHeight_ = rowHeight_ - 25;
    solidRows_ = !bg.valid() || tex_.opaqueFraction("menu-button-background") < 0.35f;
    reload();
}

void SongSelectScene::reload() {
    const std::string previous =
        selectedBeatmap_ && *selectedBeatmap_ < library_.beatmaps().size() ? library_.beatmaps()[*selectedBeatmap_].md5 : std::string();
    items_.clear();
    selectedItem_ = -1;
    selectedBeatmap_.reset();
    markCache_.clear();  // scores may have changed
    for (const data::BeatmapSetInfo& set : library_.sets()) {
        if (set.beatmaps.empty()) continue;
        if (!filter_.empty() &&
            std::none_of(set.beatmaps.begin(), set.beatmaps.end(), [this](size_t i) { return matchesFilter(library_.beatmaps()[i]); }))
            continue;
        if (favoritesOnly_ && properties_ && !properties_->isFavorite(library_.beatmaps()[set.beatmaps.front()].setDirectory))
            continue;
        Item item;
        item.beatmaps = set.beatmaps;
        const data::BeatmapInfo& first = library_.beatmaps()[set.beatmaps.front()];
        item.title = first.artistText() + " - " + first.titleText();
        item.creator = tr("Creator: ") + first.creator;  // as the current osu!droid shows it
        items_.push_back(std::move(item));
    }
    // SongMenu.sort: text orders compare the first beatmap's field ignoring case; Date, BPM, Stars and
    // Length use the set's newest import, highest BPM, highest rating and longest length.
    auto setValue = [this](const Item& item, auto field) {
        float best = -1;
        for (size_t i : item.beatmaps) best = std::max(best, field(library_.beatmaps()[i]));
        return best;
    };
    std::stable_sort(items_.begin(), items_.end(), [&](const Item& a, const Item& b) {
        const data::BeatmapInfo& fa = library_.beatmaps()[a.beatmaps.front()];
        const data::BeatmapInfo& fb = library_.beatmaps()[b.beatmaps.front()];
        switch (sortOrder_) {
            case SortOrder::Artist: return compareIgnoreCase(fa.artist, fb.artist) < 0;
            case SortOrder::Creator: return compareIgnoreCase(fa.creator, fb.creator) < 0;
            case SortOrder::Date:
                return setValue(a, [](const data::BeatmapInfo& x) { return static_cast<float>(x.dateImported / 1000); }) >
                       setValue(b, [](const data::BeatmapInfo& x) { return static_cast<float>(x.dateImported / 1000); });
            case SortOrder::Bpm:
                return setValue(a, [](const data::BeatmapInfo& x) { return x.bpmMax; }) <
                       setValue(b, [](const data::BeatmapInfo& x) { return x.bpmMax; });
            case SortOrder::Stars:
                return setValue(a, [this](const data::BeatmapInfo& x) { return starsOf(x); }) <
                       setValue(b, [this](const data::BeatmapInfo& x) { return starsOf(x); });
            case SortOrder::Length:
                return setValue(a, [](const data::BeatmapInfo& x) { return static_cast<float>(x.length); }) <
                       setValue(b, [](const data::BeatmapInfo& x) { return static_cast<float>(x.length); });
            case SortOrder::Title:
            default: return compareIgnoreCase(fa.title, fb.title) < 0;
        }
    });
    for (size_t i = 0; i < items_.size(); ++i) items_[i].setIndex = i;

    if (items_.empty()) return;
    int select = 0;
    for (size_t i = 0; i < items_.size() && !previous.empty(); ++i)
        for (size_t idx : items_[i].beatmaps)
            if (library_.beatmaps()[idx].md5 == previous) select = static_cast<int>(i);
    selectSet(select);
    layout();
}

float SongSelectScene::itemHeight(const Item& item) const {
    if (static_cast<int>(item.setIndex) == selectedItem_)
        return bgHeight_ + item.percentAppeared * bgHeight_ * static_cast<float>(item.beatmaps.size() - 1);
    return bgHeight_ - 5;
}

void SongSelectScene::layout() {
    const gfx::TextureRegion bg = tex_.texture("menu-button-background");
    (void)bg;
    const float spriteHeight = rowHeight_;
    float oy = -camY_;
    for (Item& item : items_) {
        const float h = itemHeight(item);
        const float cy = oy + height_ / 2 + h / 2;
        const float ox = width_ / 1.85f + 200 * std::fabs(std::cos(cy * kPi / (height_ * 2)));
        item.position = {ox, oy};
        item.difficultyPositions.clear();
        if (static_cast<int>(item.setIndex) == selectedItem_) {
            // BeatmapSetItem.setPos: each difficulty on its own arc, unfolding with percentAppeared.
            float doy = 0;
            for (size_t d = 0; d < item.beatmaps.size(); ++d) {
                const float dcy = oy + doy + height_ / 2 + spriteHeight / 2;
                const float dox = ox + 170 * std::fabs(std::cos(dcy * kPi / (height_ * 2)));
                item.difficultyPositions.push_back({dox - 100, oy + doy});
                doy += (spriteHeight - 25) * item.percentAppeared;
            }
        }
        oy += h;
    }
    oy += camY_;
    maxY_ = oy - height_ / 2;
}

Vector2 SongSelectScene::difficultyPosition(size_t d) const {
    if (selectedItem_ < 0) return {};
    const auto& positions = items_[static_cast<size_t>(selectedItem_)].difficultyPositions;
    return d < positions.size() ? positions[d] : Vector2{};
}

void SongSelectScene::selectSet(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    if (selectedItem_ >= 0) items_[static_cast<size_t>(selectedItem_)].percentAppeared = 0;
    selectedItem_ = index;
    velocityY_ = 0;
    selectedBeatmap_.reset();
    Item& item = items_[static_cast<size_t>(index)];

    // Difficulties are listed by star rating. Missing ratings are calculated now, or, when the host
    // has a background worker (setDifficultyRequest), requested from it; refreshDifficulties() re-sorts
    // once they arrive. (Calculating a whole set here froze the Vita for seconds.)
    for (size_t idx : item.beatmaps) {
        data::BeatmapInfo& b = library_.beatmap(idx);
        if (!b.needsDifficultyCalculation()) continue;
        if (difficultyRequest_) difficultyRequest_(idx);
        else library_.calculateDifficulty(b);
    }
    std::stable_sort(item.beatmaps.begin(), item.beatmaps.end(), [this](size_t a, size_t b) {
        return starsOf(library_.beatmaps()[a]) < starsOf(library_.beatmaps()[b]);
    });

    // Centre the set: the heights of the sets above it, then half its unfolded height.
    float height = 0;
    for (int i = 0; i < index; ++i) height += initialHeight();
    camY_ = height - height_ / 2 + bgHeight_ * static_cast<float>(item.beatmaps.size()) / 2;
    item.percentAppeared = 0;
    selectBeatmap(item.beatmaps.front());
}

// --- Beatmap properties (BeatmapPropertiesFragment) ----------------------------------------------------

namespace {
constexpr float kPropsX = 340, kPropsY = 170, kPropsW = 600, kPropsRow = 72, kPropsTitle = 70;
constexpr int kPropsRows = 5;  // favourite, offset, favourites only, delete, close
}

std::string SongSelectScene::selectedSetDirectory() const {
    if (!selectedBeatmap_ || *selectedBeatmap_ >= library_.beatmaps().size()) return {};
    return library_.beatmaps()[*selectedBeatmap_].setDirectory;
}

void SongSelectScene::openProperties() {
    if (selectedSetDirectory().empty()) return;
    propsOpen_ = true;
    propsFocus_ = 0;
    deleteConfirmTime_ = 0;
    sounds_.push_back("menuclick");
}

bool SongSelectScene::takePropertiesChanged() {
    const bool c = propsChanged_;
    propsChanged_ = false;
    return c;
}

std::optional<std::string> SongSelectScene::takeDeleteRequest() {
    auto r = std::move(deleteRequest_);
    deleteRequest_.reset();
    return r;
}

void SongSelectScene::propsActivate(int row, int direction) {
    const std::string dir = selectedSetDirectory();
    if (dir.empty()) return;
    data::BeatmapOptions o = properties_ ? properties_->get(dir) : data::BeatmapOptions{};
    switch (row) {
        case 0:  // favourite
            if (!properties_) break;
            o.favorite = !o.favorite;
            properties_->set(dir, o);
            propsChanged_ = true;
            sounds_.push_back("menuclick");
            break;
        case 1:  // offset, 1 ms steps (5 ms with Confirm-less taps on the sides)
            if (!properties_ || direction == 0) break;
            o.offset = std::clamp(o.offset + direction, data::BeatmapProperties::kMinOffset, data::BeatmapProperties::kMaxOffset);
            properties_->set(dir, o);
            propsChanged_ = true;
            break;
        case 2:  // favourites only (the filter menu's "favorites" checkbox)
            favoritesOnly_ = !favoritesOnly_;
            sounds_.push_back("menuclick");
            propsOpen_ = false;
            reload();
            break;
        case 3:  // delete the set: a second press within 3 s confirms
            if (deleteConfirmTime_ > 0) {
                deleteRequest_ = dir;
                propsOpen_ = false;
                deleteConfirmTime_ = 0;
                sounds_.push_back("menuhit");
            } else {
                deleteConfirmTime_ = 3.f;
                sounds_.push_back("menuclick");
            }
            break;
        default:  // close
            propsOpen_ = false;
            sounds_.push_back("menuback");
            break;
    }
}

void SongSelectScene::propsPress(Button b) {
    switch (b) {
        case Button::Up: propsFocus_ = (propsFocus_ + kPropsRows - 1) % kPropsRows; break;
        case Button::Down: propsFocus_ = (propsFocus_ + 1) % kPropsRows; break;
        case Button::Left: propsActivate(propsFocus_, propsFocus_ == 1 ? -1 : 0); break;
        case Button::Right: propsActivate(propsFocus_, propsFocus_ == 1 ? 1 : 0); break;
        case Button::Confirm:
            if (propsFocus_ != 1) propsActivate(propsFocus_, 0);
            break;
        case Button::Back:
        case Button::Properties:
            propsOpen_ = false;
            sounds_.push_back("menuback");
            break;
        default: break;
    }
}

int SongSelectScene::propsHit(Vector2 p) const {
    if (p.x < kPropsX || p.x > kPropsX + kPropsW) return -1;
    const float top = kPropsY + kPropsTitle;
    if (p.y < top || p.y >= top + kPropsRow * kPropsRows) return -1;
    return static_cast<int>((p.y - top) / kPropsRow);
}

void SongSelectScene::drawProperties(gfx::SpriteBatch& b) const {
    const std::string dir = selectedSetDirectory();
    const data::BeatmapOptions o = properties_ ? properties_->get(dir) : data::BeatmapOptions{};
    auto rect = [&](float x, float y, float w, float h, gfx::Rgba8 c) {
        const float q[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
        b.drawTriangles(q, 6, c);
    };
    rect(0, 0, width_, height_, gfx::Rgba8{0, 0, 0, 150});
    const float h = kPropsTitle + kPropsRow * kPropsRows + 16;
    rect(kPropsX, kPropsY, kPropsW, h, gfx::Rgba8{0x1E, 0x1E, 0x2A, 245});
    const gfx::BitmapFont& font = ui_.mainFont();
    const gfx::BitmapFont& small = ui_.smallFont();
    const std::string title = selectedBeatmap_ ? library_.beatmaps()[*selectedBeatmap_].artistText() + " - " +
                                                     library_.beatmaps()[*selectedBeatmap_].titleText()
                                               : std::string();
    font.draw(b, font.ellipsize(title, kPropsW - 40), kPropsX + 20, kPropsY + 18);
    const gfx::Rgba8 accent{0xC2, 0xCA, 0xFF, 255};
    for (int i = 0; i < kPropsRows; ++i) {
        const float y = kPropsY + kPropsTitle + kPropsRow * static_cast<float>(i);
        if (i == propsFocus_) rect(kPropsX + 8, y + 4, kPropsW - 16, kPropsRow - 8, gfx::Rgba8{0xC2, 0xCA, 0xFF, 40});
        std::string label, value;
        switch (i) {
            case 0: label = "Favourite"; value = o.favorite ? "Yes" : "No"; break;
            case 1: label = "Offset"; value = "<  " + std::to_string(o.offset) + " ms  >"; break;
            case 2: label = "Show favourites only"; value = favoritesOnly_ ? "On" : "Off"; break;
            case 3: label = deleteConfirmTime_ > 0 ? "Press again to delete this beatmap set" : "Delete beatmap set"; break;
            default: label = "Close"; break;
        }
        label = tr(label);
        value = tr(value);
        font.draw(b, label, kPropsX + 24, y + (kPropsRow - font.lineHeight()) / 2, i == 3 && deleteConfirmTime_ > 0 ? gfx::Rgba8{255, 120, 120, 255} : gfx::Rgba8{});
        if (!value.empty()) {
            const auto m = small.measure(value);
            small.draw(b, value, kPropsX + kPropsW - 24 - m.width, y + (kPropsRow - m.height) / 2, accent);
        }
    }
}

const char* SongSelectScene::sortOrderName(SortOrder o) {
    switch (o) {
        case SortOrder::Artist: return "Artist";
        case SortOrder::Creator: return "Creator";
        case SortOrder::Date: return "Date imported";
        case SortOrder::Bpm: return "BPM";
        case SortOrder::Stars: return "Stars";
        case SortOrder::Length: return "Length";
        default: return "Title";
    }
}

void SongSelectScene::setSortOrder(SortOrder o) {
    sortOrder_ = o;
    sortNoticeTime_ = 2.f;
    reload();
}

void SongSelectScene::setFilter(std::string filter) {
    filter_ = std::move(filter);
    sortNoticeTime_ = 2.f;
    reload();
}

bool SongSelectScene::takeSearchRequest() {
    const bool r = searchRequest_;
    searchRequest_ = false;
    return r;
}

bool SongSelectScene::matchesFilter(const data::BeatmapInfo& b) const {
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string haystack = lower(b.title + " " + b.titleUnicode + " " + b.artist + " " + b.artistUnicode + " " + b.creator +
                                       " " + b.version + " " + b.tags + " " + b.source);
    size_t start = 0;
    const std::string needle = lower(filter_);
    while (start < needle.size()) {
        const size_t end = needle.find(' ', start);
        const std::string word = needle.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!word.empty() && haystack.find(word) == std::string::npos) return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

BeatmapDifficulty SongSelectScene::difficultyOf(const data::BeatmapInfo& info) {
    BeatmapDifficulty difficulty;
    difficulty.gameplayCS = difficulty.difficultyCS = info.circleSize;
    difficulty.setAR(info.approachRate);
    difficulty.od = info.overallDifficulty;
    difficulty.hp = info.hpDrainRate;
    return difficulty;
}

namespace {

// ScoreBoard.formatScore: "%,d".
std::string withThousands(int64_t v) {
    std::string digits = std::to_string(v < 0 ? -v : v), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return v < 0 ? "-" + out : out;
}

} // namespace

void SongSelectScene::loadScoreboard(const data::BeatmapInfo& b) {
    // ScoreBoard.initFromLocal: "#n name", "Score: total (combo x)", then mods, accuracy and the
    // difference to the next score.
    board_.clear();
    boardScroll_ = 0;
    boardAppear_ = 0;
    const BeatmapDifficulty difficulty = difficultyOf(b);
    const std::vector<data::ScoreInfo> scores = scores_.leaderboard(b.md5, difficulty);
    for (size_t i = 0; i < scores.size(); ++i) {
        const data::ScoreInfo& s = scores[i];
        const int64_t effective = s.effectiveScore(difficulty);
        const int64_t next = i + 1 < scores.size() ? scores[i + 1].effectiveScore(difficulty) : 0;
        BoardRow row;
        row.score = s;
        row.mark = s.mark;
        row.title = "#" + std::to_string(i + 1) + " " + s.playerName + "\nScore: " + withThousands(effective) + " (" +
                    std::to_string(s.maxCombo) + "x)";
        std::string mods;
        try {
            const ModSet set = mod_settings::deserialize(s.mods);  // named: all() refers into it
            for (const Mod& m : set.all())
                if (m.isUserPlayable()) mods += m.acronym();
        } catch (const std::exception&) {
        }
        char acc[32];
        std::snprintf(acc, sizeof(acc), "%.2f%%", s.accuracy() * 100.0);
        const int64_t diff = effective - next;
        row.detail = mods + "\n" + acc + "\n" + (next == 0 ? std::string("-") : (diff != 0 ? "+" : "") + std::to_string(diff));
        board_.push_back(std::move(row));
    }
}

std::optional<data::ScoreInfo> SongSelectScene::takeScoreRequest() {
    auto r = std::move(scoreRequest_);
    scoreRequest_.reset();
    return r;
}

int SongSelectScene::hitScore(Vector2 p) const {
    if (p.x < 0 || p.x >= kBoardWidth || p.y < kBoardTop || p.y > height_ - 110) return -1;
    const int i = static_cast<int>((p.y - kBoardTop + boardScroll_) / kBoardStep);
    return i >= 0 && i < static_cast<int>(board_.size()) ? i : -1;
}

void SongSelectScene::refreshDifficulties() {
    if (selectedItem_ < 0) return;
    Item& item = items_[static_cast<size_t>(selectedItem_)];
    std::stable_sort(item.beatmaps.begin(), item.beatmaps.end(), [this](size_t a, size_t b) {
        return starsOf(library_.beatmaps()[a]) < starsOf(library_.beatmaps()[b]);
    });
    if (selectedBeatmap_) updateInfo(library_.beatmaps()[*selectedBeatmap_]);
}

bool SongSelectScene::selectByMd5(const std::string& md5) {
    for (size_t i = 0; i < items_.size(); ++i) {
        for (size_t idx : items_[i].beatmaps) {
            if (library_.beatmaps()[idx].md5 != md5) continue;
            if (selectedBeatmap_ && *selectedBeatmap_ == idx) return true;
            if (selectedItem_ != static_cast<int>(i)) selectSet(static_cast<int>(i));
            if (!selectedBeatmap_ || *selectedBeatmap_ != idx) selectBeatmap(idx);
            layout();
            return true;
        }
    }
    return false;
}

void SongSelectScene::selectBeatmap(size_t libraryIndex) {
    const data::BeatmapInfo& b = library_.beatmaps()[libraryIndex];
    const data::BeatmapInfo* previous = selectedBeatmap_ ? &library_.beatmaps()[*selectedBeatmap_] : nullptr;
    const std::string audioPath = library_.setPath(b.setDirectory) + "/" + b.audioFilename;
    if (!previous || library_.setPath(previous->setDirectory) + "/" + previous->audioFilename != audioPath)
        musicRequest_ = MusicRequest{audioPath, b.previewTime};

    if (selectedBeatmap_ && *selectedBeatmap_ == libraryIndex) {
        // The selected difficulty tapped again: play it.
        sounds_.push_back("menuhit");
        startRequest_ = libraryIndex;
        return;
    }
    selectedBeatmap_ = libraryIndex;
    updateInfo(b);
    loadScoreboard(b);

    const std::string bgPath = b.backgroundFilename ? library_.setPath(b.setDirectory) + "/" + *b.backgroundFilename : std::string();
    if (bgPath != backgroundPath_ || !background_.valid()) {
        backgroundPath_ = bgPath;
        backgroundRequest_ = bgPath;
        background_ = {};
        backgroundLuminance_ = bgPath.empty() ? 1.f : 0.f;  // a beatmap background fades in from black
    }
}

void SongSelectScene::updateInfo(const data::BeatmapInfo& b) {
    metadataText_ = b.artistText() + " - " + b.titleText() + " [" + b.version + "]";
    creatorText_ = tr("Beatmap by ") + b.creator;
    // binfoStr1 / binfoStr2 (reconstructed English text).
    // changeDimensionInfo: the rate scales length and BPM; the difficulty has the mods applied.
    const float rate = mods_.rate(std::numeric_limits<double>::infinity());
    lengthText_ = tr("Length:") + " " + formatLength(static_cast<int64_t>(static_cast<double>(b.length) / rate)) + " " +
                  tr("BPM:") + " " + formatBpm(b.bpmMin * rate, b.bpmMax * rate, b.mostCommonBPM * rate) + " " +
                  tr("Max Combo:") + " " + std::to_string(b.maxCombo);
    hitObjectsText_ = tr("Circles:") + " " + std::to_string(b.hitCircleCount) + " " + tr("Sliders:") + " " +
                      std::to_string(b.sliderCount) + " " + tr("Spinners:") + " " + std::to_string(b.spinnerCount) + " (" +
                      tr("MapId:") + " " + std::to_string(b.setId.value_or(-1)) + ")";
    BeatmapDifficulty d;
    d.difficultyCS = d.gameplayCS = b.circleSize;
    d.setAR(b.approachRate);
    d.od = b.overallDifficulty;
    d.hp = b.hpDrainRate;
    mod_effects::applyMods(d, GameMode::Droid, mods_, true);
    const float cs = round2(d.gameplayCS), ar = round2(d.ar()), od = round2(d.od), hp = round2(d.hp);
    const double stars = starsOverride_ ? *starsOverride_ : static_cast<double>(starsOf(b));
    difficultyText_ = "AR: " + jvm::floatToString(ar) + " OD: " + jvm::floatToString(od) + " CS: " + jvm::floatToString(cs) +
                      " HP: " + jvm::floatToString(hp) + " " + tr("Stars:") + " " + jvm::floatToString(round2(stars));

    // Colours: orange for Difficulty Adjust, red when anything got harder, green when easier, the
    // Precise variants of each; the length red/green for faster/slower rates.
    const bool precise = mods_.has(ModId::Precise);
    auto differs = [](float a, float b) { return std::fabs(a - b) > 1e-3f; };  // !Precision.almostEquals
    const bool harder = (differs(b.circleSize, cs) && b.circleSize < cs) || (differs(b.approachRate, ar) && b.approachRate < ar) ||
                        (differs(b.overallDifficulty, od) && b.overallDifficulty < od) ||
                        (differs(b.overallDifficulty, hp) && b.hpDrainRate < hp);
    const bool easier = (differs(b.circleSize, cs) && b.circleSize > cs) || (differs(b.approachRate, ar) && b.approachRate > ar) ||
                        (differs(b.overallDifficulty, od) && b.overallDifficulty > od) ||
                        (differs(b.overallDifficulty, hp) && b.hpDrainRate > hp);
    difficultyColor_ = rgbf(1, 1, 1);
    if (mods_.has(ModId::DifficultyAdjust)) difficultyColor_ = precise ? rgbf(1, 120 / 255.f, 0) : rgbf(1, 180 / 255.f, 0);
    else if (harder) difficultyColor_ = precise ? rgbf(214 / 255.f, 45 / 255.f, 45 / 255.f) : rgbf(205 / 255.f, 85 / 255.f, 85 / 255.f);
    else if (easier) difficultyColor_ = precise ? rgbf(158 / 255.f, 108 / 255.f, 65 / 255.f) : rgbf(46 / 255.f, 139 / 255.f, 87 / 255.f);
    else if (precise) difficultyColor_ = rgbf(205 / 255.f, 85 / 255.f, 85 / 255.f);
    lengthColor_ = rate > 1 ? rgbf(205 / 255.f, 85 / 255.f, 85 / 255.f) : rate < 1 ? rgbf(46 / 255.f, 139 / 255.f, 87 / 255.f) : rgbf(1, 1, 1);
}

void SongSelectScene::setBackground(const gfx::TextureRegion& region) { background_ = region; }

void SongSelectScene::setMods(const ModSet& mods, std::optional<double> starRating) {
    mods_ = mods;
    starsOverride_ = mods.empty() ? std::nullopt : starRating;
    if (selectedBeatmap_) updateInfo(library_.beatmaps()[*selectedBeatmap_]);
}

bool SongSelectScene::takeModMenuRequest() {
    const bool r = modMenuRequest_;
    modMenuRequest_ = false;
    return r;
}

bool SongSelectScene::hitMods(Vector2 p) const { return hitBottomButton(p, 1); }

// SongMenu's bottom row: menu-back, selection-mods, selection-options, selection-random, side by side.
float SongSelectScene::bottomButtonX(int index) const {
    static const char* names[] = {"menu-back", "selection-mods", "selection-options", "selection-random"};
    float x = 0;
    for (int i = 0; i < index && i < 4; ++i) {
        const gfx::TextureRegion r = tex_.texture(names[i]);
        if (r.valid()) x += static_cast<float>(r.width);
    }
    return x;
}

bool SongSelectScene::hitBottomButton(Vector2 p, int index) const {
    static const char* names[] = {"menu-back", "selection-mods", "selection-options", "selection-random"};
    const gfx::TextureRegion r = tex_.texture(names[index]);
    if (!r.valid()) return false;
    const float x = bottomButtonX(index);
    return p.x >= x && p.x < x + r.width && p.y >= height_ - r.height && p.y < height_;
}

// --- The options menu (SongMenu's selection-options: the search bar's filter menu, plus settings) ---------

namespace {
constexpr int kFilterRows = 5;  // search, sort, favourites only, settings, close
}

bool SongSelectScene::takeProfileRequest() {
    const bool r = profileRequest_;
    profileRequest_ = false;
    return r;
}

bool SongSelectScene::hitProfile(Vector2 p) const {
    if (!profile_.valid) return false;
    const Vector2 pp = profilePanelPosition();
    return p.x >= pp.x && p.x < pp.x + kProfilePanelWidth * kProfilePanelScale && p.y >= pp.y &&
           p.y < pp.y + kProfilePanelHeight * kProfilePanelScale;
}

bool SongSelectScene::takeSettingsRequest() {
    const bool r = settingsRequest_;
    settingsRequest_ = false;
    return r;
}

void SongSelectScene::filterActivate(int row, int direction) {
    switch (row) {
        case 0:
            filterOpen_ = false;
            searchRequest_ = true;
            break;
        case 1:
            setSortOrder(static_cast<SortOrder>((static_cast<int>(sortOrder_) + (direction < 0 ? 6 : 1)) % 7));
            break;
        case 2:
            favoritesOnly_ = !favoritesOnly_;
            reload();
            break;
        case 3:
            filterOpen_ = false;
            settingsRequest_ = true;
            break;
        default: filterOpen_ = false; break;
    }
    sounds_.push_back("menuclick");
}

void SongSelectScene::drawFilter(gfx::SpriteBatch& b) const {
    auto rect = [&](float x, float y, float w, float h, gfx::Rgba8 c) {
        const float q[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
        b.drawTriangles(q, 6, c);
    };
    rect(0, 0, width_, height_, gfx::Rgba8{0, 0, 0, 150});
    const float x = 340, y0 = 170, w = 600, rowH = 72, titleH = 70;
    rect(x, y0, w, titleH + rowH * kFilterRows + 16, gfx::Rgba8{0x1E, 0x1E, 0x2A, 245});
    const gfx::BitmapFont& font = ui_.mainFont();
    const gfx::BitmapFont& small = ui_.smallFont();
    font.draw(b, tr("Options"), x + 20, y0 + 18);
    for (int i = 0; i < kFilterRows; ++i) {
        const float y = y0 + titleH + rowH * static_cast<float>(i);
        if (i == filterFocus_) rect(x + 8, y + 4, w - 16, rowH - 8, gfx::Rgba8{0xC2, 0xCA, 0xFF, 40});
        std::string label, value;
        switch (i) {
            case 0: label = "Search"; value = filter_.empty() ? "(none)" : small.ellipsize(filter_, 240); break;
            case 1: label = "Sort by"; value = std::string("<  ") + tr(sortOrderName(sortOrder_)) + "  >"; break;
            case 2: label = "Favourites only"; value = favoritesOnly_ ? "On" : "Off"; break;
            case 3: label = "Settings"; break;
            default: label = "Close"; break;
        }
        label = tr(label);
        if (value == "(none)" || value == "On" || value == "Off") value = tr(value);
        font.draw(b, label, x + 24, y + (rowH - font.lineHeight()) / 2);
        if (!value.empty()) {
            const auto m = small.measure(value);
            small.draw(b, value, x + w - 24 - m.width, y + (rowH - m.height) / 2, gfx::Rgba8{0xC2, 0xCA, 0xFF, 255});
        }
    }
}

void SongSelectScene::update(float dt) {
    secPassed_ += dt;
    backgroundLuminance_ = std::min(1.f, backgroundLuminance_ + dt);  // increaseBackgroundLuminance
    boardAppear_ = std::min(1.f, boardAppear_ + dt * 4);             // ScoreBoard.percentShow
    if (sortNoticeTime_ > 0) sortNoticeTime_ -= dt;
    if (deleteConfirmTime_ > 0) deleteConfirmTime_ -= dt;
    if (holdTime_ >= 0 && press_.item >= 0 && !press_.moved) {
        holdTime_ += dt;
        if (holdTime_ >= 0.5f) {
            // Hold: select that set if needed, then open its properties; the release is not a tap.
            if (press_.item != selectedItem_) selectSet(press_.item);
            openProperties();
            press_.item = -6;
            touchY_.reset();
            holdTime_ = -1;
        }
    }
    layout();
    camY_ += velocityY_ * dt;
    if ((camY_ <= -height_ / 2 && velocityY_ < 0) || (camY_ >= maxY_ && velocityY_ > 0)) {
        camY_ -= velocityY_ * dt;
        velocityY_ = 0;
    }
    if (std::fabs(velocityY_) > 1000 * dt) velocityY_ -= 1000 * dt * (velocityY_ > 0 ? 1.f : -1.f);
    else velocityY_ = 0;
    // expandSelectedItem: difficulties unfold at 2 per second.
    if (selectedItem_ >= 0) {
        Item& item = items_[static_cast<size_t>(selectedItem_)];
        item.percentAppeared = std::min(1.f, item.percentAppeared + 2 * dt);
    }
}

int SongSelectScene::hitItem(Vector2 p, int& difficulty) const {
    difficulty = -1;
    const gfx::TextureRegion bg = tex_.texture("menu-button-background");
    const float w = static_cast<float>(bg.valid() ? bg.width : 724), h = rowHeight_;
    // Later sprites are on top: check the selected set's difficulties first (they replace its background).
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        if (static_cast<int>(i) == selectedItem_) {
            for (size_t d = item.difficultyPositions.size(); d-- > 0;) {
                const Vector2 q = item.difficultyPositions[d];
                if (p.x >= q.x && p.x < q.x + w && p.y >= q.y && p.y < q.y + h) {
                    difficulty = static_cast<int>(d);
                    return static_cast<int>(i);
                }
            }
            continue;
        }
        const Vector2 q = item.position;
        if (p.x >= q.x && p.x < q.x + w && p.y >= q.y && p.y < q.y + h - 25) return static_cast<int>(i);
    }
    return -1;
}

bool SongSelectScene::hitBack(Vector2 p) const {
    const gfx::TextureRegion back = tex_.texture("menu-back");
    if (!back.valid()) return false;
    return p.x >= 0 && p.x < back.width && p.y >= height_ - back.height && p.y < height_;
}

void SongSelectScene::touchDown(Vector2 p) {
    press_ = Press{};
    press_.start = p;
    holdTime_ = -1;
    if (propsOpen_) {
        press_.item = -5;  // handled on release
        return;
    }
    if (filterOpen_) {
        press_.item = -7;
        return;
    }
    if (hitBottomButton(p, 2)) {  // selection-options
        press_.item = -8;
        pressedBottom_ = 2;
        return;
    }
    if (hitBottomButton(p, 3)) {  // selection-random
        press_.item = -9;
        pressedBottom_ = 3;
        return;
    }
    if (hitProfile(p)) {
        press_.item = -10;
        return;
    }
    if (hitBack(p)) {
        press_.item = -2;
        return;
    }
    if (hitMods(p)) {
        press_.item = -3;
        return;
    }
    if (const int row = hitScore(p); row >= 0) {
        press_.item = -4;  // a scoreboard row: a tap opens it, a drag scrolls the board
        press_.difficulty = row;
        boardTouchY_ = p.y;
        return;
    }
    press_.item = hitItem(p, press_.difficulty);
    if (press_.item >= 0) {
        holdTime_ = 0;  // holding a set opens its properties (MenuItemBackground's long press)
        // stopScroll(y)
        velocityY_ = 0;
        touchY_ = p.y;
        initialY_ = -1;
        return;
    }
    if (p.x < width_ / 5 * 2) return;  // the scene only scrolls from the right 3/5
    velocityY_ = 0;
    touchY_ = p.y;
    tapTime_ = secPassed_;
    initialY_ = p.y;
}

void SongSelectScene::touchMove(Vector2 p) {
    if (press_.item != -1 && !press_.moved && p.getDistance(press_.start) > 50) press_.moved = true;
    if (press_.item == -4) {
        if (std::fabs(p.y - press_.start.y) > 12) press_.moved = true;
        const float maxScroll = std::max(0.f, static_cast<float>(board_.size()) * kBoardStep - (height_ - 110 - kBoardTop));
        boardScroll_ = std::clamp(boardScroll_ - (p.y - boardTouchY_), 0.f, maxScroll);
        boardTouchY_ = p.y;
        return;
    }
    if (press_.item <= -2 || !touchY_) return;
    if (initialY_ == -1) {
        velocityY_ = 0;
        touchY_ = p.y;
        initialY_ = p.y;
        tapTime_ = secPassed_;
    }
    camY_ -= p.y - *touchY_;
    touchY_ = p.y;
    if (camY_ <= -height_ / 2) {
        camY_ = -height_ / 2;
        velocityY_ = 0;
    } else if (camY_ >= maxY_) {
        camY_ = maxY_;
        velocityY_ = 0;
    }
}

void SongSelectScene::touchUp(Vector2 p) {
    holdTime_ = -1;
    if (press_.item == -5) {
        const int row = propsHit(p);
        if (row < 0) {
            if (p.x < kPropsX || p.x > kPropsX + kPropsW || p.y < kPropsY) propsOpen_ = false;  // a tap outside closes
        } else {
            propsFocus_ = row;
            // The offset row: the left half lowers it, the right half raises it, by 5 ms a tap.
            if (row == 1) propsActivate(1, p.x < kPropsX + kPropsW / 2 ? -5 : 5);
            else propsActivate(row, 0);
        }
        press_ = Press{};
        return;
    }
    if (press_.item == -6) {  // the hold already opened the properties
        press_ = Press{};
        return;
    }
    if (press_.item == -7) {  // the options menu
        const float x = 340, y0 = 170, w = 600, rowH = 72, titleH = 70;
        const int row = p.x >= x && p.x <= x + w && p.y >= y0 + titleH ? static_cast<int>((p.y - y0 - titleH) / rowH) : -1;
        if (row >= 0 && row < kFilterRows) {
            filterFocus_ = row;
            filterActivate(row, row == 1 && p.x < x + w / 2 ? -1 : 1);
        } else if (p.x < x || p.x > x + w || p.y < y0) {
            filterOpen_ = false;  // a tap outside closes
        }
        press_ = Press{};
        return;
    }
    if (press_.item == -10) {
        if (hitProfile(p)) {
            sounds_.push_back("menuclick");
            profileRequest_ = true;
        }
        return;
    }
    if (press_.item == -8 || press_.item == -9) {
        const int index = press_.item == -8 ? 2 : 3;
        pressedBottom_ = -1;
        if (hitBottomButton(p, index)) {
            if (index == 2) {
                sounds_.push_back("menuclick");
                openOptions();
            } else {
                press(Button::Random);
            }
        }
        press_ = Press{};
        return;
    }
    if (press_.item == -2) {
        if (hitBack(p)) backRequest_ = true;
        press_ = Press{};
        return;
    }
    if (press_.item == -3) {
        if (hitMods(p)) modMenuRequest_ = true;
        press_ = Press{};
        return;
    }
    if (press_.item == -4) {
        if (!press_.moved && hitScore(p) == press_.difficulty) {
            sounds_.push_back("menuhit");
            scoreRequest_ = board_[static_cast<size_t>(press_.difficulty)].score;
        }
        press_ = Press{};
        return;
    }
    if (touchY_) {
        velocityY_ = (secPassed_ - tapTime_ < 0.001f || initialY_ == -1) ? 0.f : (initialY_ - p.y) / (secPassed_ - tapTime_);
        touchY_.reset();
        initialY_ = -1;
    }
    if (press_.item >= 0 && !press_.moved) {
        if (press_.difficulty >= 0 && press_.item == selectedItem_) {
            const size_t idx = items_[static_cast<size_t>(press_.item)].beatmaps[static_cast<size_t>(press_.difficulty)];
            if (!selectedBeatmap_ || *selectedBeatmap_ != idx) sounds_.push_back("menuclick");
            selectBeatmap(idx);
        } else if (press_.difficulty < 0) {
            sounds_.push_back("menuclick");
            selectSet(press_.item);
        }
    }
    press_ = Press{};
}

void SongSelectScene::press(Button button) {
    if (propsOpen_) {
        propsPress(button);
        return;
    }
    if (filterOpen_) {
        switch (button) {
            case Button::Up: filterFocus_ = (filterFocus_ + kFilterRows - 1) % kFilterRows; break;
            case Button::Down: filterFocus_ = (filterFocus_ + 1) % kFilterRows; break;
            case Button::Left:
            case Button::Right:
                if (filterFocus_ == 1) filterActivate(1, button == Button::Left ? -1 : 1);
                break;
            case Button::Confirm: filterActivate(filterFocus_, 1); break;
            case Button::Back:
                filterOpen_ = false;
                sounds_.push_back("menuback");
                break;
            default: break;
        }
        return;
    }
    if (button == Button::Options) {
        sounds_.push_back("menuclick");
        openOptions();
        return;
    }
    if (button == Button::Properties) {
        openProperties();
        return;
    }
    if (button == Button::Search) {
        searchRequest_ = true;
        return;
    }
    if (button == Button::NextSort) {
        sounds_.push_back("menuclick");
        setSortOrder(static_cast<SortOrder>((static_cast<int>(sortOrder_) + 1) % 7));
        return;
    }
    if (items_.empty()) {
        if (button == Button::Back) {
            // Back with a filter that matches nothing clears the filters first.
            if (favoritesOnly_) {
                favoritesOnly_ = false;
                reload();
            } else if (!filter_.empty()) {
                setFilter({});
            } else {
                backRequest_ = true;
            }
        }
        if (button == Button::Mods) modMenuRequest_ = true;
        return;
    }
    if (button == Button::Random) {
        // The random button: any other set.
        sounds_.push_back("menuclick");
        const int count = static_cast<int>(items_.size());
        int next = static_cast<int>((static_cast<unsigned>(secPassed_ * 7919.f) * 2654435761u) % static_cast<unsigned>(count));
        if (count > 1 && next == selectedItem_) next = (next + 1) % count;
        selectSet(next);
        return;
    }
    const int count = static_cast<int>(items_.size());
    switch (button) {
        case Button::Left:
        case Button::Right: {
            const int next = ((selectedItem_ < 0 ? 0 : selectedItem_) + (button == Button::Right ? 1 : -1) + count) % count;
            sounds_.push_back("menuclick");
            selectSet(next);
            break;
        }
        case Button::Up:
        case Button::Down: {
            if (selectedItem_ < 0) break;
            const Item& item = items_[static_cast<size_t>(selectedItem_)];
            auto it = std::find(item.beatmaps.begin(), item.beatmaps.end(), selectedBeatmap_.value_or(item.beatmaps.front()));
            int d = static_cast<int>(it - item.beatmaps.begin()) + (button == Button::Down ? 1 : -1);
            d = std::clamp(d, 0, static_cast<int>(item.beatmaps.size()) - 1);
            if (item.beatmaps[static_cast<size_t>(d)] != selectedBeatmap_) {
                sounds_.push_back("menuclick");
                selectBeatmap(item.beatmaps[static_cast<size_t>(d)]);
            }
            break;
        }
        case Button::Confirm:
            if (selectedBeatmap_) selectBeatmap(*selectedBeatmap_);  // a second selection plays it
            break;
        case Button::Back:
            if (!filter_.empty()) setFilter({});  // the first Back clears the search
            else backRequest_ = true;
            break;
        case Button::Mods:
            modMenuRequest_ = true;
            break;
        default:
            break;
        case Button::BestScore:
            if (!board_.empty()) {
                sounds_.push_back("menuhit");
                scoreRequest_ = board_.front().score;
            }
            break;
    }
}

std::optional<SongSelectScene::MusicRequest> SongSelectScene::takeMusicRequest() {
    auto r = std::move(musicRequest_);
    musicRequest_.reset();
    return r;
}
std::vector<std::string> SongSelectScene::neighbourBackgrounds(int reach) const {
    std::vector<std::string> out;
    if (selectedItem_ < 0) return out;
    for (int d = 1; d <= reach; ++d) {
        for (int i : {selectedItem_ + d, selectedItem_ - d}) {
            if (i < 0 || i >= static_cast<int>(items_.size()) || items_[static_cast<size_t>(i)].beatmaps.empty()) continue;
            const data::BeatmapInfo& b = library_.beatmaps()[items_[static_cast<size_t>(i)].beatmaps.front()];
            if (!b.backgroundFilename) continue;
            std::string path = library_.setPath(b.setDirectory) + "/" + *b.backgroundFilename;
            if (path != backgroundPath_ && std::find(out.begin(), out.end(), path) == out.end()) out.push_back(std::move(path));
        }
    }
    return out;
}
std::optional<std::string> SongSelectScene::takeBackgroundRequest() {
    auto r = std::move(backgroundRequest_);
    backgroundRequest_.reset();
    return r;
}
std::optional<size_t> SongSelectScene::takeStartRequest() {
    auto r = startRequest_;
    startRequest_.reset();
    return r;
}
bool SongSelectScene::takeBackRequest() {
    const bool r = backRequest_;
    backRequest_ = false;
    return r;
}
std::vector<std::string> SongSelectScene::takeSounds() {
    std::vector<std::string> r;
    r.swap(sounds_);
    return r;
}

void SongSelectScene::drawSetItem(gfx::SpriteBatch& b, const Item& item) const {
    // MenuItemBackground: tinted menu-button-background at alpha 0.8, title (32, 25), creator (150, 60).
    const gfx::TextureRegion bg = tex_.texture("menu-button-background");
    if (item.position.y > height_ || item.position.y < -bgHeight_) return;
    const gfx::Rgba8 rowColor = withAlphaOf(skinColor(skin_, "MenuItemDefaultColor", rgbf(240 / 255.f, 150 / 255.f, 0)), 0.8f);
    if (solidRows_) fillRect(b, item.position.x, item.position.y + 6, width_ - item.position.x + 10, rowHeight_ - 12, rowColor);
    else if (bg.valid()) b.drawQuad(bg, item.position.x, item.position.y, static_cast<float>(bg.width), rowHeight_, rowColor);
    const gfx::BitmapFont& font = ui_.mainFont();
    font.draw(b, font.ellipsize(item.title, width_ - item.position.x - 40), item.position.x + 32, item.position.y + 25);
    font.draw(b, item.creator, item.position.x + 150, item.position.y + 60);
}

void SongSelectScene::drawDifficulty(gfx::SpriteBatch& b, size_t libraryIndex, Vector2 pos, bool selected) const {
    const data::BeatmapInfo& info = library_.beatmaps()[libraryIndex];
    const gfx::TextureRegion bg = tex_.texture("menu-button-background");
    if (pos.y > height_ || pos.y < -rowHeight_) return;
    const gfx::Rgba8 color = selected ? skinColor(skin_, "MenuItemVersionsSelectedColor", rgbf(1, 1, 1))
                                      : skinColor(skin_, "MenuItemVersionsDefaultColor", rgbf(25 / 255.f, 25 / 255.f, 240 / 255.f));
    const gfx::Rgba8 textColor = selected ? skinColor(skin_, "MenuItemSelectedTextColor", rgbf(0, 0, 0))
                                          : skinColor(skin_, "MenuItemDefaultTextColor", rgbf(1, 1, 1));
    if (solidRows_) fillRect(b, pos.x, pos.y + 6, width_ - pos.x + 10, rowHeight_ - 12, withAlphaOf(color, 0.8f));
    else if (bg.valid()) b.drawQuad(bg, pos.x, pos.y, static_cast<float>(bg.width), rowHeight_, withAlphaOf(color, 0.8f));
    // Children inherit the item's alpha (0.8).
    const gfx::BitmapFont& font = ui_.mainFont();
    font.draw(b, font.ellipsize(info.version + " (" + info.creator + ")", width_ - pos.x - 40), pos.x + 32, pos.y + 22,
              withAlphaOf(textColor, 0.8f));

    // Stars: one per whole star at (60 + 52 i, 50), plus one scaled by the fraction.
    const gfx::TextureRegion star = tex_.texture("star");
    const float diff = std::min(starsOf(info), 10.f);
    const int whole = static_cast<int>(diff);
    const float fraction = diff - static_cast<float>(whole);
    for (int j = 0; j < whole && j < 10; ++j) drawRegion(b, star, pos.x + 60 + 52 * j, pos.y + 50, withAlphaOf({}, 0.8f));
    if (fraction > 0 && whole != 10 && star.valid()) {
        // Scaled around its centre.
        const float cx = pos.x + 60 + 52 * whole + star.width / 2.f, cy = pos.y + 50 + star.height / 2.f;
        b.drawQuad(star, cx - star.width * fraction / 2, cy - star.height * fraction / 2, star.width * fraction,
                   star.height * fraction, withAlphaOf({}, 0.8f));
    }
    // The best local mark at (25, 55). Cached: sorting the scores for every difficulty every frame was
    // measurable on the Vita (the cache is cleared by reload(), after each play).
    auto cached = markCache_.find(info.md5);
    if (cached == markCache_.end()) cached = markCache_.emplace(info.md5, scores_.bestMark(info.md5, difficultyOf(info))).first;
    if (const auto& mark = cached->second)
        drawRegion(b, tex_.texture("ranking-" + *mark + "-small"), pos.x + 25, pos.y + 55, withAlphaOf({}, 0.8f));
}

void SongSelectScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    // Background: the beatmap's, scaled to the width and centred vertically; menu-background otherwise.
    gfx::TextureRegion bg = background_.valid() ? background_ : tex_.texture("menu-background");
    if (bg.valid()) {
        const float h = static_cast<float>(bg.height) * width_ / static_cast<float>(bg.width);
        const float lum = background_.valid() ? backgroundLuminance_ : 1.f;
        b.drawQuad(bg, 0, (height_ - h) / 2, width_, h, rgbf(lum, lum, lum));
    }

    if (items_.empty()) {
        // "There are no songs in library, try using the beatmap downloader."
        const std::string text = favoritesOnly_    ? tr("No favourite beatmaps. Circle shows every beatmap.")
                                 : filter_.empty() ? tr("There are no songs in library. Put .osz files in ux0:data/osudroid/import/.")
                                                   : tr("No beatmaps match this search. Circle clears it.") + " (" + filter_ + ")";
        const gfx::BitmapFont& caption = ui_.captionFont();
        const auto m = caption.measure(text);
        caption.draw(b, text, width_ / 2 - m.width / 2, height_ / 2 - m.height / 2);
    }

    for (const Item& item : items_) {
        if (static_cast<int>(item.setIndex) == selectedItem_) {
            for (size_t d = 0; d < item.beatmaps.size() && d < item.difficultyPositions.size(); ++d)
                drawDifficulty(b, item.beatmaps[d], item.difficultyPositions[d], selectedBeatmap_ == item.beatmaps[d]);
        } else {
            drawSetItem(b, item);
        }
    }

    // The scoreboard: rows unfold from y 146 (0.8 x (row height - 32) apart upstream: 60 px), each a dark
    // panel with the small rank, "#n name / Score", and mods / accuracy / lead on the right.
    if (!board_.empty()) {
        const gfx::BitmapFont& small = ui_.smallFont();
        const gfx::BitmapFont& xs = ui_.xs();
        for (size_t i = 0; i < board_.size(); ++i) {
            const float y = kBoardTop + boardAppear_ * static_cast<float>(i) * kBoardStep - boardScroll_;
            if (y < kBoardTop - kBoardStep || y > height_ - 110) continue;
            const BoardRow& row = board_[i];
            const float panel[12] = {-10, y, kBoardWidth, y, kBoardWidth, y + kBoardStep - 4,
                                     -10, y, kBoardWidth, y + kBoardStep - 4, -10, y + kBoardStep - 4};
            b.drawTriangles(panel, 6, gfx::Rgba8{0, 0, 0, 140});
            const gfx::TextureRegion mark = tex_.texture("ranking-" + row.mark + "-small");
            if (mark.valid()) {
                const float s = std::min(1.f, (kBoardStep - 12) / static_cast<float>(mark.height));
                b.drawQuad(mark, 8, y + (kBoardStep - 4 - mark.height * s) / 2, mark.width * s, mark.height * s);
            }
            small.draw(b, small.ellipsize(row.title.substr(0, row.title.find('\n')), 220), 60, y + 4);
            xs.draw(b, row.title.substr(row.title.find('\n') + 1), 60, y + 4 + small.lineHeight());
            // Right column, right-aligned: mods, accuracy, lead.
            float ty = y + 2;
            size_t start = 0;
            while (start <= row.detail.size()) {
                const size_t end = row.detail.find('\n', start);
                const std::string line = row.detail.substr(start, end == std::string::npos ? std::string::npos : end - start);
                const auto m = xs.measure(line);
                xs.draw(b, line, kBoardWidth - 8 - m.width, ty);
                ty += xs.lineHeight() - 2;
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
    }

    // Front layer: songselect-top (stretched to 184 px high, at x = -1640, alpha 0.6) and the info texts.
    const gfx::TextureRegion top = ui_.texture("songselect-top");
    if (top.valid())
        b.drawQuad(top, -1640, 0, static_cast<float>(top.width) * top.height / 184.f, 184, withAlphaOf({}, 0.6f));
    if (selectedBeatmap_) {
        const gfx::BitmapFont& font = ui_.mainFont();
        const gfx::BitmapFont& middle = ui_.middleFont();
        const gfx::BitmapFont& small = ui_.smallFont();
        // Every line stays inside songselect-top's band (it narrows lower down): long lines shrink to fit.
        // Lines are spaced by their glyphs (ascent + a little), not the fonts' full line height, so the five
        // lines fit the band's 172 px.
        float y = 0;
        drawInBand(b, font, font.ellipsize(metadataText_, width_ - 80), 70, y, {});
        y += font.lineHeight() - 4;
        drawInBand(b, middle, creatorText_, 70, y, {});
        y += middle.lineHeight() - 6;
        drawInBand(b, middle, lengthText_, 4, y, lengthColor_);
        y += middle.lineHeight() - 6;
        drawInBand(b, middle, hitObjectsText_, 4, y, {});
        y += middle.lineHeight() - 6;
        drawInBand(b, small, difficultyText_, 4, y, difficultyColor_);
    }

    // Back button at the bottom-left.
    const gfx::TextureRegion back = tex_.texture("menu-back");
    if (back.valid()) drawRegion(b, back, 0, height_ - static_cast<float>(back.height), {});
    const gfx::TextureRegion modsButton = tex_.texture("selection-mods");
    if (modsButton.valid())
        drawRegion(b, modsButton, static_cast<float>(back.valid() ? back.width : 0), height_ - static_cast<float>(modsButton.height), {});
    // selection-options and selection-random follow (their "-over" images while held).
    for (int index : {2, 3}) {
        const std::string name = index == 2 ? "selection-options" : "selection-random";
        gfx::TextureRegion r = tex_.texture(pressedBottom_ == index && tex_.has(name + "-over") ? name + "-over" : name);
        if (r.valid()) drawRegion(b, r, bottomButtonX(index), height_ - static_cast<float>(r.height), {});
    }

    // The local profile, after the buttons.
    if (profile_.valid) {
        const Vector2 pp = profilePanelPosition();
        b.pushTransform(gfx::Affine::translation(pp.x, pp.y) * gfx::Affine::scaling(kProfilePanelScale, kProfilePanelScale));
        drawProfilePanel(b, ui_, profile_, 0, 0);
        b.popTransform();
    }

    // The sort order and search filter, right above the profile panel: always while filtering, briefly after a
    // change (drawn after the bottom bar so the panel does not cover it).
    if (sortNoticeTime_ > 0 || !filter_.empty() || favoritesOnly_) {
        const gfx::BitmapFont& small = ui_.smallFont();
        std::string text = tr("Sort:") + " " + tr(sortOrderName(sortOrder_));
        if (!filter_.empty()) text += "   " + tr("Search:") + " " + small.ellipsize(filter_, 300);
        if (favoritesOnly_) text += "   " + tr("Favourites only");
        text += "   " + tr("{l} Random  {r} Sort  {start} Search  {select} Properties");
        const float mw = measureHint(ui_, small, text), mh = small.lineHeight();
        const Vector2 pp = profilePanelPosition();
        const float x = std::max(16.f, std::min(pp.x, width_ - mw - 16)), y = pp.y - mh - 14;
        const float box[12] = {x - 8, y - 4, x + mw + 8, y - 4, x + mw + 8, y + mh + 4,
                               x - 8, y - 4, x + mw + 8, y + mh + 4, x - 8, y + mh + 4};
        b.drawTriangles(box, 6, gfx::Rgba8{0, 0, 0, 160});
        drawHint(b, ui_, small, text, x, y);
    }

    if (propsOpen_) drawProperties(b);
    if (filterOpen_) drawFilter(b);
}

Vector2 SongSelectScene::profilePanelPosition() const {
    const gfx::TextureRegion random = tex_.texture("selection-random");
    const float x = bottomButtonX(3) + (random.valid() ? static_cast<float>(random.width) : 0) + 16;
    return {x, height_ - kProfilePanelHeight * kProfilePanelScale};
}

} // namespace odv::ui
