#pragma once
// osu!vita's profile screen: every local profile with its picture, name, pp and accuracy; switching,
// creating, renaming and deleting profiles; choosing a picture from the "Profile Pictures" folder or the
// Vita's own photos and screenshots (ux0:picture), which are copied into that folder. While the screen
// is open the host runs an FTP server on the folder, and its address is shown at the bottom, so
// pictures can be dragged in from a PC.
//
// The scene does no file or network work: it raises requests and the host answers them.
//
// Touch: tap a profile to show it, tap the buttons. Buttons: Up/Down choose a profile, Cross uses it,
// Triangle renames, Square changes the picture, SELECT adds a profile, START deletes (press twice),
// Circle goes back. In the picture picker: the D-pad moves, Cross picks, Square removes the picture,
// Circle closes.

#include <optional>
#include <string>
#include <vector>

#include "data/Profiles.h"
#include "gfx/DrawList.h"
#include "math/Vector2.h"
#include "ui/UiResources.h"

namespace odv::ui {

class ProfileScene {
public:
    explicit ProfileScene(const UiResources& ui, int resWidth = 1280, int resHeight = 725);

    struct ProfileView {
        int id = 0;
        std::string name;
        data::ProfileStats stats;
        gfx::TextureRegion avatar;  // invalid: the initial letter is drawn
        bool active = false;
    };
    struct PictureView {
        std::string path;   // the full path of the image
        std::string label;  // its file name
        bool fromPhotos = false;  // ux0:picture (copied into Profile Pictures when picked)
        gfx::TextureRegion thumbnail;
    };

    // Answers from the host.
    void setProfiles(std::vector<ProfileView> profiles);
    void setPictures(std::vector<PictureView> pictures);  // opens the picker
    void setPictureThumbnail(size_t index, gfx::TextureRegion region);
    void closePicker();
    void setFtpStatus(std::string line1, std::string line2);
    void showNotice(std::string text);

    void touchDown(Vector2 p);
    void touchMove(Vector2 p);
    void touchUp(Vector2 p);
    enum class Button { Up, Down, Left, Right, Confirm, Rename, Picture, New, Delete, Back };
    void press(Button b);
    void update(float dt);
    void draw(gfx::SpriteBatch& b) const;

    struct Request {
        enum class Kind { Activate, Rename, New, Delete, OpenPicker, SetPicture, RemovePicture };
        Kind kind;
        int profileId = 0;
        std::string path;  // SetPicture: the chosen image
    };
    std::vector<Request> takeRequests();
    // Pictures in the picker whose thumbnails are wanted (each asked once).
    std::vector<size_t> takeThumbnailRequests();
    bool takeBackRequest();
    bool takeUsbRequest();  // Connect (USB mode): copy pictures over USB
    // The FTP | USB switch: FTP serves the folder over Wi-Fi, USB shows Connect.
    void setUsbMode(bool usb) { usbMode_ = usb; }
    bool usbMode() const { return usbMode_; }
    bool takeModeChange();
    std::vector<std::string> takeSounds();

    // State, for tests and the host.
    int selectedId() const;
    bool pickerOpen() const { return pickerOpen_; }
    const std::vector<PictureView>& pictures() const { return pictures_; }
    const std::vector<ProfileView>& profiles() const { return profiles_; }

    struct Rect {
        float x, y, w, h;
        bool contains(Vector2 p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    };
    // Layout (virtual pixels).
    Rect profileCard(size_t index) const;  // index == profiles().size(): the "New profile" card
    Rect actionButton(int index) const;    // 0 use, 1 rename, 2 picture, 3 delete
    Rect backButton() const { return {30, 22, 120, 52}; }
    Rect modeButton() const { return {width_ - 340, 622, 140, 56}; }
    Rect usbButton() const { return {width_ - 190, 622, 160, 56}; }  // Connect, in USB mode
    Rect pictureCell(size_t index) const;
    Rect pickerRemoveButton() const;
    Rect pickerCloseButton() const;

private:
    const UiResources& ui_;
    float width_, height_;
    std::vector<ProfileView> profiles_;
    int selected_ = 0;  // index into profiles_
    float listScroll_ = 0;
    std::vector<PictureView> pictures_;
    std::vector<bool> thumbAsked_;
    bool pickerOpen_ = false;
    int pickerFocus_ = 0;
    float pickerScroll_ = 0;
    std::string ftp1_, ftp2_;
    std::string notice_;
    float noticeTime_ = 0;
    float deleteConfirm_ = -1;  // seconds left to press Delete again
    std::vector<Request> requests_;
    bool back_ = false;
    bool usbRequest_ = false;
    bool usbMode_ = false, modeChanged_ = false;
    std::vector<std::string> sounds_;

    struct Touch {
        bool active = false, dragging = false;
        Vector2 start, last;
        float scrollStart = 0;
    } touch_;

    void activateAction(int index);
    void pick(size_t index);
    float maxListScroll() const;
    float maxPickerScroll() const;
    void ensureListVisible();
    void ensurePickerVisible();
    void drawAvatar(gfx::SpriteBatch& b, const ProfileView& p, float x, float y, float size) const;
    void drawButton(gfx::SpriteBatch& b, const Rect& r, const std::string& text, bool enabled) const;
};

} // namespace odv::ui
