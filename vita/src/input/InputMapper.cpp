#include "input/InputMapper.h"

#include <algorithm>

namespace odv::input {

InputMapper::InputMapper() {
    // Defaults: shoulder/face buttons tap like osu!'s keyboard keys.
    bind(Action::Tap1, static_cast<uint32_t>(Button::L) | static_cast<uint32_t>(Button::Left));
    bind(Action::Tap2, static_cast<uint32_t>(Button::R) | static_cast<uint32_t>(Button::Circle));
    bind(Action::Pause, static_cast<uint32_t>(Button::Start));
    bind(Action::Skip, static_cast<uint32_t>(Button::Triangle));
    bind(Action::Confirm, static_cast<uint32_t>(Button::Cross));
    bind(Action::Back, static_cast<uint32_t>(Button::Circle));
}

Vec2 InputMapper::toScreen(const PanelArea& a, int x, int y) {
    const float w = static_cast<float>(a.maxX - a.minX), h = static_cast<float>(a.maxY - a.minY);
    const float nx = w > 0 ? std::clamp(static_cast<float>(x - a.minX) / w, 0.f, 1.f) : 0.f;
    const float ny = h > 0 ? std::clamp(static_cast<float>(y - a.minY) / h, 0.f, 1.f) : 0.f;
    return Vec2{nx * (kScreenWidth - 1), ny * (kScreenHeight - 1)};
}

void InputMapper::process(const RawSample& s, InputFrame& out) {
    out = InputFrame{};
    out.timestampMicros = s.timestampMicros;
    out.buttonsHeld = s.buttons;
    out.buttonsPressed = s.buttons & ~previousButtons_;
    previousButtons_ = s.buttons;
    out.leftStick = s.leftStick;
    out.rightStick = s.rightStick;

    std::vector<Active> next;
    auto report = [&](const RawTouch& t, TouchPanel panel, const PanelArea& area) {
        const Vec2 pos = toScreen(area, t.x, t.y);
        auto it = std::find_if(active_.begin(), active_.end(),
                               [&](const Active& a) { return a.rawId == t.id && a.panel == panel; });
        const int32_t stable = it != active_.end() ? it->stableId : nextStableId_++;
        next.push_back(Active{t.id, panel, stable, pos});
        if (out.touchCount < 16) out.touches[out.touchCount++] = TouchPoint{stable, panel, pos, true};
    };
    for (const RawTouch& t : s.front) report(t, TouchPanel::Front, front_);
    if (backEnabled_)
        for (const RawTouch& t : s.back) report(t, TouchPanel::Back, back_);

    // Fingers that lifted: one report with down = false at their last position.
    for (const Active& a : active_) {
        const bool still = std::any_of(next.begin(), next.end(),
                                       [&](const Active& n) { return n.rawId == a.rawId && n.panel == a.panel; });
        if (!still && out.touchCount < 16) out.touches[out.touchCount++] = TouchPoint{a.stableId, a.panel, a.last, false};
    }
    active_ = std::move(next);
}

void InputMapper::appendTouchSample(const std::vector<RawTouch>& front, uint64_t timestampMicros, InputFrame& out) {
    auto push = [&](int32_t id, Vec2 pos, TouchEvent::Kind kind) {
        if (out.touchEventCount >= static_cast<int>(sizeof(out.touchEvents) / sizeof(out.touchEvents[0]))) return;
        out.touchEvents[out.touchEventCount++] = TouchEvent{id, TouchPanel::Front, pos, kind, timestampMicros};
    };
    std::vector<Active> next;
    next.reserve(front.size());
    for (const RawTouch& t : front) {
        const Vec2 pos = toScreen(front_, t.x, t.y);
        auto it = std::find_if(eventActive_.begin(), eventActive_.end(), [&](const Active& a) { return a.rawId == t.id; });
        if (it == eventActive_.end()) {
            const int32_t id = nextEventId_++;
            next.push_back(Active{t.id, TouchPanel::Front, id, pos});
            push(id, pos, TouchEvent::Kind::Down);
        } else {
            next.push_back(Active{t.id, TouchPanel::Front, it->stableId, pos});
            push(it->stableId, pos, TouchEvent::Kind::Move);
        }
    }
    for (const Active& a : eventActive_) {
        const bool still = std::any_of(next.begin(), next.end(), [&](const Active& n) { return n.rawId == a.rawId; });
        if (!still) push(a.stableId, a.last, TouchEvent::Kind::Up);
    }
    eventActive_ = std::move(next);
}

} // namespace odv::input
