#include "ui/I18n.h"
#include "ui/ButtonHints.h"
#include "ui/SettingsScene.h"

#include <algorithm>
#include <cmath>

#include "ui/UiDraw.h"

namespace odv::ui {

namespace {

const gfx::Rgba8 kBackground{0x16, 0x16, 0x20, 255};
const gfx::Rgba8 kBar{0x20, 0x20, 0x2C, 255};
const gfx::Rgba8 kAccent{0xC2, 0xCA, 0xFF, 255};  // the new UI's accent (Theme.accentColor)
const gfx::Rgba8 kText{0xFF, 0xFF, 0xFF, 255};
const gfx::Rgba8 kSubtext{0xA0, 0xA4, 0xB8, 255};
const gfx::Rgba8 kTrack{0x44, 0x46, 0x5A, 255};

constexpr float kTitleBar = 80;
constexpr float kTabWidth = 280, kTabTop = 96, kTabHeight = 64;
constexpr float kHeaderHeight = 56, kRowHeight = 92, kSliderHeight = 112;

gfx::Rgba8 argb(uint32_t c) {
    return gfx::Rgba8{static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c), 255};
}

void fill(gfx::SpriteBatch& b, float x, float y, float w, float h, gfx::Rgba8 c) {
    const float q[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
    b.drawTriangles(q, 6, c);
}

} // namespace

std::vector<std::pair<std::string, uint32_t>> SettingsScene::palette() {
    return {
        {"Green", 0xFF00CA00},  {"Blue", 0xFF127CFF},   {"Red", 0xFFF21839},    {"Yellow", 0xFFFFC000},
        {"Orange", 0xFFFF7A00}, {"Pink", 0xFFFF66AA},   {"Purple", 0xFF9B4DFF}, {"Cyan", 0xFF00D8E8},
        {"Lime", 0xFF9CFF3A},   {"Sky", 0xFF7FC8FF},    {"White", 0xFFFFFFFF},  {"Gray", 0xFF9A9A9A},
    };
}

SettingsScene::SettingsScene(data::Settings& settings, const UiResources& ui, std::vector<std::string> skins, int resWidth,
                             int resHeight)
    : s_(settings), ui_(ui), skins_(std::move(skins)), width_(static_cast<float>(resWidth)),
      height_(static_cast<float>(resHeight)) {
    build();
}

void SettingsScene::setProfiles(std::vector<std::string> names, int active) {
    profiles_ = std::move(names);
    profileIndex_ = profiles_.empty() ? 0 : std::clamp(active, 0, static_cast<int>(profiles_.size()) - 1);
    rebuild();
}

void SettingsScene::rebuild() {
    const int section = section_, focus = focus_;
    build();
    section_ = std::clamp(section, 0, static_cast<int>(sections_.size()) - 1);
    focus_ = focus;
}

void SettingsScene::build() {
    using K = Item::Kind;
    using i18n::tr;
    auto header = [](std::string t) { Item i{K::Header}; i.title = tr(t); return i; };
    auto toggle = [](std::string t, std::string sum, bool* v) {
        Item i{K::Toggle};
        i.title = tr(t);
        i.summary = tr(sum);
        i.toggle = v;
        return i;
    };
    auto slider = [](std::string t, std::string sum, int* v, int mn, int mx, std::string unit, int step = 1) {
        Item i{K::Slider};
        i.title = tr(t);
        i.summary = tr(sum);
        i.value = v;
        i.min = mn;
        i.max = mx;
        i.step = step;
        i.unit = std::move(unit);
        return i;
    };
    auto choice = [](std::string t, std::string sum, int* v, std::vector<std::string> labels) {
        Item i{K::Choice};
        i.title = tr(t);
        i.summary = tr(sum);
        i.value = v;
        for (const std::string& l : labels) i.labels.push_back(tr(l));
        return i;
    };
    auto color = [](std::string t, uint32_t* c) {
        Item i{K::Color};
        i.title = tr(t);
        i.color = c;
        return i;
    };
    auto action = [](std::string t, std::string sum, Action a, std::function<std::string()> value = {}) {
        Item i{K::Action};
        i.title = tr(t);
        i.summary = tr(sum);
        i.action = a;
        i.valueText = std::move(value);
        return i;
    };

    sections_.clear();

    // General > Active Profile: the profiles by name (the player name alone until the host sets them).
    Item activeProfile{K::Choice};
    activeProfile.title = tr("Active Profile");
    activeProfile.labels = profiles_.empty() ? std::vector<std::string>{s_.playerName} : profiles_;
    activeProfile.choiceIndex = [this] { return profileIndex_; };
    activeProfile.onChoice = [this](int i) {
        profileIndex_ = i;
        action_ = Action::SwitchProfile;
    };
    // General > Language: each language by its own name.
    Item language{K::Choice};
    language.title = tr("Language");
    for (const auto& l : i18n::languages()) language.labels.push_back(l.nativeName);
    language.choiceIndex = [this] { return i18n::languageIndex(s_.language); };
    language.onChoice = [this](int i) {
        s_.language = i18n::languages()[static_cast<size_t>(i)].code;
        action_ = Action::LanguageChanged;
    };

    Section general{tr("General")};
    general.items = {
        header("Profile"),
        activeProfile,
        action("Manage Profiles", "", Action::ManageProfiles),
        header("Language"),
        language,
        header("Difficulty"),
        choice("Difficulty Algorithm", "Star rating shown in song select.", &s_.difficultyAlgorithm, {"osu!droid", "osu!standard"}),
    };
    sections_.push_back(std::move(general));

    Section gameplay{tr("Gameplay")};
    gameplay.items = {
        header("Hit Objects"),
        toggle("Show First Approach Circle", "Show the first object's approach circle with Hidden and Traceable.",
               &s_.showFirstApproachCircle),
        header("Background"),
        [&] {
            // Stored as the brightness ("bgbrightness", as osu!droid); shown as the dim: right darkens.
            Item dim = slider("Background Dim", "How dark the beatmap background is during gameplay.", &s_.backgroundBrightness,
                              0, 100, "%");
            dim.inverted = true;
            return dim;
        }(),
        toggle("Keep Background Aspect Ratio", "Fit the background to the screen height instead of filling the width.",
               &s_.keepBackgroundAspectRatio),
        toggle("Background Video", "Play the beatmap's video behind gameplay (MP4, AVI and MKV videos).", &s_.enableVideo),
        header("Playfield"),
        slider("Playfield Size", "Shrink the playfield.", &s_.playfieldSize, 50, 100, "%"),
        slider("Horizontal Position", "Where a smaller playfield sits horizontally.", &s_.playfieldHorizontalPosition, 0, 100,
               "%"),
        slider("Vertical Position", "Where a smaller playfield sits vertically.", &s_.playfieldVerticalPosition, 0, 100, "%"),
        toggle("Display Playfield Border", "Outline a smaller playfield.", &s_.displayPlayfieldBorder),
        header("HUD"),
        toggle("Hide In-Game UI", "Hide the score, combo, accuracy and health bar.", &s_.hideInGameUI),
        toggle("In-Game Leaderboard", "Show your scores on the beatmap during a play (R1).", &s_.showLeaderboard),
        toggle("Display Score Statistics", "Show the 300/100/50/miss counts during gameplay.", &s_.displayScoreStatistics),
        header("Combo Colours"),
        toggle("Use Custom Combo Colours", "Use these colours instead of the beatmap's.", &s_.useCustomColors),
        color("Combo 1", &s_.comboColors[0]),
        color("Combo 2", &s_.comboColors[1]),
        color("Combo 3", &s_.comboColors[2]),
        color("Combo 4", &s_.comboColors[3]),
    };
    sections_.push_back(std::move(gameplay));

    Section graphics{tr("Graphics")};
    {
        Item skin{K::Choice};
        skin.title = tr("Skin");
        skin.summary = tr("Skins are folders in ux0:data/osudroid/Skins/.");
        skin.labels.push_back(tr("Default"));
        for (const std::string& n : skins_) skin.labels.push_back(n);
        skin.choiceIndex = [this] {
            for (size_t i = 0; i < skins_.size(); ++i)
                if (skins_[i] == s_.skin) return static_cast<int>(i + 1);
            return 0;
        };
        skin.onChoice = [this](int i) { s_.skin = i <= 0 ? std::string() : skins_[static_cast<size_t>(i - 1)]; };
        graphics.items = {
            header("Skin"),
            skin,
            choice("Spinner Style", "How spinners look.", &s_.spinnerStyle, {"Classic", "Modern"}),
            toggle("Use Beatmap Skins", "Use the images a beatmap brings in its folder.", &s_.useBeatmapSkins),
            header("Rendering"),
            toggle("Show FPS", "Show the frame rate in the corner.", &s_.showFps),
            header("Cursor"),
            toggle("Show Cursor", "Show where each touch registers.", &s_.showCursor),
            slider("Cursor Size", "Size of the cursor.", &s_.cursorSize, 25, 300, "%"),
            toggle("Cursor Trail", "Particles behind the cursor.", &s_.particles),
            header("Animations"),
            toggle("Dim Hit Objects", "Dim objects that cannot be hit yet.", &s_.dimHitObjects),
            toggle("Combo Bursts", "Show combo burst images at combo milestones.", &s_.comboBurst),
            toggle("Countdown", "Show the countdown images before a beatmap starts.", &s_.largeImages),
            toggle("Animate Follow Circle", "Animate the slider follow circle.", &s_.animateFollowCircle),
            toggle("Animate Combo Text", "Pop the combo counter when it grows.", &s_.animateComboText),
            slider("Shake Intensity", "How much an object shakes when tapped too early.", &s_.shakeIntensity, 0, 100, "%"),
            toggle("Snaking in Sliders", "Sliders draw themselves as they appear.", &s_.snakingInSliders),
            toggle("Snaking Out Sliders", "Sliders shrink behind the ball.", &s_.snakingOutSliders),
            toggle("Keep Dim in Breaks", "Do not brighten the background during breaks.", &s_.noChangeDimInBreaks),
            toggle("Hit Bursts", "Hit objects expand and fade when hit.", &s_.bursts),
            toggle("Hit Lighting", "A glow behind hit objects when hit.", &s_.hitLighting),
        };
    }
    sections_.push_back(std::move(graphics));

    Section audio{tr("Audio")};
    audio.items = {
        header("Volume"),
        slider("Music Volume", "Volume of the song.", &s_.bgmVolume, 0, 100, "%"),
        slider("Effect Volume", "Volume of hit sounds and menu sounds.", &s_.soundVolume, 0, 100, "%"),
        header("Offset"),
        slider("Offset", "Moves the beatmap later (positive) or earlier (negative).", &s_.offset, -750, 750, " ms"),
        action("Offset Calibration", "Tap along to a metronome to measure your offset.", Action::Calibrate),
        header("Effect"),
        choice("Metronome", "When to play the metronome over the song.", &s_.metronomeSwitch,
               {"Off", "With Nightcore", "Always"}),
        toggle("Shift Pitch with Rate", "Speed-changing mods also change the pitch.", &s_.shiftPitchInRateChange),
        header("Miscellaneous"),
        toggle("Beatmap Hit Sounds", "Use the hit sounds a beatmap brings.", &s_.beatmapSounds),
        toggle("Music Preview", "Play the selected beatmap's song in song select.", &s_.musicPreview),
    };
    sections_.push_back(std::move(audio));

    Section library{tr("Library")};
    library.items = {
        header("Import"),
        toggle("Delete .osz after Import", "Remove beatmap archives once they are imported.", &s_.deleteOsz),
        header("Metadata"),
        toggle("Force Romanized Metadata", "Show titles and artists in Latin letters.", &s_.forceRomanized),
        header("Storage"),
        action("Rescan Library", "Read every beatmap folder again.", Action::RescanLibrary),
        action("USB Transfer", "Copy beatmaps, skins and profile pictures from a computer over USB.", Action::UsbTransfer),
        choice("USB Device", "The storage your computer sees during USB transfer.", &s_.usbDevice, {"Memory Card", "SD2Vita", "PSVSD"}),
    };
    sections_.push_back(std::move(library));

    Section input{tr("Input")};
    input.items = {
        header("Gameplay"),
        toggle("Remove Slider and Spinner Lock", "Objects can be hit while a slider or spinner is active.",
               &s_.removeSliderLock),
        header("Synchronization"),
        toggle("Fix Frame Offset", "Judge touches by their own time rather than the frame's.", &s_.fixFrameOffset),
    };
    sections_.push_back(std::move(input));

    Section advanced{tr("Advanced")};
    advanced.items = {
        header("Miscellaneous"),
        toggle("Safe Beatmap Background", "Use the menu background instead of beatmap backgrounds.", &s_.safeBeatmapBg),
    };
    sections_.push_back(std::move(advanced));
}

// ------------------------------------------------------------------------------------------------

float SettingsScene::itemHeight(const Item& item) const {
    float extra = 0;
    const auto& items = sections_[static_cast<size_t>(section_)].items;
    const size_t index = static_cast<size_t>(&item - items.data());
    if (index < items.size() && isExpanded(index)) {
        const size_t lines = summaryLines(item).size();
        if (lines > 1) extra = static_cast<float>(lines - 1) * ui_.smallFont().lineHeight();
    }
    switch (item.kind) {
        case Item::Kind::Header: return kHeaderHeight;
        case Item::Kind::Slider: return kSliderHeight + extra;
        default: return kRowHeight + extra;
    }
}

float SettingsScene::textMax(const Item& it) const {
    return kListRight - kListX - (it.kind == Item::Kind::Slider ? 140 : 340);
}

bool SettingsScene::summaryCut(const Item& it) const {
    return !it.summary.empty() && ui_.smallFont().measure(it.summary).width > textMax(it);
}

// The description in lines that fit the row: by words, or by characters where there are no spaces (CJK, Thai).
std::vector<std::string> SettingsScene::summaryLines(const Item& it) const {
    const gfx::BitmapFont& font = ui_.smallFont();
    const float maxW = textMax(it);
    std::vector<std::string> lines;
    std::string line;
    auto fits = [&](const std::string& s) { return font.measure(s).width <= maxW; };
    size_t i = 0;
    const std::string& text = it.summary;
    while (i < text.size()) {
        // The next word (with its trailing space), or a single UTF-8 character when it does not fit alone.
        size_t j = text.find(' ', i);
        j = j == std::string::npos ? text.size() : j + 1;
        std::string word = text.substr(i, j - i);
        if (!fits(word)) {
            size_t k = i + 1;
            while (k < text.size() && (static_cast<unsigned char>(text[k]) & 0xC0) == 0x80) ++k;
            word = text.substr(i, k - i);
            j = k;
        }
        if (!line.empty() && !fits(line + word)) {
            while (!line.empty() && line.back() == ' ') line.pop_back();
            lines.push_back(line);
            line.clear();
        }
        line += word;
        i = j;
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

float SettingsScene::itemY(size_t i) const {
    const auto& items = sections_[static_cast<size_t>(section_)].items;
    float y = kListTop;
    for (size_t k = 0; k < i && k < items.size(); ++k) y += itemHeight(items[k]);
    return y;
}

float SettingsScene::contentHeight() const {
    const auto& items = sections_[static_cast<size_t>(section_)].items;
    float h = 0;
    for (const Item& it : items) h += itemHeight(it);
    return h + 24;
}

float SettingsScene::maxScroll() const { return std::max(0.f, contentHeight() - (height_ - kListTop)); }

std::string SettingsScene::itemValueText(size_t i) const {
    const Item& it = sections_[static_cast<size_t>(section_)].items[i];
    switch (it.kind) {
        case Item::Kind::Toggle: return *it.toggle ? "On" : "Off";
        case Item::Kind::Slider: return std::to_string(*it.value) + it.unit;
        case Item::Kind::Choice: {
            const int idx = it.choiceIndex ? it.choiceIndex() : *it.value;
            return idx >= 0 && idx < static_cast<int>(it.labels.size()) ? it.labels[static_cast<size_t>(idx)] : "";
        }
        case Item::Kind::Color:
            for (const auto& [name, c] : palette())
                if (c == *it.color) return name;
            return "Custom";
        case Item::Kind::Action: return it.valueText ? it.valueText() : "";
        default: return "";
    }
}

void SettingsScene::selectSection(int s) {
    s = std::clamp(s, 0, static_cast<int>(sections_.size()) - 1);
    if (s == section_) return;
    section_ = s;
    focus_ = -1;
    scroll_ = 0;
    velocity_ = 0;
    sounds_.push_back("menuclick");
}

void SettingsScene::markChanged() { changed_ = true; }

void SettingsScene::activate(int index) {
    auto& items = sections_[static_cast<size_t>(section_)].items;
    if (index < 0 || index >= static_cast<int>(items.size())) return;
    Item& it = items[static_cast<size_t>(index)];
    switch (it.kind) {
        case Item::Kind::Toggle:
            *it.toggle = !*it.toggle;
            sounds_.push_back("menuclick");
            markChanged();
            break;
        case Item::Kind::Choice:
        case Item::Kind::Color: adjust(index, +1); break;
        case Item::Kind::Action:
            sounds_.push_back("menuhit");
            action_ = it.action;
            break;
        default: break;
    }
}

void SettingsScene::adjust(int index, int direction) {
    auto& items = sections_[static_cast<size_t>(section_)].items;
    if (index < 0 || index >= static_cast<int>(items.size())) return;
    Item& it = items[static_cast<size_t>(index)];
    switch (it.kind) {
        case Item::Kind::Slider: {
            const int v = std::clamp(*it.value + (it.inverted ? -direction : direction) * it.step, it.min, it.max);
            if (v != *it.value) {
                *it.value = v;
                markChanged();
            }
            break;
        }
        case Item::Kind::Choice: {
            const int n = static_cast<int>(it.labels.size());
            if (n == 0) break;
            const int current = it.choiceIndex ? it.choiceIndex() : *it.value;
            const int next = ((current + direction) % n + n) % n;
            if (it.onChoice) it.onChoice(next);
            else *it.value = next;
            sounds_.push_back("menuclick");
            markChanged();
            break;
        }
        case Item::Kind::Color: {
            const auto pal = palette();
            int current = -1;
            for (size_t k = 0; k < pal.size(); ++k)
                if (pal[k].second == *it.color) current = static_cast<int>(k);
            const int n = static_cast<int>(pal.size());
            const int next = current < 0 ? 0 : ((current + direction) % n + n) % n;
            *it.color = pal[static_cast<size_t>(next)].second;
            sounds_.push_back("menuclick");
            markChanged();
            break;
        }
        case Item::Kind::Toggle:
            if ((direction > 0) != *it.toggle) activate(index);
            break;
        default: break;
    }
}

void SettingsScene::setSliderFromX(int index, float x) {
    Item& it = sections_[static_cast<size_t>(section_)].items[static_cast<size_t>(index)];
    const float x0 = kListX + 24, x1 = kListRight - 150;
    const float f = std::clamp((x - x0) / (x1 - x0), 0.f, 1.f);
    int v = it.min + static_cast<int>(std::lround(f * static_cast<float>(it.max - it.min) / it.step)) * it.step;
    v = std::clamp(v, it.min, it.max);
    if (it.inverted) v = it.max - (v - it.min);
    if (v != *it.value) {
        *it.value = v;
        markChanged();
    }
}

void SettingsScene::ensureVisible(int index) {
    if (index < 0) return;
    const auto& items = sections_[static_cast<size_t>(section_)].items;
    const float top = itemY(static_cast<size_t>(index)) - kListTop;
    const float bottom = top + itemHeight(items[static_cast<size_t>(index)]);
    const float view = height_ - kListTop;
    if (top < scroll_) scroll_ = top;
    else if (bottom > scroll_ + view) scroll_ = bottom - view;
    scroll_ = std::clamp(scroll_, 0.f, maxScroll());
}

void SettingsScene::press(Button b) {
    const auto& items = sections_[static_cast<size_t>(section_)].items;
    auto step = [&](int dir) {
        int i = focus_;
        for (size_t guard = 0; guard < items.size(); ++guard) {
            i = i < 0 ? (dir > 0 ? 0 : static_cast<int>(items.size()) - 1) : i + dir;
            if (i < 0) i = static_cast<int>(items.size()) - 1;
            if (i >= static_cast<int>(items.size())) i = 0;
            if (items[static_cast<size_t>(i)].kind != Item::Kind::Header) break;
        }
        focus_ = i;
        ensureVisible(focus_);
    };
    switch (b) {
        case Button::Up: step(-1); break;
        case Button::Down: step(+1); break;
        case Button::Left: adjust(focus_, -1); break;
        case Button::Right: adjust(focus_, +1); break;
        case Button::Confirm:
            if (focus_ < 0) step(+1);
            else activate(focus_);
            break;
        case Button::Back:
            back_ = true;
            sounds_.push_back("menuback");
            break;
        case Button::PrevSection: selectSection(section_ - 1); break;
        case Button::NextSection: selectSection(section_ + 1); break;
    }
}

int SettingsScene::hitTab(Vector2 p) const {
    if (p.x < 0 || p.x >= kTabWidth || p.y < kTabTop) return -1;
    const int i = static_cast<int>((p.y - kTabTop) / kTabHeight);
    return i < static_cast<int>(sections_.size()) ? i : -1;
}

bool SettingsScene::hitBack(Vector2 p) const { return p.x < 260 && p.y < kTitleBar; }

int SettingsScene::hitItem(Vector2 p) const {
    if (p.x < kListX - 20 || p.x > kListRight + 20 || p.y < kListTop) return -1;
    const auto& items = sections_[static_cast<size_t>(section_)].items;
    float y = kListTop - scroll_;
    for (size_t i = 0; i < items.size(); ++i) {
        const float h = itemHeight(items[i]);
        if (p.y >= y && p.y < y + h) return items[i].kind == Item::Kind::Header ? -1 : static_cast<int>(i);
        y += h;
    }
    return -1;
}

void SettingsScene::touchDown(Vector2 p) {
    touch_ = Touch{};
    touch_.active = true;
    touch_.start = touch_.last = p;
    touch_.tab = hitTab(p);
    touch_.back = hitBack(p);
    touch_.item = hitItem(p);
    velocity_ = 0;
    if (touch_.item >= 0) {
        const Item& it = sections_[static_cast<size_t>(section_)].items[static_cast<size_t>(touch_.item)];
        // A press on a slider's knob (the white dot) grabs it; elsewhere on the bar nothing changes yet, so the
        // list can be scrolled over sliders (a double tap on the bar jumps there, see touchUp).
        const float y = itemY(static_cast<size_t>(touch_.item)) - scroll_;
        if (it.kind == Item::Kind::Slider && p.y > y + itemHeight(it) - kSliderHeight * 0.5f) {
            const float x0 = kListX + 24, x1 = kListRight - 150;
            const float f = it.max > it.min ? static_cast<float>(sliderShown(it) - it.min) / static_cast<float>(it.max - it.min) : 0;
            const float knobX = x0 + (x1 - x0) * f;
            if (std::fabs(p.x - knobX) <= 40) {
                touch_.sliding = true;
                touch_.knobOffset = p.x - knobX;
                focus_ = touch_.item;
            }
        }
    }
}

void SettingsScene::touchMove(Vector2 p) {
    if (!touch_.active) return;
    if (touch_.sliding) {
        setSliderFromX(touch_.item, p.x - touch_.knobOffset);
    } else if (touch_.dragging || std::fabs(p.y - touch_.start.y) > 12) {
        if (!touch_.dragging && touch_.start.x >= kListX - 20) touch_.dragging = true;
        if (touch_.dragging) {
            const float dy = p.y - touch_.last.y;
            scroll_ = std::clamp(scroll_ - dy, 0.f, maxScroll());
            const float dt = std::max(1e-3f, elapsed_ - lastMoveTime_);
            velocity_ = -dy / dt;
            lastMoveTime_ = elapsed_;
        }
    }
    touch_.last = p;
}

void SettingsScene::touchUp(Vector2 p) {
    if (!touch_.active) return;
    const bool tap = !touch_.dragging && !touch_.sliding && p.getDistance(touch_.start) < 30;
    if (tap) {
        if (touch_.back && hitBack(p)) {
            back_ = true;
            sounds_.push_back("menuback");
        } else if (touch_.tab >= 0 && hitTab(p) == touch_.tab) {
            selectSection(touch_.tab);
        } else if (touch_.item >= 0 && hitItem(p) == touch_.item && [&] {
                       const Item& it = sections_[static_cast<size_t>(section_)].items[static_cast<size_t>(touch_.item)];
                       const float top = itemY(static_cast<size_t>(touch_.item)) - scroll_;
                       const bool onText = (summaryCut(it) || isExpanded(static_cast<size_t>(touch_.item))) &&
                                           p.x < kListX + 12 + textMax(it) && p.y >= top + 44 &&
                                           (it.kind != Item::Kind::Slider || p.y < top + itemHeight(it) - kSliderHeight * 0.5f);
                       if (!onText) return false;
                       focus_ = touch_.item;
                       if (lastTextTapItem_ == touch_.item && elapsed_ - lastTextTapTime_ < 0.4f) {
                           const std::pair<int, int> key{section_, touch_.item};
                           if (!expanded_.erase(key)) expanded_.insert(key);
                           scroll_ = std::clamp(scroll_, 0.f, maxScroll());
                           lastTextTapItem_ = -1;
                       } else {
                           lastTextTapItem_ = touch_.item;
                           lastTextTapTime_ = elapsed_;
                       }
                       return true;
                   }()) {
            // The description took the tap.
        } else if (touch_.item >= 0 && hitItem(p) == touch_.item) {
            focus_ = touch_.item;
            const Item& it = sections_[static_cast<size_t>(section_)].items[static_cast<size_t>(touch_.item)];
            // Choices: the left third of the value area steps back, elsewhere forward.
            if ((it.kind == Item::Kind::Choice || it.kind == Item::Kind::Color) && p.x > kListRight - 330 &&
                p.x < kListRight - 220)
                adjust(touch_.item, -1);
            else if (it.kind != Item::Kind::Slider)
                activate(touch_.item);
            else if (p.y > itemY(static_cast<size_t>(touch_.item)) - scroll_ + itemHeight(it) - kSliderHeight * 0.5f) {
                // A double tap on the bar: the knob jumps to it.
                if (lastSliderTapItem_ == touch_.item && elapsed_ - lastSliderTapTime_ < 0.4f && p.getDistance(lastSliderTapPos_) < 60) {
                    setSliderFromX(touch_.item, p.x);
                    lastSliderTapItem_ = -1;
                } else {
                    lastSliderTapItem_ = touch_.item;
                    lastSliderTapTime_ = elapsed_;
                    lastSliderTapPos_ = p;
                }
            }
        }
    }
    if (!touch_.dragging || elapsed_ - lastMoveTime_ > 0.1f) velocity_ = 0;
    touch_ = Touch{};
}

void SettingsScene::update(float dt) {
    elapsed_ += dt;
    if (!touch_.active && velocity_ != 0) {
        scroll_ = std::clamp(scroll_ + velocity_ * dt, 0.f, maxScroll());
        const float decel = 2400 * dt;
        velocity_ = std::fabs(velocity_) <= decel ? 0 : velocity_ - std::copysign(decel, velocity_);
        if (scroll_ <= 0 || scroll_ >= maxScroll()) velocity_ = 0;
    }
}

std::optional<SettingsScene::Action> SettingsScene::takeAction() {
    auto a = action_;
    action_.reset();
    return a;
}

bool SettingsScene::takeBackRequest() {
    const bool b = back_;
    back_ = false;
    return b;
}

std::vector<std::string> SettingsScene::takeSounds() {
    std::vector<std::string> s;
    s.swap(sounds_);
    return s;
}

// ------------------------------------------------------------------------------------------------

void SettingsScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    fill(b, 0, 0, width_, height_, kBackground);

    const gfx::BitmapFont& titleFont = ui_.mainFont();
    const gfx::BitmapFont& small = ui_.smallFont();
    const auto& items = sections_[static_cast<size_t>(section_)].items;

    // The list (drawn first; the title bar covers rows scrolled above it).
    float y = kListTop - scroll_;
    for (size_t i = 0; i < items.size(); ++i) {
        const Item& it = items[i];
        const float h = itemHeight(it);
        if (y + h < kTitleBar || y > height_) {
            y += h;
            continue;
        }
        if (it.kind == Item::Kind::Header) {
            small.draw(b, it.title, kListX, y + h - 30, kAccent);
            y += h;
            continue;
        }
        const bool focused = static_cast<int>(i) == focus_;
        fillRoundedRect(b, kListX - 12, y + 4, kListRight - kListX + 24, h - 8, 12,
                        focused ? withAlpha(kAccent, 0.16f) : gfx::Rgba8{0x1E, 0x1E, 0x2A, 255});
        const float valueRight = kListRight - 8;
        const float textMax = this->textMax(it);
        // Without a description the title sits in the middle of its row.
        titleFont.draw(b, titleFont.ellipsize(it.title, textMax), kListX + 12,
                       it.summary.empty() ? y + (h - titleFont.lineHeight()) / 2 : y + 14, kText);
        if (!it.summary.empty()) {
            if (isExpanded(i)) {
                float ly = y + 52;
                for (const std::string& line : summaryLines(it)) {
                    small.draw(b, line, kListX + 12, ly, kSubtext);
                    ly += small.lineHeight();
                }
            } else {
                small.draw(b, small.ellipsize(it.summary, textMax), kListX + 12, y + 52, kSubtext);
            }
        }

        switch (it.kind) {
            case Item::Kind::Toggle: {
                const bool on = *it.toggle;
                const float tw = 68, th = 36, tx = valueRight - tw, ty = y + (h - th) / 2;
                fillRoundedRect(b, tx, ty, tw, th, th / 2, on ? kAccent : kTrack);
                const float knob = th - 8;
                fillRoundedRect(b, on ? tx + tw - knob - 4 : tx + 4, ty + 4, knob, knob, knob / 2,
                                on ? gfx::Rgba8{0x16, 0x16, 0x20, 255} : gfx::Rgba8{0xD0, 0xD0, 0xDC, 255});
                break;
            }
            case Item::Kind::Slider: {
                const float x0 = kListX + 24, x1 = kListRight - 150, by = y + h - 30;
                const int shown = sliderShown(it);
                const float f = it.max > it.min ? static_cast<float>(shown - it.min) / static_cast<float>(it.max - it.min) : 0;
                fillRoundedRect(b, x0, by - 4, x1 - x0, 8, 4, kTrack);
                fillRoundedRect(b, x0, by - 4, (x1 - x0) * f, 8, 4, kAccent);
                fillRoundedRect(b, x0 + (x1 - x0) * f - 12, by - 12, 24, 24, 12, kText);
                const std::string v = std::to_string(shown) + it.unit;
                const auto m = titleFont.measure(v);
                titleFont.draw(b, v, valueRight - m.width, by - m.height / 2, kText);
                break;
            }
            case Item::Kind::Choice:
            case Item::Kind::Action: {
                std::string v = itemValueText(i);
                if (it.kind == Item::Kind::Choice) v = "<  " + small.ellipsize(v, 240) + "  >";
                else if (!v.empty()) v = small.ellipsize(v, 280) + "  >";
                else v = ">";
                const auto m = small.measure(v);
                small.draw(b, v, valueRight - m.width, y + (h - m.height) / 2, it.kind == Item::Kind::Choice ? kAccent : kSubtext);
                break;
            }
            case Item::Kind::Color: {
                const std::string name = itemValueText(i);
                const auto m = small.measure(name);
                fillRoundedRect(b, valueRight - 64, y + (h - 36) / 2, 64, 36, 8, argb(*it.color));
                small.draw(b, name, valueRight - 80 - m.width, y + (h - m.height) / 2, kSubtext);
                break;
            }
            default: break;
        }
        y += h;
    }

    // Section tabs.
    fill(b, 0, kTitleBar, kTabWidth, height_ - kTitleBar, kBar);
    for (size_t i = 0; i < sections_.size(); ++i) {
        const float ty = kTabTop + kTabHeight * static_cast<float>(i);
        const bool selected = static_cast<int>(i) == section_;
        if (selected) {
            fillRoundedRect(b, 12, ty + 4, kTabWidth - 24, kTabHeight - 8, 12, withAlpha(kAccent, 0.16f));
            fill(b, 12, ty + 14, 4, kTabHeight - 28, kAccent);
        }
        const auto m = titleFont.measure(sections_[i].name);
        titleFont.draw(b, sections_[i].name, 36, ty + (kTabHeight - m.height) / 2, selected ? kAccent : kText);
    }

    // Title bar with the back arrow.
    fill(b, 0, 0, width_, kTitleBar, kBar);
    const gfx::TextureRegion arrow = ui_.texture("back-arrow");
    float tx = 24;
    if (arrow.valid()) {
        const float s = 36.f / static_cast<float>(arrow.height);
        b.drawQuad(arrow, 24, (kTitleBar - 36) / 2, arrow.width * s, 36, kText);
        tx += arrow.width * s + 16;
    }
    const gfx::BitmapFont& caption = ui_.captionFont();
    const std::string titleText = i18n::tr("Settings");
    const auto cm = caption.measure(titleText);
    caption.draw(b, titleText, tx, (kTitleBar - cm.height) / 2, kText);
    const std::string hint = i18n::tr("{l}/{r} Section   {up}{down} Select   {left}{right} Change   {cross} Toggle   {circle} Back");
    drawHint(b, ui_, small, hint, width_ - measureHint(ui_, small, hint) - 24, (kTitleBar - small.lineHeight()) / 2, kSubtext);

    // Scroll indicator.
    const float view = height_ - kListTop, content = contentHeight();
    if (content > view) {
        const float barH = std::max(40.f, view * view / content);
        const float barY = kListTop + (view - barH) * (scroll_ / std::max(1.f, maxScroll()));
        fillRoundedRect(b, width_ - 14, barY, 6, barH, 3, withAlpha(kText, 0.25f));
    }
}

} // namespace odv::ui
