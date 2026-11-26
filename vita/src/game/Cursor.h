#pragma once
// Ports of com.osudroid.game.{CursorEvent, Cursor}: per-finger input events
// collected during one update tick, plus the latest event carried over.

#include <cstdint>
#include <optional>
#include <vector>

#include "math/Vector2.h"

namespace odv::game {

enum class CursorAction { Down, Move, Up };

struct CursorEvent {
    int64_t systemTime = 0;  // ms (TouchEvent.eventTime)
    float trackTime = 0.f;   // ms on the gameplay clock when the event was processed
    double offset = 0.0;     // ms between the frame start and the event, times the speed multiplier
    CursorAction action = CursorAction::Down;
    Vector2 position;        // screen space
    Vector2 trackPosition;   // osu!pixels (Hard Rock flipped), what replays store

    bool isActionDown() const { return action == CursorAction::Down; }
    bool isActionMove() const { return action == CursorAction::Move; }
    bool isActionUp() const { return action == CursorAction::Up; }
    // CursorEvent.hitTime: trackTime plus the frame offset when "fix frame offset" is on.
    double hitTime(bool fixFrameOffset) const { return static_cast<double>(trackTime) + (fixFrameOffset ? offset : 0.0); }
};

class Cursor {
public:
    bool mouseBlocked = false;
    bool isMouseDown() const { return latest_ && (latest_->isActionDown() || latest_->isActionMove()); }

    void addEvent(const CursorEvent& e) {
        events_.push_back(e);
        if (e.isActionDown()) downIndices_.push_back(events_.size() - 1);
        latest_ = e;
    }

    // Events of this tick.
    const std::vector<CursorEvent>& events() const { return events_; }
    size_t downEventCount() const { return downIndices_.size(); }
    const CursorEvent& downEvent(size_t i) const { return events_[downIndices_[i]]; }
    bool isDownEventClaimed(size_t i) const { return i < claimed_.size() && claimed_[i]; }
    void claimDownEvent(size_t i) {
        if (claimed_.size() <= i) claimed_.resize(i + 1, false);
        claimed_[i] = true;
    }

    size_t latestProcessedDownEventIndex = 0;
    size_t latestProcessedEventIndex = 0;

    const CursorEvent* latestEvent() const { return latest_ ? &*latest_ : nullptr; }
    const CursorEvent* latestDownEvent() const;
    const CursorEvent* latestNonUpEvent() const;
    const CursorEvent* closestEventBefore(int64_t systemTime) const;

    // End of tick: the latest event is refreshed to this tick when nothing new arrived.
    void reset(int64_t frameTime, float trackElapsedTimeMs);

private:
    std::vector<CursorEvent> events_;
    std::vector<size_t> downIndices_;
    std::vector<bool> claimed_;
    std::optional<CursorEvent> latest_;
};

} // namespace odv::game
