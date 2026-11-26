#pragma once
#include "odv/core/Types.h"

namespace odv {

enum class TouchPanel : uint8_t { Front, Back };

struct TouchPoint {
    int32_t   id;        // stable per finger while held
    TouchPanel panel;
    Vec2      screen;    // already mapped to 960x544
    bool      down;      // false on the frame it was released
};

enum class Button : uint32_t {
    Cross = 1u << 0, Circle = 1u << 1, Square = 1u << 2, Triangle = 1u << 3,
    L = 1u << 4, R = 1u << 5, Up = 1u << 6, Down = 1u << 7, Left = 1u << 8,
    Right = 1u << 9, Start = 1u << 10, Select = 1u << 11,
};

// Gameplay actions that physical buttons can be bound to.
enum class Action : uint8_t { Tap1, Tap2, Pause, Skip, Confirm, Back, Count };

// One change of one finger, from every touch-panel sample since the last frame (the panel samples
// faster than a slow frame, so a short tap can begin and end between two frames).
struct TouchEvent {
    enum class Kind : uint8_t { Down, Move, Up };
    int32_t    id;               // stable per finger while held (its own id space, not TouchPoint's)
    TouchPanel panel;
    Vec2       screen;           // 960x544
    Kind       kind;
    uint64_t   timestampMicros;  // process time when the panel took the sample
};

struct InputFrame {
    uint64_t   timestampMicros = 0;     // sampled time, used for judgement
    TouchPoint touches[16]{};           // the latest sample (UI scenes)
    int        touchCount = 0;
    TouchEvent touchEvents[64]{};       // every sample since the last frame, in order (gameplay)
    int        touchEventCount = 0;
    uint32_t   buttonsHeld = 0;
    uint32_t   buttonsPressed = 0;      // edge since last frame
    Vec2       leftStick{}, rightStick{};  // -1..1
};

class IInput {
public:
    virtual ~IInput() = default;
    virtual Status init(bool enableBackTouch) = 0;
    virtual void   poll(InputFrame& out) = 0;   // sceCtrlPeekBufferPositive + sceTouchPeek
    virtual void   bind(Action a, uint32_t buttonMask) = 0;
    virtual bool   actionHeld(const InputFrame& f, Action a) const = 0;
    virtual bool   actionPressed(const InputFrame& f, Action a) const = 0;
};

} // namespace odv
