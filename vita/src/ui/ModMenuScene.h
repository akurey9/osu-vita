#pragma once
// The mod menu: a port of com.osudroid.ui.v2.modmenu.ModMenu with
// ModMenuSection / ModMenuToggle / ModIcon and the statistics badges, in the
// virtual 1280-wide screen and the default theme (accent #C2CAFF).
//
// Ported: the panel (accent x 0.1 at 0.9 alpha), Back and Clear, the
// selected-mods indicator, one 340 px section per ModType (Difficulty
// Reduction, Difficulty Increase, Automation, Conversion, Fun) scrolling
// horizontally, toggles in allModsInstances order (icon, name, description;
// selected = accent fill with dark text; incompatible = half alpha), adding a
// mod evicting incompatible ones (ModHashMap.put), check-on/check-off sounds,
// and the AR/OD/CS/HP/BPM, star rating, Ranked/Unranked and score multiplier
// badges computed from the selected beatmap with the mods applied.
//
// Mod customization (ModCustomizationMenu) for the mods with settings that the Vita plays: Custom Speed
// (rate 0.5x-2x), Difficulty Adjust (CS 0-15, AR 0-12.5, OD and HP 0-11, each "Default" or overridden)
// Flashlight (size, combo-based size), Muted and Random: a panel over the menu, opened by the "Customize" button (START).
//
// Not ported: presets, search, the multiplayer rules. Mods the Vita cannot play yet are shown disabled:
// Section titles come from a resource module that is not in the repository;
// their English text is reconstructed.
//
// The Vita adds buttons: the D-pad moves a highlight over toggles, Cross
// toggles, Square clears, Circle/Triangle closes.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "beatmaps/Beatmap.h"
#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "mods/ModSet.h"
#include "skin/SkinTextureCache.h"
#include "ui/UiResources.h"

namespace odv::ui {

enum class ModType { DifficultyReduction, DifficultyIncrease, Automation, Conversion, Fun };

struct ModInfo {
    ModId id;
    const char* name;
    const char* description;
    ModType type;
    bool ranked;     // with default settings
    bool available;  // playable on the Vita yet
};

// allModsInstances, minus migratable (Small Circle) and non-user-playable (Replay V6) mods.
const std::vector<ModInfo>& modMenuEntries();
const ModInfo* modInfo(ModId id);
// "selection-mod-<name without spaces, lowercased>" (Autopilot: relax2).
std::string modIconTexture(ModId id);

class ModMenuScene {
public:
    ModMenuScene(ModSet& mods, const skin::SkinTextureCache& textures, const UiResources& ui, int resWidth = 1280,
                 int resHeight = 725);

    // The selected beatmap for the badges (parsed once; star rating recalculated on each change).
    void setBeatmap(std::shared_ptr<const Beatmap> beatmap);

    void toggle(ModId id);
    void clear();

    void touchDown(Vector2 p);
    void touchMove(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Left, Right, Up, Down, Confirm, Clear, Back, Customize };
    void press(Button b);
    void update(float dt);
    void draw(gfx::SpriteBatch& b) const;

    bool takeBackRequest();
    std::vector<std::string> takeSounds();
    bool takeModsChanged();  // the enabled mods changed since the last call

    // Badge values, for tests.
    struct Stats {
        float ar = 0, od = 0, cs = 0, hp = 0, bpm = 0;
        double starRating = 0;
        double scoreMultiplier = 1;
        bool ranked = true;
    };
    const Stats& stats() const { return stats_; }
    bool isIncompatible(ModId id) const;
    // Top-left of a toggle as laid out (screen coordinates), for tests and hit testing.
    Vector2 togglePosition(ModId id) const;
    static constexpr float kToggleWidth = 316, kToggleHeight = 83;

    // The customization panel.
    bool canCustomize() const;  // an enabled mod has settings here
    bool customizeOpen() const { return customOpen_; }
    void openCustomize();
    enum class Setting {
        Speed, Cs, Ar, Od, Hp, FlashlightSize, FlashlightCombo,
        MutedInverse, MutedMetronome, MutedCombo, MutedHitSounds,
        RandomSeed, RandomAngle
    };
    static bool isToggleRow(Setting s) {
        return s == Setting::FlashlightCombo || s == Setting::MutedInverse || s == Setting::MutedMetronome ||
               s == Setting::MutedHitSounds;
    }
    std::vector<Setting> settings() const;  // the panel's rows, for the enabled mods
    // A row's value as shown ("1.25x", "Default", "7.5", "On").
    std::string settingValue(Setting s) const;
    void adjustSetting(Setting s, int steps);  // steps of the setting's step size
    void toggleSetting(Setting s);             // DA rows: Default <-> overridden; Flashlight combo: on/off

private:
    struct Section {
        ModType type;
        std::vector<ModId> mods;
        float scrollY = 0;
    };

    ModSet& mods_;
    const skin::SkinTextureCache& tex_;
    const UiResources& ui_;
    float width_, height_;
    std::vector<Section> sections_;
    std::shared_ptr<const Beatmap> beatmap_;
    Stats stats_;
    float scrollX_ = 0;

    struct Press {
        enum class Target { None, Toggle, Back, Clear, Panel, Customize } target = Target::None;
        ModId mod = ModId::Easy;
        int section = -1;
        Vector2 start, last;
        bool moved = false;
    } press_;
    int focusSection_ = -1, focusIndex_ = 0;
    bool back_ = false, changed_ = false;
    bool customOpen_ = false;
    int customFocus_ = 0;
    int customDrag_ = -1;  // the row whose track is being dragged
    int customScroll_ = 0;  // the first row shown when they do not all fit
    std::vector<std::string> sounds_;

    float topBarHeight() const { return 85; }
    float bottomBarHeight() const { return 68; }
    float sectionX(size_t i) const { return 60 + static_cast<float>(i) * (340 + 16) - scrollX_; }
    float maxScrollX() const;
    float maxScrollY(const Section& s) const;
    void recalculate();
    void hitTest(Vector2 p, Press& out) const;
    float backButtonWidth() const;
    float clearButtonX() const;
    float clearButtonWidth() const;
    float customizeButtonX() const;
    float customizeButtonWidth() const;
    // Panel geometry (rows of 66 px in a 760 px wide panel, centred).
    float panelX() const { return (width_ - 760) / 2; }
    float panelY() const;
    float panelHeight() const;
    int visibleRows() const { return std::max(1, static_cast<int>((height_ - 40 - 126) / 66)); }
    bool rowShown(size_t i) const {
        return static_cast<int>(i) >= customScroll_ && static_cast<int>(i) < customScroll_ + visibleRows();
    }
    void keepFocusShown();
    float rowY(size_t i) const { return panelY() + 70 + static_cast<float>(static_cast<int>(i) - customScroll_) * 66; }
    float trackX0() const { return panelX() + 300; }
    float trackX1() const { return panelX() + 600; }
    void settingRange(Setting s, float& min, float& max, float& step, float& value, bool& active) const;
    void setSettingValue(Setting s, float v);
    void customTouchDown(Vector2 p);
    void customTouchMove(Vector2 p);
    void customTouchUp(Vector2 p);
    void drawCustomize(gfx::SpriteBatch& b) const;
};

} // namespace odv::ui
