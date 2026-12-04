#include "rr/platform/time.h"

#include <chrono>

namespace rr::platform {

namespace {
const auto g_start = std::chrono::steady_clock::now();
}

uint64_t time_now_micros() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now() - g_start)
                                     .count());
}

double time_now_seconds() { return static_cast<double>(time_now_micros()) * 1e-6; }

} // namespace rr::platform
