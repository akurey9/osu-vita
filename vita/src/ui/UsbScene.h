#pragma once
// The USB transfer screen: while the Vita's storage is a drive on the computer, where to copy beatmaps,
// skins and profile pictures (the FTP servers' folders), and a button to disconnect. The host starts and
// stops the transfer; the scene only shows it and asks to leave.
//
// Touch: the Disconnect button. Buttons: Circle (or Cross) disconnects.

#include <string>
#include <vector>

#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "ui/UiResources.h"

namespace odv::ui {

class UsbScene {
public:
    explicit UsbScene(const UiResources& ui, int resWidth = 1280, int resHeight = 725);

    // Connected (instructions) or failed (`error`, a sentence).
    void setConnected();
    void setFailed(const std::string& error);
    bool failed() const { return !error_.empty(); }

    void touchDown(Vector2 p);
    void touchUp(Vector2 p);
    void pressBack();
    bool takeBackRequest();
    void draw(gfx::SpriteBatch& b) const;

private:
    struct Rect {
        float x, y, w, h;
        bool contains(Vector2 p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    };
    const UiResources& ui_;
    float width_, height_;
    std::string error_;
    bool pressed_ = false;
    bool back_ = false;
    Rect button() const { return {(width_ - 360) / 2, height_ - 130, 360, 64}; }
};

} // namespace odv::ui
