// Drives the REAL decomp memcard_* state machine (init/mkdir/open/write/close/read) over the host sceMc backend.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
extern "C" {
int memcard_init(void);
void memcard_poll(void);
signed char memcard_get_status(void);
unsigned memcard_chdir(unsigned, unsigned, unsigned, unsigned);
unsigned memcard_mkdir(unsigned, unsigned, unsigned);
unsigned memcard_open(unsigned, unsigned, unsigned, unsigned, unsigned);
unsigned memcard_write(unsigned, int, unsigned, unsigned *, unsigned);
unsigned memcard_read(unsigned, unsigned, unsigned, unsigned *);
unsigned memcard_close(unsigned);
}
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s st=%d\n", __FILE__, __LINE__, #x, memcard_get_status()); return 1; } } while (0)
static unsigned fd = ~0u; /* mcman fds are 0-based */
static void spin() { for (int i = 0; i < 2000 && (memcard_poll(), memcard_get_status() == 1 || memcard_get_status() == 2); ++i) {} }
int main() {
    _putenv("RR_MC_DIR=build-32/mc_layer_dir");
    CHECK(memcard_init() == 0);
    for (int i = 0; i < 2000; ++i) memcard_poll();
    std::printf("after init status=%d\n", memcard_get_status());
    static char dir[] = "BASCUS-97168RRT";
    memcard_mkdir(0, 0, (unsigned)(uintptr_t)dir); spin();
    std::printf("after mkdir status=%d\n", memcard_get_status());
    CHECK(memcard_get_status() == 4 || memcard_get_status() == 3); /* 3 = dir exists (0x1A) on re-run */
    static char path[] = "BASCUS-97168RRT/save.bin";
    memcard_open(0, 0, (unsigned)(uintptr_t)path, 0x203 | 0x400, (unsigned)(uintptr_t)&fd); spin();
    std::printf("after open status=%d fd=%u\n", memcard_get_status(), fd);
    CHECK(memcard_get_status() == 4 && fd != ~0u);
    alignas(64) static unsigned char w[128]; alignas(64) static unsigned char rd[128]; unsigned wr = 0, rr = 0;
    for (int i = 0; i < 128; ++i) w[i] = (unsigned char)(i * 5 + 1);
    memcard_write(fd, (int)(uintptr_t)w, 128, &wr, 0); spin();
    std::printf("after write status=%d wr=%u\n", memcard_get_status(), wr);
    CHECK(memcard_get_status() == 4);
    memcard_close(fd); spin(); CHECK(memcard_get_status() == 4);
    fd = ~0u; memcard_open(0, 0, (unsigned)(uintptr_t)path, 1, (unsigned)(uintptr_t)&fd); spin(); CHECK(fd != ~0u);
    memcard_read(fd, (int)(uintptr_t)rd, 128, &rr); spin();
    CHECK(memcard_get_status() == 4 && !memcmp(w, rd, 128));
    memcard_close(fd); spin();
    std::puts("memcard_layer OK");
    return 0;
}
