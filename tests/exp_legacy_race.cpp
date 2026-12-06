// Experiment (not a ctest): boot the real decompiled engine, run a MINIMAL race init (logic subsystems only,
// no GS/VU/render/audio), feed a .TRK file's chunks into the arena as legacy resource nodes and run the real
// res_dispatch_chunks.
// Usage: rr_legacy_exp [--test] [track path, default DATA/LOCSE/SE1.TRK]   (RR_DISC_DIR = extracted disc, absolute)
// --test: used by ctest (rr_legacy_track): skips (exit 0) without a disc, exit 1 if the ground-query check fails.
#include "rr/compat/rr_compat.h"
#include "rr/engine/resource/chunk_file.h"
#include "rr/platform/fs.h"
#include "rr/engine/graphics/viewer.h"
#include <array>

#include <vector>
#include <algorithm>
#include <cmath>
#include <csignal>
#include <functional>
#include <thread>
#include <chrono>
#include <cstdio>
#include "rr/platform/input.h"
#include <cstdlib>
#include <cstring>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#endif

#ifdef RR_LEGACY_TRACE_HOOKS
// Crash tracing: ring buffer of the last entered legacy functions (build with -DRR_LEGACY_TRACE=ON).
static void* g_ring[64];
static unsigned g_ring_pos;
extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_enter(void* fn, void*) { g_ring[g_ring_pos++ & 63] = fn; }
extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_exit(void*, void*) {}
static void on_crash(int) {
    std::fprintf(stderr, "[exp] CRASH. last functions entered (oldest first):\n");
    for (unsigned i = 0; i < 64; ++i) {
        void* f = g_ring[(g_ring_pos + i) & 63];
        if (f) std::fprintf(stderr, "  %p\n", f);
    }
    std::fflush(stderr);
    std::_Exit(3);
}
#endif

extern "C" {
int track_ai_get_node_dir(float* point, float* out_dir);
uint32_t track_ai_find_nearest_node(float* point, int32_t check_flags);
void engine_init(void);
unsigned heap_alloc(unsigned size, int mode, int alignment);
void heap_reset_ranges(void);
void math_rand_sys_init(unsigned seed);
void tex_table_init(int count);
void gs_vram_init(void* alloc, int end_unit, int base_offset);
void res_list_init(void);
void track_sys_init(void);
void phys_pairs_init(void);
void actor_sys_init(void);
void script_vm_init(void);
void res_dispatch_chunks(void);
void gs_ot_init(void);
void actor_grid_init(void);
void script_events_init(void);
void spawner_sys_init(void);
void prop_pool_init(void);
void ai_cnet_sys_init(void);
void cam_director_sys_init(void);
int track_gmd_parse_chunks(unsigned char* buffer, unsigned total_size);
float track_query_ground(uint32_t last_poly_slot, float* pos, float* out_normal);
void actor_process_inboxes(void);
void race_spawn_starting_grid(void);
unsigned camera_create(int);
void camera_set_pos(unsigned, float*, int);
void camera_set_rotation(float, float, float, unsigned, int);
void cam_director_sys_init(void);
void cam_race_init_players(void);
void cam_director_init_players(void);
void cam_director_set_replay_mode(int, int);
void cam_director_update_all(float);
void cam_rig_reset(unsigned, int);
void cam_bind_target_car(int, unsigned);
void* res_find(int, int);
static void* res_find_dbg(int a, int b) { return res_find(a, b); }
void actor_dispatch_all(int a0, int a1, int a2);
void race_update_cars(int a0);
void car_process_player_input(void* car, uint8_t* out, int dt);
void phys_pairs_solve_all(float dt);
void render_init(void);
void render_item_pool_sys_init(void);
}

#ifdef _WIN32
// Fault reporter: faulting instruction + accessed address (resolve the instruction with `nm` + the anchor below).
static LONG WINAPI fault_handler(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    std::fprintf(stderr, "[exp] FAULT code=0x%08lx at rip=%p", r->ExceptionCode, r->ExceptionAddress);
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        std::fprintf(stderr, " %s address=%p", r->ExceptionInformation[0] ? "writing" : "reading", reinterpret_cast<void*>(r->ExceptionInformation[1]));
    std::fprintf(stderr, "\n");
    // Registers at the fault and, for arena pointers, the first words they point to (arguments of the faulting function).
    {
        const CONTEXT* c = ep->ContextRecord;
#if defined(_WIN64)
        const struct { const char* n; uintptr_t v; } regs[] = {{"rcx", c->Rcx}, {"rdx", c->Rdx}, {"r8", c->R8}, {"r9", c->R9},
                                                              {"rbx", c->Rbx}, {"rsi", c->Rsi}, {"rdi", c->Rdi}};
#define RR_FAULT_SP Rsp
#else
        const struct { const char* n; uintptr_t v; } regs[] = {{"eax", c->Eax}, {"ecx", c->Ecx}, {"edx", c->Edx},
                                                              {"ebx", c->Ebx}, {"esi", c->Esi}, {"edi", c->Edi}};
#define RR_FAULT_SP Esp
#endif
        for (const auto& r : regs) {
            std::fprintf(stderr, "[exp]   %s=%016llx", r.n, static_cast<unsigned long long>(r.v));
            if (r.v >= 0x00100000u && r.v + 64 <= 0x02000000u) {
                const auto* w = reinterpret_cast<const uint32_t*>(r.v);
                std::fprintf(stderr, " ->");
                for (int i = 0; i < 12; ++i) std::fprintf(stderr, " %08x", w[i]);
            }
            std::fprintf(stderr, "\n");
        }
    }
    // Kept-resource list (head at gp-0x1560): helps when res_find walks a corrupt list.
    {
        uint32_t n = *reinterpret_cast<const uint32_t*>(uintptr_t(rr::compat::kGameGp) - 0x1560);
        std::fprintf(stderr, "[exp]   kept-resource list head=%08x:", n);
        for (int i = 0; i < 400 && n >= 0x00100000u && n + 0x40 <= 0x02000000u; ++i) {
            const auto* w = reinterpret_cast<const uint32_t*>(uintptr_t(n));
            if (w[8] >= 6000) std::fprintf(stderr, " [node %08x tag=%08x param=%u]", n, w[7], w[8]);
            n = w[3];
        }
        std::fprintf(stderr, "\n");
    }
#if !defined(_WIN64)
    {   // ebp chain (legacy code keeps frame pointers in this build)
        const uintptr_t* fp = reinterpret_cast<const uintptr_t*>(ep->ContextRecord->Ebp);
        for (int i = 0; i < 16 && fp && reinterpret_cast<uintptr_t>(fp) > 0x1000; ++i) {
            std::fprintf(stderr, "[exp]   ebp-frame ret=%p\n",reinterpret_cast<void*>(fp[1]));
            fp = reinterpret_cast<const uintptr_t*>(fp[0]);
        }
    }
#endif
    // Poor man's backtrace: stack words that point into this executable's code (resolve with nm + the anchor).
    {
        const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
        const uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
        const auto* sp = reinterpret_cast<const uintptr_t*>(ep->ContextRecord->RR_FAULT_SP);
        unsigned shown = 0;
        for (unsigned i = 0; i < 512 && shown < 24; ++i) {
            const uintptr_t stack_top = sizeof(void*) == 4 ? reinterpret_cast<uintptr_t>(reinterpret_cast<NT_TIB*>(NtCurrentTeb())->StackBase) : rr::compat::kStackTop;
            if (reinterpret_cast<uintptr_t>(sp + i) + sizeof(uintptr_t) > stack_top) break; // stay inside the stack
            const uintptr_t v = sp[i];
            if (v > base + 0x1000 && v < end) {
                std::fprintf(stderr, "[exp]   stack rip=%p\n", reinterpret_cast<void*>(v));
                ++shown;
            }
        }
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

#define GP8W(off) (*rr::compat::ptr<uint8_t>(kGp + (off)))
static int g_result = 0; // exit code of the checks (--test)

namespace {
constexpr uint32_t kGp = rr::compat::kGameGp;
uint32_t& gp32(int32_t off) { return *rr::compat::ptr<uint32_t>(uint32_t(int64_t(kGp) + off)); }

// Legacy ResNode (ps2-decomp/include/engine/resource/res.h): data@0, next@0xC, prev@0x10, heap_mode@0x18,
// tag@0x1C, param@0x20, size@0x24, reloc[3]@0x28; payload follows at the next 64-byte boundary after 0x34+extra.
uint32_t make_node(const rr::engine::Chunk& c) {
    using rr::engine::tag::CSAC;
    uint32_t extra = 0;
    if (c.tag == CSAC && c.header_tail.size() >= 8) {
        uint32_t l1, l2;
        std::memcpy(&l1, c.header_tail.data() + 0, 4); // shdr+0x30
        std::memcpy(&l2, c.header_tail.data() + 4, 4); // shdr+0x34
        extra = (((l1 + l2) + 3) & ~3u) + 8;
    }
    const uint32_t head = (0x34 + extra + 0x3F) & ~0x3Fu;
    int mode = int(c.heap_mode);
    if (c.tag == rr::engine::tag::TXF || c.tag == rr::engine::fourcc('C', 'p', 'y', 'r') ||
        c.tag == rr::engine::fourcc('C', 'a', 'c', 't'))
        mode = 1;
    const uint32_t node = heap_alloc(c.size + head, mode, 0x40);
    if (!node) return 0;
    uint8_t* n = rr::compat::ptr<uint8_t>(node);
    std::memset(n, 0, head);
    auto put = [&](uint32_t off, uint32_t v) { std::memcpy(n + off, &v, 4); };
    put(0x00, node + head);
    put(0x18, uint32_t(mode));
    put(0x1C, c.tag);
    put(0x20, c.param);
    put(0x24, c.size);
    for (int i = 0; i < 3; ++i) put(0x28 + 4 * i, c.reloc[i]);
    if (extra) std::memcpy(n + 0x34, c.header_tail.data(), std::min<size_t>(extra, c.header_tail.size()));
    std::memcpy(n + head, c.data.data(), c.size);
    return node;
}

void enqueue_pending(uint32_t node) { // tail/head at gp-0x1d24 / gp-0x1d20
    uint32_t& head = gp32(-0x1d20);
    uint32_t& tail = gp32(-0x1d24);
    uint8_t* n = rr::compat::ptr<uint8_t>(node);
    uint32_t zero = 0;
    std::memcpy(n + 0xC, &zero, 4);
    std::memcpy(n + 0x10, &zero, 4);
    if (tail) {
        std::memcpy(rr::compat::ptr<uint8_t>(tail) + 0xC, &node, 4);
        std::memcpy(n + 0x10, &tail, 4);
        tail = node;
    } else {
        head = tail = node;
    }
}
} // namespace

static float g_roadMax = 0.0f;
int main(int argc, char** argv) {
    { int probe = 0; if (std::getenv("RR_STACKPROBE")) std::fprintf(stderr, "[exp] main stack local @%p\n", (void*)&probe); }
#ifdef _WIN32
    AddVectoredExceptionHandler(1, fault_handler);
    std::fprintf(stderr, "[exp] anchor engine_init=%p\n", reinterpret_cast<void*>(&engine_init));
#endif
#ifdef RR_LEGACY_TRACE_HOOKS
    std::signal(SIGSEGV, on_crash);
#endif
    bool test_mode = false, race_mode = false, viewMode = false;
    const char* track = "DATA/LOCSE/SE1.TRK";
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--test") test_mode = true;
        else if (std::string(argv[i]) == "--race" || std::string(argv[i]) == "--quick-race") race_mode = true; // --quick-race: boot straight into the track (default SE1.TRK) with a spawned car + camera
        else if (std::string(argv[i]) == "--view") { viewMode = race_mode = true; }
        else track = argv[i];
    }
    const char* dir = std::getenv("RR_DISC_DIR");
    if (!dir) {
        std::cerr << (test_mode ? "rr_legacy_track: SKIP (set RR_DISC_DIR)\n" : "set RR_DISC_DIR\n");
        return test_mode ? 0 : 2;
    }
    std::string err;
    rr::platform::FileSystem fs;
    std::vector<uint8_t> elf, trk;
    if (!fs.mount_dir(dir) || !fs.read_all("SLUS_201.74", elf) || !fs.read_all(track, trk)) {
        std::cerr << (test_mode ? "rr_legacy_track: SKIP (cannot read disc files)\n" : "cannot read ELF/track\n");
        return test_mode ? 0 : 2;
    }
    if (!rr::compat::arena_init(&err) || !rr::compat::arena_load_elf(elf.data(), elf.size(), nullptr, &err)) {
        std::cerr << err << "\n";
        return 2;
    }
    const auto step = [](const char* name) { std::cerr << "[exp] " << name << "\n"; };
    if (std::getenv("RR_VIEW_EARLY")) { // bisect probe: viewer (no feed) right after arena+ELF load, before any legacy init
        rr::engine::ViewerOptions eo; eo.hidden = true; eo.max_frames = 1;
        const int rc = rr::engine::run_viewer(fs, track, eo);
        std::fprintf(stderr, "[exp] early viewer rc=%d\n", rc);
        return rc;
    }

    // Everything below runs on the arena-resident game stack: legacy code casts addresses of locals to u32.
    std::function<void()> body = [&]() {
    step("engine_init"); engine_init();
    step("heap_reset_ranges"); heap_reset_ranges();
    step("math_rand_sys_init"); math_rand_sys_init(0);
    step("gs_vram_init"); gs_vram_init((void*)0x001F0260u, 0x4000, 0);
    step("tex_table_init(14)"); tex_table_init(14);
    step("res_list_init"); res_list_init();
    step("gs_ot_init"); gs_ot_init();
    step("render_init"); render_init();
    step("render_item_pool_sys_init"); render_item_pool_sys_init();
    step("track_sys_init"); track_sys_init();
    step("phys_pairs_init"); phys_pairs_init();
    step("actor_sys_init"); actor_sys_init();
    step("actor_grid_init"); actor_grid_init();
    step("script_events_init"); script_events_init();
    step("spawner_sys_init"); spawner_sys_init();
    step("prop_pool_init"); prop_pool_init();
    step("script_vm_init"); script_vm_init();
    step("ai_cnet_sys_init"); ai_cnet_sys_init();
    step("cam_director_sys_init"); cam_director_sys_init();

    if (race_mode) { // one car, driven by the AI (state -1: no frontend preview context); car model 0 (gp+0xA70[0] = 0)
        GP8W(0xA80) = 1;
        GP8W(0xA81) = 0xFF;
    }
    unsigned queued = 0;
    {   // global resources first (the real game loads GLBLDATA.PS2 at boot): texture bank slot 0 used by sky/props
        std::vector<uint8_t> glbl;
        if (fs.read_all("GLBLDATA.PS2", glbl)) {
            const rr::engine::ChunkFile gf = rr::engine::parse_chunk_file(glbl.data(), glbl.size());
            for (const auto& c : gf.chunks) {
                // texture bank slot 0 + the prop-sized o3d models (params < 10000: pickups, props, effects)
                const bool want = c.complete && ((c.tag == rr::engine::tag::TXF && (c.param == 0 || (race_mode && c.param == 10000))) ||
                                                 (c.tag == rr::engine::tag::O3D && (c.param < 10000 || (race_mode && c.param < 10001))) ||
                                                 (race_mode && c.param == 0 && (c.tag == rr::engine::fourcc('r', 's', 'c', 'B') || c.tag == rr::engine::fourcc('r', 's', 'c', 'E'))));
                if (!want) continue;
                if (race_mode && (c.param >= 10000 || c.tag != rr::engine::tag::TXF)) std::fprintf(stderr, "[exp] glbl queue %s param=%u complete=%d\n", rr::engine::fourcc_str(c.tag).c_str(), c.param, int(c.complete));
                if (const uint32_t node = make_node(c)) {
                    enqueue_pending(node);
                    ++queued;
                }
            }
        }
    }
    const rr::engine::ChunkFile cf = rr::engine::parse_chunk_file(trk.data(), trk.size());
    std::cerr << "[exp] queueing " << cf.chunks.size() << " resources from " << track << "\n";
    bool phase1_done = false;
    for (const auto& c : cf.chunks) {
        if (!c.complete) continue;
        if (!phase1_done && c.tag == rr::engine::tag::OBF) { // dispatch everything before the first obf, then inspect
            phase1_done = true;
            if (race_mode) GP8W(0xACE) = 0; // not the frontend preview: cars load into the race slots (gp+0xA70 table)
            std::fprintf(stderr, "[exp] phase 1: dispatch %u resources before the first obf\n", queued);
            res_dispatch_chunks();
            const uint32_t tt = *rr::compat::ptr<uint32_t>(0x001EAC04);
            const uint32_t slots = *rr::compat::ptr<uint32_t>(tt);
            for (int i = 0; i < 4; ++i)
                std::fprintf(stderr, "[exp]   slot[%d] bank=%08x base=%08x\n", i, *rr::compat::ptr<uint32_t>(slots + i * 8),
                             *rr::compat::ptr<uint32_t>(slots + i * 8 + 4));
        }
        const uint32_t node = make_node(c);
        if (!node) { std::cerr << "[exp] heap exhausted at resource " << queued << "\n"; break; }
        enqueue_pending(node);
        ++queued;
        if (c.tag == rr::engine::tag::GMD) { // dispatch up to the track data chunk and dump the descriptor
            std::fprintf(stderr, "[exp] gmd queued: dispatching so far\n");
            res_dispatch_chunks();
            const uint32_t desc = *rr::compat::ptr<uint32_t>(0x001F1EBC);
            unsigned left = 0;
            for (uint32_t n = gp32(-0x1d20); n && left < 1000; n = *rr::compat::ptr<uint32_t>(n + 0xC)) ++left;
            std::fprintf(stderr, "[exp] pending nodes left: %u (gating gp+0xaf4=%u gp+0xace=%u)\n", left,
                         *rr::compat::ptr<uint8_t>(kGp + 0xaf4), *rr::compat::ptr<uint8_t>(kGp + 0xace));
            std::fprintf(stderr, "[exp] D_001F1EBC (track desc) = %08x\n", desc);
            if (desc == 0) { // diagnostic: run the track parser directly on the gmd node
                const uint32_t tail = gp32(-0x1d24);
                std::fprintf(stderr, "[exp] direct track_gmd_parse_chunks(node data=%08x size=%u)\n",
                             *rr::compat::ptr<uint32_t>(node), c.size);
                track_gmd_parse_chunks(rr::compat::ptr<unsigned char>(*rr::compat::ptr<uint32_t>(node)), c.size);
                std::fprintf(stderr, "[exp] after direct parse: D_001F1EBC = %08x (pending tail %08x)\n",
                             *rr::compat::ptr<uint32_t>(0x001F1EBC), tail);
            }
            if (rr::compat::in_arena(desc, 0x40)) {
                for (int i = 0; i < 16; ++i)
                    std::fprintf(stderr, "[exp]   desc+%02x = %08x\n", i * 4, *rr::compat::ptr<uint32_t>(desc + i * 4));
            }
        }
    }
    {   // tex table state before dispatch
        const uint32_t tt = *rr::compat::ptr<uint32_t>(0x001EAC04);
        std::fprintf(stderr, "[exp] g_tex_table=%08x", tt);
        if (rr::compat::in_arena(tt, 8)) {
            const uint32_t slots = *rr::compat::ptr<uint32_t>(tt), cnt = *rr::compat::ptr<uint32_t>(tt + 4);
            std::fprintf(stderr, " slots=%08x count=%u", slots, cnt);
        }
        std::fprintf(stderr, "\n");
    }
    std::cerr << "[exp] queued " << queued << "; res_dispatch_chunks\n";
    res_dispatch_chunks();
    std::cerr << "[exp] done; stubs hit: " << rr_stub_report(nullptr, 0) << "\n";

    {   // actors created by the Cact handlers (global actor list: head slot D_001F25F8, next link at +0xA0)
        unsigned n = 0;
        for (uint32_t a = *rr::compat::ptr<uint32_t>(0x001F25F8); a && n < 100000; a = *rr::compat::ptr<uint32_t>(a + 0xA0)) ++n;
        std::fprintf(stderr, "[exp] actors in the global list: %u\n", n);
        if (n < 100) g_result = 1; // SE1 spawns 121 actors (pickups, markers, props) through the real Cact handlers
    }

    {   // actor update loop: op 6 = per-frame update; the game's time unit is 1/1200 s (60 Hz => 20 ticks)
        constexpr int kFrames = 120;
        for (int f = 0; f < kFrames; ++f) {
            actor_process_inboxes();
            actor_dispatch_all(6, 20, 0);
        }
        unsigned n = 0;
        for (uint32_t a = *rr::compat::ptr<uint32_t>(0x001F25F8); a && n < 100000; a = *rr::compat::ptr<uint32_t>(a + 0xA0)) ++n;
        std::fprintf(stderr, "[exp] ran %d actor update frames; %u actors alive\n", kFrames, n);
    }

    if (race_mode) { // spawn the starting grid through the game's own code (one human car)
        for (int prm : {5001, 8000, 10000, 10001}) std::fprintf(stderr, "[exp] res_find(o3d,%d)=%p\n", prm, res_find_dbg(0x6F336420, prm));
        std::fprintf(stderr, "[exp] race_spawn_starting_grid\n");
        race_spawn_starting_grid();
        const uint32_t car = *rr::compat::ptr<uint32_t>(kGp + 0xB90);
        std::fprintf(stderr, "[exp] player car actor=%08x\n", car);
        if (car && rr::compat::in_arena(car, 0xF0)) { // step the sim with the car alive; actor position @+0x40, previous @+0x50
            const float* m = rr::compat::ptr<float>(car);
            const float p0[3] = {m[16], m[17], m[18]};
            float r0[16]; std::memcpy(r0, m, sizeof r0);
            std::fprintf(stderr, "[exp] car t=0 pos=(%.3f, %.3f, %.3f) phys=%08x\n", p0[0], p0[1], p0[2], *rr::compat::ptr<uint32_t>(car + 0xA8));
            if (const uint32_t cfg = gp32(0xAD0)) *rr::compat::ptr<uint32_t>(cfg + 0xC) = 3; // race config: lap count (0 => every car "finishes" at once)
            GP8W(0xa55) = 0xff; // race-running state (game_mode_init sets -1); gp+0x9e0 (pause) stays 0
            // input: buttons word at (car+0x158)+0xc, masks in the game's table at 0x1F2814 (accelerate, port 0 => index 0)
            const uint32_t inp = *rr::compat::ptr<uint32_t>(car + 0x158);
            if (!*rr::compat::ptr<uint32_t>(0x001F2814)) *rr::compat::ptr<uint32_t>(0x001F2814) = 0x4000; // pad config fills the mask tables at runtime; seed 'accelerate' (X)
            const uint32_t accel = *rr::compat::ptr<uint32_t>(0x001F2814);
            std::fprintf(stderr, "[exp] humans gp+AE0=%u BB0=%08x BB4=%08x\n", *rr::compat::ptr<uint32_t>(kGp + 0xAE0), *rr::compat::ptr<uint32_t>(kGp + 0xBB0), *rr::compat::ptr<uint32_t>(kGp + 0xBB4));
            for (uint32_t o = 0x1F2800; o <= 0x1F2828; o += 4) std::fprintf(stderr, "[exp] mask[%06x]=%08x\n", o, *rr::compat::ptr<uint32_t>(o));
            for (int b=0;b<0x18;b+=4) std::fprintf(stderr, "[exp] inp+%02x=%08x\n", b, *rr::compat::ptr<uint32_t>(inp+b));
            std::fprintf(stderr, "[exp] input=%08x accel mask=%08x\n", inp, accel);
            *rr::compat::ptr<uint32_t>(kGp + 0xAE0) = 1;   // human player count: race_update_cars only runs race_update_player_car for these
            *rr::compat::ptr<uint32_t>(kGp + 0xBB0) = car; // human player 0
            *rr::compat::ptr<uint32_t>(kGp + 0x1178) = 0;  // AI car list head: race_update_cars' AI pass rewrites flags34 for every listed car, humans are not in it
            *rr::compat::ptr<uint32_t>(kGp + 0xBC8) = 0x1000; // race timer past the countdown (0xE10)
            const bool useCam = !std::getenv("RR_NO_CAM");
            uint32_t camObj = 0;
            if (useCam) {   // chase camera: mirrors game_run_race_mode's camera setup for one view
                *rr::compat::ptr<uint32_t>(kGp + 0x9C8) = 1;
                camObj = camera_create(0);
                *rr::compat::ptr<uint32_t>(kGp + 0x4A8) = camObj;
                float cp[4] = {p0[0], p0[1] + 3.0f, p0[2] + 5.0f, 1.0f};
                camera_set_pos(camObj, cp, 0);
                camera_set_rotation(3.1415927f, 0.0f, 0.0f, camObj, 1);
                cam_director_sys_init();
                cam_race_init_players();
                cam_director_init_players();
                cam_director_set_replay_mode(0, 0);
                { // slots 0-2 are AI hover rigs, 3-4 chase rigs (cam_race_init_players): select chase slot 3
                    uint32_t* ent = rr::compat::ptr<uint32_t>(0x001F1C40);
                    std::fprintf(stderr, "[exp] cam slots count=%d active=%d rig3=%08x\n", (int)ent[10], (int)ent[11], ent[3]);
                    ent[11] = 3;
                    cam_rig_reset(ent[3], 0);
                    cam_bind_target_car(0, car);
                }
                std::fprintf(stderr, "[exp] camera obj=%08x init ok\n", camObj);
            }
            const bool realtime = std::getenv("RR_REALTIME") != nullptr; // ~60 fps pacing so a concurrent viewer --replay shows the sim live
            const int kRaceFrames = std::getenv("RR_FRAMES") ? std::atoi(std::getenv("RR_FRAMES")) : 600;
            if (!*rr::compat::ptr<uint32_t>(0x001F2804)) *rr::compat::ptr<uint32_t>(0x001F2804) = 0x8000; // seed steer masks (dpad left/right)
            if (!*rr::compat::ptr<uint32_t>(0x001F2808)) *rr::compat::ptr<uint32_t>(0x001F2808) = 0x2000;
            // RR_STEER=<mask table address, e.g. 0x1F2804 or 0x1F2808>: hold that button for the whole run
            const uint32_t steerMask = std::getenv("RR_STEER") ? *rr::compat::ptr<uint32_t>((uint32_t)std::strtoul(std::getenv("RR_STEER"), nullptr, 0)) : 0u;
            FILE* trajFile = std::getenv("RR_TRAJ") ? std::fopen(std::getenv("RR_TRAJ"), "w") : nullptr; // frame,x,y,z CSV for oracle compare
            const bool liveInput = std::getenv("RR_LIVE_INPUT") != nullptr;
            // RR_STEER_SCRIPT="from:to:L|R,from:to:L|R": scripted steering by frame range (drive the road curves without a live pad)
            struct SteerSeg { int a, b; char dir; }; std::vector<SteerSeg> steerScript;
            if (const char* ss = std::getenv("RR_STEER_SCRIPT")) { int a, b, n = 0; char d; while (std::sscanf(ss + n, "%d:%d:%c%n", &a, &b, &d, &n) >= 3 || false) { steerScript.push_back({a, b, d}); const char* c = std::strchr(ss + n, ','); if (!c) break; ss = c + 1; n = 0; } }
            const bool autoSteer = std::getenv("RR_AUTO_STEER") != nullptr; const float autoSign = -1.0f;
            rr::platform::Input liveIn; if (liveInput) liveIn.init();
            auto simStep = [&](int f) {
                if (inp) { *rr::compat::ptr<uint8_t>(inp + 0) = 0; *rr::compat::ptr<uint8_t>(inp + 3) = 0; } // port 0 (struct is uninitialised: garbage port indexes the mask tables out of range)
                // // analog-stick flags: zeroed stick bytes read as full-left + brake, so use the digital buttons
                if (inp && !std::getenv("RR_NO_THROTTLE")) {
                    // scripted portable input -> the game's per-port button word via its mask tables
                    rr::platform::ControllerState cs; cs.buttons = rr::platform::kPadCross; cs.throttle = 1.0f;
                    if (liveInput) { // RR_LIVE_INPUT=1: real backend (neutral state when headless)
                        cs = liveIn.poll(0);
                        if (cs.throttle > 0.5f) cs.buttons |= rr::platform::kPadCross;
                        if (cs.steer < -0.3f) cs.buttons |= rr::platform::kPadLeft;
                        if (cs.steer > 0.3f) cs.buttons |= rr::platform::kPadRight;
                    }
                    if (autoSteer) { // RR_AUTO_STEER=1: steer toward the AI waypoint graph direction at the car position
                        alignas(16) float pt[4] = {m[16], m[17], m[18], 1.0f}, dir[4] = {};
                        float fx = m[16] - m[20], fz = m[18] - m[22]; // motion heading (pos - prev pos @+0x50)
                        if (std::hypot(fx, fz) < 1e-4f) { fx = m[0]; fz = m[2]; }
                        { // lookahead: query the waypoint graph ahead of the car (RR_AUTO_LOOK world units, default 6)
                            static const float look = std::getenv("RR_AUTO_LOOK") ? (float)std::atof(std::getenv("RR_AUTO_LOOK")) : 6.0f;
                            const float hl = std::hypot(fx, fz);
                            if (hl > 1e-4f) { pt[0] += fx / hl * look; pt[2] += fz / hl * look; }
                        }
                        if (track_ai_get_node_dir(pt, dir) && std::hypot(dir[0], dir[2]) > 1e-4f) {
                            const float cr = fx * dir[2] - fz * dir[0], dt = fx * dir[0] + fz * dir[2];
                            const float ang = std::atan2(cr, dt) * autoSign;
                            if (ang > 0.05f) cs.buttons |= rr::platform::kPadLeft; else if (ang < -0.05f) cs.buttons |= rr::platform::kPadRight;
                        }
                    }
                    for (const SteerSeg& sg : steerScript) if (f >= sg.a && f <= sg.b) cs.buttons |= (sg.dir == 'L') ? rr::platform::kPadLeft : rr::platform::kPadRight;
                    uint32_t w = (cs.buttons & rr::platform::kPadCross) ? accel : 0u;
                    w |= (cs.buttons & rr::platform::kPadLeft) ? *rr::compat::ptr<uint32_t>(0x1F2804) : 0u;
                    w |= (cs.buttons & rr::platform::kPadRight) ? *rr::compat::ptr<uint32_t>(0x1F2808) : 0u;
                    *rr::compat::ptr<uint32_t>(inp + 0xC) = w | steerMask;
                }
                if (autoSteer && f % 100 == 0) { // on-road metric: XZ distance from the car to its nearest AI waypoint node
                    alignas(16) float q[4] = {m[16], m[17], m[18], 1.0f};
                    const uint32_t tb = *rr::compat::ptr<uint32_t>(0x1F2740);
                    if (tb) { const uint32_t ni = track_ai_find_nearest_node(q, 1); const float* np = rr::compat::ptr<float>(tb + (ni << 5) + 4);
                        const float rd = std::hypot(np[0] - m[16], np[2] - m[18]); if (rd > g_roadMax) g_roadMax = rd;
                        std::fprintf(stderr, "[exp] roaddist f=%d node=%u dist=%.2f\n", f, ni, rd); }
                }
                actor_process_inboxes();
                phys_pairs_solve_all(20.0f / 1200.0f);
                if (f == 1) { uint8_t o[16] = {}; car_process_player_input(rr::compat::ptr<void>(car), o, 20); std::fprintf(stderr, "[exp] direct process_input out=%02x port=%u b3=%02x buttons=%08x\n", o[0], *rr::compat::ptr<uint8_t>(inp), *rr::compat::ptr<uint8_t>(inp + 3), *rr::compat::ptr<uint32_t>(inp + 0xC)); }
                race_update_cars(20);
                if (f <= 2 && *rr::compat::ptr<uint32_t>(car + 0xEC)) std::fprintf(stderr, "[exp] f=%d after race_update_cars flags34=%02x\n", f, *rr::compat::ptr<uint8_t>(*rr::compat::ptr<uint32_t>(car + 0xEC) + 0x34));
                actor_dispatch_all(6, 20, 0);
                if (useCam) {
                    cam_director_update_all(20.0f / 1200.0f);
                    const float* cp = rr::compat::ptr<float>(camObj + 0x2F0);
                    if (f % 100 == 0 || f == 1) std::fprintf(stderr, "[exp] cam f=%d pos=(%.3f %.3f %.3f) car=(%.3f %.3f %.3f)\n", f, cp[0], cp[1], cp[2], m[16], m[17], m[18]);
                    if (f == kRaceFrames && std::hypot(cp[0] - m[16], cp[2] - m[18]) > 10.0f) { std::fprintf(stderr, "[exp] FAIL: chase camera not following car\n"); g_result = 1; }
                    if (!std::isfinite(cp[0] + cp[1] + cp[2])) { std::fprintf(stderr, "[exp] FAIL: camera pos not finite\n"); g_result = 1; }
                    if (const char* vd = std::getenv("RR_VIEW_DUMP")) { // renderer feed: CSV row per frame (frame, cam xyz, car xyz)
                        if (FILE* vf = std::fopen(vd, f == 1 ? "w" : "a")) { std::fprintf(vf, "%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n", f, cp[0], cp[1], cp[2], m[16], m[17], m[18]); std::fclose(vf); }
                    }
                }
                if (f % 30 == 0 || f == 1) {
                    const uint32_t se = *rr::compat::ptr<uint32_t>(car + 0xEC);
                    std::fprintf(stderr, "[exp] f=%d subEC=%08x flags34=%02x f38=%.2f f3C=%.2f state10C=%u buttons=%08x gp_bc8=%u\n", f, se,
                        se ? *rr::compat::ptr<uint8_t>(se + 0x34) : 0, se ? *rr::compat::ptr<float>(se + 0x38) : 0.f, se ? *rr::compat::ptr<float>(se + 0x3C) : 0.f,
                        *rr::compat::ptr<uint32_t>(car + 0x10C), inp ? *rr::compat::ptr<uint32_t>(inp + 0xC) : 0u, *rr::compat::ptr<uint32_t>(kGp + 0xBC8));
                }
                if (f == 1) std::memcpy(r0, m, sizeof r0); // spawn matrix is not yet synced (non-orthonormal); compare from the first stepped frame
                if (trajFile) std::fprintf(trajFile, "%d,%.6f,%.6f,%.6f\n", f, m[16], m[17], m[18]);
                if (f % 100 == 0) std::fprintf(stderr, "[exp] car t=%d pos=(%.3f, %.3f, %.3f)\n", f, m[16], m[17], m[18]);
            };
            if (viewMode && useCam) { // --view: in-process live sim, one sim step per viewer frame
                int vf = 0;
                { int probe = 0; if (std::getenv("RR_STACKPROBE")) std::fprintf(stderr, "[exp] view body local @%p\n", (void*)&probe); }
                if (std::getenv("RR_STACKPROBE")) {
                    auto* hp = new std::string("heapprobe_long_string_to_force_alloc_xxxxxxxx");
                    std::fprintf(stderr, "[exp] native new @%p data @%p malloc @%p\n", (void*)hp, (const void*)hp->data(), std::malloc(64));
                }
                if (std::getenv("RR_VIEW_PRESTEP")) { simStep(++vf); std::fprintf(stderr, "[exp] prestep ok\n"); }
                rr::engine::ViewerOptions vo; vo.feed = [&](std::array<float, 6>& row) {
                    if (vf >= kRaceFrames) return false;
                    std::fprintf(stderr, "[exp] feed %d\n", vf+1); simStep(++vf);
                    const float* cp = rr::compat::ptr<float>(camObj + 0x2F0);
                    row = {cp[0], cp[1], cp[2], m[16], m[17], m[18]};
                    return true; };
                if (const char* mf = std::getenv("RR_VIEW_FRAMES")) { vo.max_frames = std::atoi(mf); vo.hidden = true; }
                if (const char* sp = std::getenv("RR_VIEW_SHOT")) vo.screenshot = sp;
                if (rr::engine::run_viewer(fs, track, vo) != 0) g_result = 1;
            } else
            for (int f = 1; f <= kRaceFrames; ++f) {
                simStep(f);
                if (realtime) { std::this_thread::sleep_for(std::chrono::microseconds(16667)); }
            }
            if (trajFile) std::fclose(trajFile);
            if (std::getenv("RR_DUMP_CAR")) { // which words of actor/physics obj changed over the run
                const uint32_t ph = *rr::compat::ptr<uint32_t>(car + 0xA8);
                for (uint32_t base : {car, ph}) for (uint32_t o = 0; o < 0x400 && rr::compat::in_arena(base + o, 4); o += 4) {
                    const float v = *rr::compat::ptr<float>(base + o);
                    if (std::isfinite(v) && std::fabs(v) > 1.0f && std::fabs(v) < 5000.0f) std::fprintf(stderr, "[dump] %08x+%03x %.3f\n", base, o, v);
                }
            }
            const bool finite = std::isfinite(m[16]) && std::isfinite(m[17]) && std::isfinite(m[18]);
            if (!finite) g_result = 1;
            if (!std::getenv("RR_NO_THROTTLE") && !liveInput && !viewMode && std::hypot(m[16] - p0[0], m[18] - p0[2]) < 0.3f) { std::fprintf(stderr, "[exp] FAIL: throttle did not move the car"); g_result = 1; }
            for (int r = 0; r < 3; ++r) std::fprintf(stderr, "[exp] rot row%d start=(%.3f %.3f %.3f) end=(%.3f %.3f %.3f)\n", r, r0[r*4], r0[r*4+1], r0[r*4+2], m[r*4], m[r*4+1], m[r*4+2]);
            {   // row0 is the forward axis: travel direction must agree with it (no spurious yaw)
                const float dx = m[16] - p0[0], dz = m[18] - p0[2], L = std::hypot(dx, dz), h = std::hypot(m[0], m[2]);
                const float cosA = (L > 0.3f && h > 1e-3f) ? (dx * m[0] + dz * m[2]) / (L * h) : 1.0f;
                std::fprintf(stderr, "[exp] heading vs travel cos=%.3f\n", cosA);
                if (autoSteer) { const char* e = std::getenv("RR_ROAD_MAX"); const float lim = e ? (float)std::atof(e) : 10.0f;
                    std::fprintf(stderr, "[exp] roaddist max=%.2f limit=%.1f\n", g_roadMax, lim);
                    if (g_roadMax > lim) { std::fprintf(stderr, "[exp] FAIL: car left the AI line (roaddist max > limit)\n"); g_result = 1; } }
                if (!std::getenv("RR_NO_THROTTLE") && !std::getenv("RR_STEER") && !autoSteer && cosA < 0.9f) { std::fprintf(stderr, "[exp] FAIL: heading disagrees with travel\n"); g_result = 1; }
            }
            if (std::getenv("RR_STEER")) { // held steer button must drive the steer scalar to +-1
                const uint32_t se = *rr::compat::ptr<uint32_t>(car + 0xEC);
                if (!se || std::fabs(*rr::compat::ptr<float>(se + 0x38)) < 0.5f) { std::fprintf(stderr, "[exp] FAIL: steer mask did not set f38\n"); g_result = 1; }
            }
            std::fprintf(stderr, "[exp] car moved dx=%.3f dz=%.3f\n", m[16] - p0[0], m[18] - p0[2]);
            std::fprintf(stderr, "[exp] car stepped 120 frames: %s\n", finite ? "finite" : "NaN/inf");
        }
    }

    // ---- real ground query on the loaded track -------------------------------------------------------------
    {
        const uint32_t desc = *rr::compat::ptr<uint32_t>(0x001F1EBC);
        const uint32_t world = *rr::compat::ptr<uint32_t>(desc + 0xC);
        const uint32_t vertices = *rr::compat::ptr<uint32_t>(world + 0x40);
        const uint32_t polys = *rr::compat::ptr<uint32_t>(world + 0x48);
        const unsigned w = *rr::compat::ptr<uint16_t>(world + 0x10), h = *rr::compat::ptr<uint16_t>(world + 0x12);
        const float minX = *rr::compat::ptr<float>(world + 0x20), minZ = *rr::compat::ptr<float>(world + 0x28);
        std::fprintf(stderr, "[exp] track world=%08x grid %ux%u min=(%.1f, %.1f)\n", world, w, h, minX, minZ);
        unsigned tested = 0, good = 0, bad = 0;
        float worst = 0.0f;
        for (unsigned cz = 0; cz < h && tested < 400; cz += 7) {
            for (unsigned cx = 0; cx < w && tested < 400; cx += 7) {
                const uint32_t cell = *rr::compat::ptr<uint32_t>(world + 0x50 + (cx + w * cz) * 4);
                if (!cell) continue;
                const unsigned count = *rr::compat::ptr<uint8_t>(cell);
                if (count == 0) continue;
                const uint16_t pi = *rr::compat::ptr<uint16_t>(cell + 2);
                const uint16_t* poly = rr::compat::ptr<uint16_t>(polys + (uint32_t(pi) << 4));
                if (poly[7] & 1) continue; // plain surfaces only (overpass polys are ambiguous)
                float cxs = 0, czs = 0, ylo = 1e30f, yhi = -1e30f;
                for (int k = 0; k < 4; ++k) {
                    const float* v = rr::compat::ptr<float>(vertices + (uint32_t(poly[k]) << 4));
                    cxs += v[0] * 0.25f; czs += v[2] * 0.25f;
                    ylo = std::min(ylo, v[1]); yhi = std::max(yhi, v[1]);
                }
                float pos[4] = {cxs, yhi + 2.0f, czs, 0.0f}, nrm[4] = {0, 0, 0, 0};
                uint32_t last = 0;
                const float y = track_query_ground(rr::compat::addr_of(&last), pos, nrm);
                ++tested;
                const float len = std::sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
                const bool ok = y > ylo - 0.5f && y < yhi + 0.5f && std::fabs(len - 1.0f) < 1e-3f && last != 0;
                if (ok) ++good; else { ++bad; if (bad <= 3) std::fprintf(stderr, "[exp]   BAD at (%.1f,%.1f,%.1f): y=%.3f verts y in [%.3f,%.3f] |n|=%.4f last=%08x\n", cxs, yhi + 2, czs, y, ylo, yhi, len, last); }
                worst = std::max(worst, std::fabs(y - 0.5f * (ylo + yhi)));
            }
        }
        if (tested == 0 || bad != 0) g_result = 1;
        std::fprintf(stderr, "[exp] track_query_ground: %u queries, %u plausible, %u not (max |y - mean vertex y| = %.3f)\n", tested, good, bad, worst);
    }
    };
    rr::compat::run_on_arena_stack([](void* p) { (*static_cast<std::function<void()>*>(p))(); }, &body);
    if (test_mode) std::fprintf(stderr, "%s\n", g_result == 0 ? "rr_legacy_track: PASS" : "rr_legacy_track: FAIL");
    return g_result;
}
