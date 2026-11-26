#pragma once
// sceCtrl / sceTouch backend for IInput. Vita-only.

#include "input/InputMapper.h"
#include "odv/platform/IInput.h"

namespace odv {

class VitaInput final : public IInput {
public:
    Status init(bool enableBackTouch) override;
    void poll(InputFrame& out) override;
    void bind(Action a, uint32_t buttonMask) override { mapper_.bind(a, buttonMask); }
    bool actionHeld(const InputFrame& f, Action a) const override { return mapper_.actionHeld(f, a); }
    bool actionPressed(const InputFrame& f, Action a) const override { return mapper_.actionPressed(f, a); }

private:
    input::InputMapper mapper_;
    bool backTouch_ = false;
    uint64_t lastFrontStamp_ = 0;  // panel timestamp of the newest sample already turned into events
};

} // namespace odv
