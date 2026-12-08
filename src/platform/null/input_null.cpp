#include "rr/platform/input.h"

namespace rr::platform {

bool Input::init() { return true; }
void Input::shutdown() {}
ControllerState Input::poll(uint32_t, InputContext) const { return ControllerState{}; }
DebugFly Input::poll_debug_fly() const { return DebugFly{}; }

} // namespace rr::platform
