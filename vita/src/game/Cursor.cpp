#include "game/Cursor.h"

namespace odv::game {

const CursorEvent* Cursor::latestDownEvent() const {
    for (size_t i = events_.size(); i > 0; --i)
        if (events_[i - 1].isActionDown()) return &events_[i - 1];
    if (events_.empty() && latest_ && latest_->isActionDown()) return &*latest_;
    return nullptr;
}

const CursorEvent* Cursor::latestNonUpEvent() const {
    for (size_t i = events_.size(); i > 0; --i)
        if (!events_[i - 1].isActionUp()) return &events_[i - 1];
    if (events_.empty() && latest_ && !latest_->isActionUp()) return &*latest_;
    return nullptr;
}

const CursorEvent* Cursor::closestEventBefore(int64_t systemTime) const {
    if (events_.empty()) return latestEvent();
    int l = 0, r = static_cast<int>(events_.size()) - 1;
    while (l <= r) {
        const int mid = (l + r) / 2;
        const CursorEvent& e = events_[mid];
        if (e.systemTime < systemTime) l = mid + 1;
        else if (e.systemTime > systemTime) r = mid - 1;
        else return &e;
    }
    return r >= 0 ? &events_[r] : latestEvent();
}

void Cursor::reset(int64_t frameTime, float trackElapsedTimeMs) {
    if (events_.empty() && latest_) {
        // No new events: move the latest event to this tick so next tick's input can rely on it.
        latest_->systemTime = frameTime;
        latest_->trackTime = trackElapsedTimeMs;
        latest_->offset = 0.0;
    }
    events_.clear();
    downIndices_.clear();
    claimed_.clear();
    latestProcessedDownEventIndex = 0;
    latestProcessedEventIndex = 0;
}

} // namespace odv::game
