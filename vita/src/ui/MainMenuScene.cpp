#include "ui/MainMenuScene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/I18n.h"
#include "gfx/Easing.h"
#include "ui/ProfilePanel.h"
#include "ui/UiDraw.h"

namespace odv::ui {

using i18n::tr;

namespace {

constexpr float kButtonEnter = 0.5f;   // moveToX(menuBarX, 0.5, OutElastic) with fadeTo(0.9, 0.5, OutCubic)
constexpr float kButtonLeave = 1.f;    // moveToX(menuBarX - 50, 1, OutExpo) with fadeOut(1, OutExpo), then detach
constexpr float kButtonAlpha = 0.9f;

} // namespace

MainMenuScene::MainMenuScene(const skin::SkinTextureCache& textures, const UiResources& ui, std::string versionText,
                             int resWidth, int resHeight)
    : tex_(textures), ui_(ui), version_(std::move(versionText)), width_(static_cast<float>(resWidth)),
      height_(static_cast<float>(resHeight)) {
    logo_ = ui_.texture("logo");
    play_ = ui_.texture("play");
    solo_ = ui_.texture("solo");
    options_ = ui_.texture("options");
    multi_ = ui_.texture("multi");
    exit_ = ui_.texture("exit");
    back_ = ui_.texture("back");
    if (logo_.valid()) {
        logoW_ = static_cast<float>(logo_.width);
        logoH_ = static_cast<float>(logo_.height);
    }
    logoX_ = logoFromX_ = logoToX_ = (width_ - logoW_) / 2;

    // MainScene.load: the buttons' layout uses their unscaled heights (getHeight) and the logo's centred x.
    const float scale = width_ / 1024.f;
    const float h1 = play_.valid() ? static_cast<float>(play_.height) : 92.f;
    const float h2 = options_.valid() ? static_cast<float>(options_.height) : 92.f;
    const float h3 = exit_.valid() ? static_cast<float>(exit_.height) : 92.f;
    menuBarX_ = logoX_ + logoW_ - width_ / 2.5f;
    buttonY_[1] = (height_ - h2) / 2;
    buttonY_[0] = buttonY_[1] - h1 - 40 * scale;
    buttonY_[2] = buttonY_[1] + h3 + 40 * scale;
}

const gfx::TextureRegion& MainMenuScene::buttonTexture(int i) const {
    switch (i) {
        case 0: return secondMenu_ ? solo_ : play_;
        case 1: return secondMenu_ ? multi_ : options_;
        default: return secondMenu_ ? back_ : exit_;
    }
}

void MainMenuScene::moveLogo(float toX, float length, bool bounce) {
    logoFromX_ = logoX_;
    logoToX_ = toX;
    logoAnimTime_ = 0;
    logoAnimLength_ = length;
    logoBounce_ = bounce;
}

float MainMenuScene::logoScale() const {
    // The ScaleModifier pair started on each beat: 1 -> 1.07 over 0.9 beat, 1.07 -> 1 over 0.07 beat.
    const double up = bpmLength_ * 0.9, down = bpmLength_ * 0.07;
    if (beatPassTime_ < up) return static_cast<float>(1.0 + 0.07 * beatPassTime_ / up);
    if (beatPassTime_ < up + down) return static_cast<float>(1.07 - 0.07 * (beatPassTime_ - up) / down);
    return 1.f;
}

Vector2 MainMenuScene::buttonSize(int i) const {
    const gfx::TextureRegion& t = buttonTexture(i);
    const float scale = width_ / 1024.f;
    return {t.width * scale, t.height * scale};
}

float MainMenuScene::buttonAlpha() const {
    // UniversalModifierSequence starts every modifier at the same time unless .then()/.delay() moves the
    // cursor, so the move and the fade run together.
    if (!buttonsAttached_) return 0;
    if (!buttonsHiding_) {
        const float n = std::min(1.f, buttonTime_ / kButtonEnter);
        return kButtonAlpha * gfx::interpolate(gfx::Easing::OutCubic, n);
    }
    const float n = std::min(1.f, buttonTime_ / kButtonLeave);
    return kButtonAlpha * (1 - gfx::interpolate(gfx::Easing::OutExpo, n));
}

Vector2 MainMenuScene::buttonPosition(int i) const {
    float x = menuBarX_;
    if (!buttonsHiding_) {
        const float n = std::min(1.f, buttonTime_ / kButtonEnter);
        x = menuBarX_ - 100 + 100 * gfx::interpolate(gfx::Easing::OutElastic, n);
    } else {
        const float n = std::min(1.f, buttonTime_ / kButtonLeave);
        x = menuBarX_ - 50 * gfx::interpolate(gfx::Easing::OutExpo, n);
    }
    // The sprites are scaled around their centre: the drawn top-left moves with the scale.
    const gfx::TextureRegion& t = buttonTexture(i);
    const Vector2 size = buttonSize(i);
    return {x + (t.width - size.x) / 2, buttonY_[i] + (t.height - size.y) / 2};
}

bool MainMenuScene::hitLogo(Vector2 p) const {
    const float y = (height_ - logoH_) / 2;
    return p.x >= logoX_ && p.x < logoX_ + logoW_ && p.y >= y && p.y < y + logoH_;
}

int MainMenuScene::hitButton(Vector2 p) const {
    // Buttons that are fading out are no longer touch areas.
    if (!buttonsAttached_ || buttonsHiding_) return -1;
    for (int i = 0; i < 3; ++i) {
        const Vector2 pos = buttonPosition(i), size = buttonSize(i);
        if (p.x >= pos.x && p.x < pos.x + size.x && p.y >= pos.y && p.y < pos.y + size.y) return i;
    }
    return -1;
}

bool MainMenuScene::hitDownloader(Vector2 p) const {
    // MainScene's beatmapDownloader sprite: at the right edge, centred vertically.
    const gfx::TextureRegion t = ui_.texture("beatmap_downloader");
    if (!t.valid()) return false;
    return p.x >= width_ - t.width && p.y >= (height_ - t.height) / 2 && p.y < (height_ + t.height) / 2;
}

bool MainMenuScene::hitProfile(Vector2 p) const {
    return profile_.valid && p.x >= kPanelX && p.x < kPanelX + kPanelW && p.y >= kPanelY && p.y < kPanelY + kPanelH;
}

void MainMenuScene::setProfile(std::string name, double pp, double accuracy, gfx::TextureRegion avatar) {
    profile_ = ProfilePanelData{std::move(name), pp, accuracy, avatar, true};
}

void MainMenuScene::touchDown(Vector2 p) {
    pressed_ = hitButton(p);
    if (pressed_ == 0) sounds_.push_back("menuhit");  // MainMenu.first: playSound on down
    if (pressed_ < 0 && hitDownloader(p)) pressed_ = -3;
    if (pressed_ < 0 && hitProfile(p)) pressed_ = -4;
    if (pressed_ < 0 && hitLogo(p)) pressed_ = -2;
}

void MainMenuScene::touchUp(Vector2 p) {
    const int was = pressed_;
    pressed_ = -1;
    if (was >= 0 && hitButton(p) == was) activate(was);
    else if (was == -3 && hitDownloader(p)) action_ = Action::Downloader;  // new BeatmapListing().show()
    else if (was == -4 && hitProfile(p)) {
        sounds_.push_back("menuclick");
        action_ = Action::Profile;
    }
    else if (was == -2 && hitLogo(p)) logoTapped();
}

void MainMenuScene::logoTapped() {
    // The logo's onAreaTouched (up).
    if (doMenuShow_ && isMenuShowed_) showPassTime_ = 20000;
    if (!doMenuShow_ && !isMenuShowed_ && logoX_ == (width_ - logoW_) / 2) {
        doMenuShow_ = true;
        showPassTime_ = 0;
    }
}

void MainMenuScene::showNotice(const std::string& text) {
    notice_ = text;
    noticeTime_ = 2.5f;
}

void MainMenuScene::activate(int index) {
    showPassTime_ = 0;  // keep the menu up while it is being used
    switch (index) {
        case 0:
            if (!secondMenu_) {
                secondMenu_ = true;  // showSecondMenu
                focus_ = std::min(focus_, 2);
            } else {
                action_ = Action::Solo;
            }
            break;
        case 1:
            // MainMenu.second: Options opens the settings (SettingsFragment); Multi has no Vita port yet.
            if (secondMenu_) showNotice(tr("Multiplayer is not available on the Vita yet."));
            else action_ = Action::Options;
            break;
        case 2:
            if (secondMenu_) {
                secondMenu_ = false;  // showFirstMenu
            } else if (exitConfirmTime_ > 0) {
                action_ = Action::Exit;
            } else {
                exitConfirmTime_ = 3.f;
                showNotice(tr("Press Exit again to quit."));
            }
            break;
        default: break;
    }
}

void MainMenuScene::press(Button b) {
    switch (b) {
        case Button::Confirm:
            if (!isMenuShowed_ || buttonsHiding_) {
                logoTapped();
                if (focus_ < 0) focus_ = 0;
            } else if (focus_ >= 0) {
                if (focus_ == 0) sounds_.push_back("menuhit");
                activate(focus_);
            } else {
                focus_ = 0;
            }
            break;
        case Button::Up:
            if (isMenuShowed_) focus_ = focus_ <= 0 ? 2 : focus_ - 1;
            showPassTime_ = 0;
            break;
        case Button::Down:
            if (isMenuShowed_) focus_ = focus_ < 0 || focus_ >= 2 ? 0 : focus_ + 1;
            showPassTime_ = 0;
            break;
        case Button::Back:
            if (secondMenu_) secondMenu_ = false;
            else if (isMenuShowed_) showPassTime_ = 20000;
            break;
    }
}

void MainMenuScene::update(float dt, std::optional<double> musicPositionMs) {
    // Logo movement.
    if (logoAnimLength_ > 0) {
        logoAnimTime_ = std::min(logoAnimLength_, logoAnimTime_ + dt);
        const float n = logoAnimTime_ / logoAnimLength_;
        const float e = logoBounce_ ? gfx::interpolate(gfx::Easing::OutBounce, n) : gfx::interpolate(gfx::Easing::OutExpo, n);
        logoX_ = logoAnimTime_ >= logoAnimLength_ ? logoToX_ : logoFromX_ + (logoToX_ - logoFromX_) * e;
        if (logoAnimTime_ >= logoAnimLength_) logoAnimLength_ = 0;
    }
    if (buttonsAttached_) {
        buttonTime_ += dt;
        if (buttonsHiding_ && buttonTime_ >= kButtonLeave) {
            buttonsAttached_ = false;  // .after(IEntity::detachSelf)
            buttonsHiding_ = false;
        }
    }
    if (exitConfirmTime_ > 0) exitConfirmTime_ -= dt;
    if (noticeTime_ > 0) {
        noticeTime_ -= dt;
        if (noticeTime_ <= 0) notice_.clear();
    }

    // MainScene.onUpdate: show, then hide after 10 s.
    if (doMenuShow_ && !isMenuShowed_) {
        moveLogo(width_ / 3 - logoW_ / 2, 0.3f, false);
        secondMenu_ = false;
        buttonsAttached_ = true;
        buttonsHiding_ = false;
        buttonTime_ = 0;
        isMenuShowed_ = true;
    }
    if (doMenuShow_) {
        if (showPassTime_ > 10000.f) {
            secondMenu_ = false;
            buttonsHiding_ = true;
            buttonTime_ = 0;
            focus_ = -1;
            moveLogo(width_ / 2 - logoW_ / 2, 1.f, true);
            isMenuShowed_ = false;
            doMenuShow_ = false;
            showPassTime_ = 0;
        } else {
            showPassTime_ += dt * 1000.f;
        }
    }

    // Beat phase from the music position and the timing point in effect.
    if (musicPositionMs && !timing_.empty()) {
        const double pos = *musicPositionMs;
        const TimingControlPoint* tp = &timing_.front();
        for (const TimingControlPoint& p : timing_) {
            if (p.time > pos) break;
            tp = &p;
        }
        bpmLength_ = tp->msPerBeat > 0 ? tp->msPerBeat : 1000;
        double phase = std::fmod(pos - tp->time, bpmLength_);
        if (phase < 0) phase += bpmLength_;
        beatPassTime_ = phase;
    } else {
        bpmLength_ = 1000;
        beatPassTime_ = std::fmod(beatPassTime_ + dt * 1000.0, bpmLength_);
    }
}

void MainMenuScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    const gfx::TextureRegion bg = tex_.texture("menu-background");
    if (bg.valid()) {
        const float h = static_cast<float>(bg.height) * width_ / static_cast<float>(bg.width);
        b.drawQuad(bg, 0, (height_ - h) / 2, width_, h);
    } else {
        const float quad[12] = {0, 0, width_, 0, width_, height_, 0, 0, width_, height_, 0, height_};
        b.drawTriangles(quad, 6, gfx::Rgba8{70, 129, 252, 255});
    }

    // Buttons (attached below the logo).
    if (buttonsAttached_) {
        const float alpha = buttonAlpha();
        for (int i = 0; i < 3; ++i) {
            const gfx::TextureRegion& t = buttonTexture(i);
            if (!t.valid()) continue;
            const Vector2 pos = buttonPosition(i), size = buttonSize(i);
            const float shade = pressed_ == i ? 0.7f : 1.f;  // setColor(0.7) while held
            const bool focused = focus_ == i && !buttonsHiding_;
            const float grow = focused ? 1.05f : 1.f;
            const float w = size.x * grow, h = size.y * grow;
            b.drawQuad(t, pos.x - (w - size.x) / 2, pos.y - (h - size.y) / 2, w, h,
                       gfx::Rgba8::fromFloat(shade, shade, shade, alpha));
        }
    }

    // Logo with the beat scale, and logoOverlay (scale 1.07, alpha 0.2), both around their centres.
    if (logo_.valid()) {
        const float y = (height_ - logoH_) / 2;
        const float cx = logoX_ + logoW_ / 2, cy = y + logoH_ / 2;
        const float s = logoScale();
        b.drawQuad(logo_, cx - logoW_ * s / 2, cy - logoH_ * s / 2, logoW_ * s, logoH_ * s);
        b.drawQuad(logo_, cx - logoW_ * 1.07f / 2, cy - logoH_ * 1.07f / 2, logoW_ * 1.07f, logoH_ * 1.07f,
                   gfx::Rgba8::fromFloat(1, 1, 1, 0.2f));
    }

    // The beatmap downloader button (darkened while held).
    if (const gfx::TextureRegion dl = ui_.texture("beatmap_downloader"); dl.valid()) {
        const float shade = pressed_ == -3 ? 0.7f : 1.f;
        b.drawQuad(dl, width_ - dl.width, (height_ - dl.height) / 2, static_cast<float>(dl.width), static_cast<float>(dl.height),
                   gfx::Rgba8::fromFloat(shade, shade, shade, 1.f));
    }

    // The profile panel (OnlinePanel's layout), darkened while held.
    drawProfilePanel(b, ui_, profile_, kPanelX, kPanelY, pressed_ == -4 ? 0.7f : 1.f);

    // Version box (none when the text is empty).
    if (!version_.empty()) {
        const gfx::BitmapFont& small = ui_.smallFont();
        const auto m = small.measure(version_);
        const float boxW = m.width + 20, boxH = m.height + 4;
        const float boxX = 10, boxY = height_ - boxH - 10;
        fillRoundedRect(b, boxX, boxY, boxW, boxH, 12, gfx::Rgba8{0, 0, 0, 128});
        small.draw(b, version_, boxX + 10, boxY + 2);
    }

    if (!notice_.empty()) {
        const gfx::BitmapFont& font = ui_.mainFont();
        const auto nm = font.measure(notice_);
        const float a = std::min(1.f, noticeTime_ / 0.3f);
        const float w = nm.width + 40, h = nm.height + 16;
        const float x = (width_ - w) / 2, y = height_ - h - 60;
        fillRoundedRect(b, x, y, w, h, 12, gfx::Rgba8::fromFloat(0, 0, 0, 0.7f * a));
        font.draw(b, notice_, x + 20, y + 8, gfx::Rgba8::fromFloat(1, 1, 1, a));
    }
}

std::optional<MainMenuScene::Action> MainMenuScene::takeAction() {
    auto a = action_;
    action_.reset();
    return a;
}

std::vector<std::string> MainMenuScene::takeSounds() {
    std::vector<std::string> s;
    s.swap(sounds_);
    return s;
}

} // namespace odv::ui
