#include "ui/UiResources.h"

#include <cstdlib>
#include <stdexcept>

#include "gfx/Image.h"

namespace odv::ui {

bool UiResources::load(const Reader& read, IRenderBackend& backend, const std::function<void(const std::string&)>& trace) {
    bool ok = true;
    auto step = [&](const std::string& what) {
        if (trace) trace(what);
    };
    for (int size : {16, 21, 24, 28, 35, 36}) {
        const std::string base = "fonts/nunito-" + std::to_string(size);
        step("font " + base + ": reading");
        auto metrics = read(base + ".json");
        auto png = read(base + ".png");
        if (!metrics || !png) {
            ok = false;
            continue;
        }
        try {
            step("font " + base + ": decoding");
            const gfx::Image page = gfx::decodeImage(*png);
            step("font " + base + ": uploading " + std::to_string(page.width) + "x" + std::to_string(page.height));
            fonts_[size] = std::make_unique<gfx::BitmapFont>(std::string(metrics->begin(), metrics->end()), page, backend);
        } catch (const std::exception&) {
            ok = false;
        }
    }
    for (const char* name : {"songselect-top", "back-arrow", "backspace", "logo", "play", "solo", "options", "multi", "exit",
                             "back", "beatmap_downloader", "download", "search", "flashlight_cursor", "music_prev", "music_play", "music_pause", "music_stop",
                             "music_next", "music_np", "buttons/cross", "buttons/circle",
                             "buttons/square", "buttons/triangle", "buttons/start", "buttons/select", "buttons/up",
                             "buttons/down", "buttons/left", "buttons/right"}) {
        step(std::string("texture ") + name);
        auto png = read(std::string(name) + ".png");
        if (!png) continue;
        try {
            const gfx::Image image = gfx::decodeImage(*png);
            gfx::TextureRegion r;
            r.texture = backend.createTexture(image);
            r.width = image.width;
            r.height = image.height;
            textures_[name] = r;
        } catch (const std::exception&) {
        }
    }
    return ok && !fonts_.empty();
}

void UiResources::setLanguage(const std::string& code, const Reader& read, IRenderBackend& backend) {
    for (auto& [size, font] : fonts_) {
        font->clearSupplements(backend);
        std::string base = "fonts/" + code + "/nunito-" + std::to_string(size);
        auto metrics = read(base + ".json");
        if (!metrics && size == 35) {  // supplements are baked without 35: size 36's serves
            base = "fonts/" + code + "/nunito-36";
            metrics = read(base + ".json");
        }
        auto png = metrics ? read(base + ".png") : std::nullopt;
        if (!metrics || !png) continue;
        try {
            const gfx::Image page = gfx::decodeImage(*png);
            font->addSupplement(std::string(metrics->begin(), metrics->end()), page, backend);
        } catch (const std::exception&) {
        }
    }
}

void UiResources::unload(IRenderBackend& backend) {
    for (auto& [size, font] : fonts_) font->release(backend);
    fonts_.clear();
    for (auto& [name, r] : textures_) backend.destroyTexture(r.texture);
    textures_.clear();
}

const gfx::BitmapFont& UiResources::font(int size) const {
    if (fonts_.empty()) throw std::runtime_error("UI fonts are not loaded");
    const gfx::BitmapFont* best = nullptr;
    int bestDiff = 1 << 30;
    for (const auto& [s, f] : fonts_)
        if (std::abs(s - size) < bestDiff) {
            bestDiff = std::abs(s - size);
            best = f.get();
        }
    return *best;
}

gfx::TextureRegion UiResources::texture(const std::string& name) const {
    auto it = textures_.find(name);
    return it == textures_.end() ? gfx::TextureRegion{} : it->second;
}

} // namespace odv::ui
