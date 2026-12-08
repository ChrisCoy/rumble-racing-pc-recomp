/* EE low RAM semantics for the libc string copies the game makes (linked with -Wl,--wrap=strcpy,--wrap=strcat).
 *
 * On the PS2, address 0 and the first pages are ordinary readable/writable (kernel) RAM, so the original game copies
 * from / into NULL without faulting: ui_string_get() returns 0 for an absent text id and 28 callers pass the result
 * straight to strcpy/strcat/draw (e.g. frontend_screen_trophy_award + ui_name_set_default on a stale award list when
 * a race is left from the sandbox mod). The host faults there. A source in the first 64 KB (never mapped on Windows)
 * reads as "", a destination there drops the write. Valid pointers behave exactly like libc.
 */
#include <stdint.h>

extern char *__real_strcpy(char *dst, const char *src);
extern char *__real_strcat(char *dst, const char *src);

#define RR_LOW_RAM_END 0x10000u

char *__wrap_strcpy(char *dst, const char *src) {
    if ((uintptr_t)src < RR_LOW_RAM_END) src = "";
    if ((uintptr_t)dst < RR_LOW_RAM_END) return dst;
    return __real_strcpy(dst, src);
}

char *__wrap_strcat(char *dst, const char *src) {
    if ((uintptr_t)src < RR_LOW_RAM_END) src = "";
    if ((uintptr_t)dst < RR_LOW_RAM_END) return dst;
    return __real_strcat(dst, src);
}
