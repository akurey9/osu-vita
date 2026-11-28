#include "ui/ButtonHints.h"
#include "mods/ModRandom.h"
#include "ui/I18n.h"
#include "ui/ModMenuScene.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <cmath>
#include <cstdio>

#include "difficulty/DifficultyCalculator.h"
#include "mods/ModEffects.h"
#include "ui/UiDraw.h"

namespace odv::ui {

using i18n::tr;

namespace {

constexpr gfx::Rgba8 kAccent{0xC2, 0xCA, 0xFF, 255};  // Theme.accentColor default

const char* sectionTitle(ModType t) {
    // mod_section_* string resources (reconstructed English text).
    switch (t) {
        case ModType::DifficultyReduction: return "Difficulty Reduction";
        case ModType::DifficultyIncrease: return "Difficulty Increase";
        case ModType::Automation: return "Automation";
        case ModType::Conversion: return "Conversion";
        case ModType::Fun: return "Fun";
    }
    return "";
}

std::string format2(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
}

} // namespace

const std::vector<ModInfo>& modMenuEntries() {
    using T = ModType;
    static const std::vector<ModInfo> entries = {
        {ModId::ApproachDifferent, "Approach Different", "Never trust the approach circles...", T::Fun, false, true},
        {ModId::Autoplay, "Autoplay", "Watch a perfect automated play through the song.", T::Automation, false, true},
        {ModId::Autopilot, "Autopilot", "Automatic cursor movement - just follow the rhythm.", T::Automation, false, true},
        {ModId::CustomSpeed, "Custom Speed", "Play at any speed you want - slow or fast.", T::Conversion, true, true},
        {ModId::DifficultyAdjust, "Difficulty Adjust", "Override a beatmap's difficulty settings.", T::Conversion, false, true},
        {ModId::DoubleTime, "Double Time", "Zoooooooooom...", T::DifficultyIncrease, true, true},
        {ModId::Easy, "Easy", "Larger circles, more forgiving HP drain, less accuracy required, and three lives!",
         T::DifficultyReduction, true, true},
        {ModId::Flashlight, "Flashlight", "Restricted view area.", T::DifficultyIncrease, true, true},
        {ModId::FreezeFrame, "Freeze Frame", "Burn the notes into your memory.", T::Fun, false, true},
        {ModId::HalfTime, "Half Time", "Less zoom...", T::DifficultyReduction, true, true},
        {ModId::HardRock, "Hard Rock", "Everything just got a bit harder...", T::DifficultyIncrease, true, true},
        {ModId::Hidden, "Hidden", "Play with no approach circles and fading circles/sliders.", T::DifficultyIncrease, true, true},
        {ModId::Mirror, "Mirror", "Flip objects on the chosen axes.", T::Conversion, false, true},
        {ModId::Muted, "Muted", "Can you still feel the rhythm without music?", T::Fun, false, true},
        {ModId::NightCore, "Nightcore", "Uguuuuuuuu...", T::DifficultyIncrease, true, true},
        {ModId::NoFail, "No Fail", "You can't fail, no matter what.", T::DifficultyReduction, true, true},
        {ModId::Perfect, "Perfect", "SS or quit.", T::DifficultyIncrease, true, true},
        {ModId::Precise, "Precise", "Ultimate rhythm gamer timing.", T::DifficultyIncrease, true, true},
        {ModId::Random, "Random", "It never gets boring!", T::Conversion, false, true},
        {ModId::ReallyEasy, "Really Easy", "Everything just got easier...", T::DifficultyReduction, false, true},
        {ModId::Relax, "Relax", "You don't need to tap. Give your tapping fingers a break from the heat of things.",
         T::Automation, false, true},
        {ModId::ScoreV2, "Score V2", "A different scoring mode from what you have known.", T::Conversion, false, true},
        {ModId::SuddenDeath, "Sudden Death", "Miss and fail.", T::DifficultyIncrease, true, true},
        {ModId::Synesthesia, "Synesthesia", "Colors hit objects based on the rhythm.", T::Fun, false, true},
        {ModId::Traceable, "Traceable", "Put your faith in the approach circles...", T::DifficultyIncrease, false, true},
        {ModId::WindDown, "Wind Down", "Sloooow doooown...", T::Fun, false, true},
        {ModId::WindUp, "Wind Up", "Can you keep up?", T::Fun, false, true},
    };
    return entries;
}

const ModInfo* modInfo(ModId id) {
    for (const ModInfo& m : modMenuEntries())
        if (m.id == id) return &m;
    return nullptr;
}

std::string modIconTexture(ModId id) {
    if (id == ModId::Autopilot) return "selection-mod-relax2";
    const ModInfo* info = modInfo(id);
    std::string name = info ? info->name : "";
    std::string out = "selection-mod-";
    for (char c : name)
        if (c != ' ') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

ModMenuScene::ModMenuScene(ModSet& mods, const skin::SkinTextureCache& textures, const UiResources& ui, int resWidth, int resHeight)
    : mods_(mods), tex_(textures), ui_(ui), width_(static_cast<float>(resWidth)), height_(static_cast<float>(resHeight)) {
    for (ModType t : {ModType::DifficultyReduction, ModType::DifficultyIncrease, ModType::Automation, ModType::Conversion, ModType::Fun}) {
        Section s{t, {}};
        for (const ModInfo& m : modMenuEntries())
            if (m.type == t) s.mods.push_back(m.id);
        if (!s.mods.empty()) sections_.push_back(std::move(s));
    }
    recalculate();
}

void ModMenuScene::setBeatmap(std::shared_ptr<const Beatmap> beatmap) {
    beatmap_ = std::move(beatmap);
    recalculate();
}

bool ModMenuScene::isIncompatible(ModId id) const {
    if (mods_.has(id)) return false;
    const Mod candidate = Mod::make(id);
    for (const Mod& m : mods_.all())
        if (!candidate.isCompatibleWith(m) || !m.isCompatibleWith(candidate)) return true;
    return false;
}

void ModMenuScene::toggle(ModId id) {
    const ModInfo* info = modInfo(id);
    if (!info || !info->available) return;
    if (mods_.has(id)) {
        mods_.remove(id);
        sounds_.push_back("check-off");
    } else {
        mods_.add(Mod::make(id));  // evicts incompatible mods
        sounds_.push_back("check-on");
    }
    changed_ = true;
    recalculate();
}

void ModMenuScene::clear() {
    if (!mods_.empty()) changed_ = true;
    mods_ = ModSet{};
    recalculate();
}

void ModMenuScene::recalculate() {
    stats_ = Stats{};
    bool ranked = true;
    for (const Mod& m : mods_.all()) {
        const ModInfo* info = modInfo(m.id);
        if (!info || !info->ranked) ranked = false;
    }
    stats_.ranked = ranked;
    if (!beatmap_) {
        stats_.scoreMultiplier = mod_effects::scoreMultiplier(mods_, nullptr);
        return;
    }
    // parseBeatmap: the beatmap's difficulty with the mods (rate changes included), its most common
    // BPM times the rate, the score multiplier, and the droid star rating with the mods.
    BeatmapDifficulty difficulty = beatmap_->difficulty;
    mod_effects::applyMods(difficulty, GameMode::Droid, mods_, true);
    stats_.ar = difficulty.ar();
    stats_.od = difficulty.od;
    stats_.cs = difficulty.difficultyCS;
    stats_.hp = difficulty.hp;
    float bpm = 60;
    {
        // BeatmapInfo.mostCommonBPM: the BPM held longest up to the last object.
        const auto& timing = beatmap_->controlPoints.timing.controlPoints;
        const double lastTime = !beatmap_->hitObjects.empty() ? beatmap_->hitObjects.objects.back()->endTime()
                                : !timing.empty()           ? timing.back().time
                                                            : 0.0;
        double longest = -1;
        for (size_t i = 0; i < timing.size(); ++i) {
            if (timing[i].time > lastTime) {
                if (longest < 0) bpm = static_cast<float>(timing[i].bpm), longest = 0;
                continue;
            }
            const double current = i == 0 ? 0.0 : timing[i].time;
            const double next = i + 1 == timing.size() ? lastTime : timing[i + 1].time;
            if (longest < 0 || next - current > longest) {
                longest = next - current;
                bpm = static_cast<float>(timing[i].bpm);
            }
        }
    }
    stats_.bpm = bpm * mods_.rate(std::numeric_limits<double>::infinity());
    stats_.scoreMultiplier = mod_effects::scoreMultiplier(mods_, &beatmap_->difficulty);
    try {
        stats_.starRating = DroidDifficultyCalculator().calculate(*beatmap_, mods_).starRating;
    } catch (const std::exception&) {
        stats_.starRating = 0;
    }
}

float ModMenuScene::maxScrollX() const {
    const float content = 60 * 2 + static_cast<float>(sections_.size()) * 340 + static_cast<float>(sections_.size() - 1) * 16;
    return std::max(0.f, content - width_);
}

float ModMenuScene::maxScrollY(const Section& s) const {
    const float sectionHeight = height_ - topBarHeight() - bottomBarHeight();
    const float title = ui_.smallFont().lineHeight() + 24;
    const float content = static_cast<float>(s.mods.size()) * kToggleHeight + static_cast<float>(s.mods.size() - 1) * 16 + 12;
    return std::max(0.f, content - (sectionHeight - title));
}

Vector2 ModMenuScene::togglePosition(ModId id) const {
    const float title = ui_.smallFont().lineHeight() + 24;
    for (size_t i = 0; i < sections_.size(); ++i) {
        const auto& mods = sections_[i].mods;
        for (size_t j = 0; j < mods.size(); ++j)
            if (mods[j] == id)
                return {sectionX(i) + 12, topBarHeight() + title + static_cast<float>(j) * (kToggleHeight + 16) - sections_[i].scrollY};
    }
    return {-1e6f, -1e6f};
}

float ModMenuScene::backButtonWidth() const { return 12 + 28 + 8 + ui_.smallFont().measure(tr("Back")).width + 12; }
float ModMenuScene::clearButtonX() const { return 60 + backButtonWidth() + 10; }
float ModMenuScene::clearButtonWidth() const { return 12 + 28 + 8 + ui_.smallFont().measure(tr("Clear")).width + 12; }
float ModMenuScene::customizeButtonWidth() const { return 24 + ui_.smallFont().measure(tr("Customize")).width; }
float ModMenuScene::customizeButtonX() const { return width_ - 60 - customizeButtonWidth(); }

// --- Customization --------------------------------------------------------------------------------------

bool ModMenuScene::canCustomize() const { return !settings().empty(); }

std::vector<ModMenuScene::Setting> ModMenuScene::settings() const {
    std::vector<Setting> out;
    if (mods_.has(ModId::CustomSpeed)) out.push_back(Setting::Speed);
    if (mods_.has(ModId::DifficultyAdjust)) out.insert(out.end(), {Setting::Cs, Setting::Ar, Setting::Od, Setting::Hp});
    if (mods_.has(ModId::Flashlight)) out.insert(out.end(), {Setting::FlashlightSize, Setting::FlashlightCombo});
    if (mods_.has(ModId::Muted))
        out.insert(out.end(), {Setting::MutedInverse, Setting::MutedMetronome, Setting::MutedCombo, Setting::MutedHitSounds});
    if (mods_.has(ModId::Random)) out.insert(out.end(), {Setting::RandomSeed, Setting::RandomAngle});
    return out;
}

void ModMenuScene::openCustomize() {
    if (!canCustomize()) return;
    customOpen_ = true;
    customFocus_ = 0;
    customScroll_ = 0;
    sounds_.push_back("click-short-confirm");
}

void ModMenuScene::keepFocusShown() {
    const int n = static_cast<int>(settings().size());
    if (customFocus_ < customScroll_) customScroll_ = customFocus_;
    if (customFocus_ >= customScroll_ + visibleRows()) customScroll_ = customFocus_ - visibleRows() + 1;
    customScroll_ = std::clamp(customScroll_, 0, std::max(0, n - visibleRows()));
}

float ModMenuScene::panelHeight() const {
    return 70 + static_cast<float>(std::min(static_cast<int>(settings().size()), visibleRows())) * 66 + 56;
}
float ModMenuScene::panelY() const { return std::max(20.f, (height_ - panelHeight()) / 2); }

void ModMenuScene::settingRange(Setting s, float& min, float& max, float& step, float& value, bool& active) const {
    active = true;
    const Mod* m = nullptr;
    auto beatmapValue = [&](float BeatmapDifficulty::*field, float fallback) {
        return beatmap_ ? beatmap_->difficulty.*field : fallback;
    };
    switch (s) {
        case Setting::Speed:
            min = 0.5f, max = 2.f, step = 0.05f;
            m = mods_.find(ModId::CustomSpeed);
            value = m ? m->trackRateMultiplier : 1.f;
            return;
        case Setting::Cs:
        case Setting::Ar:
        case Setting::Od:
        case Setting::Hp: {
            min = 0, step = 0.1f;
            max = s == Setting::Cs ? 15.f : s == Setting::Ar ? 12.5f : 11.f;
            m = mods_.find(ModId::DifficultyAdjust);
            const std::optional<float> v = !m ? std::nullopt
                                           : s == Setting::Cs ? m->cs
                                           : s == Setting::Ar ? m->ar
                                           : s == Setting::Od ? m->od
                                                              : m->hp;
            active = v.has_value();
            const float base = s == Setting::Cs   ? beatmapValue(&BeatmapDifficulty::difficultyCS, 5)
                               : s == Setting::Ar ? (beatmap_ ? beatmap_->difficulty.ar() : 5.f)
                               : s == Setting::Od ? beatmapValue(&BeatmapDifficulty::od, 5)
                                                  : beatmapValue(&BeatmapDifficulty::hp, 5);
            value = v.value_or(base);
            return;
        }
        case Setting::FlashlightSize:
            min = 0.5f, max = 2.f, step = 0.1f;
            m = mods_.find(ModId::Flashlight);
            value = m ? m->sizeMultiplier : 1.f;
            return;
        case Setting::FlashlightCombo:
            min = 0, max = 1, step = 1;
            m = mods_.find(ModId::Flashlight);
            value = m && m->comboBasedSize ? 1.f : 0.f;
            return;
        case Setting::MutedInverse:
        case Setting::MutedMetronome:
        case Setting::MutedHitSounds: {
            min = 0, max = 1, step = 1;
            m = mods_.find(ModId::Muted);
            const bool on = m && (s == Setting::MutedInverse ? m->inverseMuting
                                  : s == Setting::MutedMetronome ? m->enableMetronome
                                                                 : m->affectsHitSounds);
            value = on ? 1.f : 0.f;
            return;
        }
        case Setting::MutedCombo:
            m = mods_.find(ModId::Muted);
            min = m && m->inverseMuting ? 1.f : 0.f, max = 500, step = 1;
            value = m ? static_cast<float>(m->muteComboCount) : 100.f;
            return;
        case Setting::RandomSeed:
            min = 0, max = 999999, step = 1;
            m = mods_.find(ModId::Random);
            active = m && m->seed.has_value();
            value = active ? static_cast<float>(*m->seed) : 0.f;
            return;
        case Setting::RandomAngle:
            min = 1, max = 10, step = 0.1f;
            m = mods_.find(ModId::Random);
            value = m ? m->angleSharpness : 7.f;
            return;
    }
}

void ModMenuScene::setSettingValue(Setting s, float v) {
    float min, max, step, value;
    bool active;
    settingRange(s, min, max, step, value, active);
    v = std::clamp(std::round((v - min) / step) * step + min, min, max);
    Mod* m = nullptr;
    switch (s) {
        case Setting::Speed:
            if ((m = mods_.find(ModId::CustomSpeed))) m->setTrackRateMultiplier(v);
            break;
        case Setting::Cs:
        case Setting::Ar:
        case Setting::Od:
        case Setting::Hp:
            if ((m = mods_.find(ModId::DifficultyAdjust))) {
                std::optional<float> cs = m->cs, ar = m->ar, od = m->od, hp = m->hp;
                (s == Setting::Cs ? cs : s == Setting::Ar ? ar : s == Setting::Od ? od : hp) = v;
                m->setDifficulty(cs, ar, od, hp);
            }
            break;
        case Setting::FlashlightSize:
            if ((m = mods_.find(ModId::Flashlight))) m->setSizeMultiplier(v);
            break;
        case Setting::FlashlightCombo:
            if ((m = mods_.find(ModId::Flashlight))) m->comboBasedSize = v >= 0.5f;
            break;
        case Setting::MutedInverse:
            if ((m = mods_.find(ModId::Muted))) m->setInverseMuting(v >= 0.5f);
            break;
        case Setting::MutedMetronome:
            if ((m = mods_.find(ModId::Muted))) m->enableMetronome = v >= 0.5f;
            break;
        case Setting::MutedHitSounds:
            if ((m = mods_.find(ModId::Muted))) m->affectsHitSounds = v >= 0.5f;
            break;
        case Setting::MutedCombo:
            if ((m = mods_.find(ModId::Muted))) m->setMuteComboCount(static_cast<int>(std::lround(v)));
            break;
        case Setting::RandomSeed:
            if ((m = mods_.find(ModId::Random))) m->setSeed(static_cast<int>(std::lround(v)));
            break;
        case Setting::RandomAngle:
            if ((m = mods_.find(ModId::Random))) m->setAngleSharpness(v);
            break;
    }
    changed_ = true;
    recalculate();
}

void ModMenuScene::adjustSetting(Setting s, int steps) {
    float min, max, step, value;
    bool active;
    settingRange(s, min, max, step, value, active);
    if (isToggleRow(s)) {
        toggleSetting(s);
        return;
    }
    setSettingValue(s, value + step * static_cast<float>(steps));  // a Default DA value starts from the beatmap's
    sounds_.push_back("click-short");
}

void ModMenuScene::toggleSetting(Setting s) {
    Mod* m = nullptr;
    switch (s) {
        case Setting::Cs:
        case Setting::Ar:
        case Setting::Od:
        case Setting::Hp:
            if ((m = mods_.find(ModId::DifficultyAdjust))) {
                float min, max, step, value;
                bool active;
                settingRange(s, min, max, step, value, active);
                std::optional<float> cs = m->cs, ar = m->ar, od = m->od, hp = m->hp;
                std::optional<float>& field = s == Setting::Cs ? cs : s == Setting::Ar ? ar : s == Setting::Od ? od : hp;
                field = active ? std::nullopt : std::optional<float>(value);
                m->setDifficulty(cs, ar, od, hp);
                changed_ = true;
                recalculate();
            }
            break;
        case Setting::FlashlightCombo:
        case Setting::MutedInverse:
        case Setting::MutedMetronome:
        case Setting::MutedHitSounds: {
            float min, max, step, value;
            bool active;
            settingRange(s, min, max, step, value, active);
            setSettingValue(s, value >= 0.5f ? 0.f : 1.f);
            break;
        }
        case Setting::RandomSeed:
            // The name: a fixed seed <-> a new one every play.
            if ((m = mods_.find(ModId::Random))) {
                if (m->seed) m->setSeed(std::nullopt);
                else m->setSeed(static_cast<int>(static_cast<uint32_t>(newRandomSeed()) % 1000000u));
                changed_ = true;
                recalculate();
            }
            break;
        default: break;
    }
    sounds_.push_back("click-short");
}

std::string ModMenuScene::settingValue(Setting s) const {
    float min, max, step, value;
    bool active;
    settingRange(s, min, max, step, value, active);
    char buf[32];
    switch (s) {
        case Setting::Speed: std::snprintf(buf, sizeof buf, "%.2fx", value); return buf;
        case Setting::FlashlightSize: std::snprintf(buf, sizeof buf, "%.1fx", value); return buf;
        case Setting::FlashlightCombo:
        case Setting::MutedInverse:
        case Setting::MutedMetronome:
        case Setting::MutedHitSounds: return tr(value >= 0.5f ? "On" : "Off");
        case Setting::MutedCombo: std::snprintf(buf, sizeof buf, "%d", static_cast<int>(value)); return buf;
        case Setting::RandomSeed:
            if (!active) return tr("Random");
            std::snprintf(buf, sizeof buf, "%d", static_cast<int>(value));
            return buf;
        default:
            if (!active) return tr("Default");
            std::snprintf(buf, sizeof buf, "%.1f", value);
            return buf;
    }
}

namespace {
const char* settingName(ModMenuScene::Setting s) {
    using S = ModMenuScene::Setting;
    switch (s) {
        case S::Speed: return "Speed";
        case S::Cs: return "Circle size";
        case S::Ar: return "Approach rate";
        case S::Od: return "Overall difficulty";
        case S::Hp: return "Health drain";
        case S::FlashlightSize: return "Flashlight size";
        case S::FlashlightCombo: return "Change size with combo";
        case S::MutedInverse: return "Start muted";
        case S::MutedMetronome: return "Enable metronome";
        case S::MutedCombo: return "Final volume at combo";
        case S::MutedHitSounds: return "Mute hit sounds";
        case S::RandomSeed: return "Seed";
        case S::RandomAngle: return "Angle sharpness";
    }
    return "";
}
} // namespace

void ModMenuScene::customTouchDown(Vector2 p) {
    const auto rows = settings();
    customDrag_ = -1;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!rowShown(i)) continue;
        const float y = rowY(i);
        if (p.y < y || p.y >= y + 60 || p.x < panelX() || p.x >= panelX() + 760) continue;
        customFocus_ = static_cast<int>(i);
        const Setting s = rows[i];
        if (isToggleRow(s)) {
            toggleSetting(s);
        } else if (p.x >= trackX0() - 56 && p.x < trackX0() - 8) {
            adjustSetting(s, -1);
        } else if (p.x >= trackX1() + 8 && p.x < trackX1() + 56) {
            adjustSetting(s, 1);
        } else if (p.x >= trackX0() - 8 && p.x < trackX1() + 8) {
            customDrag_ = static_cast<int>(i);
            customTouchMove(p);
        } else if (p.x < trackX0() - 56) {
            toggleSetting(s);  // the name: Default <-> overridden for Difficulty Adjust
        }
        return;
    }
    // Outside the panel: closes it.
    if (p.x < panelX() || p.x >= panelX() + 760 || p.y < panelY() || p.y >= panelY() + panelHeight()) {
        customOpen_ = false;
        sounds_.push_back("click-short");
    }
}

void ModMenuScene::customTouchMove(Vector2 p) {
    const auto rows = settings();
    if (customDrag_ < 0 || customDrag_ >= static_cast<int>(rows.size())) return;
    const Setting s = rows[static_cast<size_t>(customDrag_)];
    float min, max, step, value;
    bool active;
    settingRange(s, min, max, step, value, active);
    const float f = std::clamp((p.x - trackX0()) / (trackX1() - trackX0()), 0.f, 1.f);
    const float v = min + (max - min) * f;
    if (std::fabs(v - value) >= step * 0.5f || !active) setSettingValue(s, v);
}

void ModMenuScene::customTouchUp(Vector2) { customDrag_ = -1; }

void ModMenuScene::drawCustomize(gfx::SpriteBatch& b) const {
    const gfx::BitmapFont& small = ui_.smallFont();
    const gfx::BitmapFont& middle = ui_.middleFont();
    fillRoundedRect(b, 0, 0, width_, height_, 0, gfx::Rgba8{0, 0, 0, 150});
    const float x = panelX(), y = panelY(), h = panelHeight();
    fillRoundedRect(b, x, y, 760, h, 16, scaleRgb(kAccent, 0.12f));
    middle.draw(b, tr("Customize mods"), x + 24, y + 20, kAccent);
    const auto rows = settings();
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!rowShown(i)) continue;
        const Setting s = rows[i];
        const float ry = rowY(i);
        const bool focused = static_cast<int>(i) == customFocus_;
        fillRoundedRect(b, x + 12, ry, 736, 60, 12, focused ? scaleRgb(kAccent, 0.3f) : scaleRgb(kAccent, 0.18f));
        small.draw(b, tr(settingName(s)), x + 28, ry + (60 - small.lineHeight()) / 2, kAccent);
        const std::string value = settingValue(s);
        small.draw(b, value, x + 760 - 28 - small.measure(value).width, ry + (60 - small.lineHeight()) / 2, kAccent);
        if (isToggleRow(s)) continue;
        float min, max, step, v;
        bool active;
        settingRange(s, min, max, step, v, active);
        const float f = max > min ? (v - min) / (max - min) : 0;
        const float ty = ry + 30;
        const gfx::Rgba8 dim = withAlpha(kAccent, active ? 1.f : 0.4f);
        fillRoundedRect(b, trackX0(), ty - 3, trackX1() - trackX0(), 6, 3, scaleRgb(kAccent, 0.35f));
        fillRoundedRect(b, trackX0(), ty - 3, (trackX1() - trackX0()) * f, 6, 3, dim);
        fillRoundedRect(b, trackX0() + (trackX1() - trackX0()) * f - 11, ty - 11, 22, 22, 11, dim);
        small.draw(b, "-", trackX0() - 40, ry + (60 - small.lineHeight()) / 2, kAccent);
        small.draw(b, "+", trackX1() + 22, ry + (60 - small.lineHeight()) / 2, kAccent);
    }
    drawHint(b, ui_, small, tr("{up}{down} Select   {left}{right} Change   {cross} Default / Override   {circle} Close"), x + 24,
             y + h - 44, withAlpha(kAccent, 0.75f));
}

void ModMenuScene::hitTest(Vector2 p, Press& out) const {
    out.target = Press::Target::None;
    const float buttonY = 12, buttonH = topBarHeight() - 24;
    if (p.y >= buttonY && p.y < buttonY + buttonH) {
        if (p.x >= 60 && p.x < 60 + backButtonWidth()) out.target = Press::Target::Back;
        else if (p.x >= clearButtonX() && p.x < clearButtonX() + clearButtonWidth()) out.target = Press::Target::Clear;
        else if (canCustomize() && p.x >= customizeButtonX() && p.x < customizeButtonX() + customizeButtonWidth())
            out.target = Press::Target::Customize;
        if (out.target != Press::Target::None) return;
    }
    if (p.y < topBarHeight() || p.y >= height_ - bottomBarHeight()) return;
    out.target = Press::Target::Panel;
    for (size_t i = 0; i < sections_.size(); ++i) {
        if (p.x < sectionX(i) || p.x >= sectionX(i) + 340) continue;
        out.section = static_cast<int>(i);
        for (ModId id : sections_[i].mods) {
            const Vector2 q = togglePosition(id);
            if (p.x >= q.x && p.x < q.x + kToggleWidth && p.y >= q.y && p.y < q.y + kToggleHeight &&
                q.y + kToggleHeight > topBarHeight() + ui_.smallFont().lineHeight() + 24) {
                out.target = Press::Target::Toggle;
                out.mod = id;
                return;
            }
        }
    }
}

void ModMenuScene::touchDown(Vector2 p) {
    if (customOpen_) {
        customTouchDown(p);
        return;
    }
    press_ = Press{};
    hitTest(p, press_);
    press_.start = press_.last = p;
}

void ModMenuScene::touchMove(Vector2 p) {
    if (customOpen_) {
        customTouchMove(p);
        return;
    }
    if (press_.target == Press::Target::None) return;
    if (p.getDistance(press_.start) > 20) press_.moved = true;
    if (press_.moved && (press_.target == Press::Target::Toggle || press_.target == Press::Target::Panel)) {
        const float dx = p.x - press_.last.x, dy = p.y - press_.last.y;
        // UIScrollableContainer: the outer list scrolls on X, each section on Y.
        if (std::fabs(p.x - press_.start.x) >= std::fabs(p.y - press_.start.y)) {
            scrollX_ = std::clamp(scrollX_ - dx, 0.f, maxScrollX());
        } else if (press_.section >= 0) {
            Section& s = sections_[static_cast<size_t>(press_.section)];
            s.scrollY = std::clamp(s.scrollY - dy, 0.f, maxScrollY(s));
        }
    }
    press_.last = p;
}

void ModMenuScene::touchUp(Vector2 p) {
    if (customOpen_) {
        customTouchUp(p);
        return;
    }
    Press up;
    hitTest(p, up);
    if (!press_.moved && up.target == press_.target) {
        switch (press_.target) {
            case Press::Target::Toggle:
                if (up.mod == press_.mod) toggle(press_.mod);
                break;
            case Press::Target::Back:
                sounds_.push_back("click-short-confirm");
                back_ = true;
                break;
            case Press::Target::Clear:
                sounds_.push_back("click-short-confirm");
                clear();
                break;
            case Press::Target::Customize: openCustomize(); break;
            default: break;
        }
    }
    press_ = Press{};
}

void ModMenuScene::press(Button b) {
    if (customOpen_) {
        const auto rows = settings();
        if (rows.empty()) {
            customOpen_ = false;
            return;
        }
        customFocus_ = std::clamp(customFocus_, 0, static_cast<int>(rows.size()) - 1);
        const Setting s = rows[static_cast<size_t>(customFocus_)];
        switch (b) {
            case Button::Up:
                customFocus_ = std::max(0, customFocus_ - 1);
                keepFocusShown();
                break;
            case Button::Down:
                customFocus_ = std::min(static_cast<int>(rows.size()) - 1, customFocus_ + 1);
                keepFocusShown();
                break;
            case Button::Left: adjustSetting(s, -1); break;
            case Button::Right: adjustSetting(s, 1); break;
            case Button::Confirm: toggleSetting(s); break;
            case Button::Back:
            case Button::Customize:
                customOpen_ = false;
                sounds_.push_back("click-short");
                break;
            default: break;
        }
        return;
    }
    if (b == Button::Customize) {
        openCustomize();
        return;
    }
    if (sections_.empty()) return;
    if (focusSection_ < 0 && b != Button::Back && b != Button::Clear) {
        focusSection_ = 0;
        focusIndex_ = 0;
        return;
    }
    auto clampFocus = [this]() {
        focusSection_ = std::clamp(focusSection_, 0, static_cast<int>(sections_.size()) - 1);
        focusIndex_ = std::clamp(focusIndex_, 0, static_cast<int>(sections_[static_cast<size_t>(focusSection_)].mods.size()) - 1);
    };
    switch (b) {
        case Button::Left: --focusSection_; break;
        case Button::Right: ++focusSection_; break;
        case Button::Up: --focusIndex_; break;
        case Button::Down: ++focusIndex_; break;
        case Button::Confirm:
            clampFocus();
            toggle(sections_[static_cast<size_t>(focusSection_)].mods[static_cast<size_t>(focusIndex_)]);
            return;
        case Button::Clear:
            sounds_.push_back("click-short-confirm");
            clear();
            return;
        case Button::Back:
            sounds_.push_back("click-short-confirm");
            back_ = true;
            return;
    }
    clampFocus();
    // Keep the highlighted toggle on screen.
    Section& s = sections_[static_cast<size_t>(focusSection_)];
    const float x = 60 + static_cast<float>(focusSection_) * (340 + 16);
    if (x - scrollX_ < 60) scrollX_ = std::max(0.f, x - 60);
    if (x + 340 - scrollX_ > width_ - 60) scrollX_ = std::min(maxScrollX(), x + 340 - (width_ - 60));
    const float sectionHeight = height_ - topBarHeight() - bottomBarHeight() - (ui_.smallFont().lineHeight() + 24);
    const float top = static_cast<float>(focusIndex_) * (kToggleHeight + 16);
    if (top < s.scrollY) s.scrollY = top;
    if (top + kToggleHeight > s.scrollY + sectionHeight) s.scrollY = std::min(maxScrollY(s), top + kToggleHeight - sectionHeight);
}

void ModMenuScene::update(float) {}

bool ModMenuScene::takeBackRequest() {
    const bool r = back_;
    back_ = false;
    return r;
}

bool ModMenuScene::takeModsChanged() {
    const bool r = changed_;
    changed_ = false;
    return r;
}

std::vector<std::string> ModMenuScene::takeSounds() {
    std::vector<std::string> s;
    s.swap(sounds_);
    return s;
}

void ModMenuScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    const gfx::BitmapFont& small = ui_.smallFont();
    const gfx::BitmapFont& xs = ui_.xs();
    // The panel: accent x 0.1 at 0.9 alpha over the song select.
    fillRoundedRect(b, 0, 0, width_, height_, 0, withAlpha(scaleRgb(kAccent, 0.1f), 0.9f));

    // A UITextButton: icon + label, 12 px corner radius.
    auto button = [&](float x, float w, const std::string& label, const char* icon, gfx::Rgba8 bg, gfx::Rgba8 fg) {
        const float y = 12, h = topBarHeight() - 24;
        fillRoundedRect(b, x, y, w, h, 12, bg);
        const gfx::TextureRegion tex = ui_.texture(icon);
        if (tex.valid()) b.drawQuad(tex, x + 12, y + (h - 28) / 2, 28, 28, fg);
        small.draw(b, label, x + 12 + 28 + 8, y + (h - small.lineHeight()) / 2, fg);
    };
    button(60, backButtonWidth(), tr("Back"), "back-arrow", scaleRgb(kAccent, 0.175f), kAccent);
    button(clearButtonX(), clearButtonWidth(), tr("Clear"), "backspace", gfx::Rgba8{0x34, 0x21, 0x21, 255}, gfx::Rgba8{0xFF, 0xBF, 0xBF, 255});
    if (canCustomize()) {
        const float cx = customizeButtonX(), cy = 12, ch = topBarHeight() - 24;
        fillRoundedRect(b, cx, cy, customizeButtonWidth(), ch, 12, kAccent);
        small.draw(b, tr("Customize"), cx + 12, cy + (ch - small.lineHeight()) / 2, scaleRgb(kAccent, 0.1f));
    }
    // Selected mods indicator.
    {
        float x = clearButtonX() + clearButtonWidth() + 16;
        for (const Mod& m : mods_.all()) {
            const gfx::TextureRegion icon = tex_.texture(modIconTexture(m.id));
            if (icon.valid()) b.drawQuad(icon, x, 12 + (topBarHeight() - 24 - 38) / 2, 38, 38);
            x += 30;
        }
    }

    // Sections.
    const float sectionTop = topBarHeight(), sectionHeight = height_ - topBarHeight() - bottomBarHeight();
    const float titleHeight = small.lineHeight() + 24;
    for (size_t i = 0; i < sections_.size(); ++i) {
        const Section& s = sections_[i];
        const float x = sectionX(i);
        if (x > width_ || x + 340 < 0) continue;
        fillRoundedRect(b, x, sectionTop, 340, sectionHeight, 16, scaleRgb(kAccent, 0.1f));
        const std::string title = tr(sectionTitle(s.type));
        small.draw(b, title, x + 170 - small.measure(title).width / 2, sectionTop + 12, withAlpha(kAccent, 0.75f));
        for (size_t j = 0; j < s.mods.size(); ++j) {
            const ModId id = s.mods[j];
            const ModInfo& info = *modInfo(id);
            const Vector2 q = togglePosition(id);
            // Clipped to the section's scroll area (whole toggles only, the Vita has no scissor here).
            if (q.y < sectionTop + titleHeight - 1 || q.y + kToggleHeight > sectionTop + sectionHeight + 1) continue;
            const bool selected = mods_.has(id);
            const float alpha = !info.available ? 0.35f : isIncompatible(id) ? 0.5f : 1.f;
            const gfx::Rgba8 bg = selected ? kAccent : scaleRgb(kAccent, 0.175f);
            const gfx::Rgba8 fg = selected ? scaleRgb(kAccent, 0.1f) : kAccent;
            const bool focused = static_cast<int>(i) == focusSection_ && static_cast<int>(j) == focusIndex_;
            if (focused) fillRoundedRect(b, q.x - 3, q.y - 3, kToggleWidth + 6, kToggleHeight + 6, 14, withAlpha(kAccent, alpha));
            fillRoundedRect(b, q.x, q.y, kToggleWidth, kToggleHeight, 12, withAlpha(bg, alpha));
            const gfx::TextureRegion icon = tex_.texture(modIconTexture(id));
            if (icon.valid()) b.drawQuad(icon, q.x + 12, q.y + (kToggleHeight - 38) / 2, 38, 38, withAlpha({}, alpha));
            const float textX = q.x + 12 + 38 + 8, textW = kToggleWidth - (12 + 38 + 8) - 12;
            const float textY = q.y + (kToggleHeight - small.lineHeight() - xs.lineHeight()) / 2;
            small.draw(b, info.name, textX, textY, withAlpha(fg, alpha));
            const std::string description = tr(info.available ? info.description : "Not available on the Vita yet.");
            xs.draw(b, xs.ellipsize(description, textW), textX, textY + small.lineHeight(), withAlpha(fg, alpha * 0.75f));
        }
    }

    // Bottom badges: AR OD CS HP BPM on the left; stars, Ranked, Score on the right.
    const float badgeY = height_ - bottomBarHeight() + 12, badgeH = bottomBarHeight() - 24;
    auto badge = [&](float x, const std::string& label, const std::string& value, gfx::Rgba8 bg, gfx::Rgba8 fg) {
        const float w = 12 + (label.empty() ? 0 : small.measure(label).width + 8) + small.measure(value).width + 12;
        fillRoundedRect(b, x, badgeY, w, badgeH, 12, bg);
        float tx = x + 12;
        if (!label.empty()) {
            small.draw(b, label, tx, badgeY + (badgeH - small.lineHeight()) / 2, withAlpha(fg, 0.75f));
            tx += small.measure(label).width + 8;
        }
        small.draw(b, value, tx, badgeY + (badgeH - small.lineHeight()) / 2, fg);
        return w;
    };
    float x = 60;
    const gfx::Rgba8 badgeBg = scaleRgb(kAccent, 0.175f);
    if (beatmap_) {
        x += badge(x, "AR", format2(stats_.ar), badgeBg, kAccent) + 10;
        x += badge(x, "OD", format2(stats_.od), badgeBg, kAccent) + 10;
        x += badge(x, "CS", format2(stats_.cs), badgeBg, kAccent) + 10;
        x += badge(x, "HP", format2(stats_.hp), badgeBg, kAccent) + 10;
        badge(x, "BPM", std::to_string(static_cast<int>(std::lround(stats_.bpm))), badgeBg, kAccent);
    }
    // Right side, laid out from the right edge.
    char mult[32];
    std::snprintf(mult, sizeof mult, "%.2fx", stats_.scoreMultiplier);
    const std::string stars = format2(stats_.starRating);
    const float wScore = 12 + small.measure(tr("Score")).width + 8 + small.measure(mult).width + 12;
    const std::string rankedText = tr(stats_.ranked ? "Ranked" : "Unranked");
    const float wRanked = 24 + small.measure(rankedText).width;
    const float wStars = 24 + small.measure(stars).width;
    float rx = width_ - 60 - wScore;
    badge(rx, tr("Score"), mult, badgeBg, kAccent);
    rx -= 10 + wRanked;
    badge(rx, "", rankedText, stats_.ranked ? gfx::Rgba8{0x83, 0xDF, 0x6B, 255} : scaleRgb(kAccent, 0.15f),
          stats_.ranked ? gfx::Rgba8{0x16, 0x16, 0x22, 255} : kAccent);
    if (beatmap_) {
        rx -= 10 + wStars;
        badge(rx, "", stars, badgeBg, kAccent);
    }
    if (customOpen_) drawCustomize(b);
}

} // namespace odv::ui
