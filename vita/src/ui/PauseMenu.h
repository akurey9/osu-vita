#pragma once
// The pause and fail menus: a port of the legacy PauseMenu on
// AndEngine's MenuScene with the default AlphaMenuAnimator.
//
//  - Items, top to bottom: pause-save-replay, pause-continue, pause-retry,
//    pause-back. All four take part in the layout (hidden ones keep their
//    space): a centred column, 1 px apart, each item centred on the widest.
//  - Pause hides save-replay; fail hides continue (and save-replay when
//    watching a replay). The overlay is pause-overlay or fail-background,
//    scaled to the screen width and centred.
//  - Items fade in over AlphaMenuAnimator's 1 s, run at 2.5x (0.4 s).
//  - A tap is a press and release on an item within 50 px (itemSelected).
//    Continue plays "menuback" and resumes; retry plays "menuhit"; back plays
//    "menuback"; save replay saves once per menu (fail only).
//
// The Vita adds buttons: Up/Down move a highlight, Cross activates it, START
// continues (pause menu).

#include <optional>
#include <string>
#include <vector>

#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "skin/SkinTextureCache.h"

namespace odv::ui {

class PauseMenu {
public:
    enum class Action { SaveReplay, Continue, Retry, Back };

    PauseMenu(bool fail, bool replaying, const skin::SkinTextureCache& textures, int resWidth = 1280, int resHeight = 725);

    void touchDown(Vector2 p);
    void touchMove(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Up, Down, Confirm, Start };
    void press(Button b);
    void update(float dt) { elapsed_ += dt * 2.5f; }
    void draw(gfx::SpriteBatch& b) const;

    std::optional<Action> takeAction();
    std::vector<std::string> takeSounds();

    bool isFail() const { return fail_; }
    bool replaySaved() const { return replaySaved_; }
    // Top-left of item i (0 save-replay, 1 continue, 2 retry, 3 back) and its visibility.
    Vector2 itemPosition(int i) const { return items_[static_cast<size_t>(i)].position; }
    bool itemVisible(int i) const { return items_[static_cast<size_t>(i)].visible; }
    float itemAlpha() const;

private:
    struct Item {
        Action action;
        gfx::TextureRegion texture;
        Vector2 position;
        bool visible = true;
    };

    bool fail_, replaying_;
    const skin::SkinTextureCache& tex_;
    float width_, height_;
    std::vector<Item> items_;
    float elapsed_ = 0;
    int pressed_ = -1;
    Vector2 pressStart_;
    bool itemSelected_ = false;
    int focus_ = -1;  // button navigation highlight
    bool replaySaved_ = false;
    std::optional<Action> action_;
    std::vector<std::string> sounds_;

    int hit(Vector2 p) const;
    void activate(int index);
};

} // namespace odv::ui
