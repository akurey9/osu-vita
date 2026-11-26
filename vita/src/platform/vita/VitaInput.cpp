// sceCtrl / sceTouch input (psp2/ctrl.h, psp2/touch.h).

#include "platform/vita/VitaInput.h"

#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/touch.h>

#include <algorithm>
#include <vector>

namespace odv {

namespace {

input::PanelArea panelArea(SceTouchPortType port, input::PanelArea fallback) {
    SceTouchPanelInfo info{};
    if (sceTouchGetPanelInfo(port, &info) < 0) return fallback;
    return input::PanelArea{info.minAaX, info.minAaY, info.maxAaX, info.maxAaY};
}

uint32_t mapButtons(uint32_t sce) {
    struct Pair {
        uint32_t sce;
        Button odv;
    };
    static const Pair pairs[] = {
        {SCE_CTRL_CROSS, Button::Cross},     {SCE_CTRL_CIRCLE, Button::Circle}, {SCE_CTRL_SQUARE, Button::Square},
        {SCE_CTRL_TRIANGLE, Button::Triangle}, {SCE_CTRL_LTRIGGER, Button::L},  {SCE_CTRL_RTRIGGER, Button::R},
        {SCE_CTRL_UP, Button::Up},           {SCE_CTRL_DOWN, Button::Down},     {SCE_CTRL_LEFT, Button::Left},
        {SCE_CTRL_RIGHT, Button::Right},     {SCE_CTRL_START, Button::Start},   {SCE_CTRL_SELECT, Button::Select},
    };
    uint32_t out = 0;
    for (const Pair& p : pairs)
        if (sce & p.sce) out |= static_cast<uint32_t>(p.odv);
    return out;
}

float stickAxis(unsigned char v) { return (static_cast<float>(v) - 127.5f) / 127.5f; }

// Returns the sample's own timestamp (0 when the read failed).
uint64_t readTouches(SceTouchPortType port, std::vector<input::RawTouch>& out) {
    SceTouchData data{};
    if (sceTouchPeek(port, &data, 1) < 0) return 0;
    for (unsigned i = 0; i < data.reportNum && i < SCE_TOUCH_MAX_REPORT; ++i) {
        out.push_back(input::RawTouch{static_cast<int32_t>(data.report[i].id), data.report[i].x, data.report[i].y});
    }
    return data.timeStamp;
}

// How long ago (µs) the panel took a sample with timestamp `sampleStamp`. The documented base of the
// sceTouch/sceCtrl timestamps is not something to rely on, so the age is taken against the system clock
// and then the process clock, and kept only when it is plausible (under 50 ms); otherwise 0.
uint64_t sampleAgeMicros(uint64_t sampleStamp) {
    if (sampleStamp == 0) return 0;
    constexpr uint64_t kMaxAge = 50000;
    const uint64_t system = sceKernelGetSystemTimeWide();
    if (system >= sampleStamp && system - sampleStamp < kMaxAge) return system - sampleStamp;
    const uint64_t process = sceKernelGetProcessTimeWide();
    if (process >= sampleStamp && process - sampleStamp < kMaxAge) return process - sampleStamp;
    return 0;
}

} // namespace

Status VitaInput::init(bool enableBackTouch) {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    if (enableBackTouch) sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    backTouch_ = enableBackTouch;
    mapper_.setPanels(panelArea(SCE_TOUCH_PORT_FRONT, input::kFrontPanel), panelArea(SCE_TOUCH_PORT_BACK, input::kBackPanel));
    mapper_.setBackTouchEnabled(enableBackTouch);
    return Status::Ok;
}

void VitaInput::poll(InputFrame& out) {
    input::RawSample s;
    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);
    s.buttons = mapButtons(pad.buttons);
    s.leftStick = Vec2{stickAxis(pad.lx), stickAxis(pad.ly)};
    s.rightStick = Vec2{stickAxis(pad.rx), stickAxis(pad.ry)};
    const uint64_t touchStamp = readTouches(SCE_TOUCH_PORT_FRONT, s.front);
    if (backTouch_) readTouches(SCE_TOUCH_PORT_BACK, s.back);
    // The frame is stamped in process time (the base of the gameplay frame times), moved back by the age
    // of the front-panel sample so a touch is judged when the panel saw it, not when this frame polled.
    // (Before, this was pad.timeStamp, a different base, which put every tap far off the beatmap clock.)
    const uint64_t now = sceKernelGetProcessTimeWide();
    const uint64_t age = sampleAgeMicros(touchStamp);
    s.timestampMicros = now > age ? now - age : now;
    mapper_.process(s, out);

    // Every front-panel sample since the last poll (the panel keeps a ring of recent samples), oldest
    // first, each stamped by its own age: at 30 fps a frame spans two samples, and a quick tap can start
    // and end between two polls. Only those turn into gameplay touch events.
    constexpr int kBuffers = 8;
    SceTouchData samples[kBuffers];
    const int count = sceTouchPeek(SCE_TOUCH_PORT_FRONT, samples, kBuffers);
    if (count > 0) {
        std::vector<const SceTouchData*> fresh;
        fresh.reserve(kBuffers);
        uint64_t newest = 0;
        for (int i = 0; i < count && i < kBuffers; ++i) {
            newest = std::max<uint64_t>(newest, samples[i].timeStamp);
            if (samples[i].timeStamp > lastFrontStamp_) fresh.push_back(&samples[i]);
        }
        std::sort(fresh.begin(), fresh.end(), [](const SceTouchData* a, const SceTouchData* b) { return a->timeStamp < b->timeStamp; });
        const uint64_t newestAge = sampleAgeMicros(newest);
        std::vector<input::RawTouch> touches;
        for (const SceTouchData* sample : fresh) {
            touches.clear();
            for (unsigned r = 0; r < sample->reportNum && r < SCE_TOUCH_MAX_REPORT; ++r)
                touches.push_back(input::RawTouch{static_cast<int32_t>(sample->report[r].id), sample->report[r].x, sample->report[r].y});
            const uint64_t back = newestAge + (newest - sample->timeStamp);
            mapper_.appendTouchSample(touches, now > back ? now - back : now, out);
        }
        if (newest > lastFrontStamp_) lastFrontStamp_ = newest;
    }
}

} // namespace odv
