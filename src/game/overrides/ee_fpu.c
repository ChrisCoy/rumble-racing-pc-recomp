/* EE FPU rounding for the legacy game code (see tools/ee_fpu_cc.py).
 *
 * R5900 add.s/sub.s/mul.s and VU0 round toward zero and flush denormals; div.s/sqrt.s (and libgcc soft-float doubles)
 * round to nearest. The game thread runs with MXCSR = RZ + FTZ + DAZ, the mode PCSX2 uses for the EE; the launcher
 * brackets every legacy divide / square root / double op with `ldmxcsr rr_mxcsr_div` ... `ldmxcsr rr_mxcsr_game`.
 * Until rr_ee_fpu_enter() both words are the host default, so tools/tests that never call it are unaffected. */
#include <xmmintrin.h>

unsigned int rr_mxcsr_game = 0x1F80u;
unsigned int rr_mxcsr_div = 0x1F80u;

void rr_ee_fpu_enter(void) {
    rr_mxcsr_game = 0x1F80u | 0x6000u | 0x8040u; /* masks + round toward zero + FTZ + DAZ */
    rr_mxcsr_div = 0x1F80u | 0x8040u;            /* masks + round to nearest + FTZ + DAZ */
    _mm_setcsr(rr_mxcsr_game);
}
