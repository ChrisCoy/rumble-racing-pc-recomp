// N1: run the REAL game entry point (game_main -> engine_init -> game_main_loop) natively on the identity arena.
// Not a test: measures how far the real game gets. On exit, fault or watchdog timeout it prints the last stub hit,
// the ranked stub hit counts and the main thread's code addresses (resolve with build-32/syms.txt via
// tools/resolve_addrs.py; the anchor line gives the load base).
// Usage: rr_game                       (RR_DISC_DIR = extracted disc, absolute; RR_GAME_SECONDS = watchdog in seconds,
//                                       0 = disabled [default when RR_WINDOW=1], default 20 headless;
//                                       RR_STUB_QUIET=1 hides the per-stub first-hit lines)
#include "rr/compat/rr_compat.h"
#include "rr/engine/flm_demux.hpp"
#include "rr/platform/audio.h"
#include "rr/platform/fs.h"
#include "rr/platform/input.h"
#include "rr/platform/media.h"
#include "rr/platform/video.h"
#include "rr_scenario.hpp"
#include "rr_ctl_server.hpp"
#include "../src/mods/rr_mods.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <chrono>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace rr_trace { void set_frame(uint64_t frame); } // tests/rr_trace.cpp (instrumented builds)
extern "C" {
int game_main(unsigned argc, unsigned argv);
void rr_ee_fpu_enter(void); // src/game/overrides/ee_fpu.c
struct RrGsTriVert { float x, y, z, u, v, q; uint8_t r, g, b, a; };
void rr_gs_set_present_cb(void (*cb)(void));
void rr_clock_pause(void);
void rr_clock_resume(void);
const RrGsTriVert* rr_gs_get_tri_verts(uint32_t* count);
const uint64_t* rr_gs_get_tri_tex0(void);
const uint64_t* rr_gs_get_tri_scissor(void);
const uint8_t* rr_gs_get_tri_flags(void);
const uint16_t* rr_gs_get_tri_atest(void);
const uint8_t* rr_gs_get_tri_clamp(void);
double rr_gs_take_kick_ms(void);
void rr_gs_take_kick_breakdown(double* vu1_ms, double* gif_ms, double* mscal, double* xgkicks);
extern unsigned long long rr_vu1_mpg_blocks;
uint32_t rr_gs_get_vram_gen(void);
const uint8_t* rr_gs_get_last_big_image(uint32_t* w, uint32_t* h, uint32_t* gen);
int rr_gs_decode_tex0(uint64_t tex0, uint32_t* out_w, uint32_t* out_h, uint8_t* out_rgba, uint32_t max_bytes);
typedef uint32_t (*rr_pad_poll_fn)(int port, uint8_t analog_out[4]);
void rr_pad_set_poll_cb(rr_pad_poll_fn cb);
typedef int (*rr_mpeg_play_fn)(const char* path, int allow_skip);
void rr_mpeg_set_play_cb(rr_mpeg_play_fn cb);
void rr_audio_mix(float* out_stereo, uint32_t frame_count, uint32_t sample_rate);
void rr_audio_get_stats(uint32_t* cvkh, uint32_t* cvkb, uint32_t* cshd,
                        uint32_t* cmd_bufs, uint32_t* cmds_total,
                        uint32_t* sfx_2d, uint32_t* sfx_3d, uint32_t* voices_started);
void rr_audio_get_stream_stats(uint32_t* music_chunks, uint32_t* vagb_chunks,
                               uint32_t* speech_chunks, uint32_t* music_frames,
                               uint32_t* speech_frames);
void rr_audio_flm_reset(void);
uint32_t rr_audio_flm_submit_mgav(const uint8_t* chunk, uint32_t size);
uint32_t rr_audio_flm_queued_frames(void);
void rr_audio_get_flm_stats(uint32_t* chunks, uint32_t* frames);
}

namespace {
rr::platform::Video* g_video = nullptr;
rr::platform::Input* g_input = nullptr;
rr::platform::Audio* g_audio = nullptr;
bool g_windowed = false;
bool g_paced = false;
std::atomic<uint64_t> g_frames_presented{0};
std::atomic<uint64_t> g_frames_nonempty{0};
std::atomic<uint64_t> g_tris_drawn_total{0};
std::atomic<uint64_t> g_textured_tris_total{0};
std::unordered_map<uint64_t, rr::platform::TextureHandle> g_tex_cache;
uint32_t g_tex_cache_gen = 0;
std::vector<uint8_t> g_tex_scratch;
bool g_profile = false;
uint64_t g_prof_batches = 0;
uint64_t g_prof_tex_flushes = 0;
uint64_t g_prof_tex_uploads = 0;
double g_prof_game_ms = 0.0;
double g_prof_worst_frame_ms = 0.0;   // longest present-to-present interval in the current 30-frame window
double g_prof_present_ms = 0.0;
std::chrono::steady_clock::time_point g_prof_last_end{};
bool g_prof_has_last = false;
const char* g_screenshot_path = nullptr;
uint64_t g_screenshot_frame = 5;
bool g_screenshot_saved = false;
uint64_t g_max_frames = 0;
uint64_t g_test_finish_frame = 0;

struct ScriptedPress {
    int port = 0;
    uint64_t start_frame = 0;
    uint64_t end_frame = 0;
    uint32_t ps2_mask = 0;
};
std::vector<ScriptedPress> g_input_script;

void parse_input_script(const char* s) {
    if (!s || !*s) return;
    while (*s) {
        while (*s == ' ' || *s == ',') ++s;
        if (!*s) break;
        int port = 0;
        if ((s[0] == 'p' || s[0] == 'P') && (s[1] == '1' || s[1] == '2') && s[2] == ':') {
            port = (s[1] == '2') ? 1 : 0;
            s += 3;
        }
        char* end = nullptr;
        const uint64_t start_f = std::strtoull(s, &end, 10);
        if (!end) break;
        uint64_t end_f = start_f + 3;
        if (*end == '-') {
            s = end + 1;
            end_f = std::strtoull(s, &end, 10);
        }
        if (!end || *end != ':') break;
        s = end + 1;
        const char* tok = s;
        while (*s && *s != ',' && *s != ' ') ++s;
        std::string name(tok, static_cast<size_t>(s - tok));
        uint32_t mask = 0;
        if (name == "up") mask = 0x1000u;
        else if (name == "right") mask = 0x2000u;
        else if (name == "down") mask = 0x4000u;
        else if (name == "left") mask = 0x8000u;
        else if (name == "cross") mask = 0x0040u;
        else if (name == "triangle") mask = 0x0010u;
        else if (name == "circle") mask = 0x0020u;
        else if (name == "square") mask = 0x0080u;
        else if (name == "start") mask = 0x0800u;
        else if (name == "select") mask = 0x0100u;
        else if (name == "l1") mask = 0x0004u;
        else if (name == "r1") mask = 0x0008u;
        else if (name == "l2") mask = 0x0001u;
        else if (name == "r2") mask = 0x0002u;
        if (mask) g_input_script.push_back({port, start_f, end_f, mask});
    }
}

bool is_race_driving_mode() {
    const uint8_t frontend = *reinterpret_cast<const volatile uint8_t*>(uintptr_t(0x001F21BEu));
    const uint8_t mode     = *reinterpret_cast<const volatile uint8_t*>(uintptr_t(0x001F21E4u));
    const int8_t  paused   = *reinterpret_cast<const volatile int8_t*>(uintptr_t(0x001F2145u));
    const int32_t humans   = *reinterpret_cast<const volatile int32_t*>(uintptr_t(0x001F21D0u));
    return (frontend == 0u) && (mode == 4u) && (paused < 0) && (humans > 0);
}

uint32_t pad_poll_host(int port, uint8_t analog_out[4]) {
    analog_out[0] = 0x80; analog_out[1] = 0x80;
    analog_out[2] = 0x80; analog_out[3] = 0x80;
    uint32_t ps2 = 0;
    if (g_input && port >= 0 && port < 2) {
        const auto ctx = is_race_driving_mode() ? rr::platform::InputContext::Race
                                                : rr::platform::InputContext::Menu;
        const auto st = g_input->poll(static_cast<uint32_t>(port), ctx);
        const uint32_t b = st.buttons;
        if (b & rr::platform::kPadCross)    ps2 |= 0x0040u;
        if (b & rr::platform::kPadTriangle) ps2 |= 0x0010u;
        if (b & rr::platform::kPadCircle)   ps2 |= 0x0020u;
        if (b & rr::platform::kPadSquare)   ps2 |= 0x0080u;
        if (b & rr::platform::kPadL1)       ps2 |= 0x0004u;
        if (b & rr::platform::kPadR1)       ps2 |= 0x0008u;
        if (b & rr::platform::kPadL2)       ps2 |= 0x0001u;
        if (b & rr::platform::kPadR2)       ps2 |= 0x0002u;
        if (b & rr::platform::kPadStart)    ps2 |= 0x0800u;
        if (b & rr::platform::kPadSelect)   ps2 |= 0x0100u;
        if (b & rr::platform::kPadUp)       ps2 |= 0x1000u;
        if (b & rr::platform::kPadRight)    ps2 |= 0x2000u;
        if (b & rr::platform::kPadDown)     ps2 |= 0x4000u;
        if (b & rr::platform::kPadLeft)     ps2 |= 0x8000u;
        int lx = 128 + static_cast<int>(st.steer * 127.0f);
        if (lx < 0) lx = 0; else if (lx > 255) lx = 255;
        analog_out[2] = static_cast<uint8_t>(lx);
    }
    if (!g_input_script.empty()) {
        const uint64_t f = g_frames_presented.load(std::memory_order_relaxed);
        for (const auto& sp : g_input_script) {
            if (sp.port == port && f >= sp.start_frame && f < sp.end_frame) ps2 |= sp.ps2_mask;
        }
    }
    ps2 |= rr_scn::pad_mask(port);
    ps2 |= rr_ctl::pad_mask(port);          // RR_CTL_PORT client (tools/sandbox): buttons + sticks
    rr_ctl::pad_analog(port, analog_out);
    return ps2;
}

rr::platform::TextureHandle get_or_upload_tex(uint64_t tex0) {
    if (tex0 == 0) return {};
    const uint32_t gen = rr_gs_get_vram_gen();
    if (gen != g_tex_cache_gen) {
        for (const auto& kv : g_tex_cache) {
            if (kv.second.id != 0) g_video->destroy_texture(kv.second);
        }
        g_tex_cache.clear();
        g_tex_cache_gen = gen;
        ++g_prof_tex_flushes;
    }
    auto it = g_tex_cache.find(tex0);
    if (it != g_tex_cache.end()) return it->second;

    if (g_tex_scratch.size() < 1024u * 1024u * 4u) {
        g_tex_scratch.resize(1024u * 1024u * 4u);
    }
    uint32_t w = 0, h = 0;
    rr::platform::TextureHandle th{};
    if (rr_gs_decode_tex0(tex0, &w, &h, g_tex_scratch.data(), static_cast<uint32_t>(g_tex_scratch.size()))) {
        th = g_video->create_texture_rgba8(w, h, g_tex_scratch.data());
        ++g_prof_tex_uploads;
    }
    g_tex_cache.emplace(tex0, th);
    return th;
}

static void gs_present_frame_impl() {
    if (!g_video || !g_video->is_ready()) return;
    const auto t_start = std::chrono::steady_clock::now();
    if (g_profile && g_prof_has_last) {
        static auto prev_start = t_start;
        const double frame_ms = std::chrono::duration<double, std::milli>(t_start - prev_start).count();
        prev_start = t_start;
        if (frame_ms > g_prof_worst_frame_ms) g_prof_worst_frame_ms = frame_ms;
        g_prof_game_ms += std::chrono::duration<double, std::milli>(t_start - g_prof_last_end).count();
    }
    uint32_t nverts = 0;
    const RrGsTriVert* verts = rr_gs_get_tri_verts(&nverts);
    const uint64_t* tri_tex0 = rr_gs_get_tri_tex0();
    const uint64_t* tri_scissor = rr_gs_get_tri_scissor();
    const uint8_t* tri_flags = rr_gs_get_tri_flags();
    const uint16_t* tri_atest = rr_gs_get_tri_atest();
    const uint8_t* tri_clamp = rr_gs_get_tri_clamp();
    static_assert(sizeof(RrGsTriVert) == sizeof(rr::platform::Vertex2D), "Vertex2D layout mismatch");

    static rr::platform::RenderTargetHandle g_gs_fb[2] = {};
    if (g_gs_fb[0].id == 0) {
        g_gs_fb[0] = g_video->create_render_target(640, 448);
        g_gs_fb[1] = g_video->create_render_target(640, 448);
    }
    static rr::platform::RenderTargetHandle g_shadow_mask = {};
    if (g_shadow_mask.id == 0) g_shadow_mask = g_video->create_render_target(640, 448);
    bool mask_need_clear = true;
    const uint32_t ntris = nverts / 3;
    if (std::getenv("RR_ATEST_STATS") && g_frames_presented.load(std::memory_order_relaxed) % 300 == 299) {
        std::map<uint32_t, uint32_t> hist;   /* (atest << 8 | flags) -> tris */
        for (uint32_t k = 0; k < ntris; ++k) hist[(uint32_t(tri_atest[k]) << 8) | tri_flags[k]]++;
        std::fprintf(stderr, "[atest] f=%llu tris=%u:", static_cast<unsigned long long>(g_frames_presented.load()), ntris);
        for (const auto& kv : hist)
            std::fprintf(stderr, " [ate=%u atst=%u aref=0x%02X afail=%u fl=0x%02X]=%u", (kv.first >> 23) & 1u,
                         (kv.first >> 16) & 7u, (kv.first >> 8) & 0xFFu, (kv.first >> 20) & 3u, kv.first & 0xFFu, kv.second);
        std::fprintf(stderr, "\n");
    }
    bool is_fade_only = (ntris > 0);
    for (uint32_t k = 0; k < ntris && is_fade_only; ++k) {
        if (tri_tex0[k] != 0 || !(tri_flags[k] & 16u)) is_fade_only = false;
    }
    g_video->begin_frame({0, 0, 0, 255});
    const size_t fb_idx = static_cast<size_t>(g_frames_presented.load(std::memory_order_relaxed) & 1u);
    g_video->begin_render_target(g_gs_fb[fb_idx], !is_fade_only, {0, 0, 0, 255});
    if (!is_fade_only) {
        /* Loadscreen: the original scans the uploaded image out of GS VRAM; show it when nothing textured is drawn. */
        bool any_tex = false;
        for (uint32_t k = 0; k < ntris && !any_tex; ++k) any_tex = tri_tex0[k] != 0;
        uint32_t iw = 0, ih = 0, igen = 0;
        const uint8_t* ipx = any_tex ? nullptr : rr_gs_get_last_big_image(&iw, &ih, &igen);
        if (std::getenv("RR_PRESENT_TRACE")) {
            static int s_n = 0;
            if (s_n++ < 60) std::fprintf(stderr, "[present] #%d ntris=%u any_tex=%d img_gen=%u\n", s_n, ntris, any_tex ? 1 : 0, igen);
            if (s_n <= 60 && ntris > 0 && ntris <= 4) for (uint32_t k = 0; k < ntris; ++k) {
                const RrGsTriVert& v0 = verts[k * 3];
                std::fprintf(stderr, "[present]   tri%u flags=0x%x rgba=%u,%u,%u,%u xy=%.0f,%.0f\n", k, tri_flags[k], v0.r, v0.g, v0.b, v0.a, v0.x, v0.y);
            }
        }
        if (ipx) {
            static uint32_t s_gen = 0;
            static rr::platform::TextureHandle s_th{};
            if (igen != s_gen) { s_th = g_video->create_texture_rgba8(iw, ih, ipx); s_gen = igen; }
            if (s_th.id != 0) {
                rr::platform::Vertex2D q[6];
                const float xs[6] = {0, 640, 0, 640, 640, 0}, ys[6] = {0, 0, 448, 0, 448, 448};
                for (int k = 0; k < 6; ++k) { q[k].x = xs[k]; q[k].y = ys[k]; q[k].u = xs[k] / 640.f; q[k].v = ys[k] / 448.f; }
                rr::platform::RenderState rs{};
                g_video->set_render_state(rs);
                g_video->draw_triangles_2d(q, 6, s_th);
            }
        }
    }
    if (ntris > 0) {
        const auto* v2d = reinterpret_cast<const rr::platform::Vertex2D*>(verts);
        uint32_t i = 0;
        uint64_t tex_tris = 0;
        while (i < ntris) {
            const uint64_t t0 = tri_tex0[i];
            const uint64_t sc = tri_scissor[i];
            const uint8_t fl = tri_flags[i];
            const uint16_t at = tri_atest[i];
            uint32_t j = i + 1;
            while (j < ntris && tri_tex0[j] == t0 && tri_flags[j] == fl && tri_scissor[j] == sc && tri_atest[j] == at && tri_clamp[j] == tri_clamp[i]) ++j;
            if (fl & 32u) {
                /* alpha-only silhouette draw (dynamic car shadow): coverage into the offscreen mask RT */
                g_video->end_render_target();
                g_video->begin_render_target(g_shadow_mask, mask_need_clear, {0, 0, 0, 0});
                mask_need_clear = false;
                rr::platform::RenderState rm{};
                rm.blend = rr::platform::BlendMode::Opaque;
                rm.depth_test = false;
                rm.depth_write = false;
                if (sc != 0) {
                    rm.scissor = true;
                    rm.scissor_x = static_cast<int>(sc & 0xFFFFu);
                    rm.scissor_y = static_cast<int>((sc >> 16) & 0xFFFFu);
                    rm.scissor_w = static_cast<int>((sc >> 32) & 0xFFFFu);
                    rm.scissor_h = static_cast<int>((sc >> 48) & 0xFFFFu);
                }
                g_video->set_render_state(rm);
                g_video->draw_triangles_2d(v2d + i * 3, static_cast<size_t>(j - i) * 3, {});
                g_video->end_render_target();
                g_video->begin_render_target(g_gs_fb[fb_idx], false, {0, 0, 0, 255});
                i = j;
                continue;
            }
            rr::platform::TextureHandle th = get_or_upload_tex(t0);
            if (fl & 64u) { th = g_video->render_target_texture(g_shadow_mask); mask_need_clear = true; }
            if (t0 != 0 && th.id == 0) {
                /* Skip un-uploaded framebuffer/feedback self-blits (e.g. motion-blur TBP0=0x0700). */
                i = j;
                continue;
            }
            if (th.id != 0) tex_tris += (j - i);
            rr::platform::RenderState rs{};
            rs.depth_test = (fl & 1u) != 0;
            rs.depth_write = (fl & 2u) != 0;
            rs.tex_clamp_s = (tri_clamp[i] & 1u) != 0;
            rs.tex_clamp_t = (tri_clamp[i] & 2u) != 0;
            if (fl & 128u) rs.blend = rr::platform::BlendMode::Subtract;
            else if (fl & 8u) rs.blend = rr::platform::BlendMode::Additive;
            else if (fl & 4u) rs.blend = rr::platform::BlendMode::Alpha;
            else rs.blend = rr::platform::BlendMode::Opaque;
            if (sc != 0) {
                rs.scissor = true;
                rs.scissor_x = static_cast<int>(sc & 0xFFFFu);
                rs.scissor_y = static_cast<int>((sc >> 16) & 0xFFFFu);
                rs.scissor_w = static_cast<int>((sc >> 32) & 0xFFFFu);
                rs.scissor_h = static_cast<int>((sc >> 48) & 0xFFFFu);
            }
            const size_t nv = static_cast<size_t>(j - i) * 3;
            static const bool no_atest = std::getenv("RR_NO_ATEST") != nullptr;   // A/B debugging aid
            if (at == 0 || no_atest) {
                g_video->set_render_state(rs);
                g_video->draw_triangles_2d(v2d + i * 3, nv, th);
            } else {
                /* GS alpha test (TEST.ATE): pixels that pass are drawn normally; the ones that fail are dropped
                 * (AFAIL KEEP), or keep only colour (FB_ONLY / RGB_ONLY) or only depth (ZB_ONLY): one pass per set. */
                static const rr::platform::AlphaTest kAtst[8] = {
                    rr::platform::AlphaTest::Never, rr::platform::AlphaTest::Always,
                    rr::platform::AlphaTest::Less, rr::platform::AlphaTest::LessEqual,
                    rr::platform::AlphaTest::Equal, rr::platform::AlphaTest::GreaterEqual,
                    rr::platform::AlphaTest::Greater, rr::platform::AlphaTest::NotEqual};
                const uint32_t atst = (at >> 8) & 7u, afail = (at >> 12) & 3u;
                rs.alpha_test = kAtst[atst];
                rs.alpha_ref = static_cast<float>(at & 0xFFu) / 128.0f;
                if (atst != 0u) {   /* NEVER: nothing passes */
                    g_video->set_render_state(rs);
                    g_video->draw_triangles_2d(v2d + i * 3, nv, th);
                }
                if (afail != 0u) {
                    rr::platform::RenderState rf = rs;
                    rf.alpha_test_invert = true;
                    if (afail == 2u) rf.color_write = false;   /* ZB_ONLY */
                    else rf.depth_write = false;               /* FB_ONLY, RGB_ONLY */
                    if (rf.color_write || rf.depth_write) {
                        g_video->set_render_state(rf);
                        g_video->draw_triangles_2d(v2d + i * 3, nv, th);
                    }
                }
            }
            ++g_prof_batches;
            i = j;
        }
        g_frames_nonempty.fetch_add(1, std::memory_order_relaxed);
        g_tris_drawn_total.fetch_add(ntris, std::memory_order_relaxed);
        g_textured_tris_total.fetch_add(tex_tris, std::memory_order_relaxed);
    }
    g_video->end_render_target();
    g_video->draw_texture_2d(g_video->render_target_texture(g_gs_fb[fb_idx]), 0, 0, 640, 448, {255, 255, 255, 255});
    const uint64_t f = g_frames_presented.fetch_add(1, std::memory_order_relaxed) + 1;
    const uint64_t ne = g_frames_nonempty.load(std::memory_order_relaxed);
    if (g_screenshot_path && !g_screenshot_saved && ne >= g_screenshot_frame) {
        if (g_video->save_screenshot(g_screenshot_path)) {
            g_screenshot_saved = true;
            std::fprintf(stderr, "[gs-present] saved screenshot %s (frame=%llu nonempty=%llu tris=%u tex_tris=%llu)\n",
                         g_screenshot_path, static_cast<unsigned long long>(f),
                         static_cast<unsigned long long>(ne), ntris,
                         static_cast<unsigned long long>(g_textured_tris_total.load(std::memory_order_relaxed)));
        }
    }
    rr_trace::set_frame(f);
    rr_scn::tick(f, g_video, g_audio ? g_audio->frames_rendered() : 0);
    rr_ctl::on_present(f, g_video, g_audio ? g_audio->frames_rendered() : 0);
    g_video->end_frame();
    if (rr_scn::active() && rr_scn::finished()) {
        std::fprintf(stderr, "[scenario] finished at frame=%llu exit=%d\n", static_cast<unsigned long long>(f),
                     rr_scn::exit_code());
        std::fflush(stderr);
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(rr_scn::exit_code()));
#else
        std::_Exit(rr_scn::exit_code());
#endif
    }
    if (g_profile) {
        const auto t_end = std::chrono::steady_clock::now();
        g_prof_present_ms += std::chrono::duration<double, std::milli>(t_end - t_start).count();
        g_prof_last_end = t_end;
        g_prof_has_last = true;
        if (f % 30 == 0) {
            const uint32_t gp = 0x001F16F0u;
            const int32_t d9e0 = *reinterpret_cast<const int32_t*>(gp + 0x9e0);
            const int8_t da55 = *reinterpret_cast<const int8_t*>(gp + 0xa55);
            const uint8_t daf4 = *reinterpret_cast<const uint8_t*>(gp + 0xaf4);
            const int32_t dbc4 = *reinterpret_cast<const int32_t*>(gp + 0xbc4);
            const int32_t dbc8 = *reinterpret_cast<const int32_t*>(gp + 0xbc8);
            const int8_t d21bc = *reinterpret_cast<const int8_t*>(0x001F21BCu);
            const uint32_t hud_mgr = *reinterpret_cast<const uint32_t*>(gp - 0x2820u);
            uint32_t hc46 = 0, hc47 = 0, hvis = 0;
            if (hud_mgr >= 0x00100000u && hud_mgr < 0x02000000u) {
                const uint32_t ent = hud_mgr + 0x640u;
                hc46 = *reinterpret_cast<const uint8_t*>(ent + 0xc46u);
                hc47 = *reinterpret_cast<const uint8_t*>(ent + 0xc47u);
                hvis = *reinterpret_cast<const uint32_t*>(gp - 0x3bb0u + hc47 * 4u);
            }
            const uint32_t car = *reinterpret_cast<const uint32_t*>(gp + 0xbb0);
            float cx = 0.0f, cy = 0.0f, cz = 0.0f;
            if (car >= 0x00100000u && car < 0x02000000u) {
                cx = *reinterpret_cast<const float*>(car + 0x40);
                cy = *reinterpret_cast<const float*>(car + 0x44);
                cz = *reinterpret_cast<const float*>(car + 0x48);
            }
            const double kick_ms = rr_gs_take_kick_ms();
            double vu1_ms = 0, gif_ms = 0, mscal = 0, xgk = 0;
            rr_gs_take_kick_breakdown(&vu1_ms, &gif_ms, &mscal, &xgk);
            static auto last_wall = std::chrono::steady_clock::now();
            const auto now_wall = std::chrono::steady_clock::now();
            const double wall_ms = std::chrono::duration<double, std::milli>(now_wall - last_wall).count();
            last_wall = now_wall;
            std::fprintf(stderr, "[prof-kick] f=%llu fps=%.1f worst=%.1fms vu1=%.1fms/f (incl gif) gif=%.1fms/f mscal=%.0f/f vu1_pairs=%.0f/f mpg_total=%llu\n",
                         static_cast<unsigned long long>(f), 30000.0 / wall_ms, g_prof_worst_frame_ms, vu1_ms / 30.0,
                         gif_ms / 30.0, mscal / 30.0, xgk / 30.0, rr_vu1_mpg_blocks);
            g_prof_worst_frame_ms = 0.0;
            std::fprintf(stderr, "[prof] f=%llu tris=%u game=%.1fms/f (kick=%.1f) present=%.1fms/f batches=%.0f/f flushes=%llu uploads=%llu | 9e0=%d a55=%d af4=%u bc4=%d bc8=%d 21bc=%d hud=(%x,%u,%u,0x%x) car=(%.1f,%.1f,%.1f)\n",
                         static_cast<unsigned long long>(f), ntris,
                         g_prof_game_ms / 30.0, kick_ms / 30.0, g_prof_present_ms / 30.0,
                         static_cast<double>(g_prof_batches) / 30.0,
                         static_cast<unsigned long long>(g_prof_tex_flushes),
                         static_cast<unsigned long long>(g_prof_tex_uploads),
                         d9e0, static_cast<int>(da55), static_cast<unsigned>(daf4), dbc4, dbc8, static_cast<int>(d21bc),
                         hud_mgr, hc46, hc47, hvis, cx, cy, cz);
            g_prof_game_ms = 0.0;
            g_prof_present_ms = 0.0;
            g_prof_batches = 0;
            g_prof_tex_flushes = 0;
            g_prof_tex_uploads = 0;
        }
    }
    if (g_windowed && g_video->should_close()) {
        std::fprintf(stderr, "[gs-present] window closed at frame=%llu\n", static_cast<unsigned long long>(f));
        std::fflush(stderr);
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#else
        std::_Exit(0);
#endif
    }
    if (g_test_finish_frame && f == g_test_finish_frame) {
        const uint32_t gp = 0x001F16F0u;
        const uint8_t state = *reinterpret_cast<const uint8_t*>(gp + 0xaf4u);
        const uint32_t cfg = *reinterpret_cast<const uint32_t*>(gp + 0xad0u);
        const uint32_t car = *reinterpret_cast<const uint32_t*>(gp + 0xbb0u);
        if (state == 4 && cfg >= 0x00100000u && cfg < 0x02000000u &&
            car >= 0x00100000u && car < 0x02000000u) {
            const int32_t race_laps = *reinterpret_cast<const int32_t*>(cfg + 0x0cu);
            *reinterpret_cast<int16_t*>(car + 0xf2u) = static_cast<int16_t>(race_laps);
            std::fprintf(stderr, "[test-finish] f=%llu: triggered P1 finish (laps=%d)\n",
                         static_cast<unsigned long long>(f), race_laps);
        } else {
            std::fprintf(stderr, "[test-finish] f=%llu: skipped (state=%u cfg=0x%x car=0x%x)\n",
                         static_cast<unsigned long long>(f), static_cast<unsigned>(state), cfg, car);
        }
    }
    if (g_max_frames && f >= g_max_frames) {
        std::fprintf(stderr, "[gs-present] reached RR_MAX_FRAMES=%llu nonempty=%llu tris_drawn=%llu tex_tris=%llu\n",
                     static_cast<unsigned long long>(f), static_cast<unsigned long long>(ne),
                     static_cast<unsigned long long>(g_tris_drawn_total.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(g_textured_tris_total.load(std::memory_order_relaxed)));
        uint32_t cvkh = 0, cvkb = 0, cshd = 0, cbufs = 0, cmds = 0, s2d = 0, s3d = 0, voices = 0;
        rr_audio_get_stats(&cvkh, &cvkb, &cshd, &cbufs, &cmds, &s2d, &s3d, &voices);
        uint32_t m_chk = 0, v_chk = 0, s_chk = 0, m_frm = 0, s_frm = 0, flm_chk = 0, flm_frm = 0;
        rr_audio_get_stream_stats(&m_chk, &v_chk, &s_chk, &m_frm, &s_frm);
        rr_audio_get_flm_stats(&flm_chk, &flm_frm);
        std::fprintf(stderr, "[audio] banks=(cvkh=%u,cvkb=%u,cshd=%u) cmd_bufs=%u cmds=%u sfx2d=%u sfx3d=%u voices=%u streams=(music=%u/%uf,vagb=%u,speech=%u/%uf,flm=%u/%uf) pcm_frames=%llu\n",
                     cvkh, cvkb, cshd, cbufs, cmds, s2d, s3d, voices,
                     m_chk, m_frm, v_chk, s_chk, s_frm, flm_chk, flm_frm,
                     static_cast<unsigned long long>(g_audio ? g_audio->frames_rendered() : 0));
        std::fflush(stderr);
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#else
        std::_Exit(0);
#endif
    }
}

/* RR_ORACLE_DUMP=FROM:TO[:FUNC] (debug aid, tools/oracle_lockstep.py): every player-1 call of a hooked physics callback
 * in frames [FROM, TO] dumps EE RAM before and after the call, so the retail R5900 code can be replayed on the exact
 * same input. Hooked by swapping the host function pointer stored in game RAM for a wrapper. */
extern "C" void phys_box_resolve_contacts(float f12, void* a1, uint8_t* a2, uint8_t* a3);
namespace oracle_dump {
uint32_t g_from = 0, g_to = 0, g_seq = 0;
bool g_on = false;
uint32_t player_body() {
    const uint32_t car = *reinterpret_cast<const volatile uint32_t*>(uintptr_t(0x001F22A0u));
    if (car < 0x00100000u || car >= 0x02000000u) return 0;
    const uint32_t cobj = *reinterpret_cast<const volatile uint32_t*>(uintptr_t(car + 0xECu));
    if (cobj < 0x00100000u || cobj >= 0x02000000u) return 0;
    return *reinterpret_cast<const volatile uint32_t*>(uintptr_t(cobj + 0x0Cu));
}
void wrap_box_resolve(float f12, void* a1, uint8_t* a2, uint8_t* a3) {
    const uint64_t f = g_frames_presented.load(std::memory_order_relaxed);
    const bool dump = g_on && f >= g_from && f <= g_to && uint32_t(uintptr_t(a3)) == player_body();
    FILE* fp = nullptr;
    if (dump) {
        char path[256];
        std::snprintf(path, sizeof(path), "local/oracle/box_%05llu_%03u.bin", static_cast<unsigned long long>(f), g_seq++);
        fp = std::fopen(path, "wb");
        if (fp) {
            /* v2 header (tools/oracle_lockstep.py): magic, entry, f12..f15, a0..a3, frame, nf, np, ret kind, ret, 0 */
            uint32_t hdr[16] = {0x3252434Cu, 0x0014F6E0u, 0, 0, 0, 0, uint32_t(uintptr_t(a1)), uint32_t(uintptr_t(a2)),
                                uint32_t(uintptr_t(a3)), 0, uint32_t(f), 1, 3, 0, 0, 0};
            std::memcpy(&hdr[2], &f12, 4);
            std::fwrite(hdr, sizeof(hdr), 1, fp);
            std::fwrite(reinterpret_cast<const void*>(uintptr_t(0x00100000u)), 1, 0x01F00000u, fp);
        }
    }
    phys_box_resolve_contacts(f12, a1, a2, a3);
    if (fp) {
        std::fwrite(reinterpret_cast<const void*>(uintptr_t(0x00100000u)), 1, 0x01F00000u, fp);
        std::fclose(fp);
    }
}
/* Swap every stored pointer to the real callback for the wrapper (game RAM only; cheap enough once per frame). */
void install() {
    const uint32_t real = uint32_t(uintptr_t(reinterpret_cast<void*>(&phys_box_resolve_contacts)));
    const uint32_t wrap = uint32_t(uintptr_t(reinterpret_cast<void*>(&wrap_box_resolve)));
    auto* p = reinterpret_cast<volatile uint32_t*>(uintptr_t(0x00100000u));
    auto* e = reinterpret_cast<volatile uint32_t*>(uintptr_t(0x02000000u));
    for (; p < e; ++p) if (*p == real) *p = wrap;
}
/* RR_ORACLE_REPLAY=in.bin RR_ORACLE_OUT=out.bin: load a v2 dump's "before" RAM (except [skip_lo, skip_hi): the code
 * region, which holds the x86 trampolines here), call the native function registered for the dump's PS2 entry with
 * the same arguments (floats first, then integers: the legacy_common.py canonical order), write a v2 dump. */
extern "C" void* rr_fn_resolve(uint32_t v);
int replay(const char* in, const char* out) {
    FILE* fp = std::fopen(in, "rb");
    if (!fp) { std::fprintf(stderr, "[oracle] cannot open %s\n", in); return 2; }
    uint32_t hdr[16];
    std::vector<uint8_t> before(0x01F00000u);
    if (std::fread(hdr, sizeof(hdr), 1, fp) != 1 || hdr[0] != 0x3252434Cu ||
        std::fread(before.data(), 1, before.size(), fp) != before.size()) {
        std::fprintf(stderr, "[oracle] bad dump %s\n", in);
        std::fclose(fp);
        return 2;
    }
    std::fclose(fp);
    const uint32_t skip_lo = hdr[15] >> 16 << 12, skip_hi = (hdr[15] & 0xFFFFu) << 12;
    auto* ram = reinterpret_cast<uint8_t*>(uintptr_t(0x00100000u));
    for (uint32_t off = 0; off < 0x01F00000u; off += 0x1000u) {
        const uint32_t a = 0x00100000u + off;
        if (a >= skip_lo && a < skip_hi) continue;
        std::memcpy(ram + off, before.data() + off, 0x1000u);
    }
    void* fn = rr_fn_resolve(hdr[1]);
    if (!fn) { std::fprintf(stderr, "[oracle] no native function for %08X\n", hdr[1]); return 2; }
    uint32_t args[8] = {};
    uint32_t n = 0;
    for (uint32_t i = 0; i < hdr[11] && i < 4; ++i) args[n++] = hdr[2 + i];
    for (uint32_t i = 0; i < hdr[12] && i < 4; ++i) args[n++] = hdr[6 + i];
    uint32_t ret = 0;
    if (hdr[13] == 2) {
        using FnF = float (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
        const float r = reinterpret_cast<FnF>(fn)(args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7]);
        std::memcpy(&ret, &r, 4);
    } else {
        using FnI = uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
        ret = reinterpret_cast<FnI>(fn)(args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7]);
    }
    hdr[14] = ret;
    if (out && (fp = std::fopen(out, "wb")) != nullptr) {
        std::fwrite(hdr, sizeof(hdr), 1, fp);
        std::fwrite(before.data(), 1, before.size(), fp);
        std::fwrite(ram, 1, 0x01F00000u, fp);
        std::fclose(fp);
    }
    std::fprintf(stderr, "[oracle] replayed %08X ret=%08X -> %s\n", hdr[1], ret, out ? out : "(no output)");
    return 0;
}
} // namespace oracle_dump

/* Present (draw + vsync wait) is host-only time: keep it out of the game clock (see host_clock.c). */
void gs_present_frame() {
    {
        static int init = 0;
        if (!init) {
            init = 1;
            if (const char* e = std::getenv("RR_ORACLE_DUMP")) {
                unsigned a = 0, b = 0;
                if (std::sscanf(e, "%u:%u", &a, &b) == 2) { oracle_dump::g_from = a; oracle_dump::g_to = b; oracle_dump::g_on = true; }
                CreateDirectoryA("local\\oracle", nullptr);
            }
        }
        const uint64_t f = g_frames_presented.load(std::memory_order_relaxed);
        if (oracle_dump::g_on && f + 2 >= oracle_dump::g_from && f <= oracle_dump::g_to) oracle_dump::install();
    }
    /* RR_CAR_TRACE=1: per-frame player-1 phys body state (debug aid for collision response). */
    static int car_trace = -1;
    if (car_trace < 0) car_trace = std::getenv("RR_CAR_TRACE") ? 1 : 0;
    if (car_trace) {
        static uint32_t trace_frame = 0;
        const uint32_t car = *reinterpret_cast<const volatile uint32_t*>(uintptr_t(0x001F22A0u));
        const uint32_t cobj = (car >= 0x00100000u && car < 0x02000000u)
                                  ? *reinterpret_cast<const volatile uint32_t*>(uintptr_t(car + 0xECu)) : 0u;
        const uint32_t body = (cobj >= 0x00100000u && cobj < 0x02000000u)
                                  ? *reinterpret_cast<const volatile uint32_t*>(uintptr_t(cobj + 0x0Cu)) : 0u;
        if (body >= 0x00100000u && body < 0x02000000u) {
            const float* p = reinterpret_cast<const float*>(uintptr_t(body + 0xD0u));
            const float* v = reinterpret_cast<const float*>(uintptr_t(body + 0x60u));
            const float* w = reinterpret_cast<const float*>(uintptr_t(body + 0x80u));
            const int32_t dt = *reinterpret_cast<const volatile int32_t*>(uintptr_t(0x001F16F0u + 0xBC4u));
            std::fprintf(stderr, "[car] f=%u pos=%.6f,%.6f,%.6f vel=%.6f,%.6f,%.6f ang=%.6f,%.6f,%.6f dt=%d\n", trace_frame,
                         (double)p[0], (double)p[1], (double)p[2], (double)v[0], (double)v[1], (double)v[2],
                         (double)w[0], (double)w[1], (double)w[2], dt);
            // %.6f: the 32-bit CRT printed -42.999542 as "-42.999" at %.3f (Python's car.log: "-43.000"),
            // which looked like a spawn divergence (#114); trajcmp parses any precision.
        }
        trace_frame++;
    }
    rr_clock_pause();
    gs_present_frame_impl();
    rr_clock_resume();
}

#ifdef _WIN32
HANDLE g_main_thread = nullptr;

void dump_code_addrs(const CONTEXT& c, const char* why) {
    std::fprintf(stderr, "[game] %s: eip=%p last_stub=%s\n", why, reinterpret_cast<void*>(uintptr_t(c.Eip)), rr_stub_last());
    // ebp chain (legacy code is built with -fno-omit-frame-pointer)
    const auto* fp = reinterpret_cast<const uintptr_t*>(uintptr_t(c.Ebp));
    for (int i = 0; i < 32 && fp && reinterpret_cast<uintptr_t>(fp) > 0x10000; ++i) {
        if (IsBadReadPtr(fp, 8)) break;
        std::fprintf(stderr, "[game]   frame ret=%p\n", reinterpret_cast<void*>(fp[1]));
        fp = reinterpret_cast<const uintptr_t*>(fp[0]);
    }
    // Stopped outside this exe (a Windows DLL without frame pointers): scan the stack for return addresses into the exe.
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
    if (c.Eip < base || c.Eip >= end) {
        const auto* sp = reinterpret_cast<const uintptr_t*>(uintptr_t(c.Esp));
        unsigned shown = 0;
        for (unsigned i = 0; i < 4096 && shown < 16 && !IsBadReadPtr(sp + i, sizeof(uintptr_t)); ++i)
            if (sp[i] > base + 0x1000 && sp[i] < end) {
                std::fprintf(stderr, "[game]   stack ret=%p\n", reinterpret_cast<void*>(sp[i]));
                ++shown;
            }
    }
}

void dump_all(const CONTEXT* c, const char* why) {
    if (c) dump_code_addrs(*c, why);
    std::fprintf(stderr, "[gs-present] frames=%llu nonempty=%llu tris_drawn=%llu\n",
                 static_cast<unsigned long long>(g_frames_presented.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_frames_nonempty.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(g_tris_drawn_total.load(std::memory_order_relaxed)));
    rr_stub_dump_ranked(stderr, 40);
    std::fflush(stderr);
}

LONG WINAPI fault_handler(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    if (r->ExceptionCode < 0x80000000u) return EXCEPTION_CONTINUE_SEARCH; // debug prints etc.
    static std::atomic<bool> busy{false};
    if (busy.exchange(true)) TerminateProcess(GetCurrentProcess(), 3); // fault inside the reporter
    std::fprintf(stderr, "[game] FAULT code=0x%08lx at %p", r->ExceptionCode, r->ExceptionAddress);
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        std::fprintf(stderr, " %s address=%p", r->ExceptionInformation[0] ? "writing" : "reading",
                     reinterpret_cast<void*>(r->ExceptionInformation[1]));
    std::fprintf(stderr, "\n");
    dump_all(ep->ContextRecord, "fault");
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif
} // namespace

static int host_play_flm(const char* ps2_path, int allow_skip) {
    if (!ps2_path) return 0;
    const char* disc_dir = std::getenv("RR_DISC_DIR");
    if (!disc_dir) return 0;

    std::string rel = ps2_path;
    if (rel.rfind("cdrom0:", 0) == 0) rel.erase(0, 7);
    if (const size_t semi = rel.find(';'); semi != std::string::npos) rel.erase(semi);
    for (char& c : rel) {
        if (c == '\\') c = '/';
    }
    while (!rel.empty() && rel.front() == '/') rel.erase(0, 1);

    const std::string full_path = std::string(disc_dir) + "/" + rel;
    std::ifstream f(full_path, std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "[mpeg] file not found: %s\n", full_path.c_str());
        return 0;
    }
    std::vector<uint8_t> raw((std::istreambuf_iterator<char>(f)), {});
    std::vector<uint8_t> es;
    std::vector<rr::flm::AudioChunk> audio_chunks;
    const auto info = rr::flm::demux_mpeg(raw.data(), raw.size(), es, &audio_chunks);
    if (es.empty()) {
        std::fprintf(stderr, "[mpeg] no 2GPM video stream in %s\n", full_path.c_str());
        return 0;
    }

    rr::platform::Mpeg2Decoder dec;
    if (!dec.init()) {
        std::fprintf(stderr, "[mpeg] Mpeg2Decoder::init failed for %s\n", full_path.c_str());
        return 0;
    }

    const char* ss_path = std::getenv("RR_MOVIE_SCREENSHOT");
    uint64_t ss_frame = 60;
    if (const char* sf = std::getenv("RR_MOVIE_SCREENSHOT_FRAME")) ss_frame = std::strtoull(sf, nullptr, 10);
    uint64_t max_movie_frames = 0;
    if (const char* mf = std::getenv("RR_MAX_MOVIE_FRAMES")) max_movie_frames = std::strtoull(mf, nullptr, 10);

    size_t next_audio_idx = 0;
    uint64_t audio_frames_submitted = 0;
    const uint64_t pcm_before = g_audio ? g_audio->frames_rendered() : 0;
    if (g_audio) {
        rr_audio_flm_reset();
        while (next_audio_idx < audio_chunks.size() && audio_chunks[next_audio_idx].picture_index == 0) {
            const auto& ac = audio_chunks[next_audio_idx++];
            audio_frames_submitted += rr_audio_flm_submit_mgav(raw.data() + ac.offset, ac.size);
        }
    }

    dec.feed(es.data(), es.size());
    rr::platform::VideoFrame frame{};
    uint64_t frames_played = 0;
    bool skipped = false;
    bool flushed = false;
    static bool ss_taken = false;
    const auto movie_start = std::chrono::steady_clock::now();

    for (;;) {
        if (!dec.next_frame(frame)) {
            if (!flushed) {
                flushed = true;
                dec.flush();
                continue;
            }
            break;
        }
        ++frames_played;
        if (g_audio) {
            while (next_audio_idx < audio_chunks.size() &&
                   audio_chunks[next_audio_idx].picture_index <= frames_played) {
                const auto& ac = audio_chunks[next_audio_idx++];
                audio_frames_submitted += rr_audio_flm_submit_mgav(raw.data() + ac.offset, ac.size);
            }
        }
        if (g_video) {
            if (g_windowed && g_video->should_close()) {
                skipped = true;
                break;
            }
            if (allow_skip && g_input) {
                const auto pad = g_input->poll(0);
                if (pad.buttons & (rr::platform::kPadCross | rr::platform::kPadStart | rr::platform::kPadCircle | rr::platform::kPadTriangle)) {
                    skipped = true;
                    break;
                }
            }
            g_video->begin_frame({0, 0, 0, 255});
            rr::platform::TextureHandle tex = g_video->create_texture_rgba8(frame.width, frame.height, frame.rgba);
            if (tex.id != 0) {
                rr::platform::RenderState rs;
                rs.blend = rr::platform::BlendMode::Opaque;
                rs.depth_test = false;
                rs.depth_write = false;
                rs.scissor = false;
                g_video->set_render_state(rs);
                const float vw = static_cast<float>(g_video->width());
                const float vh = static_cast<float>(g_video->height());
                const rr::platform::Vertex2D quad[6] = {
                    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 255, 255, 255, 255},
                    {0.0f, vh,   0.0f, 0.0f, 1.0f, 1.0f, 255, 255, 255, 255},
                    {vw,   vh,   0.0f, 1.0f, 1.0f, 1.0f, 255, 255, 255, 255},
                    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 255, 255, 255, 255},
                    {vw,   vh,   0.0f, 1.0f, 1.0f, 1.0f, 255, 255, 255, 255},
                    {vw,   0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 255, 255, 255, 255},
                };
                g_video->draw_triangles_2d(quad, 6, tex);
            }
            if (ss_path && !ss_taken && frames_played == ss_frame) {
                g_video->save_screenshot(ss_path);
                ss_taken = true;
                std::fprintf(stderr, "[mpeg] saved screenshot %s at frame %llu (%s)\n",
                             ss_path, static_cast<unsigned long long>(frames_played), rel.c_str());
            }
            g_video->end_frame();
            if (tex.id != 0) g_video->destroy_texture(tex);
            if (g_paced) {
                const auto target = movie_start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(static_cast<double>(frames_played) * (1001.0 / 30000.0)));
                std::this_thread::sleep_until(target);
            }
        }
        if (max_movie_frames && frames_played >= max_movie_frames) break;
    }

    if (g_audio) {
        if (!skipped && !max_movie_frames) {
            while (next_audio_idx < audio_chunks.size()) {
                const auto& ac = audio_chunks[next_audio_idx++];
                audio_frames_submitted += rr_audio_flm_submit_mgav(raw.data() + ac.offset, ac.size);
            }
        }
        rr_audio_flm_reset();
    }
    const uint64_t pcm_played = g_audio ? (g_audio->frames_rendered() - pcm_before) : 0;

    std::fprintf(stderr, "[mpeg] played %s (%ux%u, chunks=%zu, decoded=%llu, mgav=%zu/%zu, audio_frames=%llu, pcm_out=%llu, skipped=%d)\n",
                 rel.c_str(), info.width, info.height, info.chunks,
                 static_cast<unsigned long long>(frames_played),
                 next_audio_idx, audio_chunks.size(),
                 static_cast<unsigned long long>(audio_frames_submitted),
                 static_cast<unsigned long long>(pcm_played),
                 skipped ? 1 : 0);
    std::fflush(stderr);
    return 1;
}

int main() {
    const char* dir = std::getenv("RR_DISC_DIR");
    if (!dir) { std::fprintf(stderr, "set RR_DISC_DIR (absolute path of the extracted disc)\n"); return 2; }
    std::string err;
    rr::platform::FileSystem fs;
    std::vector<uint8_t> elf;
    if (!fs.mount_dir(dir) || !fs.read_all("SLUS_201.74", elf)) { std::fprintf(stderr, "cannot read SLUS_201.74 from %s\n", dir); return 2; }
    if (!rr::compat::arena_init(&err) || !rr::compat::arena_load_elf(elf.data(), elf.size(), nullptr, &err)) {
        std::fprintf(stderr, "arena: %s\n", err.c_str());
        return 2;
    }
#ifdef _WIN32
    AddVectoredExceptionHandler(1, fault_handler);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    std::fprintf(stderr, "[game] anchor game_main=%p\n", reinterpret_cast<void*>(&game_main));
    const bool windowed_env = (std::getenv("RR_WINDOW") != nullptr);
    const char* secs_env = std::getenv("RR_GAME_SECONDS");
    const int secs = secs_env ? std::atoi(secs_env) : (windowed_env ? 0 : 20);
    if (secs > 0) {
        std::thread([secs] {
            std::this_thread::sleep_for(std::chrono::seconds(secs));
            SuspendThread(g_main_thread);
            CONTEXT c{};
            c.ContextFlags = CONTEXT_FULL;
            GetThreadContext(g_main_thread, &c);
            std::fprintf(stderr, "[game] WATCHDOG after %d s (hang or still running)\n", secs);
            dump_all(&c, "watchdog");
            TerminateProcess(GetCurrentProcess(), 4); // no CRT teardown while the main thread is suspended
        }).detach();
    }
#endif
#ifdef _WIN32
    if (const char* sp = std::getenv("RR_SAMPLE_PROF")) {
        // Poor man's sampling profiler: EIP of the main thread every ~1 ms, histogram rewritten to the file every
        // 2000 samples (resolve with llvm-symbolizer --obj=rr_game.exe). Optional RR_SAMPLE_PROF_FROM_S delays start.
        const std::string path = sp;
        const char* from = std::getenv("RR_SAMPLE_PROF_FROM_S");
        const int from_s = from ? std::atoi(from) : 0;
        std::thread([path, from_s] {
            std::this_thread::sleep_for(std::chrono::seconds(from_s));
            std::map<uint32_t, uint32_t> hist;
            for (uint64_t n = 1;; n++) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (SuspendThread(g_main_thread) == static_cast<DWORD>(-1)) continue;
                CONTEXT c{};
                c.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(g_main_thread, &c)) hist[static_cast<uint32_t>(c.Eip)]++;
                ResumeThread(g_main_thread);
                if (n % 2000 == 0) {
                    if (FILE* f = std::fopen(path.c_str(), "w")) {
                        for (const auto& [eip, cnt] : hist) std::fprintf(f, "%08x %u\n", eip, cnt);
                        std::fclose(f);
                    }
                }
            }
        }).detach();
    }
#endif
    rr::platform::Video video;
    rr::platform::Input input;
    rr::platform::Audio audio;
    // RR_DETERMINISTIC=1: no device; host_clock.c mixes by game-clock time so the IOP audio model (music ring
    // free slots -> stream state in game RAM) advances like the PS2's SPU2, not at wall-clock speed.
    const char* det_env = std::getenv("RR_DETERMINISTIC");
    const bool det_audio = det_env && det_env[0] == '1';
    if (std::getenv("RR_NO_AUDIO") == nullptr && !det_audio) {
        if (audio.init(48000)) {
            audio.set_mix_callback(rr_audio_mix);
            g_audio = &audio;
            std::fprintf(stderr, "[audio] miniaudio ready (48000 Hz stereo)\n");
        } else {
            std::fprintf(stderr, "[audio] miniaudio init failed; continuing without audio\n");
        }
    }
    input.init();
    // RR_DETERMINISTIC=1 (memdiff / fnoracle runs): no live host input. A connected controller or held key otherwise
    // leaks into scePadRead / the FMV skip and changes the run (memdiff #62: random held buttons kept boot on the
    // memcard screen); scripted presses (scenario, RR_INPUT_SCRIPT, RR_CTL_PORT) still apply.
    if (!det_audio) g_input = &input;
    g_profile = (std::getenv("RR_PROFILE") != nullptr);
    parse_input_script(std::getenv("RR_INPUT_SCRIPT"));
    rr_pad_set_poll_cb(pad_poll_host);
    rr_scn::load_from_env();
    rr_mods_init_from_env();     // RR_MOD=sandbox,ai_driver (src/mods/)
    rr_ctl::start_from_env();    // RR_CTL_PORT=<port>: control server for tools/sandbox/
    const bool no_video = std::getenv("RR_NO_VIDEO") != nullptr;
    if (!no_video) {
        g_windowed = (std::getenv("RR_WINDOW") != nullptr);
        const bool paced = g_windowed || (std::getenv("RR_PACING") != nullptr);
        g_paced = paced;
        rr::platform::VideoConfig vcfg;
        vcfg.width = 640;
        vcfg.height = 448;
        vcfg.vsync = paced;
        vcfg.target_fps = paced ? 60 : 0;
        vcfg.title = "Rumble Racing (real game)";
        vcfg.hidden = !g_windowed;
        if (video.init(vcfg)) {
            g_video = &video;
            g_screenshot_path = std::getenv("RR_SCREENSHOT");
            if (const char* sf = std::getenv("RR_SCREENSHOT_FRAME")) g_screenshot_frame = std::strtoull(sf, nullptr, 10);
            if (const char* mf = std::getenv("RR_MAX_FRAMES")) g_max_frames = std::strtoull(mf, nullptr, 10);
            if (const char* ff = std::getenv("RR_TEST_FINISH_FRAME")) g_test_finish_frame = std::strtoull(ff, nullptr, 10);
            rr_gs_set_present_cb(gs_present_frame);
            rr_mpeg_set_play_cb(host_play_flm);
            std::fprintf(stderr, "[gs-present] video ready (%ux%u, hidden=%d, paced=%d)\n",
                         video.width(), video.height(), vcfg.hidden ? 1 : 0, paced ? 1 : 0);
        } else {
            std::fprintf(stderr, "[gs-present] video init failed; continuing without display\n");
        }
    }
    if (const char* rp = std::getenv("RR_ORACLE_REPLAY")) return oracle_dump::replay(rp, std::getenv("RR_ORACLE_OUT"));
    // EE FPU rounding (add/mul toward zero, div/sqrt nearest, no denormals); RR_EE_FPU=0 keeps the host mode (A/B).
    if (const char* ef = std::getenv("RR_EE_FPU"); !(ef && ef[0] == '0')) rr_ee_fpu_enter();
    std::fprintf(stderr, "[game] calling game_main(0, 0)\n");
    const int rc = game_main(0, 0);
    std::fprintf(stderr, "[game] game_main returned %d\n", rc);
    rr_stub_dump_ranked(stderr, 40);
    return 0;
}
