#include "game/TouchRouter.h"

namespace odv::game {

void TouchRouter::event(int32_t fingerId, Kind kind, float x, float y, int64_t ms, const Sink& sink) {
    auto it = slotOf_.find(fingerId);
    if (it == slotOf_.end()) {
        if (kind != Kind::Down) return;  // a finger we never saw go down (e.g. held through a pause)
        int slot = -1;
        for (int p = 0; p < kSlots && slot < 0; ++p) {
            bool used = false;
            for (const auto& kv : slotOf_) used = used || kv.second == p;
            if (!used) slot = p;
        }
        if (slot < 0) return;
        slotOf_[fingerId] = slot;
        at_[fingerId] = Vector2(x, y);
        sink(slot, CursorAction::Down, x, y, ms);
        return;
    }
    if (kind == Kind::Move) {
        const Vector2 last = at_[fingerId];
        if (last.x == x && last.y == y) return;  // the panel repeats unchanged positions every sample
        at_[fingerId] = Vector2(x, y);
        sink(it->second, CursorAction::Move, x, y, ms);
        return;
    }
    if (kind == Kind::Down) return;  // already down
    sink(it->second, CursorAction::Up, x, y, ms);
    slotOf_.erase(it);
    at_.erase(fingerId);
}

void TouchRouter::releaseAll(int64_t ms, const Sink& sink) {
    for (const auto& [finger, slot] : slotOf_) {
        const Vector2 p = at_[finger];
        sink(slot, CursorAction::Up, p.x, p.y, ms);
    }
    reset();
}

void TouchRouter::reset() {
    slotOf_.clear();
    at_.clear();
}

} // namespace odv::game
