#include "ui/ButtonHints.h"
#include "ui/I18n.h"
#include "ui/ProfileScene.h"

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
const gfx::Rgba8 kButton{0x2C, 0x2E, 0x3E, 255};
const gfx::Rgba8 kAccent{0xC2, 0xCA, 0xFF, 255};
const gfx::Rgba8 kSubtext{0xA0, 0xA4, 0xB8, 255};

constexpr float kListX = 30, kListTop = 110, kListBottom = 600, kCardW = 410, kCardH = 88, kCardStep = 98;
constexpr float kPanelX = 470, kPanelW = 780;
constexpr int kPickerColumns = 5;
constexpr float kCellW = 220, kCellH = 250, kCellGapX = 20, kCellGapY = 20, kPickerTop = 100;

void fill(gfx::SpriteBatch& b, float x, float y, float w, float h, gfx::Rgba8 c) {
    const float q[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
    b.drawTriangles(q, 6, c);
}

std::string formatPp(double pp) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.0fpp", std::floor(pp + 0.5));
    return buf;
}
std::string formatAccuracy(double acc) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f%%", acc * 100.0);
    return buf;
}
std::string formatThousands(int64_t v) {
    std::string s = std::to_string(v < 0 ? -v : v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return v < 0 ? "-" + s : s;
}

// The first character of a UTF-8 name, upper-cased when ASCII.
std::string initialOf(const std::string& name) {
    if (name.empty()) return "?";
    size_t len = 1;
    const unsigned char c = static_cast<unsigned char>(name[0]);
    if (c >= 0xF0) len = 4;
    else if (c >= 0xE0) len = 3;
    else if (c >= 0xC0) len = 2;
    std::string s = name.substr(0, len);
    if (len == 1 && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

} // namespace

ProfileScene::ProfileScene(const UiResources& ui, int resWidth, int resHeight)
    : ui_(ui), width_(static_cast<float>(resWidth)), height_(static_cast<float>(resHeight)) {}

void ProfileScene::setProfiles(std::vector<ProfileView> profiles) {
    const int keepId = selectedId();
    const bool first = profiles_.empty();
    profiles_ = std::move(profiles);
    selected_ = 0;
    for (size_t i = 0; i < profiles_.size(); ++i) {
        if (first ? profiles_[i].active : profiles_[i].id == keepId) selected_ = static_cast<int>(i);
    }
    if (!first) {
        bool found = false;
        for (const auto& p : profiles_) found = found || p.id == keepId;
        if (!found)
            for (size_t i = 0; i < profiles_.size(); ++i)
                if (profiles_[i].active) selected_ = static_cast<int>(i);
    }
    listScroll_ = std::clamp(listScroll_, 0.f, maxListScroll());
}

int ProfileScene::selectedId() const {
    if (selected_ < 0 || selected_ >= static_cast<int>(profiles_.size())) return -1;
    return profiles_[static_cast<size_t>(selected_)].id;
}

void ProfileScene::setPictures(std::vector<PictureView> pictures) {
    pictures_ = std::move(pictures);
    thumbAsked_.assign(pictures_.size(), false);
    for (size_t i = 0; i < pictures_.size(); ++i) thumbAsked_[i] = pictures_[i].thumbnail.valid();
    pickerOpen_ = true;
    pickerFocus_ = 0;
    pickerScroll_ = 0;
}

void ProfileScene::setPictureThumbnail(size_t index, gfx::TextureRegion region) {
    if (index < pictures_.size()) pictures_[index].thumbnail = region;
}

void ProfileScene::closePicker() { pickerOpen_ = false; }

void ProfileScene::setFtpStatus(std::string line1, std::string line2) {
    ftp1_ = std::move(line1);
    ftp2_ = std::move(line2);
}

void ProfileScene::showNotice(std::string text) {
    notice_ = std::move(text);
    noticeTime_ = 2.5f;
}

ProfileScene::Rect ProfileScene::profileCard(size_t index) const {
    return {kListX, kListTop + kCardStep * static_cast<float>(index) - listScroll_, kCardW, kCardH};
}

ProfileScene::Rect ProfileScene::actionButton(int index) const {
    constexpr float w = 180, h = 58, gap = 12;
    return {kPanelX + 18 + (w + gap) * static_cast<float>(index), 520, w, h};
}

ProfileScene::Rect ProfileScene::pictureCell(size_t index) const {
    const float totalW = kPickerColumns * kCellW + (kPickerColumns - 1) * kCellGapX;
    const float x0 = (width_ - totalW) / 2;
    const size_t col = index % kPickerColumns, row = index / kPickerColumns;
    return {x0 + static_cast<float>(col) * (kCellW + kCellGapX), kPickerTop + static_cast<float>(row) * (kCellH + kCellGapY) - pickerScroll_,
            kCellW, kCellH};
}
ProfileScene::Rect ProfileScene::pickerRemoveButton() const { return {width_ - 470, 22, 260, 52}; }
ProfileScene::Rect ProfileScene::pickerCloseButton() const { return {width_ - 190, 22, 160, 52}; }

float ProfileScene::maxListScroll() const {
    const float content = kCardStep * static_cast<float>(profiles_.size() + 1);
    return std::max(0.f, content - (kListBottom - kListTop));
}

float ProfileScene::maxPickerScroll() const {
    const size_t rows = (pictures_.size() + kPickerColumns - 1) / kPickerColumns;
    const float content = static_cast<float>(rows) * (kCellH + kCellGapY);
    return std::max(0.f, content - (height_ - kPickerTop - 10));
}

void ProfileScene::ensureListVisible() {
    const float top = kCardStep * static_cast<float>(selected_);
    if (top - listScroll_ < 0) listScroll_ = top;
    if (top + kCardH - listScroll_ > kListBottom - kListTop) listScroll_ = top + kCardH - (kListBottom - kListTop);
    listScroll_ = std::clamp(listScroll_, 0.f, maxListScroll());
}

void ProfileScene::ensurePickerVisible() {
    const float top = static_cast<float>(pickerFocus_ / kPickerColumns) * (kCellH + kCellGapY);
    const float view = height_ - kPickerTop - 10;
    if (top < pickerScroll_) pickerScroll_ = top;
    if (top + kCellH > pickerScroll_ + view) pickerScroll_ = top + kCellH - view;
    pickerScroll_ = std::clamp(pickerScroll_, 0.f, maxPickerScroll());
}

void ProfileScene::activateAction(int index) {
    const int id = selectedId();
    if (id < 0) return;
    sounds_.push_back("menuclick");
    switch (index) {
        case 0: requests_.push_back({Request::Kind::Activate, id, {}}); break;
        case 1: requests_.push_back({Request::Kind::Rename, id, {}}); break;
        case 2: requests_.push_back({Request::Kind::OpenPicker, id, {}}); break;
        case 3:
            if (profiles_.size() <= 1) {
                showNotice(tr("The last profile cannot be deleted."));
            } else if (deleteConfirm_ > 0) {
                deleteConfirm_ = -1;
                requests_.push_back({Request::Kind::Delete, id, {}});
            } else {
                deleteConfirm_ = 3;
                showNotice(tr("Press Delete again to delete this profile and its scores.") + " (" + profiles_[static_cast<size_t>(selected_)].name + ")");
            }
            break;
        default: break;
    }
}

void ProfileScene::pick(size_t index) {
    if (index >= pictures_.size()) return;
    sounds_.push_back("menuclick");
    requests_.push_back({Request::Kind::SetPicture, selectedId(), pictures_[index].path});
}

void ProfileScene::touchDown(Vector2 p) {
    touch_ = Touch{true, false, p, p, pickerOpen_ ? pickerScroll_ : listScroll_};
}

void ProfileScene::touchMove(Vector2 p) {
    if (!touch_.active) return;
    if (!touch_.dragging && std::abs(p.y - touch_.start.y) > 20) touch_.dragging = true;
    touch_.last = p;
    if (!touch_.dragging) return;
    const float delta = touch_.start.y - p.y;
    if (pickerOpen_) pickerScroll_ = std::clamp(touch_.scrollStart + delta, 0.f, maxPickerScroll());
    else if (touch_.start.x < kPanelX) listScroll_ = std::clamp(touch_.scrollStart + delta, 0.f, maxListScroll());
}

void ProfileScene::touchUp(Vector2 p) {
    const bool wasTap = touch_.active && !touch_.dragging;
    touch_.active = false;
    if (!wasTap) return;
    if (pickerOpen_) {
        if (pickerCloseButton().contains(p)) {
            sounds_.push_back("click-short");
            pickerOpen_ = false;
            return;
        }
        if (pickerRemoveButton().contains(p)) {
            sounds_.push_back("menuclick");
            requests_.push_back({Request::Kind::RemovePicture, selectedId(), {}});
            return;
        }
        if (p.y < kPickerTop - 10) return;
        for (size_t i = 0; i < pictures_.size(); ++i) {
            if (pictureCell(i).contains(p)) {
                pickerFocus_ = static_cast<int>(i);
                pick(i);
                return;
            }
        }
        return;
    }
    if (backButton().contains(p)) {
        sounds_.push_back("menuback");
        back_ = true;
        return;
    }
    if (modeButton().contains(p)) {
        sounds_.push_back("menuclick");
        usbMode_ = !usbMode_;
        modeChanged_ = true;
        return;
    }
    if (usbMode_ && usbButton().contains(p)) {
        sounds_.push_back("menuclick");
        usbRequest_ = true;
        return;
    }
    if (p.y >= kListTop && p.y < kListBottom) {
        for (size_t i = 0; i <= profiles_.size(); ++i) {
            if (!profileCard(i).contains(p)) continue;
            if (i == profiles_.size()) {
                sounds_.push_back("menuclick");
                requests_.push_back({Request::Kind::New, 0, {}});
            } else if (selected_ != static_cast<int>(i)) {
                sounds_.push_back("click-short");
                selected_ = static_cast<int>(i);
                deleteConfirm_ = -1;
            }
            return;
        }
    }
    for (int i = 0; i < 4; ++i) {
        if (actionButton(i).contains(p)) {
            activateAction(i);
            return;
        }
    }
}

void ProfileScene::press(Button b) {
    if (pickerOpen_) {
        const int n = static_cast<int>(pictures_.size());
        switch (b) {
            case Button::Left: pickerFocus_ = std::max(0, pickerFocus_ - 1); break;
            case Button::Right: pickerFocus_ = std::min(std::max(0, n - 1), pickerFocus_ + 1); break;
            case Button::Up: pickerFocus_ = std::max(0, pickerFocus_ - kPickerColumns); break;
            case Button::Down: pickerFocus_ = std::min(std::max(0, n - 1), pickerFocus_ + kPickerColumns); break;
            case Button::Confirm: pick(static_cast<size_t>(pickerFocus_)); break;
            case Button::Picture:
                sounds_.push_back("menuclick");
                requests_.push_back({Request::Kind::RemovePicture, selectedId(), {}});
                break;
            case Button::Back:
                sounds_.push_back("click-short");
                pickerOpen_ = false;
                break;
            default: break;
        }
        ensurePickerVisible();
        return;
    }
    const int n = static_cast<int>(profiles_.size());
    switch (b) {
        case Button::Up:
            if (selected_ > 0) {
                --selected_;
                deleteConfirm_ = -1;
                sounds_.push_back("click-short");
            }
            ensureListVisible();
            break;
        case Button::Down:
            if (selected_ < n - 1) {
                ++selected_;
                deleteConfirm_ = -1;
                sounds_.push_back("click-short");
            }
            ensureListVisible();
            break;
        case Button::Confirm: activateAction(0); break;
        case Button::Rename: activateAction(1); break;
        case Button::Picture: activateAction(2); break;
        case Button::Delete: activateAction(3); break;
        case Button::New:
            sounds_.push_back("menuclick");
            requests_.push_back({Request::Kind::New, 0, {}});
            break;
        case Button::Back:
            sounds_.push_back("menuback");
            back_ = true;
            break;
        default: break;
    }
}

void ProfileScene::update(float dt) {
    if (noticeTime_ > 0) noticeTime_ = std::max(0.f, noticeTime_ - dt);
    if (deleteConfirm_ > 0) {
        deleteConfirm_ -= dt;
        if (deleteConfirm_ <= 0) deleteConfirm_ = -1;
    }
}

std::vector<ProfileScene::Request> ProfileScene::takeRequests() {
    std::vector<Request> r;
    r.swap(requests_);
    return r;
}

std::vector<size_t> ProfileScene::takeThumbnailRequests() {
    std::vector<size_t> out;
    if (!pickerOpen_) return out;
    for (size_t i = 0; i < pictures_.size(); ++i) {
        if (thumbAsked_[i]) continue;
        const Rect r = pictureCell(i);
        if (r.y + r.h < kPickerTop - kCellH || r.y > height_ + kCellH) continue;  // a row of margin
        thumbAsked_[i] = true;
        out.push_back(i);
    }
    return out;
}

bool ProfileScene::takeModeChange() {
    const bool r = modeChanged_;
    modeChanged_ = false;
    return r;
}

bool ProfileScene::takeUsbRequest() {
    const bool r = usbRequest_;
    usbRequest_ = false;
    return r;
}

bool ProfileScene::takeBackRequest() {
    const bool b = back_;
    back_ = false;
    return b;
}

std::vector<std::string> ProfileScene::takeSounds() {
    std::vector<std::string> s;
    s.swap(sounds_);
    return s;
}

void ProfileScene::drawAvatar(gfx::SpriteBatch& b, const ProfileView& p, float x, float y, float size) const {
    if (p.avatar.valid()) {
        b.drawQuad(p.avatar, x, y, size, size);
        return;
    }
    fillRoundedRect(b, x, y, size, size, size * 0.12f, gfx::Rgba8{0x3A, 0x3E, 0x58, 255});
    const gfx::BitmapFont& font = size >= 150 ? ui_.bigFont() : ui_.mainFont();
    const std::string letter = initialOf(p.name);
    const float scale = size >= 150 ? 2.5f : 1.f;
    const auto m = font.measure(letter);
    font.draw(b, letter, x + (size - m.width * scale) / 2, y + (size - m.height * scale) / 2, kAccent, scale);
}

void ProfileScene::drawButton(gfx::SpriteBatch& b, const Rect& r, const std::string& text, bool enabled) const {
    fillRoundedRect(b, r.x, r.y, r.w, r.h, 12, enabled ? kButton : gfx::Rgba8{0x24, 0x24, 0x30, 255});
    const gfx::BitmapFont& font = ui_.middleFont();
    const auto m = font.measure(text);
    font.draw(b, text, r.x + (r.w - m.width) / 2, r.y + (r.h - font.lineHeight()) / 2, enabled ? gfx::Rgba8{} : kSubtext);
}

void ProfileScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    fill(b, 0, 0, width_, height_, kBackground);
    const gfx::BitmapFont& small = ui_.smallFont();
    const gfx::BitmapFont& middle = ui_.middleFont();
    const gfx::BitmapFont& main = ui_.mainFont();
    const gfx::BitmapFont& big = ui_.bigFont();

    // Profile list (cards outside the list area are skipped; the bars cover the edges).
    for (size_t i = 0; i <= profiles_.size(); ++i) {
        const Rect r = profileCard(i);
        if (r.y + r.h < kListTop - kCardStep || r.y > kListBottom) continue;
        if (i == profiles_.size()) {
            if (profiles_.size() >= data::ProfileStore::kMaxProfiles) continue;
            fillRoundedRect(b, r.x, r.y, r.w, r.h, 14, kCard);
            const std::string t = "+ " + tr("New profile");
            const auto m = main.measure(t);
            main.draw(b, t, r.x + (r.w - m.width) / 2, r.y + (r.h - main.lineHeight()) / 2, kSubtext);
            continue;
        }
        const ProfileView& p = profiles_[i];
        const bool sel = static_cast<int>(i) == selected_;
        fillRoundedRect(b, r.x, r.y, r.w, r.h, 14, sel ? withAlpha(kAccent, 0.2f) : kCard);
        if (p.active) fillRoundedRect(b, r.x, r.y + 10, 6, r.h - 20, 3, kAccent);
        drawAvatar(b, p, r.x + 14, r.y + 8, 72);
        main.draw(b, main.ellipsize(p.name, r.w - 120), r.x + 100, r.y + 12);
        small.draw(b, formatPp(p.stats.pp) + "  |  " + formatAccuracy(p.stats.accuracy) + (p.active ? "  |  active" : ""),
                   r.x + 100, r.y + 52, kSubtext);
    }

    // The selected profile.
    fillRoundedRect(b, kPanelX, kListTop, kPanelW, kListBottom - kListTop, 16, kCard);
    if (selected_ >= 0 && selected_ < static_cast<int>(profiles_.size())) {
        const ProfileView& p = profiles_[static_cast<size_t>(selected_)];
        drawAvatar(b, p, kPanelX + 24, kListTop + 24, 220);
        const float tx = kPanelX + 270;
        big.draw(b, big.ellipsize(p.name, kPanelW - 290), tx, kListTop + 28);
        if (p.active) small.draw(b, tr("Playing as this profile"), tx, kListTop + 76, kAccent);
        const char* labels[5] = {"Performance", "Accuracy", "Plays", "Beatmaps played", "Total score"};
        const std::string values[5] = {formatPp(p.stats.pp), formatAccuracy(p.stats.accuracy), formatThousands(p.stats.plays),
                                       formatThousands(p.stats.beatmaps), formatThousands(p.stats.totalScore)};
        for (int i = 0; i < 5; ++i) {
            const float y = kListTop + 112 + 30.f * static_cast<float>(i);
            middle.draw(b, tr(labels[i]), tx, y, kSubtext);
            middle.draw(b, values[i], tx + 230, y);
        }
        drawButton(b, actionButton(0), tr(p.active ? "In use" : "Use profile"), !p.active);
        drawButton(b, actionButton(1), tr("Rename"), true);
        drawButton(b, actionButton(2), tr("Picture"), true);
        drawButton(b, actionButton(3), tr(deleteConfirm_ > 0 ? "Confirm?" : "Delete"), profiles_.size() > 1);
        drawHint(b, ui_, small, tr("{cross} Use   {triangle} Rename   {square} Picture   {select} New   {start} Delete"), kPanelX + 18,
                 kListTop + 360, kSubtext);
    }

    // Top bar.
    fill(b, 0, 0, width_, kListTop - 14, kBar);
    const Rect back = backButton();
    drawButton(b, back, tr("Back"), true);
    big.draw(b, tr("Profiles"), back.x + back.w + 30, back.y + (back.h - big.lineHeight()) / 2);

    // FTP status bar.
    fill(b, 0, kListBottom + 12, width_, height_ - kListBottom - 12, kBar);
    middle.draw(b, middle.ellipsize(tr(ftp1_), width_ - 400), 30, kListBottom + 28);
    {
        const Rect m = modeButton();
        const Rect left{m.x, m.y, m.w / 2 - 2, m.h}, right{m.x + m.w / 2 + 2, m.y, m.w / 2 - 2, m.h};
        for (const auto& [r, label, lit] : {std::tuple<Rect, const char*, bool>{left, "FTP", !usbMode_},
                                            std::tuple<Rect, const char*, bool>{right, "USB", usbMode_}}) {
            fillRoundedRect(b, r.x, r.y, r.w, r.h, 12, lit ? kButton : gfx::Rgba8{0x24, 0x24, 0x30, 255});
            middle.draw(b, label, r.x + (r.w - middle.measure(label).width) / 2, r.y + (r.h - middle.lineHeight()) / 2,
                        lit ? gfx::Rgba8{} : kSubtext);
        }
    }
    if (usbMode_) drawButton(b, usbButton(), tr("Connect"), true);
    drawHint(b, ui_, small, tr(ftp2_), 30, kListBottom + 64, kSubtext);

    // Picture picker.
    if (pickerOpen_) {
        fill(b, 0, 0, width_, height_, gfx::Rgba8{0x10, 0x10, 0x18, 245});
        for (size_t i = 0; i < pictures_.size(); ++i) {
            const Rect r = pictureCell(i);
            if (r.y + r.h < kPickerTop - kCellH || r.y > height_) continue;
            const bool focused = static_cast<int>(i) == pickerFocus_;
            fillRoundedRect(b, r.x, r.y, r.w, r.h, 12, focused ? withAlpha(kAccent, 0.3f) : kCard);
            const float img = 200;
            if (pictures_[i].thumbnail.valid()) {
                b.drawQuad(pictures_[i].thumbnail, r.x + 10, r.y + 10, img, img);
            } else {
                fill(b, r.x + 10, r.y + 10, img, img, gfx::Rgba8{0x2A, 0x2A, 0x38, 255});
            }
            const std::string label = (pictures_[i].fromPhotos ? tr("Photos:") + " " : std::string()) + pictures_[i].label;
            small.draw(b, small.ellipsize(label, r.w - 16), r.x + 8, r.y + 216, pictures_[i].fromPhotos ? kSubtext : gfx::Rgba8{});
        }
        fill(b, 0, 0, width_, kPickerTop - 10, kBar);
        main.draw(b, tr("Choose a picture"), 30, 32);
        drawButton(b, pickerRemoveButton(), tr("No picture"), true);
        drawButton(b, pickerCloseButton(), tr("Close"), true);
        if (pictures_.empty()) {
            const std::string t = tr("No pictures yet: add some to \"Profile Pictures\" over FTP, or take a screenshot.");
            const auto m = middle.measure(t);
            middle.draw(b, t, (width_ - m.width) / 2, height_ / 2, kSubtext);
        }
    }

    if (noticeTime_ > 0 && !notice_.empty()) {
        const auto nm = main.measure(notice_);
        const float a = std::min(1.f, noticeTime_ / 0.3f);
        const float w = nm.width + 40, h = nm.height + 16;
        const float x = (width_ - w) / 2, y = height_ - h - 140;
        fillRoundedRect(b, x, y, w, h, 12, gfx::Rgba8::fromFloat(0, 0, 0, 0.8f * a));
        main.draw(b, notice_, x + 20, y + 8, gfx::Rgba8::fromFloat(1, 1, 1, a));
    }
}

} // namespace odv::ui
