#pragma once
// Platform-independent input processing behind IInput: maps raw touch-panel
// reports to 960x544 screen space, keeps finger identity stable (down on the
// first frame, one "up" report on the frame a finger lifts), computes button
// edges, and resolves action bindings. The Vita backend
// (platform/vita/VitaInput.cpp) feeds it sceTouch/sceCtrl samples.

#include <array>
#include <cstdint>
#include <vector>

#include "odv/platform/IInput.h"

namespace odv::input {

// Active area of a touch panel in panel units (sceTouchGetPanelInfo: minAaX..maxAaX, minAaY..maxAaY).
struct PanelArea {
    int minX = 0, minY = 0, maxX = 1919, maxY = 1087;
};

// VitaSDK reference values: front 1920x1088; back reports y 108..889.
constexpr PanelArea kFrontPanel{0, 0, 1919, 1087};
constexpr PanelArea kBackPanel{0, 108, 1919, 889};

struct RawTouch {
    int32_t id;  // sceTouch report id
    int x, y;    // panel units
};

struct RawSample {
    uint64_t timestampMicros = 0;
    std::vector<RawTouch> front, back;
    uint32_t buttons = 0;  // odv::Button bits
    Vec2 leftStick{}, rightStick{};
};

class InputMapper {
public:
    InputMapper();

    void setPanels(PanelArea front, PanelArea back) {
        front_ = front;
        back_ = back;
    }
    void setBackTouchEnabled(bool enabled) { backEnabled_ = enabled; }

    // Builds the next frame from a raw sample.
    void process(const RawSample& sample, InputFrame& out);
    // Adds the finger changes of one front-panel sample, taken at `timestampMicros`, to out.touchEvents.
    // Call it for every sample since the last frame, oldest first, after process().
    void appendTouchSample(const std::vector<RawTouch>& front, uint64_t timestampMicros, InputFrame& out);

    void bind(Action a, uint32_t buttonMask) { bindings_[static_cast<size_t>(a)] = buttonMask; }
    uint32_t binding(Action a) const { return bindings_[static_cast<size_t>(a)]; }
    bool actionHeld(const InputFrame& f, Action a) const { return (f.buttonsHeld & binding(a)) != 0; }
    bool actionPressed(const InputFrame& f, Action a) const { return (f.buttonsPressed & binding(a)) != 0; }

    static Vec2 toScreen(const PanelArea& area, int x, int y);

private:
    PanelArea front_ = kFrontPanel, back_ = kBackPanel;
    bool backEnabled_ = false;
    uint32_t previousButtons_ = 0;
    std::array<uint32_t, static_cast<size_t>(Action::Count)> bindings_{};

    struct Active {
        int32_t rawId;
        TouchPanel panel;
        int32_t stableId;
        Vec2 last;
    };
    std::vector<Active> active_;
    int32_t nextStableId_ = 0;
    // The event stream's own finger tracking (per sample rather than per frame).
    std::vector<Active> eventActive_;
    int32_t nextEventId_ = 0;
};

} // namespace odv::input
