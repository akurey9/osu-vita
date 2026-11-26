#pragma once
// The local profile's panel (laid out like upstream's OnlinePanel): a 110 px picture, the name, then
// performance and accuracy, on black at 50%. Shown in the main menu (top left) and in song select
// (bottom, next to the buttons), as upstream shows the online panel in both.

#include <string>

#include "gfx/DrawList.h"
#include "ui/UiResources.h"

namespace odv::ui {

struct ProfilePanelData {
    std::string name;
    double pp = 0;
    double accuracy = 1;  // 0..1
    gfx::TextureRegion avatar;  // invalid: the name's initial is drawn
    bool valid = false;
};

constexpr float kProfilePanelWidth = 410, kProfilePanelHeight = 110;

// `shade` darkens it while it is held (0.7), as upstream's buttons.
void drawProfilePanel(gfx::SpriteBatch& b, const UiResources& ui, const ProfilePanelData& p, float x, float y, float shade = 1.f);

} // namespace odv::ui
