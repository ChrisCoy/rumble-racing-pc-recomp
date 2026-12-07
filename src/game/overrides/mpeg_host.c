/* Host boundary for PS2 MPEG-2 (.FLM) playback: mpeg_sys_init / mpeg_sys_shutdown / mpeg_play_file.
 * Delegates to the host callback registered by rr_mpeg_set_play_cb (libmpeg2 + rr::platform::Video),
 * bracketed by the real mpeg_render_begin/mpeg_render_end so GS/prim/text state returns to field mode. */
#include <stddef.h>

typedef int (*rr_mpeg_play_fn)(const char* path, int allow_skip);
static rr_mpeg_play_fn g_mpeg_play_cb = NULL;

extern void mpeg_play_movie(unsigned int flags);
extern void mpeg_render_begin(void);
extern void mpeg_render_end(void);

void rr_mpeg_set_play_cb(rr_mpeg_play_fn cb) {
    g_mpeg_play_cb = cb;
}

void mpeg_sys_init(void) {}
void mpeg_sys_shutdown(void) {}

void mpeg_play_file(void* path, const void* skip_cb, int a2, int a3) {
    (void)a2;
    if (!path || !g_mpeg_play_cb) return;
    mpeg_play_movie(((unsigned int)a3 & 0xffu) | 1u);
    mpeg_render_begin();
    g_mpeg_play_cb((const char*)path, skip_cb != NULL ? 1 : 0);
    mpeg_render_end();
}
