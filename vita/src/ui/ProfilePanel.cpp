#include "ui/ProfilePanel.h"

#include <cmath>
#include <cstdio>

#include "ui/I18n.h"
#include "ui/UiDraw.h"

namespace odv::ui {

using i18n::tr;

void drawProfilePanel(gfx::SpriteBatch& b, const UiResources& ui, const ProfilePanelData& p, float x, float y, float shade) {
    if (!p.valid) return;
    const float w = kProfilePanelWidth, h = kProfilePanelHeight;
    fillRoundedRect(b, x, y, w, h, 12, gfx::Rgba8::fromFloat(0, 0, 0, 0.5f));
    if (p.avatar.valid()) {
        b.drawQuad(p.avatar, x, y, h, h, gfx::Rgba8::fromFloat(shade, shade, shade, 1.f));
    } else {
        fillRoundedRect(b, x, y, h, h, 12, gfx::Rgba8::fromFloat(0.23f * shade, 0.24f * shade, 0.35f * shade, 1.f));
        std::string letter = p.name.empty() ? "?" : p.name.substr(0, 1);
        if (letter[0] >= 'a' && letter[0] <= 'z') letter[0] = static_cast<char>(letter[0] - 'a' + 'A');
        const gfx::BitmapFont& big = ui.bigFont();
        const auto lm = big.measure(letter);
        big.draw(b, letter, x + (h - lm.width * 2) / 2, y + (h - lm.height * 2) / 2, gfx::Rgba8{}, 2.f);
    }
    const float tx = x + h + 10;
    const gfx::BitmapFont& caption = ui.captionFont();
    caption.draw(b, caption.ellipsize(p.name, w - h - 20), tx, y + 6, gfx::Rgba8::fromFloat(shade, shade, shade, 1.f));
    const gfx::Rgba8 grey = gfx::Rgba8::fromFloat(0.85f * shade, 0.85f * shade, 0.85f * shade, 1.f);
    char line[64];
    std::snprintf(line, sizeof(line), "%s %.0fpp", tr("Performance:").c_str(), std::floor(p.pp + 0.5));
    ui.smallFont().draw(b, line, tx, y + 52, grey);
    std::snprintf(line, sizeof(line), "%s %.2f%%", tr("Accuracy:").c_str(), p.accuracy * 100.0);
    ui.smallFont().draw(b, line, tx, y + 78, grey);
}

} // namespace odv::ui
