// N1: run the REAL game entry point (game_main -> engine_init -> game_main_loop) natively on the identity arena.
// Not a test: measures how far the real game gets. On exit, fault or watchdog timeout it prints the last stub hit,
// the ranked stub hit counts and the main thread's code addresses (resolve with build-32/syms.txt via
// tools/resolve_addrs.py; the anchor line gives the load base).
// Usage: rr_game                       (RR_DISC_DIR = extracted disc, absolute; RR_GAME_SECONDS = watchdog, default 20;
//                                       RR_STUB_QUIET=1 hides the per-stub first-hit lines)
#include "rr/compat/rr_compat.h"
#include "rr/platform/fs.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <chrono>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

extern "C" int game_main(unsigned argc, unsigned argv);

namespace {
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
    const char* secs_env = std::getenv("RR_GAME_SECONDS");
    const int secs = secs_env ? std::atoi(secs_env) : 20;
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
#endif
    std::fprintf(stderr, "[game] calling game_main(0, 0)\n");
    const int rc = game_main(0, 0);
    std::fprintf(stderr, "[game] game_main returned %d\n", rc);
    rr_stub_dump_ranked(stderr, 40);
    return 0;
}
