#include "platform/vita/VitaFallbackScreen.h"

#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>

#include <cstring>

#include "odv/platform/IInput.h"
#include "platform/vita/VitaInput.h"

namespace odv {

namespace {

#include "platform/vita/DebugFont.inc"

constexpr int kWidth = 960, kHeight = 544, kPitch = 960;
constexpr unsigned kFrameBytes = kPitch * kHeight * 4;

unsigned alignUp(unsigned v, unsigned a) { return (v + a - 1) & ~(a - 1); }

} // namespace

VitaFallbackScreen::~VitaFallbackScreen() {
    if (memblock_ >= 0) sceKernelFreeMemBlock(memblock_);
}

bool VitaFallbackScreen::open() {
    if (pixels_) return true;
    // CDRAM first (256 KiB granularity); physically contiguous main memory (1 MiB) if CDRAM is full.
    SceUID block = sceKernelAllocMemBlock("odv_fallback_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
                                          alignUp(kFrameBytes, 256 * 1024), nullptr);
    if (block < 0)
        block = sceKernelAllocMemBlock("odv_fallback_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,
                                       alignUp(kFrameBytes, 1024 * 1024), nullptr);
    if (block < 0) return false;
    void* base = nullptr;
    if (sceKernelGetMemBlockBase(block, &base) < 0 || !base) {
        sceKernelFreeMemBlock(block);
        return false;
    }
    memblock_ = block;
    pixels_ = static_cast<uint32_t*>(base);
    clear(0xFF1C1414);
    present();
    return true;
}

void VitaFallbackScreen::clear(uint32_t abgr) {
    if (!pixels_) return;
    for (unsigned i = 0; i < static_cast<unsigned>(kPitch * kHeight); ++i) pixels_[i] = abgr;
}

int VitaFallbackScreen::text(int x, int y, const std::string& s, uint32_t abgr, int maxWidth) {
    if (!pixels_) return y;
    const int perLine = maxWidth / kDebugFontCellW;
    // Word wrap.
    std::vector<std::string> lines;
    std::string line;
    size_t i = 0;
    while (i <= s.size()) {
        const size_t space = s.find(' ', i);
        const std::string word = s.substr(i, space == std::string::npos ? std::string::npos : space - i);
        if (!line.empty() && static_cast<int>(line.size() + 1 + word.size()) > perLine) {
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        if (space == std::string::npos) break;
        i = space + 1;
    }
    lines.push_back(line);
    for (const std::string& l : lines) {
        int cx = x;
        for (char ch : l) {
            if (ch >= 32 && ch <= 126) {
                const uint16_t* glyph = &kDebugFont[(ch - 32) * kDebugFontCellH];
                for (int gy = 0; gy < kDebugFontCellH; ++gy) {
                    const int py = y + gy;
                    if (py < 0 || py >= kHeight) continue;
                    for (int gx = 0; gx < kDebugFontCellW; ++gx) {
                        const int px = cx + gx;
                        if (px < 0 || px >= kWidth) continue;
                        if (glyph[gy] & (0x8000 >> gx)) pixels_[py * kPitch + px] = abgr;
                    }
                }
            }
            cx += kDebugFontCellW;
        }
        y += kDebugFontCellH + 2;
    }
    return y;
}

void VitaFallbackScreen::present() {
    if (!pixels_) return;
    SceDisplayFrameBuf fb;
    std::memset(&fb, 0, sizeof fb);
    fb.size = sizeof fb;
    fb.base = pixels_;
    fb.pitch = kPitch;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = kWidth;
    fb.height = kHeight;
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
}

void VitaFallbackScreen::showAndWait(VitaInput& input, const std::string& title, const std::vector<std::string>& lines) {
    VitaFallbackScreen screen;
    if (!screen.open()) return;
    screen.clear(0xFF1C1414);
    int y = screen.text(32, 28, title, 0xFFFFCAC2);  // the theme accent, #C2CAFF
    y += 10;
    for (const std::string& l : lines) y = screen.text(32, y, l, 0xFFFFFFFF) + 6;
    screen.text(32, kHeight - 40, "Hold START + SELECT to exit.", 0xFFB0B0B0);
    screen.present();
    InputFrame frame;
    const uint32_t both = static_cast<uint32_t>(Button::Start) | static_cast<uint32_t>(Button::Select);
    for (;;) {
        input.poll(frame);
        if ((frame.buttonsHeld & both) == both) break;
        sceDisplayWaitVblankStart();
        screen.present();  // keep it shown even if something else set a buffer
    }
}

} // namespace odv
