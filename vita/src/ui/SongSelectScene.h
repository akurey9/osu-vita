#pragma once
// Song select: a port of the legacy SongMenu with BeatmapSetItem /
// BeatmapItem / MenuItemBackground, in osu!droid's virtual 1280-wide screen.
//
// Ported: the set list sorted by title, its arc layout (x = W / 1.85 + 200 x
// |cos(cy x pi / 2H)|), drag scrolling with fling and deceleration (1000 px/s^2),
// selecting a set (camera centres it, its difficulties unfold over 0.5 s with
// their own arc), selecting a difficulty (info texts, preview music request,
// background request with the 1 s luminance fade-in), tapping it again to
// play, best marks and star rows, songselect-top and the back button.
//
// The Vita adds buttons: Left/Right previous/next set, Up/Down previous/next
// difficulty, Cross selects/plays, Circle goes back.
//
// The selection-mods button opens the mod menu (ModMenuScene).
//
// Not ported: search/filter/sort menus, options/random buttons, the
// local/online scoreboard panel, the beatmap properties menu, favourites,
// collections, the scrollbar. Two info strings come from a resource module
// that is not in the repository (binfoStr1/binfoStr2, menu_creator); their
// English text is reconstructed.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "data/BeatmapLibrary.h"
#include "data/BeatmapProperties.h"
#include "data/ScoreDatabase.h"
#include "mods/ModSet.h"
#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "skin/Skin.h"
#include "skin/SkinTextureCache.h"
#include "ui/ProfilePanel.h"
#include "ui/UiResources.h"

namespace odv::ui {

class SongSelectScene {
public:
    SongSelectScene(data::BeatmapLibrary& library, const data::ScoreDatabase& scores, const skin::Skin& skin,
                    const skin::SkinTextureCache& textures, const UiResources& ui, int resWidth = 1280, int resHeight = 725);

    // Rebuilds the item list from the library (after an import or scan); keeps the selection when possible.
    void reload();
    // Selects the beatmap with this MD5 (the main menu's song, so song select opens on it); false if absent.
    bool selectByMd5(const std::string& md5);

    // Input in virtual coordinates.
    void touchDown(Vector2 p);
    void touchMove(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Left, Right, Up, Down, Confirm, Back, Mods, BestScore, Random, NextSort, Search, Properties, Options };

    // BeatmapPropertiesFragment for the selected set (SELECT, or holding a set for 0.5 s): favourite,
    // beatmap offset, delete (pressed twice), and the favourites-only filter. Changes go to `properties`.
    void setProperties(data::BeatmapProperties* properties) { properties_ = properties; }
    bool propertiesOpen() const { return propsOpen_; }
    bool takePropertiesChanged();
    std::optional<std::string> takeDeleteRequest();  // a set folder to delete
    bool favoritesOnly() const { return favoritesOnly_; }
    // The selection-options button: search, sort, favourites only and Settings (SongMenu's filter menu).
    bool optionsOpen() const { return filterOpen_; }
    void openOptions() {
        filterOpen_ = true;
        filterFocus_ = 0;
    }
    bool takeSettingsRequest();
    bool takeProfileRequest();  // the profile panel was tapped: the profile screen

    // SongMenu's sort orders (SortOrder) and search filter (the words must all appear in the title,
    // artist, creator, version, tags or source of one of the set's beatmaps).
    enum class SortOrder { Title, Artist, Creator, Date, Bpm, Stars, Length };
    static const char* sortOrderName(SortOrder o);
    void setSortOrder(SortOrder o);
    SortOrder sortOrder() const { return sortOrder_; }
    void setFilter(std::string filter);
    const std::string& filter() const { return filter_; }
    bool takeSearchRequest();
    void press(Button b);

    void update(float dt);
    void draw(gfx::SpriteBatch& b) const;

    // Requests for the host (each taken once).
    struct MusicRequest {
        std::string audioPath;
        int previewTime;
    };
    std::optional<MusicRequest> takeMusicRequest();
    std::optional<std::string> takeBackgroundRequest();  // beatmap background path, or "" for menu-background
    // The backgrounds of the sets next to the selected one (nearest first), to decode ahead of time.
    std::vector<std::string> neighbourBackgrounds(int reach = 1) const;
    std::optional<size_t> takeStartRequest();           // library index of the beatmap to play
    bool takeBackRequest();
    bool takeModMenuRequest();  // the selection-mods button

    // The enabled mods (ModMenu.enabledMods) for the info texts (changeDimensionInfo), and the star
    // rating the mod menu calculated with them (setStarsDisplay); without one the library's is shown.
    void setMods(const ModSet& mods, std::optional<double> starRating = std::nullopt);
    // Config.getDifficultyAlgorithm: which library star rating to show and sort difficulties by.
    void setStarRatingAlgorithm(bool standard) { standardStars_ = standard; }
    // The local scoreboard (ScoreBoard.initFromLocal) of the selected beatmap, left side: tap a score
    // (or press Square for the best one) to open it on the results screen.
    std::optional<data::ScoreInfo> takeScoreRequest();
    size_t scoreboardSize() const { return board_.size(); }
    const std::string& scoreboardTitle(size_t i) const { return board_[i].title; }
    const std::string& scoreboardDetail(size_t i) const { return board_[i].detail; }
    // The scoreboard starts below the info texts (the songselect-top band is 184 px high).
    static constexpr float kBoardTop = 184, kBoardStep = 60, kBoardWidth = 370;
    // A row holds the title at y 25 and the creator at y 60 (MenuItemBackground): a skin's shorter
    // menu-button-background is stretched to this, so the text stays inside its row.
    static constexpr float kMinRowHeight = 127;  // the default skin's menu-button-background
    static constexpr float kProfilePanelScale = 0.85f;
    // The local profile's panel at the bottom, after the buttons (upstream's online panel).
    void setProfile(ProfilePanelData profile) { profile_ = std::move(profile); }
    Vector2 profilePanelPosition() const;
    // Missing star ratings go to `request` (a library index) instead of being calculated on the spot.
    void setDifficultyRequest(std::function<void(size_t)> request) { difficultyRequest_ = std::move(request); }
    // New ratings arrived in the library: re-sort the open set and refresh the info texts.
    void refreshDifficulties();
    gfx::Rgba8 lengthColor() const { return lengthColor_; }
    gfx::Rgba8 difficultyColor() const { return difficultyColor_; }
    // Sound effect names to play ("menuclick", "menuhit").
    std::vector<std::string> takeSounds();

    void setBackground(const gfx::TextureRegion& region);  // the requested background, now loaded

    // State, for tests and the host.
    bool empty() const { return items_.empty(); }
    size_t setCount() const { return items_.size(); }
    std::optional<size_t> selectedBeatmap() const { return selectedBeatmap_; }
    int selectedSet() const { return selectedItem_; }
    float camY() const { return camY_; }
    // Top-left of the set item `i` (or of difficulty `d` of the selected set) as last laid out.
    Vector2 itemPosition(size_t i) const { return items_[i].position; }
    Vector2 difficultyPosition(size_t d) const;
    std::string metadataText() const { return metadataText_; }
    std::string lengthText() const { return lengthText_; }
    std::string hitObjectsText() const { return hitObjectsText_; }
    std::string difficultyText() const { return difficultyText_; }

    // SongMenu's info strings for a beatmap (no mods: speed 1).
    static std::string formatLength(int64_t lengthMs);
    static std::string formatBpm(float minBpm, float maxBpm, float commonBpm);

private:
    struct Item {
        size_t setIndex;
        std::vector<size_t> beatmaps;  // library indices, sorted by star rating once selected
        std::string title, creator;
        Vector2 position;
        std::vector<Vector2> difficultyPositions;
        float percentAppeared = 0;
    };

    data::BeatmapLibrary& library_;
    const data::ScoreDatabase& scores_;
    const skin::Skin& skin_;
    const skin::SkinTextureCache& tex_;
    const UiResources& ui_;
    float width_, height_;
    float rowHeight_;  // menu-button-background height, at least kMinRowHeight (drawn stretched to it)
    float bgHeight_;   // rowHeight_ - 25
    // The skin's menu-button-background is mostly see-through (some skins ship a faint shape): rows are
    // drawn as solid bars in the row colours instead, as the default skin looks, so the text stays legible.
    bool solidRows_ = false;
    ProfilePanelData profile_;

    std::vector<Item> items_;
    int selectedItem_ = -1;
    std::optional<size_t> selectedBeatmap_;
    float camY_ = 0, velocityY_ = 0, maxY_ = 0;
    float secPassed_ = 0, tapTime_ = 0;
    std::optional<float> touchY_;
    float initialY_ = -1;
    // Item press tracking (MenuItemBackground / BeatmapItem: a tap is a release within 50 px).
    struct Press {
        int item = -1, difficulty = -1;
        Vector2 start;
        bool moved = false;
    } press_;

    gfx::TextureRegion background_;
    float backgroundLuminance_ = 1;

    std::string metadataText_, creatorText_, lengthText_, hitObjectsText_, difficultyText_;
    std::optional<MusicRequest> musicRequest_;
    std::optional<std::string> backgroundRequest_;
    std::optional<size_t> startRequest_;
    bool backRequest_ = false;
    bool modMenuRequest_ = false;
    ModSet mods_;
    std::optional<double> starsOverride_;
    bool standardStars_ = false;
    std::function<void(size_t)> difficultyRequest_;
    bool filterOpen_ = false, settingsRequest_ = false, profileRequest_ = false;
    int filterFocus_ = 0;
    int pressedBottom_ = -1;  // a bottom button held (its "-over" image shows)
    float bottomButtonX(int index) const;
    bool hitBottomButton(Vector2 p, int index) const;
    void filterActivate(int row, int direction);
    void drawFilter(gfx::SpriteBatch& b) const;
    data::BeatmapProperties* properties_ = nullptr;
    bool propsOpen_ = false, propsChanged_ = false, favoritesOnly_ = false;
    int propsFocus_ = 0;
    float deleteConfirmTime_ = 0;
    std::optional<std::string> deleteRequest_;
    float holdTime_ = -1;  // a set held down: opens the properties after 0.5 s
    void openProperties();
    void propsPress(Button b);
    void propsActivate(int row, int direction);
    int propsHit(Vector2 p) const;
    void drawProperties(gfx::SpriteBatch& b) const;
    std::string selectedSetDirectory() const;
    SortOrder sortOrder_ = SortOrder::Title;
    std::string filter_;
    bool searchRequest_ = false;
    float sortNoticeTime_ = 0;  // shows the sort order / filter for a moment after a change
    bool matchesFilter(const data::BeatmapInfo& b) const;

    struct BoardRow {
        data::ScoreInfo score;
        std::string title, detail, mark;  // "#1 Name\nScore: 1,234 (12x)", "MODS\n98.50%\n+123"
    };
    std::vector<BoardRow> board_;
    float boardScroll_ = 0, boardAppear_ = 0, boardTouchY_ = 0;
    std::optional<data::ScoreInfo> scoreRequest_;
    mutable std::map<std::string, std::optional<std::string>> markCache_;  // md5 -> best mark
    void loadScoreboard(const data::BeatmapInfo& b);
    int hitScore(Vector2 p) const;
    static BeatmapDifficulty difficultyOf(const data::BeatmapInfo& b);
    float starsOf(const data::BeatmapInfo& b) const {
        return (standardStars_ ? b.standardStarRating : b.droidStarRating).value_or(0.f);
    }
    gfx::Rgba8 lengthColor_{}, difficultyColor_{};
    bool hitMods(Vector2 p) const;
    std::vector<std::string> sounds_;
    std::string backgroundPath_;

    float itemHeight(const Item& item) const;
    float initialHeight() const { return bgHeight_ - 5; }
    void layout();
    void selectSet(int index);
    void selectBeatmap(size_t libraryIndex);
    void updateInfo(const data::BeatmapInfo& b);
    int hitItem(Vector2 p, int& difficulty) const;
    bool hitBack(Vector2 p) const;
    bool hitProfile(Vector2 p) const;
    void drawSetItem(gfx::SpriteBatch& b, const Item& item) const;
    void drawDifficulty(gfx::SpriteBatch& b, size_t libraryIndex, Vector2 pos, bool selected) const;
};

} // namespace odv::ui
