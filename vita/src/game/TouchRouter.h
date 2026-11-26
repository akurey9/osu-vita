#pragma once
// Fingers on the touch panel -> gameplay cursors (pointer slots 0..9), as GameScene's touch handling:
// each finger is its own cursor, pressing where it lands, and every press, move and release is passed on
// at once (osu!droid's behaviour).

#include <cstdint>
#include <functional>
#include <map>

#include "game/Cursor.h"
#include "math/Vector2.h"

namespace odv::game {

class TouchRouter {
public:
    static constexpr int kSlots = 10;  // GameScene.CursorCount
    enum class Kind { Down, Move, Up };
    // Receives every cursor event: slot, action, position (gameplay screen space), the event's time (ms).
    using Sink = std::function<void(int slot, CursorAction action, float x, float y, int64_t ms)>;

    void event(int32_t fingerId, Kind kind, float x, float y, int64_t ms, const Sink& sink);
    // Pause (removeAllCursors): every held cursor is released.
    void releaseAll(int64_t ms, const Sink& sink);
    void reset();

    size_t held() const { return slotOf_.size(); }

private:
    std::map<int32_t, int> slotOf_;  // finger -> cursor slot
    std::map<int32_t, Vector2> at_;  // finger -> its last position
};

} // namespace odv::game
