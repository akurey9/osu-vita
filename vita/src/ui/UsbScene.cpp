#include "ui/UsbScene.h"

#include "ui/ButtonHints.h"
#include "ui/I18n.h"
#include "ui/UiDraw.h"

namespace odv::ui {

using i18n::tr;

namespace {
const gfx::Rgba8 kBackground{0x16, 0x16, 0x20, 255};
const gfx::Rgba8 kCard{0x1E, 0x1E, 0x2A, 255};
const gfx::Rgba8 kButton{0x2C, 0x2E, 0x3E, 255};
const gfx::Rgba8 kAccent{0xC2, 0xCA, 0xFF, 255};
const gfx::Rgba8 kSubtext{0xA0, 0xA4, 0xB8, 255};
const gfx::Rgba8 kError{0xFF, 0x8A, 0x8A, 255};

void centered(gfx::SpriteBatch& b, const gfx::BitmapFont& f, const std::string& text, float cx, float y, gfx::Rgba8 c = {}) {
    const std::string t = f.ellipsize(text, 1200);
    f.draw(b, t, cx - f.measure(t).width / 2, y, c);
}
} // namespace

UsbScene::UsbScene(const UiResources& ui, int resWidth, int resHeight)
    : ui_(ui), width_(static_cast<float>(resWidth)), height_(static_cast<float>(resHeight)) {}

void UsbScene::setConnected() { error_.clear(); }
void UsbScene::setFailed(const std::string& error) { error_ = error; }

void UsbScene::touchDown(Vector2 p) { pressed_ = button().contains(p); }

void UsbScene::touchUp(Vector2 p) {
    if (pressed_ && button().contains(p)) back_ = true;
    pressed_ = false;
}

void UsbScene::pressBack() { back_ = true; }

bool UsbScene::takeBackRequest() {
    const bool r = back_;
    back_ = false;
    return r;
}

void UsbScene::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    const float bg[12] = {0, 0, width_, 0, width_, height_, 0, 0, width_, height_, 0, height_};
    b.drawTriangles(bg, 6, kBackground);
    const gfx::BitmapFont& small = ui_.smallFont();
    const gfx::BitmapFont& middle = ui_.middleFont();
    const gfx::BitmapFont& big = ui_.bigFont();
    const float cx = width_ / 2;

    centered(b, big, tr("USB Transfer"), cx, 40);
    fillRoundedRect(b, 140, 120, width_ - 280, height_ - 290, 18, kCard);
    if (!error_.empty()) {
        centered(b, middle, tr("USB transfer could not start."), cx, 200, kError);
        centered(b, small, tr(error_), cx, 250, kSubtext);
    } else {
        centered(b, middle, tr("Connect the Vita to your computer with a USB cable."), cx, 150);
        centered(b, small, tr("Its storage shows up as a drive. Copy your files into these folders:"), cx, 196, kSubtext);
        const char* rows[3][2] = {
            {"Beatmaps (.osz)", "data/osudroid/import/"},
            {"Skins (.osk)", "data/osudroid/import/"},
            {"Profile pictures", "data/osudroid/Profile Pictures/"},
        };
        for (int i = 0; i < 3; ++i) {
            const float y = 250 + 50.f * static_cast<float>(i);
            const std::string label = tr(rows[i][0]);
            middle.draw(b, label, cx - 30 - middle.measure(label).width, y, kSubtext);
            middle.draw(b, rows[i][1], cx + 10, y, kAccent);
        }
        centered(b, small, tr("When you are done, eject the drive on your computer, then disconnect here."), cx, 430, kSubtext);
        centered(b, small, tr("The new files are imported as soon as you disconnect."), cx, 462, kSubtext);
    }
    const Rect r = button();
    fillRoundedRect(b, r.x, r.y, r.w, r.h, 14, pressed_ ? gfx::Rgba8{0x22, 0x24, 0x32, 255} : kButton);
    const std::string label = tr(error_.empty() ? "Disconnect" : "Back");
    centered(b, middle, label, cx, r.y + (r.h - middle.lineHeight()) / 2);
    const std::string hint = tr(error_.empty() ? "{circle} Disconnect" : "{circle} Back");
    drawHint(b, ui_, small, hint, cx - measureHint(ui_, small, hint) / 2, height_ - 40, kSubtext);
}

} // namespace odv::ui
