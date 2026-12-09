#include "rr_scenario.hpp"

#include "rr/platform/video.h"
#include "rr_watch.hpp"

namespace rr_trace {   // tests/rr_trace.cpp (call logs need the instrumented build)
bool log_calls(uint32_t ps2, uint32_t ni, uint32_t nf, const std::string& out);
void stop_calls();
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace rr_scn {
namespace {

enum class Op { Wait, Until, Poke, Log, Dump, Watch, Unwatch, Calls, Uncalls, Press, Hold, Release, Shot, Burst, Mark, End };
enum class Cmp { Eq, Ne, Lt, Gt, Le, Ge };

struct Addr {
    bool deref = false;   // [base]+off : read u32 at base, then add off
    uint32_t base = 0;
    uint32_t off = 0;
};

struct Step {
    Op op = Op::End;
    int line = 0;
    uint64_t n = 0;          // wait frames / press frames / burst count / until timeout
    uint64_t step = 1;       // burst step
    int width = 4;           // until: 1,2,4 bytes
    bool is_signed = false;
    Addr addr;
    Cmp cmp = Cmp::Eq;
    int64_t value = 0;
    uint32_t mask = 0;       // press/hold
    int port = 0;
    std::string name;
};

std::vector<Step> g_steps;
std::map<std::string, std::string> g_defs;
std::string g_out;
FILE* g_timeline = nullptr;
FILE* g_trace = nullptr;
bool g_active = false;
bool g_finished = false;
int g_exit = 0;
size_t g_pc = 0;
uint64_t g_step_start = 0;   // frame the current blocking step started
bool g_step_started = false;
uint32_t g_hold[2] = {0, 0};
uint32_t g_press[2] = {0, 0};
uint64_t g_burst_left = 0, g_burst_next = 0, g_burst_idx = 0, g_burst_step = 1;
std::string g_burst_name;
int g_burst_line = 0;

constexpr uint32_t kGp = 0x001F16F0u;

uint32_t button_mask(const std::string& name) {
    static const std::map<std::string, uint32_t> m = {
        {"up", 0x1000u}, {"right", 0x2000u}, {"down", 0x4000u}, {"left", 0x8000u},
        {"cross", 0x0040u}, {"triangle", 0x0010u}, {"circle", 0x0020u}, {"square", 0x0080u},
        {"start", 0x0800u}, {"select", 0x0100u}, {"l1", 0x0004u}, {"r1", 0x0008u},
        {"l2", 0x0001u}, {"r2", 0x0002u}};
    auto it = m.find(name);
    return it == m.end() ? 0u : it->second;
}

bool parse_buttons(std::string s, uint32_t* mask, int* port) {
    *port = 0;
    if (s.size() > 3 && (s[0] == 'p' || s[0] == 'P') && (s[1] == '1' || s[1] == '2') && s[2] == ':') {
        *port = s[1] == '2' ? 1 : 0;
        s = s.substr(3);
    }
    *mask = 0;
    std::stringstream ss(s);
    std::string tok;
    while (std::getline(ss, tok, '+')) {
        const uint32_t b = button_mask(tok);
        if (!b) return false;
        *mask |= b;
    }
    return *mask != 0;
}

bool parse_u32(const std::string& s, uint32_t* v) {
    char* end = nullptr;
    *v = static_cast<uint32_t>(std::strtoul(s.c_str(), &end, 0));
    return end && *end == 0 && !s.empty();
}

// ADDR := NUM | gp+NUM | [ADDR0]+NUM | [ADDR0]   (ADDR0 = NUM | gp+NUM); names from `define` expand first.
bool parse_addr(std::string s, Addr* a) {
    auto it = g_defs.find(s);
    if (it != g_defs.end()) s = it->second;
    auto simple = [](const std::string& t, uint32_t* v) {
        if (t.rfind("gp+", 0) == 0) {
            uint32_t o;
            if (!parse_u32(t.substr(3), &o)) return false;
            *v = kGp + o;
            return true;
        }
        return parse_u32(t, v);
    };
    if (!s.empty() && s[0] == '[') {
        const size_t close = s.find(']');
        if (close == std::string::npos) return false;
        a->deref = true;
        if (!simple(s.substr(1, close - 1), &a->base)) return false;
        a->off = 0;
        if (close + 1 < s.size()) {
            if (s[close + 1] != '+') return false;
            if (!parse_u32(s.substr(close + 2), &a->off)) return false;
        }
        return true;
    }
    a->deref = false;
    return simple(s, &a->base);
}

bool valid(uint32_t a, uint32_t n) { return a >= 0x00100000u && a + n <= 0x02000000u; }

int64_t read_mem(const Addr& a, int width, bool is_signed, bool* ok) {
    uint32_t addr = a.base;
    *ok = true;
    if (a.deref) {
        if (!valid(addr, 4)) { *ok = false; return 0; }
        addr = *reinterpret_cast<const uint32_t*>(addr) + a.off;
    }
    if (!valid(addr, static_cast<uint32_t>(width))) { *ok = false; return 0; }
    switch (width) {
    case 1: return is_signed ? int64_t(*reinterpret_cast<const int8_t*>(addr)) : int64_t(*reinterpret_cast<const uint8_t*>(addr));
    case 2: return is_signed ? int64_t(*reinterpret_cast<const int16_t*>(addr)) : int64_t(*reinterpret_cast<const uint16_t*>(addr));
    default: return is_signed ? int64_t(*reinterpret_cast<const int32_t*>(addr)) : int64_t(*reinterpret_cast<const uint32_t*>(addr));
    }
}

bool write_mem(const Addr& a, int width, int64_t value) {
    uint32_t addr = a.base;
    if (a.deref) {
        if (!valid(addr, 4)) return false;
        addr = *reinterpret_cast<const uint32_t*>(addr) + a.off;
    }
    if (!valid(addr, static_cast<uint32_t>(width))) return false;
    switch (width) {
    case 1: *reinterpret_cast<uint8_t*>(addr) = static_cast<uint8_t>(value); break;
    case 2: *reinterpret_cast<uint16_t*>(addr) = static_cast<uint16_t>(value); break;
    default: *reinterpret_cast<uint32_t*>(addr) = static_cast<uint32_t>(value); break;
    }
    return true;
}

void fail(int line, const char* why) {
    std::fprintf(stderr, "[scenario] line %d: %s\n", line, why);
    g_exit = 2;
}

bool parse_file(const char* path) {
    FILE* f = std::fopen(path, "r");
    if (!f) { std::fprintf(stderr, "[scenario] cannot open %s\n", path); return false; }
    char buf[512];
    int line = 0;
    bool ok = true;
    while (std::fgets(buf, sizeof buf, f)) {
        ++line;
        std::string s(buf);
        const size_t hash = s.find('#');
        if (hash != std::string::npos) s.resize(hash);
        std::stringstream ss(s);
        std::vector<std::string> t;
        for (std::string w; ss >> w;) t.push_back(w);
        if (t.empty()) continue;
        Step st;
        st.line = line;
        const std::string& op = t[0];
        auto num = [&](size_t i, uint64_t* v) {
            if (i >= t.size()) return false;
            char* end = nullptr;
            *v = std::strtoull(t[i].c_str(), &end, 0);
            return end && *end == 0;
        };
        bool good = true;
        if (op == "define" && t.size() == 3) { g_defs[t[1]] = t[2]; continue; }
        else if (op == "wait") { st.op = Op::Wait; good = num(1, &st.n); }
        else if (op == "until" && (t.size() == 5 || t.size() == 7)) {
            // until TYPE ADDR OP VALUE [timeout N]
            st.op = Op::Until;
            const std::string& ty = t[1];
            st.is_signed = ty[0] == 's';
            st.width = ty == "u8" || ty == "s8" ? 1 : ty == "u16" || ty == "s16" ? 2 : 4;
            good = (ty == "u8" || ty == "s8" || ty == "u16" || ty == "s16" || ty == "u32" || ty == "s32") &&
                   parse_addr(t[2], &st.addr);
            const std::string& c = t[3];
            st.cmp = c == "==" ? Cmp::Eq : c == "!=" ? Cmp::Ne : c == "<" ? Cmp::Lt : c == ">" ? Cmp::Gt
                   : c == "<=" ? Cmp::Le : Cmp::Ge;
            good = good && (c == "==" || c == "!=" || c == "<" || c == ">" || c == "<=" || c == ">=");
            st.value = std::strtoll(t[4].c_str(), nullptr, 0);
            st.n = 3600;
            if (t.size() == 7) good = good && t[5] == "timeout" && num(6, &st.n);
        }
        else if (op == "poke" && t.size() == 4) {
            // poke TYPE ADDR VALUE
            st.op = Op::Poke;
            const std::string& ty = t[1];
            st.width = ty == "u8" ? 1 : ty == "u16" ? 2 : 4;
            good = (ty == "u8" || ty == "u16" || ty == "u32") && parse_addr(t[2], &st.addr);
            st.value = static_cast<int64_t>(std::strtoull(t[3].c_str(), nullptr, 0));
        }
        else if (op == "log" && t.size() == 3) {
            // log TYPE ADDR : timeline event with the hex value
            st.op = Op::Log;
            const std::string& ty = t[1];
            st.width = ty == "u8" ? 1 : ty == "u16" ? 2 : 4;
            st.name = t[2];
            good = (ty == "u8" || ty == "u16" || ty == "u32") && parse_addr(t[2], &st.addr);
        }
        else if (op == "dump" && (t.size() == 2 || t.size() == 4)) {
            // dump NAME [ADDR LEN] : raw RAM snapshot for tools/memdiff (default: all EE RAM above the kernel)
            st.op = Op::Dump;
            st.name = t[1];
            st.addr.base = 0x00100000u;
            st.n = 0x01F00000u;
            if (t.size() == 4) good = parse_u32(t[2], &st.addr.base) && num(3, &st.n);
            good = good && st.n > 0 && valid(st.addr.base, static_cast<uint32_t>(st.n));
        }
        else if (op == "watch" && (t.size() == 3 || t.size() == 4)) {
            // watch NAME ADDR [LEN] : log every write to the word (tests/rr_watch.cpp; PS2 side: write memcheck)
            st.op = Op::Watch;
            st.name = t[1];
            st.width = 4;
            uint64_t w = 4;
            good = parse_addr(t[2], &st.addr) && (t.size() == 3 || num(3, &w)) && (w == 1 || w == 2 || w == 4);
            st.width = static_cast<int>(w);
        }
        else if (op == "unwatch" && t.size() == 1) { st.op = Op::Unwatch; }
        else if (op == "calls" && t.size() >= 2 && t.size() <= 4) {
            // calls ADDR [NI [NF]] : log every call of the function at PS2 address ADDR (caller + arguments)
            st.op = Op::Calls;
            uint64_t ni = 4, nf = 0;
            good = parse_u32(t[1], &st.addr.base) && (t.size() < 3 || num(2, &ni)) && (t.size() < 4 || num(3, &nf));
            st.n = ni;
            st.step = nf;
        }
        else if (op == "uncalls" && t.size() == 1) { st.op = Op::Uncalls; }
        else if (op == "press" && t.size() >= 2) {
            st.op = Op::Press; st.n = 6;
            good = parse_buttons(t[1], &st.mask, &st.port) && (t.size() == 2 || num(2, &st.n));
        }
        else if (op == "hold" && t.size() == 2) { st.op = Op::Hold; good = parse_buttons(t[1], &st.mask, &st.port); }
        else if (op == "release") { st.op = Op::Release; st.port = t.size() > 1 && t[1] == "p2" ? 1 : 0; }
        else if (op == "shot" && t.size() == 2) { st.op = Op::Shot; st.name = t[1]; }
        else if (op == "burst" && t.size() >= 3) {
            st.op = Op::Burst; st.name = t[1];
            good = num(2, &st.n) && (t.size() == 3 || num(3, &st.step)) && st.step > 0;
        }
        else if (op == "mark" && t.size() == 2) { st.op = Op::Mark; st.name = t[1]; }
        else if (op == "end") { st.op = Op::End; }
        else good = false;
        if (!good) { fail(line, ("bad command: " + s).c_str()); ok = false; continue; }
        g_steps.push_back(st);
    }
    std::fclose(f);
    if (g_steps.empty() || g_steps.back().op != Op::End) { Step e; e.op = Op::End; e.line = line + 1; g_steps.push_back(e); }
    return ok;
}

void timeline(uint64_t frame, const char* ev, const std::string& name, uint64_t audio_frames, int line) {
    if (!g_timeline) return;
    std::fprintf(g_timeline, "%llu,%d,%s,%s,%llu\n", static_cast<unsigned long long>(frame), line, ev, name.c_str(),
                 static_cast<unsigned long long>(audio_frames));
    std::fflush(g_timeline);
}

void save_dump(const Step& st, uint64_t frame, uint64_t audio_frames) {
    std::error_code ec;
    std::filesystem::create_directories(g_out + "/dumps", ec);
    const std::string base = g_out + "/dumps/" + st.name;
    bool ok = false;
    if (FILE* f = std::fopen((base + ".bin").c_str(), "wb")) {
        ok = std::fwrite(reinterpret_cast<const void*>(uintptr_t(st.addr.base)), 1, st.n, f) == st.n;
        std::fclose(f);
    }
    if (FILE* f = std::fopen((base + ".json").c_str(), "w")) {
        std::fprintf(f, "{\"side\": \"native\", \"frame\": %llu, \"line\": %d, \"base\": %u, \"size\": %llu}\n",
                     static_cast<unsigned long long>(frame), st.line, st.addr.base, static_cast<unsigned long long>(st.n));
        std::fclose(f);
    }
    char nm[96];
    std::snprintf(nm, sizeof nm, "%s:%08x:%llx", st.name.c_str(), st.addr.base, static_cast<unsigned long long>(st.n));
    timeline(frame, ok ? "dump" : "dump_failed", nm, audio_frames, st.line);
}

void save_shot(rr::platform::Video* video, const std::string& name, uint64_t frame, uint64_t audio_frames, int line) {
    const std::string path = g_out + "/shots/" + name + ".png";
    const bool ok = video && video->save_screenshot(path.c_str());
    timeline(frame, ok ? "shot" : "shot_failed", name, audio_frames, line);
}

} // namespace

bool load_from_env() {
    const char* scn = std::getenv("RR_SCENARIO");
    if (!scn || !*scn) return false;
    const char* out = std::getenv("RR_PARITY_OUT");
    g_out = out && *out ? out : "local/parity/native";
    std::error_code ec;
    std::filesystem::create_directories(g_out + "/shots", ec);
    g_timeline = std::fopen((g_out + "/timeline.csv").c_str(), "w");
    g_trace = std::fopen((g_out + "/trace.csv").c_str(), "w");
    if (g_timeline) std::fprintf(g_timeline, "frame,line,event,name,audio_frames\n");
    if (g_trace) std::fprintf(g_trace, "frame,line,screen,state_af4,pad\n");
    g_active = true;
    if (!parse_file(scn)) {
        g_finished = true;
        return true;
    }
    std::fprintf(stderr, "[scenario] %s: %zu steps -> %s\n", scn, g_steps.size(), g_out.c_str());
    return true;
}

bool active() { return g_active; }
bool finished() { return g_finished; }
int exit_code() { return g_exit; }
uint32_t pad_mask(int port) { return g_active ? (g_hold[port & 1] | g_press[port & 1]) : 0u; }

void tick(uint64_t frame, rr::platform::Video* video, uint64_t audio_frames) {
    if (!g_active || g_finished) return;
    rr_watch::set_frame(frame);
    for (int guard = 0; guard < 256 && g_pc < g_steps.size(); ++guard) {
        Step& st = g_steps[g_pc];
        if (!g_step_started) { g_step_start = frame; g_step_started = true; }
        bool done = true;
        switch (st.op) {
        case Op::Wait: done = frame - g_step_start >= st.n; break;
        case Op::Until: {
            bool ok = false;
            const int64_t v = read_mem(st.addr, st.width, st.is_signed, &ok);
            switch (st.cmp) {
            case Cmp::Eq: done = ok && v == st.value; break;
            case Cmp::Ne: done = ok && v != st.value; break;
            case Cmp::Lt: done = ok && v < st.value; break;
            case Cmp::Gt: done = ok && v > st.value; break;
            case Cmp::Le: done = ok && v <= st.value; break;
            case Cmp::Ge: done = ok && v >= st.value; break;
            }
            if (done) timeline(frame, "until", "", audio_frames, st.line);
            else if (frame - g_step_start >= st.n) {
                timeline(frame, "timeout", "", audio_frames, st.line);
                fail(st.line, "until timed out");
                g_finished = true;
                return;
            }
            break;
        }
        case Op::Poke:
            timeline(frame, write_mem(st.addr, st.width, st.value) ? "poke" : "poke_failed", "", audio_frames, st.line);
            break;
        case Op::Log: {
            bool ok = false;
            const int64_t v = read_mem(st.addr, st.width, false, &ok);
            char buf[32];
            if (ok) std::snprintf(buf, sizeof buf, "=%0*llx", st.width * 2, static_cast<unsigned long long>(v));
            else std::snprintf(buf, sizeof buf, "=NA");
            timeline(frame, "log", st.name + buf, audio_frames, st.line);
            break;
        }
        case Op::Dump: save_dump(st, frame, audio_frames); break;
        case Op::Watch: {
            uint32_t addr = st.addr.base;
            if (st.addr.deref) addr = valid(addr, 4) ? *reinterpret_cast<const uint32_t*>(uintptr_t(addr)) + st.addr.off : 0;
            char nm[96];
            std::snprintf(nm, sizeof nm, "%s:%08x:%d", st.name.c_str(), addr, st.width);
            const bool ok = rr_watch::add(st.name, addr, static_cast<uint32_t>(st.width), g_out);
            timeline(frame, ok ? "watch" : "watch_failed", nm, audio_frames, st.line);
            break;
        }
        case Op::Unwatch: rr_watch::clear(); timeline(frame, "unwatch", "", audio_frames, st.line); break;
        case Op::Calls: {
            const bool ok = rr_trace::log_calls(st.addr.base, static_cast<uint32_t>(st.n), static_cast<uint32_t>(st.step), g_out);
            if (!ok) std::fprintf(stderr, "[scenario] calls %08x: needs the instrumented build (build-32-trace)\n", st.addr.base);
            char nm[32];
            std::snprintf(nm, sizeof nm, "%08x", st.addr.base);
            timeline(frame, ok ? "calls" : "calls_failed", nm, audio_frames, st.line);
            break;
        }
        case Op::Uncalls: rr_trace::stop_calls(); timeline(frame, "uncalls", "", audio_frames, st.line); break;
        case Op::Press:
            g_press[st.port] = st.mask;
            done = frame - g_step_start >= st.n;
            if (done) g_press[st.port] = 0;
            break;
        case Op::Hold: g_hold[st.port] = st.mask; break;
        case Op::Release: g_hold[st.port] = 0; break;
        case Op::Shot: save_shot(video, st.name, frame, audio_frames, st.line); break;
        case Op::Burst:
            // frame-by-frame sequence that runs alongside the following steps
            g_burst_left = st.n; g_burst_idx = 0; g_burst_next = frame; g_burst_step = st.step;
            g_burst_name = st.name; g_burst_line = st.line;
            timeline(frame, "burst", st.name, audio_frames, st.line);
            break;
        case Op::Mark: timeline(frame, "mark", st.name, audio_frames, st.line); break;
        case Op::End:
            if (g_burst_left) { done = false; break; }   // let a running burst finish
            rr_watch::clear();
            rr_trace::stop_calls();
            timeline(frame, "end", "", audio_frames, st.line);
            g_finished = true;
            break;
        }
        if (!done || g_finished) break;
        ++g_pc;
        g_step_started = false;
        if (st.op == Op::Wait || st.op == Op::Until || st.op == Op::Press) break; // blocking steps end the frame
    }
    if (g_burst_left && frame >= g_burst_next) {
        char nm[32];
        std::snprintf(nm, sizeof nm, "_%03llu", static_cast<unsigned long long>(g_burst_idx));
        save_shot(video, g_burst_name + nm, frame, audio_frames, g_burst_line);
        ++g_burst_idx;
        --g_burst_left;
        g_burst_next = frame + g_burst_step;
    }
    if (g_trace) {
        bool ok = false;
        Addr scr; scr.deref = true; scr.base = kGp + 0x120Cu; scr.off = 0;
        const int64_t screen = read_mem(scr, 2, true, &ok);
        Addr st; st.base = kGp + 0xAF4u;
        bool ok2 = false;
        const int64_t af4 = read_mem(st, 1, false, &ok2);
        const int32_t simdt = *reinterpret_cast<const int32_t*>(static_cast<uintptr_t>(kGp + 0xBC4u));
        std::fprintf(g_trace, "%llu,%d,%lld,%lld,0x%04x,%d\n", static_cast<unsigned long long>(frame),
                     g_pc < g_steps.size() ? g_steps[g_pc].line : -1, static_cast<long long>(ok ? screen : -1),
                     static_cast<long long>(ok2 ? af4 : -1), pad_mask(0), simdt);
        std::fflush(g_trace);
    }
}

} // namespace rr_scn
