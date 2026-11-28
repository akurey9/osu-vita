#pragma once
// The settings menu: osu!droid's SettingsFragment (sections General, Gameplay, Graphics, Audio,
// Library, Input, Advanced) on the Vita, editing data::Settings.
//
// Layout (virtual 1280x725): a title bar with the back arrow, the section tabs on the left, the
// selected section's preferences on the right as a scrolling list of rows:
//  - toggle (CheckBoxPreference): tap or Cross flips it;
//  - slider (SeekBarPreference): drag along the bar, or Left/Right (hold L/R... see press());
//  - choice (ListPreference): tap or Cross/Right picks the next value, Left the previous;
//  - colour (ColorPickerPreference): a choice over a palette, shown as a swatch;
//  - action (Preference with a click handler): reported to the host (takeAction).
// Buttons: Up/Down move the highlight, Left/Right change it, Cross activates, L/R switch section,
// Circle goes back. The upstream strings module is not in the repository: titles and summaries are
// reconstructed English text.
//
// Preferences for systems the Vita port does not have (online account, updates, language, storyboard,
// video, HUD editor, block areas, vibration, downloads, folders) are left out.

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "data/Settings.h"
#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "ui/UiResources.h"

namespace odv::ui {

class SettingsScene {
public:
    // ChangeName is kept for the host; General now offers SwitchProfile (Active Profile), ManageProfiles
    // (the profile screen) and LanguageChanged (Language).
    enum class Action { ChangeName, Calibrate, RescanLibrary, SwitchProfile, ManageProfiles, LanguageChanged, UsbTransfer };

    // `skins`: folder names under Skins/ (the default skin is offered first, as "Default").
    SettingsScene(data::Settings& settings, const UiResources& ui, std::vector<std::string> skins, int resWidth = 1280,
                  int resHeight = 725);

    void touchDown(Vector2 p);
    void touchMove(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Up, Down, Left, Right, Confirm, Back, PrevSection, NextSection };
    void press(Button b);
    void update(float dt);
    void draw(gfx::SpriteBatch& b) const;

    std::optional<Action> takeAction();
    // General > Active Profile: the profiles' names and the active one; the choice raises SwitchProfile.
    void setProfiles(std::vector<std::string> names, int active);
    int selectedProfile() const { return profileIndex_; }
    // Builds the rows again (after a language change), keeping the section and the highlight.
    void rebuild();
    bool takeBackRequest();
    std::vector<std::string> takeSounds();
    // Whether a setting changed since the scene opened (the host saves and applies them).
    bool changed() const { return changed_; }

    // State, for tests.
    size_t sectionCount() const { return sections_.size(); }
    int section() const { return section_; }
    const std::string& sectionName(size_t i) const { return sections_[i].name; }
    size_t itemCount() const { return sections_[static_cast<size_t>(section_)].items.size(); }
    std::string itemTitle(size_t i) const { return sections_[static_cast<size_t>(section_)].items[i].title; }
    std::string itemValueText(size_t i) const;
    int focus() const { return focus_; }
    void selectSection(int s);
    // Top-left y of item i in the list (before scrolling), and the scroll offset.
    float itemY(size_t i) const;
    float scroll() const { return scroll_; }
    static constexpr float kListX = 300, kListTop = 96, kListRight = 1250;

private:
    struct Item {
        enum class Kind { Header, Toggle, Slider, Choice, Color, Action } kind;
        std::string title, summary;
        bool* toggle = nullptr;
        int* value = nullptr;  // slider value, or choice index
        int min = 0, max = 100, step = 1;
        bool inverted = false;  // slider: shows max - value, and grows to the left (Background Dim)
        std::string unit;
        std::vector<std::string> labels;        // choice labels
        std::function<void(int)> onChoice;      // choice: apply index
        std::function<int()> choiceIndex;       // choice: current index
        uint32_t* color = nullptr;
        Action action = Action::ChangeName;
        std::function<std::string()> valueText;  // action rows: a value shown on the right
    };
    struct Section {
        std::string name;
        std::vector<Item> items;
    };

    data::Settings& s_;
    const UiResources& ui_;
    std::vector<std::string> skins_;
    std::vector<std::string> profiles_;
    int profileIndex_ = 0;
    float width_, height_;
    std::vector<Section> sections_;
    int section_ = 0;
    int focus_ = -1;
    float scroll_ = 0, velocity_ = 0;
    bool changed_ = false;
    std::optional<Action> action_;
    bool back_ = false;
    std::vector<std::string> sounds_;

    // Touch tracking.
    struct Touch {
        bool active = false;
        Vector2 start, last;
        bool dragging = false;   // scrolling the list
        int item = -1;           // row under the finger
        bool sliding = false;    // dragging a slider's knob
        float knobOffset = 0;    // finger x - knob x when the knob was grabbed
        int tab = -1;
        bool back = false;
    } touch_;
    float lastMoveTime_ = 0, elapsed_ = 0;
    // A slider jumps to a tapped spot only on a double tap (a single tap or a swipe over it scrolls).
    // Rows whose description is shown whole (a double tap on a description cut short by "...").
    std::set<std::pair<int, int>> expanded_;  // (section, item)
    int lastTextTapItem_ = -1;
    float lastTextTapTime_ = -10;
    bool isExpanded(size_t i) const { return expanded_.count({section_, static_cast<int>(i)}) != 0; }
    float textMax(const Item& it) const;
    std::vector<std::string> summaryLines(const Item& it) const;  // the description wrapped to the row
    bool summaryCut(const Item& it) const;
    int sliderShown(const Item& it) const { return it.inverted ? it.max - (*it.value - it.min) : *it.value; }
    int lastSliderTapItem_ = -1;
    float lastSliderTapTime_ = -10;
    Vector2 lastSliderTapPos_;

    void build();
    float itemHeight(const Item& item) const;
    float contentHeight() const;
    float maxScroll() const;
    int hitItem(Vector2 p) const;
    int hitTab(Vector2 p) const;
    bool hitBack(Vector2 p) const;
    void activate(int index);
    void adjust(int index, int direction);
    void setSliderFromX(int index, float x);
    void ensureVisible(int index);
    void markChanged();
    static std::vector<std::pair<std::string, uint32_t>> palette();
};

} // namespace odv::ui
