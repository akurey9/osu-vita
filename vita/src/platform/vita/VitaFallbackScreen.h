#pragma once
// A GPU-free text screen for the Vita: draws into its own display framebuffer
// with sceDisplaySetFrameBuf, so it works when vitaGL cannot start (no runtime
// shader compiler, init failure) and for fatal errors. Text uses a 1-bit font
// baked from Nunito (tools/bake_debug_font.py), long lines wrap.

#include <cstdint>
#include <string>
#include <vector>

namespace odv {

class VitaInput;

class VitaFallbackScreen {
public:
    ~VitaFallbackScreen();
    bool open();  // allocates and shows the framebuffer
    void clear(uint32_t abgr);
    // Draws wrapped text from (x, y); returns the y below it.
    int text(int x, int y, const std::string& s, uint32_t abgr, int maxWidth = 960 - 64);
    void present();

    // Shows a titled message until START+SELECT is held (then returns).
    static void showAndWait(VitaInput& input, const std::string& title, const std::vector<std::string>& lines);

private:
    int memblock_ = -1;
    uint32_t* pixels_ = nullptr;
};

} // namespace odv
