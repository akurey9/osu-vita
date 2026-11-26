#include "ui/PauseMenu.h"

#include <algorithm>

namespace odv::ui {

PauseMenu::PauseMenu(bool fail, bool replaying, const skin::SkinTextureCache& textures, int resWidth, int resHeight)
    : fail_(fail), replaying_(replaying), tex_(textures), width_(static_cast<float>(resWidth)), height_(static_cast<float>(resHeight)) {
    items_ = {
        {Action::SaveReplay, tex_.texture("pause-save-replay")},
        {Action::Continue, tex_.texture("pause-continue")},
        {Action::Retry, tex_.texture("pause-retry")},
        {Action::Back, tex_.texture("pause-back")},
    };
    if (fail_) {
        items_[1].visible = false;
        if (replaying_) items_[0].visible = false;
    } else {
        items_[0].visible = false;
    }

    // AlphaMenuAnimator.prepareAnimations: a centred column, 1 px apart. Upstream keeps the hidden items'
    // space in the column, which left "save replay" floating above a gap in the fail menu; here only the
    // visible items make the column, so every item sits right above the next. Hidden items go off-screen
    // (they are not touch areas either).
    constexpr float spacing = 1.f;
    float maxWidth = 0, overall = 0;
    int visibleCount = 0;
    for (const Item& it : items_) {
        if (!it.visible) continue;
        maxWidth = std::max(maxWidth, static_cast<float>(it.texture.width));
        overall += static_cast<float>(it.texture.height);
        ++visibleCount;
    }
    overall += static_cast<float>(std::max(0, visibleCount - 1)) * spacing;
    const float baseX = (width_ - maxWidth) * 0.5f, baseY = (height_ - overall) * 0.5f;
    float offsetY = 0;
    for (Item& it : items_) {
        if (!it.visible) {
            it.position = {-10000.f, -10000.f};
            continue;
        }
        it.position = {baseX + (maxWidth - it.texture.width) * 0.5f, baseY + offsetY};
        offsetY += static_cast<float>(it.texture.height) + spacing;
    }
}

float PauseMenu::itemAlpha() const { return std::min(1.f, elapsed_ / 1.f); }  // AlphaModifier(1 s, 0 -> 1)

int PauseMenu::hit(Vector2 p) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (!it.texture.valid()) continue;
        if (p.x >= it.position.x && p.x < it.position.x + it.texture.width && p.y >= it.position.y &&
            p.y < it.position.y + it.texture.height)
            return static_cast<int>(i);
    }
    return -1;
}

void PauseMenu::touchDown(Vector2 p) {
    pressed_ = hit(p);
    itemSelected_ = pressed_ >= 0;
    pressStart_ = p;
}

void PauseMenu::touchMove(Vector2 p) {
    if (itemSelected_ && p.getDistance(pressStart_) > 50) itemSelected_ = false;
}

void PauseMenu::touchUp(Vector2 p) {
    const int index = hit(p);
    if (index >= 0 && itemSelected_) activate(index);
    itemSelected_ = false;
    pressed_ = -1;
}

void PauseMenu::activate(int index) {
    // Hidden items are still touch areas upstream; their handlers do nothing in that state.
    switch (items_[static_cast<size_t>(index)].action) {
        case Action::SaveReplay:
            if (fail_ && !replaySaved_ && !replaying_) {
                replaySaved_ = true;
                action_ = Action::SaveReplay;
            }
            break;
        case Action::Continue:
            if (fail_) break;
            sounds_.push_back("menuback");
            action_ = Action::Continue;
            break;
        case Action::Retry:
            sounds_.push_back("menuhit");
            action_ = Action::Retry;
            break;
        case Action::Back:
            sounds_.push_back("menuback");
            action_ = Action::Back;
            break;
    }
}

void PauseMenu::press(Button b) {
    std::vector<int> visible;
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].visible && items_[i].texture.valid()) visible.push_back(static_cast<int>(i));
    if (visible.empty()) return;
    auto pos = std::find(visible.begin(), visible.end(), focus_);
    switch (b) {
        case Button::Up:
            focus_ = pos == visible.end() || pos == visible.begin() ? visible.back() : *(pos - 1);
            break;
        case Button::Down:
            focus_ = pos == visible.end() || pos + 1 == visible.end() ? visible.front() : *(pos + 1);
            break;
        case Button::Confirm:
            if (pos != visible.end()) activate(focus_);
            else focus_ = visible.front();
            break;
        case Button::Start:
            if (!fail_) activate(1);
            break;
    }
}

std::optional<PauseMenu::Action> PauseMenu::takeAction() {
    auto a = action_;
    action_.reset();
    return a;
}

std::vector<std::string> PauseMenu::takeSounds() {
    std::vector<std::string> s;
    s.swap(sounds_);
    return s;
}

void PauseMenu::draw(gfx::SpriteBatch& b) const {
    b.setBlend(gfx::BlendMode::Alpha);
    const gfx::TextureRegion bg = tex_.texture(fail_ ? "fail-background" : "pause-overlay");
    if (bg.valid()) {
        const float h = static_cast<float>(bg.height) * width_ / static_cast<float>(bg.width);
        b.drawQuad(bg, 0, (height_ - h) / 2, width_, h);
    }
    const float alpha = itemAlpha();
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (!it.visible || !it.texture.valid()) continue;
        // The Vita's button highlight: a slightly brighter, larger item.
        const bool focused = static_cast<int>(i) == focus_;
        const float s = focused ? 1.05f : 1.f;
        const float w = it.texture.width * s, h = it.texture.height * s;
        b.drawQuad(it.texture, it.position.x - (w - it.texture.width) / 2, it.position.y - (h - it.texture.height) / 2, w, h,
                   gfx::Rgba8::fromFloat(1, 1, 1, alpha));
    }
}

} // namespace odv::ui
