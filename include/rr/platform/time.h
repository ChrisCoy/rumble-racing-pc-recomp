#pragma once

#include <cstdint>

namespace rr::platform {

// Monotonic high-resolution clock (seconds since first call).
double  time_now_seconds();
uint64_t time_now_micros();

} // namespace rr::platform
