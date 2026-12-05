/* Host replacement for the EE COP0 Count register (294.912 MHz), used by timer_get_ticks / perf_frame_begin. */
#include <windows.h>
#include <stdint.h>
uint32_t rr_cop0_count(void) {
    static LARGE_INTEGER f, t0;
    LARGE_INTEGER n;
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); }
    QueryPerformanceCounter(&n);
    uint64_t d = (uint64_t)(n.QuadPart - t0.QuadPart);
    return (uint32_t)((d / (uint64_t)f.QuadPart) * 294912000ull + (d % (uint64_t)f.QuadPart) * 294912000ull / (uint64_t)f.QuadPart);
}
