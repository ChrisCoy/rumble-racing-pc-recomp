#include "rr_watch.hpp"

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace rr_watch {
namespace {

struct Slot {
    bool on = false;
    uint32_t addr = 0, len = 0;
    std::string name;
};

Slot g_slot[4];
FILE* g_log = nullptr;
volatile uint64_t g_frame = 0;
uint64_t g_hits = 0;
constexpr uint64_t kMaxHits = 200000;

#if defined(_WIN32) && !defined(_WIN64)
DWORD g_game_tid = 0;
HANDLE g_game_thread = nullptr;
bool g_veh = false;

LONG WINAPI watch_handler(EXCEPTION_POINTERS* ep) {
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = ep->ContextRecord;
    const DWORD dr6 = c->Dr6;
    if (!(dr6 & 0xFu)) return EXCEPTION_CONTINUE_SEARCH;
    if (g_log && g_hits < kMaxHits) {
        for (int i = 0; i < 4; ++i) {
            if (!(dr6 & (1u << i)) || !g_slot[i].on) continue;
            const Slot& s = g_slot[i];
            uint32_t v = 0;
            std::memcpy(&v, reinterpret_cast<const void*>(uintptr_t(s.addr)), s.len);
            // frame,name,addr,value,pc,callers (return addresses up the EBP chain; legacy code keeps frame pointers)
            std::fprintf(g_log, "%llu,%s,%08X,%0*X,%08lX,", static_cast<unsigned long long>(g_frame), s.name.c_str(),
                         s.addr, int(s.len * 2), v, static_cast<unsigned long>(c->Eip));
            uint32_t bp = c->Ebp;
            for (int k = 0; k < 12; ++k) {
                if (bp < 0x00010000u || (bp & 3u)) break;
                MEMORY_BASIC_INFORMATION mbi;
                if (!VirtualQuery(reinterpret_cast<void*>(uintptr_t(bp)), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT)
                    break;
                const uint32_t* f = reinterpret_cast<const uint32_t*>(uintptr_t(bp));
                std::fprintf(g_log, "%s%08X", k ? " " : "", f[1]);
                if (f[0] <= bp) break;
                bp = f[0];
            }
            std::fputc('\n', g_log);
            ++g_hits;
        }
    }
    c->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

// Debug registers of a running thread can only be set from another thread: suspend, edit, resume.
DWORD WINAPI apply_thread(LPVOID) {
    if (SuspendThread(g_game_thread) == DWORD(-1)) return 1;
    CONTEXT c{};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(g_game_thread, &c)) {
        DWORD dr7 = 0;
        DWORD* drs[4] = {&c.Dr0, &c.Dr1, &c.Dr2, &c.Dr3};
        for (int i = 0; i < 4; ++i) {
            if (!g_slot[i].on) { *drs[i] = 0; continue; }
            *drs[i] = g_slot[i].addr;
            const DWORD lenbits = g_slot[i].len == 1 ? 0u : g_slot[i].len == 2 ? 1u : 3u;
            dr7 |= 1u << (2 * i);                                   // local enable
            dr7 |= (1u /* write */ | (lenbits << 2)) << (16 + 4 * i);
        }
        c.Dr7 = dr7;
        c.Dr6 = 0;
        SetThreadContext(g_game_thread, &c);
    }
    ResumeThread(g_game_thread);
    return 0;
}

void apply() {
    if (!g_game_thread)
        g_game_thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE,
                                   GetCurrentThreadId());
    if (!g_veh) {
        AddVectoredExceptionHandler(1, watch_handler);   // registered after rr_game's fault handler -> runs first
        g_veh = true;
    }
    HANDLE h = CreateThread(nullptr, 0, apply_thread, nullptr, 0, nullptr);
    if (h) {
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
}
#else
void apply() {}
#endif

} // namespace

bool add(const std::string& name, uint32_t addr, uint32_t len, const std::string& out_dir) {
    if (!(len == 1 || len == 2 || len == 4) || (addr & (len - 1)) || addr < 0x00100000u || addr >= 0x02000000u)
        return false;
    int k = -1;
    for (int i = 0; i < 4; ++i)
        if (!g_slot[i].on) { k = i; break; }
    if (k < 0) return false;
    if (!g_log) {
        g_log = std::fopen((out_dir + "/watch.csv").c_str(), "w");
        if (g_log) {
            std::setvbuf(g_log, nullptr, _IOFBF, 1 << 16);
            std::fprintf(g_log, "frame,name,addr,value,pc,callers\n");
        }
    }
    g_slot[k].on = true;
    g_slot[k].addr = addr;
    g_slot[k].len = len;
    g_slot[k].name = name;
    apply();
    return true;
}

void clear() {
    for (auto& s : g_slot) s.on = false;
    apply();
    if (g_log) std::fflush(g_log);
}

void set_frame(uint64_t frame) {
    g_frame = frame + 1;
    if (g_log && (frame % 60) == 0) std::fflush(g_log);
}

} // namespace rr_watch
