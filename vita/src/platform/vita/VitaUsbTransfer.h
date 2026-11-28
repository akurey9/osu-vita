#pragma once
// USB transfer: the Vita's storage as a USB drive on a computer (as VitaShell's USB mode does), so
// beatmaps, skins and profile pictures can be copied into the same folders the FTP servers use.
//
// The system's USB storage driver (SceUsbstorVStor) only answers apps once VitaShell's kernel helper,
// usbdevice.skprx, is loaded; it is taken from VitaShell's own folder (osu!vita is installed with VitaShell,
// so it is there). While the drive is connected the computer owns the storage: the game must not read or
// write it until stop(), which also remounts it.

#include <string>

namespace odv {

class VitaUsbTransfer {
public:
    enum class Device { MemoryCard, Sd2Vita, Psvsd };  // which storage the computer sees (VitaShell's choice)
    static constexpr const char* kDriverPath = "ux0:VitaShell/module/usbdevice.skprx";

    ~VitaUsbTransfer() { stop(); }

    // Starts the USB drive. False with a reason (no VitaShell, unsafe homebrew off, no such storage...).
    bool start(Device device, std::string& error);
    // Stops it and remounts the storage. Nothing happens when it is not running.
    void stop();
    bool active() const { return module_ >= 0; }
    // The system's error code behind the last failure, for the log ("" when there is none).
    const std::string& detail() const { return detail_; }

private:
    int module_ = -1;
    std::string detail_;
};

} // namespace odv
