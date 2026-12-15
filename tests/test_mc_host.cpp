// SDK-boundary test for the host memory card backend (src/game/overrides/mc_host.c).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
extern "C" {
int sceMcGetInfo(int, int, int *, int *, int *);
int sceMcSync(int, int *, int *);
int sceMcOpen(int, int, void *, unsigned);
int sceMcClose(unsigned);
int sceMcRead(unsigned, unsigned, unsigned);
int sceMcWrite(unsigned, unsigned, unsigned);
int sceMcMkdir(int, int, void *);
int sceMcChdir(int, int, void *, unsigned);
int sceMcDelete(int, int, void *);
}
static int res() { int c = 0, r = 0; sceMcSync(0, &c, &r); return r; }
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
int main() {
    _putenv("RR_MC_DIR=build-32/mc_test_dir");
    int t = 0, f = 0, fmt = 0;
    // new formatted card: -1 first, 0 after; outputs land at completion; sceMcSync(1) polls the latency
    CHECK(sceMcGetInfo(0, 0, &t, &f, &fmt) == 0 && fmt == 0 && res() == -1 && fmt == 1 && f == 7000);
    { int c = 0, r = 1, polls = 1; CHECK(sceMcGetInfo(0, 0, &t, &f, &fmt) == 0);
      while (sceMcSync(1, &c, &r) == 0) ++polls; CHECK(polls == 4 && r == 0 && c == 1); }
    char dir[] = "BASCUS-97168RR";
    sceMcMkdir(0, 0, dir); int r = res(); CHECK(r == 0 || r == -4);
    sceMcChdir(0, 0, dir, 0); CHECK(res() == 0);
    char fn[] = "save.bin"; unsigned char w[64], rd[64] = {0};
    for (int i = 0; i < 64; ++i) w[i] = (unsigned char)(i * 7);
    int fd = (sceMcOpen(0, 0, fn, 0x203 | 0x400), res()); CHECK(fd >= 0);
    sceMcWrite(fd, (unsigned)(uintptr_t)w, 64); CHECK(res() == 64);
    sceMcClose(fd); CHECK(res() == 0);
    fd = (sceMcOpen(0, 0, fn, 1), res()); CHECK(fd >= 0);
    sceMcRead(fd, (unsigned)(uintptr_t)rd, 64); CHECK(res() == 64 && !memcmp(w, rd, 64));
    sceMcClose(fd);
    sceMcDelete(0, 0, fn); CHECK(res() == 0);
    sceMcOpen(0, 0, fn, 1); CHECK(res() < 0);
    std::puts("mc_host OK");
    return 0;
}
