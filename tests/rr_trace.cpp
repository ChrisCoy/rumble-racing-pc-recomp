// memdiff step 3 (native side): function-entry/exit hooks for the instrumented build (cmake -DRR_LEGACY_TRACE=ON,
// legacy code compiled with -finstrument-functions; see tools/memdiff/README.md). Inert in normal builds (the hooks
// are never called).
//
//   RR_CALLTRACE=FROM:TO [RR_CALLTRACE_OUT=file]   call tree of every frame in [FROM, TO]: "F frame" then one line
//                                                  "depth ps2addr" per legacy call (PS2 address of the callee)
//   RR_ORACLE_FN=ADDR[,ADDR...]  RR_ORACLE_SIG=NF:NP[,NF:NP...]  RR_ORACLE_FRAMES=FROM:TO  RR_ORACLE_MAX=N
//   RR_ORACLE_DIR=dir            every outermost call of those functions (PS2 addresses) in the frame window, at most
//                                N per function: RAM before/after + arguments + the callee tree -> <dir>/<addr>_<frame>_<n>
//                                .lcr (sparse LCR3 dump) + .calls; tools/memdiff/fnoracle.py replays the retail code on
//                                the same RAM in the R5900 interpreter and diffs RAM and call trees.
// Arguments are read from the instrumented function's frame ([ebp+8...], all 4-byte, floats first = the legacy_common
// canonical order), so NF/NP must match the function (fnoracle.py passes them from ps2tr signatures).
//   RR_MXCSR_CHECK=1             print every legacy function entry/exit where the SSE MXCSR stops / starts matching
//                                the EE mode (rr_mxcsr_game, src/game/overrides/ee_fpu.c): finds host code that resets
//                                the rounding mode under the game (memdiff #12).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <xmmintrin.h>

#if defined(_WIN32)
#include <windows.h>
#endif

extern "C" {
void* rr_fn_resolve(uint32_t v);
uint32_t rr_fn_ps2_of(void* fn);
extern unsigned int rr_mxcsr_game;
}

namespace {

constexpr uint32_t kBase = 0x00100000u, kSize = 0x01F00000u, kPage = 0x1000u;
constexpr uint32_t kMagic3 = 0x3352434Cu;   // "LCR3"

struct Target {
    uint32_t ps2 = 0;
    void* host = nullptr;
    uint32_t nf = 0, np = 4;
    uint32_t taken = 0;
};

bool g_init = false, g_any = false;
uint64_t g_frame = 0;
unsigned long g_tid = 0;
int g_depth = 0;
bool g_mxcsr_check = false, g_mxcsr_bad = false;

// call trace
uint64_t g_ct_from = 1, g_ct_to = 0;
FILE* g_ct = nullptr;
uint64_t g_ct_frame_written = ~0ull;

// call logs (scenario `calls` directive): every call of a function with caller + arguments -> calls.csv
struct CallLog {
    uint32_t ps2 = 0;
    void* host = nullptr;
    uint32_t ni = 4, nf = 0;
};
std::vector<CallLog> g_calllogs;
FILE* g_calls_csv = nullptr;
bool g_instrumented = false;

// oracle
std::vector<Target> g_targets;
uint64_t g_or_from = 0, g_or_to = ~0ull;
uint32_t g_or_max = 4;
std::string g_or_dir = "local/oracle";
int g_active = -1;            // index into g_targets of the call being captured
int g_active_depth = 0;
uint32_t g_hdr[16];
std::vector<uint8_t> g_before;
FILE* g_calls = nullptr;
std::string g_path;

__attribute__((no_instrument_function)) uint64_t parse_range(const char* s, uint64_t* to) {
    char* e = nullptr;
    const uint64_t a = std::strtoull(s, &e, 0);
    *to = (e && *e == ':') ? std::strtoull(e + 1, nullptr, 0) : a;
    return a;
}

__attribute__((no_instrument_function)) void mxcsr_check(const char* where, void* fn) {
    const unsigned int m = _mm_getcsr() & ~0x3Fu;   // ignore the sticky exception flags
    const bool bad = m != rr_mxcsr_game;
    if (bad == g_mxcsr_bad) return;
    g_mxcsr_bad = bad;
    std::fprintf(stderr, "[mxcsr] frame %llu %s %08X: mxcsr %04X %s (game %04X)\n", (unsigned long long)g_frame,
                 where, rr_fn_ps2_of(fn), m, bad ? "WRONG" : "ok again", rr_mxcsr_game);
}

__attribute__((no_instrument_function)) void init() {
    g_init = true;
#if defined(_WIN32)
    g_tid = GetCurrentThreadId();
#endif
    if (const char* s = std::getenv("RR_MXCSR_CHECK"); s && s[0] == '1') g_mxcsr_check = g_any = true;
    if (const char* s = std::getenv("RR_CALLTRACE")) {
        g_ct_from = parse_range(s, &g_ct_to);
        const char* o = std::getenv("RR_CALLTRACE_OUT");
        std::string path = o && *o ? o : "local/memdiff/calltrace.txt";
        g_ct = std::fopen(path.c_str(), "w");
        if (g_ct) std::setvbuf(g_ct, nullptr, _IOFBF, 1 << 20);
        std::fprintf(stderr, "[trace] call tree frames %llu..%llu -> %s\n", (unsigned long long)g_ct_from,
                     (unsigned long long)g_ct_to, path.c_str());
        g_any = true;
    }
    if (const char* s = std::getenv("RR_ORACLE_FN")) {
        const char* sig = std::getenv("RR_ORACLE_SIG");
        std::string a = s, g = sig ? sig : "";
        size_t i = 0, j = 0;
        while (i <= a.size()) {
            size_t k = a.find(',', i);
            if (k == std::string::npos) k = a.size();
            Target t;
            t.ps2 = static_cast<uint32_t>(std::strtoul(a.substr(i, k - i).c_str(), nullptr, 16));
            t.host = rr_fn_resolve(t.ps2);
            if (j < g.size()) {
                size_t m = g.find(',', j);
                if (m == std::string::npos) m = g.size();
                std::sscanf(g.substr(j, m - j).c_str(), "%u:%u", &t.nf, &t.np);
                j = m + 1;
            }
            if (t.host) g_targets.push_back(t);
            else std::fprintf(stderr, "[trace] RR_ORACLE_FN: no native function for %08X\n", t.ps2);
            i = k + 1;
        }
        if (const char* f = std::getenv("RR_ORACLE_FRAMES")) g_or_from = parse_range(f, &g_or_to);
        if (const char* m = std::getenv("RR_ORACLE_MAX")) g_or_max = static_cast<uint32_t>(std::strtoul(m, nullptr, 0));
        if (const char* d = std::getenv("RR_ORACLE_DIR")) g_or_dir = d;
        CreateDirectoryA(g_or_dir.c_str(), nullptr);
        g_before.resize(kSize);
        std::fprintf(stderr, "[trace] oracle: %zu function(s), frames %llu..%llu, max %u -> %s\n", g_targets.size(),
                     (unsigned long long)g_or_from, (unsigned long long)g_or_to, g_or_max, g_or_dir.c_str());
        g_any = !g_targets.empty() || g_any;
    }
}

__attribute__((no_instrument_function)) void write_pages(FILE* f, const uint8_t* cur, const uint8_t* ref) {
    static const uint8_t zero[kPage] = {};
    uint32_t n = 0;
    const long at = std::ftell(f);
    std::fwrite(&n, 4, 1, f);
    for (uint32_t p = 0; p < kSize / kPage; ++p) {
        const uint8_t* pg = cur + size_t(p) * kPage;
        if (std::memcmp(pg, ref ? ref + size_t(p) * kPage : zero, kPage) == 0) continue;
        std::fwrite(&p, 4, 1, f);
        std::fwrite(pg, 1, kPage, f);
        ++n;
    }
    const long end = std::ftell(f);
    std::fseek(f, at, SEEK_SET);
    std::fwrite(&n, 4, 1, f);
    std::fseek(f, end, SEEK_SET);
}

__attribute__((no_instrument_function)) void begin_capture(int ti, void* frame_ptr) {
    Target& t = g_targets[size_t(ti)];
    const uint32_t* args = reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(frame_ptr) + 8);
    std::memset(g_hdr, 0, sizeof g_hdr);
    g_hdr[0] = kMagic3;
    g_hdr[1] = t.ps2;
    for (uint32_t i = 0; i < t.nf && i < 4; ++i) g_hdr[2 + i] = args[i];
    for (uint32_t i = 0; i < t.np && i < 4; ++i) g_hdr[6 + i] = args[t.nf + i];
    g_hdr[10] = static_cast<uint32_t>(g_frame);
    g_hdr[11] = t.nf;
    g_hdr[12] = t.np;
    g_hdr[15] = t.taken;
    std::memcpy(g_before.data(), reinterpret_cast<const void*>(uintptr_t(kBase)), kSize);
    char nm[64];
    std::snprintf(nm, sizeof nm, "/%08X_%05llu_%02u", t.ps2, (unsigned long long)g_frame, t.taken);
    g_path = g_or_dir + nm;
    g_calls = std::fopen((g_path + ".calls").c_str(), "w");
    g_active = ti;
    g_active_depth = g_depth;
    ++t.taken;
}

__attribute__((no_instrument_function)) void end_capture() {
    const uint8_t* now = reinterpret_cast<const uint8_t*>(uintptr_t(kBase));
    if (FILE* f = std::fopen((g_path + ".lcr").c_str(), "wb")) {
        std::fwrite(g_hdr, sizeof g_hdr, 1, f);
        write_pages(f, g_before.data(), nullptr);
        write_pages(f, now, g_before.data());
        std::fclose(f);
    }
    if (g_calls) std::fclose(g_calls);
    g_calls = nullptr;
    g_active = -1;
}

} // namespace

namespace rr_trace {
__attribute__((no_instrument_function)) void set_frame(uint64_t frame) {
    g_frame = frame + 1;   // calls after present N belong to frame N+1 (memdiff convention)
    if (g_ct) std::fflush(g_ct);
    if (g_calls_csv && (frame % 30) == 0) std::fflush(g_calls_csv);
}
} // namespace rr_trace

namespace rr_trace {
// `calls ADDR [NI [NF]]` (tests/rr_scenario.cpp). Needs the instrumented build: returns false otherwise.
__attribute__((no_instrument_function)) bool log_calls(uint32_t ps2, uint32_t ni, uint32_t nf, const std::string& out) {
    CallLog c;
    c.ps2 = ps2;
    c.host = rr_fn_resolve(ps2);
    c.ni = ni;
    c.nf = nf;
    if (!c.host) return false;
    if (!g_calls_csv) {
        g_calls_csv = std::fopen((out + "/calls.csv").c_str(), "w");
        if (g_calls_csv) {
            std::setvbuf(g_calls_csv, nullptr, _IOFBF, 1 << 18);
            std::fprintf(g_calls_csv, "frame,fn,caller,args\n");
        }
    }
    g_calllogs.push_back(c);
    g_any = true;
    return g_instrumented;
}
__attribute__((no_instrument_function)) void stop_calls() {
    g_calllogs.clear();
    if (g_calls_csv) std::fflush(g_calls_csv);
}
} // namespace rr_trace

extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_enter(void* fn, void*) {
    if (!g_init) init();
    g_instrumented = true;
    if (!g_any) return;
#if defined(_WIN32)
    if (GetCurrentThreadId() != g_tid) return;
#endif
    ++g_depth;
    if (g_mxcsr_check) mxcsr_check("enter", fn);
    for (const CallLog& c : g_calllogs) {
        if (c.host != fn || !g_calls_csv) continue;
        const uint8_t* fp = reinterpret_cast<const uint8_t*>(__builtin_frame_address(1));
        const uint32_t* args = reinterpret_cast<const uint32_t*>(fp + 8);
        // caller = host return address (symbolised offline); args: ints a0.. then floats f12.. (as on the PS2 side)
        std::fprintf(g_calls_csv, "%llu,%08X,%08X,", (unsigned long long)g_frame, c.ps2,
                     *reinterpret_cast<const uint32_t*>(fp + 4));
        for (uint32_t i = 0; i < c.ni; ++i) std::fprintf(g_calls_csv, "%s%08X", i ? " " : "", args[c.nf + i]);
        for (uint32_t i = 0; i < c.nf; ++i) std::fprintf(g_calls_csv, " f%08X", args[i]);
        std::fputc('\n', g_calls_csv);
    }
    if (g_ct && g_frame >= g_ct_from && g_frame <= g_ct_to) {
        if (g_ct_frame_written != g_frame) {
            std::fprintf(g_ct, "F %llu\n", (unsigned long long)g_frame);
            g_ct_frame_written = g_frame;
        }
        std::fprintf(g_ct, "%d %08X\n", g_depth, rr_fn_ps2_of(fn));
    }
    if (g_active >= 0) {
        if (g_calls) std::fprintf(g_calls, "%d %08X\n", g_depth - g_active_depth, rr_fn_ps2_of(fn));
        return;
    }
    if (g_targets.empty() || g_frame < g_or_from || g_frame > g_or_to) return;
    for (size_t i = 0; i < g_targets.size(); ++i) {
        if (g_targets[i].host == fn && g_targets[i].taken < g_or_max) {
            begin_capture(static_cast<int>(i), __builtin_frame_address(1));
            break;
        }
    }
}

extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_exit(void* fn, void*) {
    if (!g_any) return;
#if defined(_WIN32)
    if (GetCurrentThreadId() != g_tid) return;
#endif
    if (g_mxcsr_check) mxcsr_check("exit", fn);
    if (g_active >= 0 && g_depth == g_active_depth) end_capture();
    --g_depth;
}
