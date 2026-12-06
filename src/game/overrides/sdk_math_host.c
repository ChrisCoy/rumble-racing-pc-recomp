/* Host implementations of PS2 SDK math helpers (fptoui, libm_fabsf). */
#include <math.h>
#include <stdint.h>

uint32_t fptoui(float val) {
    if (val <= 0.0f) return 0u;
    if (val >= 4294967295.0f) return 0xFFFFFFFFu;
    return (uint32_t)val;
}

float libm_fabsf(float x) {
    return fabsf(x);
}
