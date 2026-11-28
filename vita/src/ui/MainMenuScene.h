#pragma once
// The main menu: a port of the legacy MainScene (logo, menu background, version box) with the
// MainMenu buttons (com.osudroid.ui.MainMenu), in osu!droid's virtual 1280x725 screen.
//
// Ported:
//  - menu-background scaled to the screen width and centred (else the colour 70,129,252);
//  - the logo, centred, with logoOverlay (scale 1.07, alpha 0.2) on top;
//  - the beat pulse: on each beat the logo scales 1 -> 1.07 over 0.9 beat and back over 0.07 beat.
//    Upstream starts that modifier when its beat counter wraps; here the phase is taken from the
//    music position and the current timing point each frame, so the pulse cannot drift off the beat.
//    Without music the beat is 1000 ms, as upstream;
//  - tapping the logo: the logo moves to W/3 over 0.3 s (exponential out), the buttons appear at
//    menuBarX - 100 and move to menuBarX over 0.5 s (elastic out) while fading to 0.9 (cubic out);
//    after 10 s, or another logo tap, they slide 50 px left while fading out over 1 s (exponential
//    out; the modifiers of a sequence run together), and the logo bounces back to the centre over 1 s;
//  - buttons Play / Options / Exit, Play turning them into Solo / Multi / Back (MainMenu);
//    "menuhit" on pressing the first button;
//  - the version box: smallFont on black at 50%, corner radius 12, bottom left.
//
// Options opens the settings (SettingsScene). The Vita has no multiplayer yet: Multi shows a notice.
// Exit asks for confirmation (upstream's exit dialog) by a second press within 3 s.
// Buttons: Cross opens the menu / activates the highlight, Up/Down move it, Circle goes back.
//
// The music player (MainScene.musicControl), top right: "Now Playing" with the song's artist and title,
// previous / play / pause / stop / next, and the song's progress bar. Buttons: L1 previous, R1 next,
// Square play / pause, Triangle stop.
//
// Not ported: the spectrum, snow and fireworks, kiai particles. The online panel shows the local
// profile instead (osu!vita has no online login).

#include <optional>
#include <string>
#include <vector>

#include "beatmaps/ControlPoints.h"
#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "skin/SkinTextureCache.h"
#include "ui/ProfilePanel.h"
#include "ui/UiResources.h"

namespace odv::ui {

class MainMenuScene {
public:
    MainMenuScene(const skin::SkinTextureCache& textures, const UiResources& ui, std::string versionText,
                  int resWidth = 1280, int resHeight = 725);

    enum class Action { Solo, Options, Exit, Downloader, Profile };

    // MainScene.MusicOption.
    enum class MusicAction { Prev, Play, Pause, Stop, Next };
    // The song playing: "Artist - Title" (musicInfoText), and its position and length.
    void setNowPlaying(std::string text) { nowPlaying_ = std::move(text); }
    void setMusicProgress(double positionMs, double lengthMs);
    void pressMusic(MusicAction a);
    std::optional<MusicAction> takeMusicAction();
    const std::string& nowPlaying() const { return nowPlaying_; }
    // Music button i (0 prev .. 4 next): top-left corner, 40 x 40 (MainScene's layout).
    Vector2 musicButtonPosition(int i) const { return {width_ - 50.f * static_cast<float>(6 - i) + 35.f, 47.f}; }

    // The profile panel at the top left (upstream's online panel, for the local profile): picture,
    // name, pp and accuracy. Tapping it opens the profile screen.
    void setProfile(std::string name, double pp, double accuracy, gfx::TextureRegion avatar);
    static constexpr float kPanelX = 5, kPanelY = 5, kPanelW = 410, kPanelH = 110;

    void touchDown(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Up, Down, Confirm, Back };
    void press(Button b);

    // `musicPositionMs`: the playing song's position, or nullopt when nothing plays.
    void update(float dt, std::optional<double> musicPositionMs);
    void draw(gfx::SpriteBatch& b) const;

    // The playing song's timing points (empty: the 1000 ms default beat).
    void setTimingPoints(std::vector<TimingControlPoint> points) { timing_ = std::move(points); }

    std::optional<Action> takeAction();
    std::vector<std::string> takeSounds();

    // State, for tests.
    bool menuShown() const { return isMenuShowed_; }
    bool secondMenu() const { return secondMenu_; }
    float logoX() const { return logoX_; }
    float logoScale() const;
    // Top-left of button i (0 first, 1 second, 2 third), its drawn size and alpha.
    Vector2 buttonPosition(int i) const;
    Vector2 buttonSize(int i) const;
    float buttonAlpha() const;
    const std::string& notice() const { return notice_; }

private:
    const skin::SkinTextureCache& tex_;
    const UiResources& ui_;
    std::string version_;
    float width_, height_;
    gfx::TextureRegion logo_, play_, solo_, options_, multi_, exit_, back_;
    float logoW_ = 540, logoH_ = 540;
    float menuBarX_ = 0;
    float buttonY_[3] = {0, 0, 0};

    // Logo position animation (x of its left edge).
    float logoX_ = 0, logoFromX_ = 0, logoToX_ = 0, logoAnimTime_ = 0, logoAnimLength_ = 0;
    bool logoBounce_ = false;

    // Menu show/hide (MainScene.onUpdate).
    bool doMenuShow_ = false, isMenuShowed_ = false;
    float showPassTime_ = 0;
    bool buttonsAttached_ = false, buttonsHiding_ = false;
    float buttonTime_ = 0;
    bool secondMenu_ = false;

    // Beat.
    std::vector<TimingControlPoint> timing_;
    double beatPassTime_ = 0, bpmLength_ = 1000;

    int pressed_ = -1;  // -2: the logo
    int focus_ = -1;
    float exitConfirmTime_ = -1;
    std::string notice_;
    float noticeTime_ = 0;
    std::optional<Action> action_;
    std::vector<std::string> sounds_;

    // Music player.
    gfx::TextureRegion musicTex_[5], nowPlayingTex_;
    std::string nowPlaying_;
    double musicPosition_ = 0, musicLength_ = 0;
    std::optional<MusicAction> musicAction_;
    float sinceSkip_ = 10.f;  // prev / next ignore presses within a second of the last one
    int hitMusicButton(Vector2 p) const;

    void moveLogo(float toX, float length, bool bounce);
    void logoTapped();
    int hitButton(Vector2 p) const;
    bool hitLogo(Vector2 p) const;
    bool hitDownloader(Vector2 p) const;
    bool hitProfile(Vector2 p) const;
    ProfilePanelData profile_;
    void activate(int index);
    void showNotice(const std::string& text);
    const gfx::TextureRegion& buttonTexture(int i) const;
};

} // namespace odv::ui
