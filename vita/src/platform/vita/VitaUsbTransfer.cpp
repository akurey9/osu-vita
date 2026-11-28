#include "platform/vita/VitaUsbTransfer.h"

#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/mtpif.h>
#include <psp2/shellutil.h>
#include <psp2/usbstorvstor.h>
#include <psp2/vshbridge.h>
#include <taihen.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace odv {

namespace {

bool exists(const char* path) {
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

std::string hex(int v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(v));
    return buf;
}

// Unmounts a partition and mounts it again (VitaShell's remount), so the Vita sees what the computer wrote.
void remount(int id) {
    const auto mount = static_cast<SceVshMountId>(id);
    vshIoUmount(mount, 0, 0, 0);
    vshIoUmount(mount, 1, 0, 0);
    uint32_t buf[6] = {0, 0, 0, 0, 0, 0};
    _vshIoMount(mount, nullptr, 0, buf);
}

// A raw storage device: the status call does not answer for all of them (an SD2Vita's gcd device among
// them), so opening it counts too.
bool deviceExists(const char* path) {
    if (exists(path)) return true;
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    sceIoClose(fd);
    return true;
}

// The block devices for each choice, as VitaShell uses them, most likely first.
std::vector<const char*> devicePaths(VitaUsbTransfer::Device d) {
    switch (d) {
        case VitaUsbTransfer::Device::MemoryCard:
            return {"sdstor0:xmc-lp-ign-userext", "sdstor0:int-lp-ign-userext"};  // int: PS TV / 2000 internal storage
        case VitaUsbTransfer::Device::Sd2Vita: return {"sdstor0:gcd-lp-ign-entire"};
        case VitaUsbTransfer::Device::Psvsd: return {"sdstor0:uma-pp-act-a", "sdstor0:uma-lp-act-entire"};
    }
    return {};
}

void initShellEvents() {
    static bool ready = false;
    if (!ready) {
        sceShellUtilInitEvents(0);
        ready = true;
    }
}

// During a transfer the system must not react to the cable (its own USB connection screen would send the
// game to the background) and the PS button is locked, so nothing else uses the storage meanwhile. The lock
// is held only then: held all the time, it keeps the system keyboard from opening.
void lockShell(bool lock) {
    initShellEvents();
    const auto locks = static_cast<SceShellUtilLockType>(SCE_SHELL_UTIL_LOCK_TYPE_USB_CONNECTION | SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN);
    if (lock) sceShellUtilLock(locks);
    else sceShellUtilUnlock(locks);
}

} // namespace

bool VitaUsbTransfer::start(Device device, std::string& error) {
    if (active()) return true;
    detail_.clear();
    if (!exists(kDriverPath)) {
        error = "The USB driver comes with VitaShell, which is not installed (ux0:VitaShell/module/usbdevice.skprx is missing).";
        return false;
    }
    // The first device that answers; when none can be checked, they are still tried in turn below.
    std::vector<const char*> paths = devicePaths(device);
    for (size_t i = 0; i < paths.size(); ++i) {
        if (deviceExists(paths[i])) {
            std::swap(paths[0], paths[i]);
            break;
        }
    }
    lockShell(true);
    sceAppMgrDestroyOtherApp();
    const SceUID module = taiLoadStartKernelModule(kDriverPath, 0, nullptr, 0);
    if (module < 0) {
        error = "The USB driver could not start. Enable unsafe homebrew in HENkaku's settings.";
        detail_ = hex(module);
        lockShell(false);
        return false;
    }
    // The system's own USB connection (Content Manager) gives way; 0x8054360C: it was not running.
    int r = sceMtpIfStopDriver(1);
    if (r == static_cast<int>(0x8054360C)) r = 0;
    if (r >= 0) r = sceUsbstorVStorSetDeviceInfo("\"PS Vita\" MC", "1.00");
    bool pathSet = false;
    if (r >= 0) {
        for (const char* path : paths) {
            r = sceUsbstorVStorSetImgFilePath(path);
            if (r < 0) continue;
            pathSet = true;
            r = sceUsbstorVStorStart(SCE_USBSTOR_VSTOR_TYPE_FAT);
            if (r >= 0) break;
        }
    }
    if (r < 0) {
        sceMtpIfStartDriver(1);
        taiStopUnloadKernelModule(module, 0, nullptr, 0, nullptr, nullptr);
        lockShell(false);
        error = pathSet ? "USB storage could not start."
                        : "That storage is not in this Vita. Choose another USB device in Settings > Library.";
        detail_ = hex(r);
        return false;
    }
    module_ = module;
    return true;
}

void VitaUsbTransfer::stop() {
    if (!active()) return;
    sceUsbstorVStorStop();
    sceMtpIfStartDriver(1);
    taiStopUnloadKernelModule(module_, 0, nullptr, 0, nullptr, nullptr);
    module_ = -1;
    // The computer may have changed the storage: mount it again (ux0, then the others that exist).
    remount(0x800);
    if (exists("imc0:")) remount(0xD00);
    if (exists("xmc0:")) remount(0xE00);
    if (exists("uma0:")) remount(0xF00);
    lockShell(false);
}

} // namespace odv
