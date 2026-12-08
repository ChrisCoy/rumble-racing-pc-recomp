// rr_game control server. Protocol: rr_ctl_server.hpp. Client: tools/sandbox/native_session.py.
#include "rr_ctl_server.hpp"

#include "rr/platform/video.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#endif

extern "C" void* rr_mod_sym(const char* name);

namespace rr_ctl {
namespace {

std::atomic<bool> g_active{false};
std::atomic<uint64_t> g_frame{0};
std::atomic<uint64_t> g_audio_frames{0};

struct PadState {
    std::atomic<bool> held{false};
    std::atomic<uint32_t> mask{0};
    std::atomic<uint32_t> analog{0x80808080u};   // rx | ry << 8 | lx << 16 | ly << 24
};
PadState g_pad[2];

std::mutex g_shot_mu;
std::condition_variable g_shot_cv;
std::string g_shot_path;       // pending request ("" = none)
int g_shot_result = 0;         // 0 pending, 1 ok, -1 failed
uint64_t g_shot_seq = 0;

#ifdef _WIN32
bool readable(uintptr_t a, size_t n) {
    while (n > 0) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        const size_t chunk = (end - a) < n ? (end - a) : n;
        a += chunk;
        n -= chunk;
    }
    return true;
}
bool writable(uintptr_t a, size_t n) {
    while (n > 0) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof(mbi))) return false;
        const DWORD w = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & w)) return false;
        const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        const size_t chunk = (end - a) < n ? (end - a) : n;
        a += chunk;
        n -= chunk;
    }
    return true;
}
#endif

uint32_t parse_hex(const char* s) { return static_cast<uint32_t>(std::strtoul(s, nullptr, 16)); }

std::string handle(const std::string& line) {
    char cmd[16] = {};
    if (std::sscanf(line.c_str(), "%15s", cmd) != 1) return "err empty";
    const char* rest = line.c_str() + std::strlen(cmd);
    while (*rest == ' ') ++rest;
    static const char* kHex = "0123456789abcdef";
    if (!std::strcmp(cmd, "ping")) return "ok";
    if (!std::strcmp(cmd, "r")) {
        char a[32];
        unsigned n = 0;
        if (std::sscanf(rest, "%31s %u", a, &n) != 2 || n == 0 || n > (1u << 20)) return "err usage: r ADDR N";
        const uintptr_t addr = parse_hex(a);
        if (!readable(addr, n)) return "err unreadable";
        std::string out = "ok ";
        out.reserve(3 + n * 2);
        const auto* p = reinterpret_cast<const volatile uint8_t*>(addr);
        for (unsigned i = 0; i < n; ++i) {
            const uint8_t b = p[i];
            out += kHex[b >> 4];
            out += kHex[b & 15];
        }
        return out;
    }
    if (!std::strcmp(cmd, "w")) {
        char a[32];
        int off = 0;
        if (std::sscanf(rest, "%31s %n", a, &off) != 1) return "err usage: w ADDR HEX";
        const char* hex = rest + off;
        const size_t len = std::strlen(hex);
        if (len == 0 || (len & 1)) return "err odd hex";
        const uintptr_t addr = parse_hex(a);
        if (!writable(addr, len / 2)) return "err unwritable";
        auto* p = reinterpret_cast<volatile uint8_t*>(addr);
        for (size_t i = 0; i < len / 2; ++i) {
            char b[3] = {hex[i * 2], hex[i * 2 + 1], 0};
            p[i] = static_cast<uint8_t>(std::strtoul(b, nullptr, 16));
        }
        return "ok";
    }
    if (!std::strcmp(cmd, "pad")) {
        int port = 0;
        char m[32];
        unsigned lx = 128, ly = 128, rx = 128, ry = 128;
        const int k = std::sscanf(rest, "%d %31s %u %u %u %u", &port, m, &lx, &ly, &rx, &ry);
        if (k < 2 || port < 0 || port > 1) return "err usage: pad PORT MASK [LX LY RX RY]";
        g_pad[port].mask = parse_hex(m);
        g_pad[port].analog = (rx & 0xFFu) | ((ry & 0xFFu) << 8) | ((lx & 0xFFu) << 16) | ((ly & 0xFFu) << 24);
        g_pad[port].held = true;
        return "ok";
    }
    if (!std::strcmp(cmd, "sym")) {
        char name[128];
        if (std::sscanf(rest, "%127s", name) != 1) return "err usage: sym NAME";
        void* a = rr_mod_sym(name);
        if (!a) return "err unknown symbol";
        char buf[32];
        std::snprintf(buf, sizeof(buf), "ok %08x", static_cast<unsigned>(reinterpret_cast<uintptr_t>(a)));
        return buf;
    }
    if (!std::strcmp(cmd, "frame")) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "ok %llu %llu", static_cast<unsigned long long>(g_frame.load()),
                      static_cast<unsigned long long>(g_audio_frames.load()));
        return buf;
    }
    if (!std::strcmp(cmd, "shot")) {
        if (!*rest) return "err usage: shot PATH";
        std::unique_lock<std::mutex> lk(g_shot_mu);
        g_shot_path = rest;
        g_shot_result = 0;
        const uint64_t seq = ++g_shot_seq;
        const bool done = g_shot_cv.wait_for(lk, std::chrono::seconds(5), [&] { return g_shot_result != 0 || g_shot_seq != seq; });
        const int r = g_shot_result;
        g_shot_path.clear();
        if (!done) return "err no frame presented";
        return r > 0 ? "ok" : "err save failed";
    }
    if (!std::strcmp(cmd, "quit")) {
        std::fflush(stderr);
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#endif
        std::_Exit(0);
    }
    return "err unknown command";
}

#ifdef _WIN32
void serve(int port) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::fprintf(stderr, "[ctl] WSAStartup failed\n");
        return;
    }
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(static_cast<u_short>(port));
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (ls == INVALID_SOCKET || bind(ls, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0 || listen(ls, 1) != 0) {
        std::fprintf(stderr, "[ctl] cannot listen on 127.0.0.1:%d\n", port);
        return;
    }
    std::fprintf(stderr, "[ctl] listening on 127.0.0.1:%d\n", port);
    for (;;) {
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        const int one = 1;
        setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
        std::string buf;
        char tmp[4096];
        for (;;) {
            const int n = recv(cs, tmp, sizeof(tmp), 0);
            if (n <= 0) break;
            buf.append(tmp, static_cast<size_t>(n));
            size_t nl;
            while ((nl = buf.find('\n')) != std::string::npos) {
                std::string line = buf.substr(0, nl);
                buf.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::string reply = handle(line) + "\n";
                size_t sent = 0;
                while (sent < reply.size()) {
                    const int k = send(cs, reply.data() + sent, static_cast<int>(reply.size() - sent), 0);
                    if (k <= 0) break;
                    sent += static_cast<size_t>(k);
                }
            }
        }
        closesocket(cs);
        // a disconnected client releases its pad (like drive.py's release on exit)
        for (auto& p : g_pad) { p.held = false; p.mask = 0; }
    }
}
#endif

} // namespace

bool start_from_env() {
    const char* e = std::getenv("RR_CTL_PORT");
    if (!e || !*e) return false;
    const int port = std::atoi(e);
    if (port <= 0) return false;
#ifdef _WIN32
    g_active = true;
    std::thread(serve, port).detach();
    return true;
#else
    return false;
#endif
}

bool active() { return g_active.load(); }

uint32_t pad_mask(int port) {
    if (port < 0 || port > 1 || !g_pad[port].held) return 0;
    return g_pad[port].mask.load();
}

bool pad_analog(int port, uint8_t analog_out[4]) {
    if (port < 0 || port > 1 || !g_pad[port].held) return false;
    const uint32_t a = g_pad[port].analog.load();
    analog_out[0] = static_cast<uint8_t>(a);
    analog_out[1] = static_cast<uint8_t>(a >> 8);
    analog_out[2] = static_cast<uint8_t>(a >> 16);
    analog_out[3] = static_cast<uint8_t>(a >> 24);
    return true;
}

void on_present(uint64_t frame, rr::platform::Video* video, uint64_t audio_frames) {
    g_frame = frame;
    g_audio_frames = audio_frames;
    if (!g_active) return;
    std::lock_guard<std::mutex> lk(g_shot_mu);
    if (!g_shot_path.empty() && g_shot_result == 0) {
        g_shot_result = (video && video->save_screenshot(g_shot_path.c_str())) ? 1 : -1;
        g_shot_cv.notify_all();
    }
}

} // namespace rr_ctl
