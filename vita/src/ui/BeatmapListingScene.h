#pragma once
// The beatmap downloader (com.osudroid.beatmaplisting.BeatmapListing) on the Vita: search the
// osu.direct or catboy.best (Mino) mirror, filter by ranked status, sort, page through the results,
// preview a difficulty's audio and download a set (with or without video) into the library.
//
// The scene does no networking: it raises requests (search, next page, download, preview, cover
// image) and the host answers them (setResults, setDownloadState, setThumbnail, ...).
//
// Touch: the search field opens the keyboard; the mirror, sort, order and status buttons cycle; a
// card's buttons preview and download; dragging scrolls (the next page loads near the end).
// Buttons: Up/Down select a card, Cross downloads, Square downloads without video, Triangle previews,
// L the mirror, R the sort, SELECT the status filter, START the search field, Circle back.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "net/BeatmapMirror.h"
#include "ui/UiResources.h"

namespace odv::ui {

class BeatmapListingScene {
public:
    BeatmapListingScene(const UiResources& ui, int resWidth = 1280, int resHeight = 725);

    void touchDown(Vector2 p);
    void touchMove(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Up, Down, Download, DownloadNoVideo, Preview, Mirror, Sort, Status, Search, Back };
    void press(Button b);
    void update(float dt);
    void draw(gfx::SpriteBatch& b) const;

    // Requests for the host (each taken once).
    struct SearchRequest {
        net::Mirror mirror;
        net::SearchQuery query;
        bool append;  // the next page of the same search
        int generation;
    };
    std::optional<SearchRequest> takeSearchRequest();
    struct DownloadRequest {
        net::BeatmapSetModel set;
        bool withVideo;
        std::string url, filename;
    };
    std::optional<DownloadRequest> takeDownloadRequest();
    // A preview to play (a beatmap id and its URL), or a stop (id 0).
    struct PreviewRequest {
        int64_t beatmapId;
        std::string url;
    };
    std::optional<PreviewRequest> takePreviewRequest();
    // Cover images the visible cards still need: set id and URL (asked once each).
    std::vector<std::pair<int64_t, std::string>> takeThumbnailRequests();
    bool takeQueryEditRequest();  // the search field was tapped: the host shows the keyboard
    bool takeBackRequest();
    bool takeCancelDownloadRequest();
    // "Import your own - Maps and Skins [FTP]": the host starts or stops an FTP server on import/.
    bool takeImportFtpToggle();
    bool takeUsbRequest();  // the import button in USB mode: copy maps and skins over USB
    // The FTP | USB switch: which transfer the import button starts.
    void setUsbMode(bool usb) { usbMode_ = usb; }
    bool usbMode() const { return usbMode_; }
    bool takeModeChange();
    std::vector<std::string> takeSounds();

    // Answers from the host.
    void setQuery(std::string query);  // starts a new search
    void setResults(int generation, std::vector<net::BeatmapSetModel> sets, bool append);
    void setSearchError(int generation, std::string message);
    void setThumbnail(int64_t setId, gfx::TextureRegion region);
    enum class DownloadPhase { None, Downloading, Importing, Done, Failed };
    void setDownloadState(DownloadPhase phase, float progress, std::string text);
    void setPreviewPlaying(int64_t beatmapId);  // 0: none
    // The import FTP server's state: on with its address, or off ("L1 + R1 to Scan").
    void setImportFtp(bool on, std::string text);

    // State, for tests and the host.
    const std::vector<net::BeatmapSetModel>& results() const { return sets_; }
    int selected() const { return selected_; }
    bool loading() const { return loading_; }
    net::Mirror mirror() const { return mirror_; }
    int generation() const { return generation_; }
    // The mirror that answered when the chosen one failed: downloads and later pages use it too.
    void setMirror(net::Mirror m) { mirror_ = m; }
    const net::SearchQuery& query() const { return query_; }
    bool downloading() const { return phase_ == DownloadPhase::Downloading || phase_ == DownloadPhase::Importing; }
    // Thumbnails the host loaded; it frees them when the scene closes.
    const std::map<int64_t, gfx::TextureRegion>& thumbnails() const { return thumbs_; }

    static constexpr float kTop = 150, kCardHeight = 132, kCardX = 40, kCardWidth = 1200;

private:
    const UiResources& ui_;
    float width_, height_;
    net::Mirror mirror_ = net::Mirror::OsuDirect;
    net::SearchQuery query_;
    std::vector<net::BeatmapSetModel> sets_;
    bool loading_ = false, hasMore_ = true;
    int generation_ = 0;
    std::string error_;
    int selected_ = -1;
    float scroll_ = 0, velocity_ = 0, elapsed_ = 0, lastMove_ = 0;
    std::map<int64_t, gfx::TextureRegion> thumbs_;
    std::map<int64_t, bool> thumbAsked_;
    std::optional<SearchRequest> searchRequest_;
    std::optional<DownloadRequest> downloadRequest_;
    std::optional<PreviewRequest> previewRequest_;
    bool queryEdit_ = false, back_ = false, cancelDownload_ = false;
    std::vector<std::string> sounds_;
    DownloadPhase phase_ = DownloadPhase::None;
    float progress_ = 0;
    std::string downloadText_;
    float downloadTextTime_ = 0;
    int64_t previewing_ = 0;
    bool importFtpOn_ = false, importToggle_ = false;
    bool usbRequest_ = false;
    bool usbMode_ = false, modeChanged_ = false;
    std::string importFtpText_ = "{l} + {r} to Scan";  // beside the import button

    struct Touch {
        bool active = false, dragging = false;
        Vector2 start, last;
    } touch_;

    void search(bool append);
    void requestDownload(int index, bool withVideo);
    void togglePreview(int index);
    float contentHeight() const;
    float maxScroll() const;
    int cardAt(Vector2 p) const;
    void ensureVisible(int index);

    // Top-bar controls and card buttons (rectangles in virtual pixels).
    struct Rect {
        float x, y, w, h;
        bool contains(Vector2 p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    };
    Rect searchField() const { return {150, 20, 560, 52}; }
    Rect mirrorButton() const { return {730, 20, 160, 52}; }
    Rect sortButton() const { return {900, 20, 220, 52}; }
    Rect orderButton() const { return {1130, 20, 52, 52}; }
    Rect statusButton() const { return {150, 84, 260, 48}; }
    Rect modeButton() const { return {425, 84, 120, 48}; }
    Rect importButton() const { return {555, 84, 385, 48}; }
    Rect backButton() const { return {20, 20, 110, 52}; }
    Rect previewButton(int index) const;
    Rect downloadButton(int index) const;
};

} // namespace odv::ui
