#include "ui/ButtonHints.h"
#include "ui/I18n.h"
#include "ui/BeatmapListingScene.h"

#include <algorithm>
#include <tuple>
#include <cmath>
#include <cstdio>

#include "ui/UiDraw.h"

namespace odv::ui {

using i18n::tr;

namespace {

const gfx::Rgba8 kBackground{0x16, 0x16, 0x20, 255};
const gfx::Rgba8 kBar{0x20, 0x20, 0x2C, 255};
const gfx::Rgba8 kCard{0x1E, 0x1E, 0x2A, 255};
const gfx::Rgba8 kAccent{0xC2, 0xCA, 0xFF, 255};
const gfx::Rgba8 kSubtext{0xA0, 0xA4, 0xB8, 255};

void fill(gfx::SpriteBatch& b, float x, float y, float w, float h, gfx::Rgba8 c) {
    const float q[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
    b.drawTriangles(q, 6, c);
}

// RankedStatus colours, roughly as the listing's status badges.
gfx::Rgba8 statusColor(net::RankedStatus s) {
    switch (s) {
        case net::RankedStatus::Ranked:
        case net::RankedStatus::Approved: return {0x64, 0xD8, 0x6E, 255};
        case net::RankedStatus::Qualified: return {0x66, 0xCC, 0xFF, 255};
        case net::RankedStatus::Loved: return {0xFF, 0x66, 0xAA, 255};
        default: return {0x9A, 0x9A, 0x9A, 255};
    }
}

// The status filter cycle: any, then RankedStatus in the listing's order.
const std::optional<net::RankedStatus> kStatuses[] = {
    std::nullopt, net::RankedStatus::Ranked, net::RankedStatus::Approved, net::RankedStatus::Qualified,
    net::RankedStatus::Loved, net::RankedStatus::Pending, net::RankedStatus::WorkInProgress, net::RankedStatus::Graveyard,
};

// No %lld / %zu here or anywhere: the Vita's newlib printf does not take them (the arguments after one are
// misread; a following %s crashed the downloader).
std::string lengthText(int64_t sec) {
    if (sec < 0) sec = 0;
    const int s = static_cast<int>(sec % 60);
    return std::to_string(sec / 60) + (s < 10 ? ":0" : ":") + std::to_string(s);
}

} // namespace

BeatmapListingScene::BeatmapListingScene(const UiResources& ui, int resWidth, int resHeight)
    : ui_(ui), width_(static_cast<float>(resWidth)), height_(static_cast<float>(resHeight)) {
    search(false);  // the listing opens on the newest ranked-date order
}

void BeatmapListingScene::search(bool append) {
    if (append && (!hasMore_ || loading_)) return;
    if (!append) {
        ++generation_;
        sets_.clear();
        selected_ = -1;
        scroll_ = 0;
        hasMore_ = true;
        query_.offset = 0;
    }
    error_.clear();
    loading_ = true;
    searchRequest_ = SearchRequest{mirror_, query_, append, generation_};
}

void BeatmapListingScene::setQuery(std::string query) {
    query_.query = std::move(query);
    search(false);
}

void BeatmapListingScene::setResults(int generation, std::vector<net::BeatmapSetModel> sets, bool append) {
    if (generation != generation_) return;  // an older search
    loading_ = false;
    // A page shorter than the limit is the last one (BeatmapListing stops asking then).
    hasMore_ = static_cast<int>(sets.size()) >= query_.limit / 2;
    query_.offset += query_.limit;
    if (!append) {
        sets_.clear();
        // Covers asked for but never delivered (the host skips those of an older result list) are asked again.
        for (auto it = thumbAsked_.begin(); it != thumbAsked_.end();) {
            if (thumbs_.count(it->first)) ++it;
            else it = thumbAsked_.erase(it);
        }
    }
    for (auto& s : sets) {
        // Mirrors can repeat a set across pages: keep the first.
        if (std::none_of(sets_.begin(), sets_.end(), [&](const net::BeatmapSetModel& o) { return o.id == s.id; }))
            sets_.push_back(std::move(s));
    }
    if (selected_ < 0 && !sets_.empty()) selected_ = 0;
}

void BeatmapListingScene::setSearchError(int generation, std::string message) {
    if (generation != generation_) return;
    loading_ = false;
    error_ = std::move(message);
}

void BeatmapListingScene::setThumbnail(int64_t setId, gfx::TextureRegion region) { thumbs_[setId] = region; }

void BeatmapListingScene::setDownloadState(DownloadPhase phase, float progress, std::string text) {
    phase_ = phase;
    progress_ = std::clamp(progress, 0.f, 1.f);
    downloadText_ = std::move(text);
    downloadTextTime_ = phase == DownloadPhase::Done || phase == DownloadPhase::Failed ? 4.f : 0.f;
}

void BeatmapListingScene::setPreviewPlaying(int64_t beatmapId) { previewing_ = beatmapId; }

void BeatmapListingScene::requestDownload(int index, bool withVideo) {
    if (index < 0 || index >= static_cast<int>(sets_.size())) return;
    if (downloading()) {
        sounds_.push_back("menuback");
        return;
    }
    const net::BeatmapSetModel& set = sets_[static_cast<size_t>(index)];
    // Without video only when the set has one and the mirror can leave it out.
    const bool video = withVideo || !set.hasVideo || !net::mirrorSupportsNoVideo(mirror_);
    downloadRequest_ = DownloadRequest{set, video, net::downloadUrl(mirror_, set.id, video), net::downloadFilename(set, !video)};
    phase_ = DownloadPhase::Downloading;
    progress_ = 0;
    downloadText_ = "Connecting...";
    sounds_.push_back("menuhit");
}

void BeatmapListingScene::togglePreview(int index) {
    if (index < 0 || index >= static_cast<int>(sets_.size())) return;
    const net::BeatmapSetModel& set = sets_[static_cast<size_t>(index)];
    if (set.beatmaps.empty()) return;
    // The listing previews the hardest difficulty's audio (all share the song).
    const int64_t id = set.beatmaps.back().id;
    if (previewing_ == id) previewRequest_ = PreviewRequest{0, {}};
    else previewRequest_ = PreviewRequest{id, net::previewUrl(mirror_, id)};
    sounds_.push_back("menuclick");
}

float BeatmapListingScene::contentHeight() const {
    return static_cast<float>(sets_.size()) * kCardHeight + 80;
}

float BeatmapListingScene::maxScroll() const { return std::max(0.f, contentHeight() - (height_ - kTop - 50)); }

int BeatmapListingScene::cardAt(Vector2 p) const {
    if (p.y < kTop || p.y > height_ - 50 || p.x < kCardX || p.x > kCardX + kCardWidth) return -1;
    const int i = static_cast<int>((p.y - kTop + scroll_) / kCardHeight);
    return i >= 0 && i < static_cast<int>(sets_.size()) ? i : -1;
}

BeatmapListingScene::Rect BeatmapListingScene::previewButton(int index) const {
    const float y = kTop + static_cast<float>(index) * kCardHeight - scroll_;
    return {kCardX + kCardWidth - 230, y + 34, 100, 56};
}

BeatmapListingScene::Rect BeatmapListingScene::downloadButton(int index) const {
    const float y = kTop + static_cast<float>(index) * kCardHeight - scroll_;
    return {kCardX + kCardWidth - 120, y + 34, 100, 56};
}

void BeatmapListingScene::ensureVisible(int index) {
    if (index < 0) return;
    const float top = static_cast<float>(index) * kCardHeight;
    const float view = height_ - kTop - 50;
    if (top < scroll_) scroll_ = top;
    else if (top + kCardHeight > scroll_ + view) scroll_ = top + kCardHeight - view;
    scroll_ = std::clamp(scroll_, 0.f, maxScroll());
}

void BeatmapListingScene::press(Button b) {
    const int count = static_cast<int>(sets_.size());
    switch (b) {
        case Button::Up:
            if (count > 0) selected_ = std::max(0, selected_ - 1);
            ensureVisible(selected_);
            break;
        case Button::Down:
            if (count > 0) selected_ = std::min(count - 1, selected_ + 1);
            ensureVisible(selected_);
            break;
        case Button::Download: requestDownload(selected_, true); break;
        case Button::DownloadNoVideo: requestDownload(selected_, false); break;
        case Button::Preview: togglePreview(selected_); break;
        case Button::Mirror:
            mirror_ = mirror_ == net::Mirror::OsuDirect ? net::Mirror::Catboy : net::Mirror::OsuDirect;
            sounds_.push_back("menuclick");
            search(false);
            break;
        case Button::Sort:
            query_.sort = static_cast<net::SortType>((static_cast<int>(query_.sort) + 1) % net::kSortTypeCount);
            sounds_.push_back("menuclick");
            search(false);
            break;
        case Button::Status: {
            size_t i = 0;
            for (size_t k = 0; k < std::size(kStatuses); ++k)
                if (kStatuses[k] == query_.status) i = k;
            query_.status = kStatuses[(i + 1) % std::size(kStatuses)];
            sounds_.push_back("menuclick");
            search(false);
            break;
        }
        case Button::Search: queryEdit_ = true; break;
        case Button::Back:
            if (downloading()) {
                cancelDownload_ = true;  // Circle first cancels a running download
            } else {
                back_ = true;
                sounds_.push_back("menuback");
            }
            break;
    }
}

void BeatmapListingScene::touchDown(Vector2 p) {
    touch_ = Touch{};
    touch_.active = true;
    touch_.start = touch_.last = p;
    velocity_ = 0;
}

void BeatmapListingScene::touchMove(Vector2 p) {
    if (!touch_.active) return;
    if (!touch_.dragging && std::fabs(p.y - touch_.start.y) > 14 && touch_.start.y >= kTop) touch_.dragging = true;
    if (touch_.dragging) {
        const float dy = p.y - touch_.last.y;
        scroll_ = std::clamp(scroll_ - dy, 0.f, maxScroll());
        const float dt = std::max(1e-3f, elapsed_ - lastMove_);
        velocity_ = -dy / dt;
        lastMove_ = elapsed_;
    }
    touch_.last = p;
}

void BeatmapListingScene::touchUp(Vector2 p) {
    if (!touch_.active) return;
    const bool tap = !touch_.dragging && p.getDistance(touch_.start) < 30;
    if (!touch_.dragging || elapsed_ - lastMove_ > 0.1f) velocity_ = 0;
    touch_ = Touch{};
    if (!tap) return;
    if (backButton().contains(p)) press(Button::Back);
    else if (searchField().contains(p)) queryEdit_ = true;
    else if (mirrorButton().contains(p)) press(Button::Mirror);
    else if (sortButton().contains(p)) press(Button::Sort);
    else if (orderButton().contains(p)) {
        query_.descending = !query_.descending;
        sounds_.push_back("menuclick");
        search(false);
    } else if (statusButton().contains(p)) press(Button::Status);
    else if (modeButton().contains(p)) {
        sounds_.push_back("menuclick");
        usbMode_ = !usbMode_;
        modeChanged_ = true;
    } else if (importButton().contains(p)) {
        sounds_.push_back("menuclick");
        (usbMode_ ? usbRequest_ : importToggle_) = true;
    } else if (const int i = cardAt(p); i >= 0) {
        selected_ = i;
        if (previewButton(i).contains(p)) togglePreview(i);
        else if (downloadButton(i).contains(p)) requestDownload(i, true);
    }
}

void BeatmapListingScene::update(float dt) {
    elapsed_ += dt;
    if (!touch_.active && velocity_ != 0) {
        scroll_ = std::clamp(scroll_ + velocity_ * dt, 0.f, maxScroll());
        const float decel = 2400 * dt;
        velocity_ = std::fabs(velocity_) <= decel ? 0 : velocity_ - std::copysign(decel, velocity_);
    }
    if (downloadTextTime_ > 0) {
        downloadTextTime_ -= dt;
        if (downloadTextTime_ <= 0 && (phase_ == DownloadPhase::Done || phase_ == DownloadPhase::Failed)) {
            phase_ = DownloadPhase::None;
            downloadText_.clear();
        }
    }
    // The next page, when the end is in view (BeatmapListing's scroll listener).
    if (!loading_ && hasMore_ && !sets_.empty() && scroll_ >= maxScroll() - kCardHeight * 2) search(true);
}

std::optional<BeatmapListingScene::SearchRequest> BeatmapListingScene::takeSearchRequest() {
    auto r = std::move(searchRequest_);
    searchRequest_.reset();
    return r;
}
std::optional<BeatmapListingScene::DownloadRequest> BeatmapListingScene::takeDownloadRequest() {
    auto r = std::move(downloadRequest_);
    downloadRequest_.reset();
    return r;
}
std::optional<BeatmapListingScene::PreviewRequest> BeatmapListingScene::takePreviewRequest() {
    auto r = std::move(previewRequest_);
    previewRequest_.reset();
    return r;
}
std::vector<std::pair<int64_t, std::string>> BeatmapListingScene::takeThumbnailRequests() {
    std::vector<std::pair<int64_t, std::string>> out;
    const int first = std::max(0, static_cast<int>(scroll_ / kCardHeight));
    const int last = std::min(static_cast<int>(sets_.size()) - 1, first + static_cast<int>((height_ - kTop) / kCardHeight) + 1);
    for (int i = first; i <= last; ++i) {
        const net::BeatmapSetModel& s = sets_[static_cast<size_t>(i)];
        if (s.thumbnail.empty() || thumbAsked_[s.id]) continue;
        thumbAsked_[s.id] = true;
        out.emplace_back(s.id, s.thumbnail);
    }
    return out;
}
bool BeatmapListingScene::takeQueryEditRequest() {
    const bool r = queryEdit_;
    queryEdit_ = false;
    return r;
}
bool BeatmapListingScene::takeBackRequest() {
    const bool r = back_;
    back_ = false;
    return r;
}
bool BeatmapListingScene::takeModeChange() {
    const bool r = modeChanged_;
    modeChanged_ = false;
    return r;
}
bool BeatmapListingScene::takeUsbRequest() {
    const bool r = usbRequest_;
    usbRequest_ = false;
    return r;
}
bool BeatmapListingScene::takeImportFtpToggle() {
    const bool r = importToggle_;
    importToggle_ = false;
    return r;
}
void BeatmapListingScene::setImportFtp(bool on, std::string text) {
    importFtpOn_ = on;
    importFtpText_ = std::move(text);
}
bool BeatmapListingScene::takeCancelDownloadRequest() {
    const bool r = cancelDownload_;
    cancelDownload_ = false;
    return r;
}
std::vector<std::string> BeatmapListingScene::takeSounds() {
    std::vector<std::string> s;
    s.swap(sounds_);
    return s;
}

void BeatmapListingScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    fill(b, 0, 0, width_, height_, kBackground);
    const gfx::BitmapFont& font = ui_.mainFont();
    const gfx::BitmapFont& small = ui_.smallFont();

    // Cards.
    for (size_t i = 0; i < sets_.size(); ++i) {
        const float y = kTop + static_cast<float>(i) * kCardHeight - scroll_;
        if (y + kCardHeight < kTop - kCardHeight || y > height_) continue;
        const net::BeatmapSetModel& s = sets_[i];
        const bool sel = static_cast<int>(i) == selected_;
        fillRoundedRect(b, kCardX, y + 6, kCardWidth, kCardHeight - 12, 14, sel ? withAlpha(kAccent, 0.18f) : kCard);
        // Cover (card.jpg, 400x140 upstream), 300x105 here.
        float textX = kCardX + 20;
        auto thumb = thumbs_.find(s.id);
        if (thumb != thumbs_.end() && thumb->second.valid()) {
            b.drawQuad(thumb->second, kCardX + 12, y + 14, 300, 105);
            textX = kCardX + 330;
        } else if (!s.thumbnail.empty()) {
            fill(b, kCardX + 12, y + 14, 300, 105, gfx::Rgba8{0x2A, 0x2A, 0x38, 255});
            textX = kCardX + 330;
        }
        const float textW = kCardX + kCardWidth - 250 - textX;
        font.draw(b, font.ellipsize(s.artist + " - " + s.title, textW), textX, y + 16);
        small.draw(b, small.ellipsize(tr("Mapped by") + " " + s.creator, textW), textX, y + 52, kSubtext);
        // Status, difficulties and their star range, length and BPM of the hardest.
        const std::string status = tr(net::rankedStatusName(s.status));
        small.draw(b, status, textX, y + 82, statusColor(s.status));
        char info[160];
        const net::BeatmapModel& hard = s.beatmaps.back();
        std::snprintf(info, sizeof(info), "%u %s  |  %.2f - %.2f %s  |  %s  |  %.0f BPM%s", static_cast<unsigned>(s.beatmaps.size()),
                      tr(s.beatmaps.size() == 1 ? "Difficulty" : "Difficulties").c_str(), s.beatmaps.front().starRating, hard.starRating,
                      tr("Stars").c_str(), lengthText(hard.lengthSec).c_str(), hard.bpm,
                      s.hasVideo ? ("  |  " + tr("Video")).c_str() : "");
        small.draw(b, small.ellipsize(info, textW - small.measure(status).width - 20), textX + small.measure(status).width + 20, y + 82,
                   kSubtext);
        // Buttons.
        const Rect pv = previewButton(static_cast<int>(i)), dl = downloadButton(static_cast<int>(i));
        const bool playing = !s.beatmaps.empty() && previewing_ == s.beatmaps.back().id;
        fillRoundedRect(b, pv.x, pv.y, pv.w, pv.h, 10, playing ? kAccent : gfx::Rgba8{0x34, 0x36, 0x48, 255});
        const std::string pvText = tr(playing ? "Stop" : "Play");
        small.draw(b, pvText, pv.x + (pv.w - small.measure(pvText).width) / 2, pv.y + (pv.h - small.lineHeight()) / 2,
                   playing ? kBackground : gfx::Rgba8{});
        fillRoundedRect(b, dl.x, dl.y, dl.w, dl.h, 10, gfx::Rgba8{0x34, 0x36, 0x48, 255});
        const gfx::TextureRegion icon = ui_.texture("download");
        if (icon.valid()) {
            const float s2 = std::min(36.f / icon.width, 36.f / icon.height);
            b.drawQuad(icon, dl.x + (dl.w - icon.width * s2) / 2, dl.y + (dl.h - icon.height * s2) / 2, icon.width * s2, icon.height * s2);
        } else {
            small.draw(b, "Get", dl.x + (dl.w - small.measure("Get").width) / 2, dl.y + (dl.h - small.lineHeight()) / 2);
        }
    }
    if (sets_.empty()) {
        const std::string text = loading_ ? tr("Searching") + " " + std::string(net::mirrorName(mirror_)) + "..."
                                 : !error_.empty() ? error_
                                                   : tr("No beatmaps found.");
        const auto m = font.measure(text);
        font.draw(b, font.ellipsize(text, width_ - 80), std::max(40.f, (width_ - m.width) / 2), 380);
    } else if (loading_) {
        const std::string text = tr("Loading more...");
        small.draw(b, text, (width_ - small.measure(text).width) / 2,
                   std::min(height_ - 80, kTop + static_cast<float>(sets_.size()) * kCardHeight - scroll_ + 10), kSubtext);
    }

    // Top bar.
    fill(b, 0, 0, width_, kTop - 6, kBar);
    auto button = [&](const Rect& r, const std::string& text, bool highlight) {
        fillRoundedRect(b, r.x, r.y, r.w, r.h, 10, highlight ? withAlpha(kAccent, 0.25f) : gfx::Rgba8{0x2C, 0x2E, 0x3E, 255});
        small.draw(b, small.ellipsize(text, r.w - 16), r.x + 10, r.y + (r.h - small.lineHeight()) / 2);
    };
    button(backButton(), tr("Back"), false);
    const Rect sf = searchField();
    fillRoundedRect(b, sf.x, sf.y, sf.w, sf.h, 10, gfx::Rgba8{0x10, 0x10, 0x18, 255});
    const gfx::TextureRegion searchIcon = ui_.texture("search");
    float qx = sf.x + 14;
    if (searchIcon.valid()) {
        const float s2 = 30.f / searchIcon.height;
        b.drawQuad(searchIcon, sf.x + 10, sf.y + (sf.h - 30) / 2, searchIcon.width * s2, 30);
        qx += searchIcon.width * s2 + 8;
    }
    if (query_.query.empty()) drawHint(b, ui_, small, tr("Search {start}"), qx, sf.y + (sf.h - small.lineHeight()) / 2, kSubtext);
    else small.draw(b, small.ellipsize(query_.query, sf.x + sf.w - qx - 10), qx, sf.y + (sf.h - small.lineHeight()) / 2);
    button(mirrorButton(), net::mirrorName(mirror_), false);
    button(sortButton(), tr("Sort:") + " " + tr(net::sortTypeName(query_.sort)), false);
    button(orderButton(), query_.descending ? "v" : "^", false);
    button(statusButton(), tr("Status:") + " " + tr(query_.status ? net::rankedStatusName(*query_.status) : "Any"), false);
    {
        // FTP | USB: the half in use is lit.
        const Rect m = modeButton();
        const Rect left{m.x, m.y, m.w / 2 - 2, m.h}, right{m.x + m.w / 2 + 2, m.y, m.w / 2 - 2, m.h};
        for (const auto& [r, label, lit] : {std::tuple<Rect, const char*, bool>{left, "FTP", !usbMode_},
                                            std::tuple<Rect, const char*, bool>{right, "USB", usbMode_}}) {
            fillRoundedRect(b, r.x, r.y, r.w, r.h, 10, lit ? withAlpha(kAccent, 0.45f) : gfx::Rgba8{0x2C, 0x2E, 0x3E, 255});
            small.draw(b, label, r.x + (r.w - small.measure(label).width) / 2, r.y + (r.h - small.lineHeight()) / 2,
                       lit ? gfx::Rgba8{} : kSubtext);
        }
    }
    button(importButton(), tr(usbMode_ ? "Import your own - Maps and Skins [USB]" : "Import your own - Maps and Skins [FTP]"),
           importFtpOn_);
    {
        // The FTP address (or how to scan) beside the button, in the small font when it fits, else smaller.
        const Rect ib = importButton();
        const float x = ib.x + ib.w + 12, room = width_ - x - 10;
        const gfx::BitmapFont& f = measureHint(ui_, small, importFtpText_) <= room ? small : ui_.xs();
        drawHint(b, ui_, f, tr(importFtpText_), x, ib.y + (ib.h - f.lineHeight()) / 2, importFtpOn_ ? kAccent : kSubtext);
    }

    // The buttons, in a bar at the bottom (the download bar takes its place while it shows).
    if (phase_ == DownloadPhase::None) {
        const float y = height_ - 44;
        fill(b, 0, y, width_, 44, kBar);
        drawHint(b, ui_, small, tr("{cross} Download   {square} No Video   {triangle} Preview   {l} Mirror   {r} Sort   {select} Status   {start} Search   {l} + {r} Scan"),
                 20, y + (44 - small.lineHeight()) / 2, kSubtext);
    }

    // Download bar.
    if (phase_ != DownloadPhase::None) {
        const float y = height_ - 50;
        fill(b, 0, y, width_, 50, kBar);
        if (phase_ == DownloadPhase::Downloading || phase_ == DownloadPhase::Importing) {
            fill(b, 0, y, width_ * (phase_ == DownloadPhase::Importing ? 1.f : progress_), 4, kAccent);
        }
        const gfx::Rgba8 color = phase_ == DownloadPhase::Failed ? gfx::Rgba8{255, 120, 120, 255} : gfx::Rgba8{};
        const float tx = 20 + small.measure(small.ellipsize(downloadText_, width_ - 240)).width;
        small.draw(b, small.ellipsize(downloadText_, width_ - 240), 20, y + (50 - small.lineHeight()) / 2, color);
        if (downloading()) drawHint(b, ui_, small, "   " + tr("{circle} Cancel"), tx, y + (50 - small.lineHeight()) / 2, color);
    }
}

} // namespace odv::ui
