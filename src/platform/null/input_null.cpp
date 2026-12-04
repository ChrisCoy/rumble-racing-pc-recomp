#include "rr/platform/input.h"

namespace rr::platform {

bool Input::init() { return true; }
void Input::shutdown() {}
ControllerState Input::poll(uint32_t) const { return ControllerState{}; }

} // namespace rr::platform
