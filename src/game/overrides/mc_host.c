/* Host memory-card SDK boundary: sceMc* backed by a directory (RR_MC_DIR, default local/memcard0/<slot>).
 * Calls run synchronously; sceMcSync reports the stored result (GetInfo: modelled latency, see below). Pointers are identity-mapped u32. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <direct.h>
#include <windows.h>

/* CRT stat() is a link stub in this build; use Win32 attributes. Returns -1 missing, 0 file, 1 dir. */
static int path_kind(const char *p) {
    DWORD a = GetFileAttributesA(p);
    if (a == INVALID_FILE_ATTRIBUTES) return -1;
    return (a & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
}

#define MC_MAXFD 8
static FILE *g_fd[MC_MAXFD];
static int g_last_cmd = 0, g_last_res = 0, g_pending = 0;
static char g_cwd[256] = "/";

static int g_wait = 0;                  /* sceMcSync(1) polls still answering "running" */
static long long g_due = -1;            /* deterministic clock: frame at which the pending GetInfo completes */
static int *g_out[3]; static int g_outv[3]; /* GetInfo outputs, written at completion */
extern long long rr_clock_det_frame(void);
static int g_other = 0;                 /* a card-I/O command (not GetInfo/Close) ran since the last formatted GetInfo */
static int done(int cmd, int res) { if (cmd != 1 && cmd != 3) g_other = 1; g_wait = 0; g_due = -1; g_out[0] = g_out[1] = g_out[2] = 0; g_last_cmd = cmd; g_last_res = res; g_pending = 1; if (getenv("RR_MC_TRACE")) fprintf(stderr, "[mc] f%lld cmd=%d res=%d\n", rr_clock_det_frame(), cmd, res); return 0; }
static void host_path(int port, int slot, const char *name, char *out, size_t n) {
    const char *base = getenv("RR_MC_DIR");
    char rel[512];
    if (name[0] == '/') snprintf(rel, sizeof rel, "%s", name);
    else snprintf(rel, sizeof rel, "%s/%s", g_cwd, name);
    snprintf(out, n, "%s/card%d%d%s", base ? base : "local/memcard0", port, slot, rel);
    for (char *p = out; *p; ++p) if (*p == '\\') *p = '/';
    size_t l = strlen(out);
    while (l > 1 && out[l - 1] == '/') out[--l] = 0;
}

static void ensure_root(int port, int slot) {
    char p[512];
    host_path(port, slot, "/", p, sizeof p);
    char tmp[512]; snprintf(tmp, sizeof tmp, "%s", p);
    for (char *q = tmp + 1; *q; ++q) if (*q == '/') { *q = 0; _mkdir(tmp); *q = '/'; }
    _mkdir(tmp);
}

static int match(const char *pat, const char *s) {
    if (!*pat) return !*s;
    if (*pat == '*') return match(pat + 1, s) || (*s && match(pat, s + 1));
    if (*s && (*pat == '?' || *pat == *s)) return match(pat + 1, s + 1);
    return 0;
}

int sceMcInit(void) { return 0; }

/* Card model per port (memdiff #63), from `<RR_MC_DIR>/cardP0/.mcinfo` written by tools/parity/mcd_extract.py:
 * "formatted <free_kb>" or "unformatted" (no file: formatted, 7000 KB). Like mcman/libmc as seen on PCSX2:
 * GetInfo answers -1 the first time it sees a formatted card, then 0; an unformatted card answers -2 with
 * type 2, free 0, format 0; the outputs are written when the call completes (sceMcSync), not at the call.
 * Latency in vsyncs (PCSX2 boot watch: issue 1 -> 12, 12 -> 14, then 4 / 1; memcard_poll ran twice in frame 16
 * and the call still ended at 18, so it is IOP time, not polls): formatted first 11 then 4, unformatted first 2
 * then 1, 6 for a formatted card's first GetInfo after another command (PCSX2: the port-0 GetInfo after the
 * boot GetDir and after Open+Read; not after a Close: memdiff #65, the boot rescan GetInfo after the save-header
 * Close takes 4 on PCSX2); other commands complete at the next poll; sceMcSync(0) never waits. Host-timed runs count polls. */
static struct { int loaded, formatted, free_kb, seen; } g_card[2];
static void card_load(int port) {
    if (g_card[port].loaded) return;
    g_card[port].loaded = 1; g_card[port].formatted = 1; g_card[port].free_kb = 7000;
    char p[512]; host_path(port, 0, "/.mcinfo", p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    char kind[32] = ""; int kb = 0;
    if (fscanf(f, "%31s %d", kind, &kb) >= 1) {
        g_card[port].formatted = strcmp(kind, "unformatted") != 0;
        if (g_card[port].formatted && kb > 0) g_card[port].free_kb = kb;
    }
    fclose(f);
}

int sceMcGetInfo(int port, int slot, int *type, int *free_kb, int *format) {
    if (port != 0 && port != 1) return done(1, -1);
    card_load(port);
    int first = !g_card[port].seen, fmt = g_card[port].formatted;
    g_card[port].seen = 1;
    if (fmt) ensure_root(port, slot);
    done(1, fmt ? (first ? -1 : 0) : -2);
    g_out[0] = type; g_out[1] = free_kb; g_out[2] = format;
    g_outv[0] = 2; g_outv[1] = fmt ? g_card[port].free_kb : 0; g_outv[2] = fmt;
    int lat = fmt ? (first ? 11 : g_other ? 6 : 4) : (first ? 2 : 1);
    if (fmt) g_other = 0;
    long long v = rr_clock_det_frame();
    if (v >= 0) g_due = v + lat; else g_wait = lat - 1;
    return 0;
}

int sceMcSync(int mode, int *cmd, int *result) {
    if (!g_pending && !g_last_cmd) return -1;
    if (mode == 1 && g_pending) {
        if (g_due >= 0 && rr_clock_det_frame() < g_due) return 0;
        if (g_wait > 0) { --g_wait; return 0; }
    }
    g_wait = 0; g_due = -1;
    if (g_pending)
        for (int i = 0; i < 3; ++i) if (g_out[i]) { *g_out[i] = g_outv[i]; g_out[i] = 0; }
    if (cmd) *cmd = g_last_cmd;
    if (result) *result = g_last_res;
    g_pending = 0;
    return 1;
}

int sceMcOpen(int port, int slot, void *name, unsigned mode) {
    char p[512]; host_path(port, slot, (const char *)name, p, sizeof p);
    ensure_root(port, slot);
    const char *m = (mode & 0x200) ? ((mode & 0x400) ? "w+b" : "r+b") : ((mode & 2) ? "r+b" : "rb");
    FILE *f = fopen(p, m);
    if (!f && (mode & 0x200)) f = fopen(p, "w+b");
    if (!f) return done(2, -4);
    /* mcman descriptors are 0-based: the first open file is fd 0 (PCSX2, memdiff #62: save fd D_0022B1D0) */
    for (int i = 0; i < MC_MAXFD; ++i) if (!g_fd[i]) { g_fd[i] = f; return done(2, i); }
    fclose(f);
    return done(2, -5);
}

static FILE *fdget(unsigned fd) { return fd < MC_MAXFD ? g_fd[fd] : 0; }

int sceMcClose(unsigned fd) {
    FILE *f = fdget(fd);
    if (!f) return done(3, -3);
    fclose(f); g_fd[fd] = 0;
    return done(3, 0);
}
int sceMcSeek(unsigned fd, unsigned off, unsigned org) {
    FILE *f = fdget(fd);
    if (!f) return done(4, -3);
    fseek(f, (long)(int)off, org == 0 ? SEEK_SET : org == 1 ? SEEK_CUR : SEEK_END);
    return done(4, (int)ftell(f));
}
int sceMcRead(unsigned fd, unsigned buf, unsigned size) {
    FILE *f = fdget(fd);
    if (!f) return done(5, -3);
    return done(5, (int)fread((void *)(uintptr_t)buf, 1, size, f));
}
int sceMcWrite(unsigned fd, unsigned buf, unsigned size) {
    FILE *f = fdget(fd);
    if (!f) return done(6, -3);
    return done(6, (int)fwrite((void *)(uintptr_t)buf, 1, size, f));
}
int sceMcFlush(unsigned fd) {
    FILE *f = fdget(fd);
    if (f) fflush(f);
    return done(10, f ? 0 : -3);
}
int sceMcMkdir(int port, int slot, void *name) {
    char p[512]; host_path(port, slot, (const char *)name, p, sizeof p);
    ensure_root(port, slot);
    if (path_kind(p) >= 0) return done(7, -4);
    return done(7, _mkdir(p) == 0 ? 0 : -2);
}
int sceMcChdir(int port, int slot, void *name, unsigned cur) {
    char p[512]; host_path(port, slot, (const char *)name, p, sizeof p);
    if (path_kind(p) != 1) return done(8, -4);
    if (((const char *)name)[0] == '/') snprintf(g_cwd, sizeof g_cwd, "%s", (const char *)name);
    else if (strcmp((const char *)name, "..") == 0) { char *s = strrchr(g_cwd, '/'); if (s && s != g_cwd) *s = 0; else strcpy(g_cwd, "/"); }
    else if (strcmp((const char *)name, ".") != 0) {
        size_t l = strlen(g_cwd);
        snprintf(g_cwd + l, sizeof g_cwd - l, "%s%s", l > 1 ? "/" : "", (const char *)name);
    }
    if (cur) snprintf((char *)(uintptr_t)cur, 0x400, "%s", g_cwd);
    return done(8, 0);
}
int sceMcDelete(int port, int slot, void *name) {
    char p[512]; host_path(port, slot, (const char *)name, p, sizeof p);
    int k = path_kind(p);
    if (k < 0) return done(11, -4);
    int r = (k == 1) ? _rmdir(p) : remove(p);
    return done(11, r == 0 ? 0 : -6);
}
int sceMcFormat(int port, int slot) { ensure_root(port, slot); return done(12, 0); }
int sceMcUnformat(int port, int slot) { (void)port; (void)slot; return done(13, 0); }
int sceMcSetFileInfo(int port, int slot, void *name, unsigned info, unsigned flags) {
    (void)port; (void)slot; (void)name; (void)info; (void)flags; return done(14, 0);
}
int sceMcRename(int port, int slot, void *from, void *to) {
    char a[512], b[512];
    host_path(port, slot, (const char *)from, a, sizeof a);
    host_path(port, slot, (const char *)to, b, sizeof b);
    return done(15, rename(a, b) == 0 ? 0 : -4);
}
int sceMcGetEntSpace(int port, int slot, void *name) { (void)port; (void)slot; (void)name; return done(16, 500); }

/* sceMcTblGetDir: 64 bytes {create[8], modify[8], u32 size, u16 attr, u16, u32, u8 pda[2], char name[32]}.
 * A directory may carry a `.mcdir` manifest (tools/parity/mcd_extract.py): its entries in card order with the MCFS
 * mode and create/modify sceMcStDateTime, so the listing matches mcman on the real card (memdiff #62: order, dates,
 * attrs). Entries not in the manifest follow in host order with a fixed date; `.mcdir` itself is never listed. */
#define MC_MAN_MAX 64
typedef struct { char name[32]; uint16_t mode; uint8_t cre[8], mod[8]; } McManEnt;

static int hexbytes(const char *h, uint8_t *o, int n) {
    for (int i = 0; i < n; ++i) { unsigned v; if (sscanf(h + 2 * i, "%2x", &v) != 1) return 0; o[i] = (uint8_t)v; }
    return 1;
}

static int load_manifest(const char *dirp, McManEnt *m) {
    char p[800], line[256];
    snprintf(p, sizeof p, "%s/.mcdir", dirp);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    int n = 0;
    while (n < MC_MAN_MAX && fgets(line, sizeof line, f)) {
        char nm[64], cre[32], mod[32]; unsigned mode;
        if (sscanf(line, "%63[^\t]\t%x\t%31s\t%31s", nm, &mode, cre, mod) != 4) continue;
        snprintf(m[n].name, sizeof m[n].name, "%s", nm);
        m[n].mode = (uint16_t)mode;
        if (hexbytes(cre, m[n].cre, 8) && hexbytes(mod, m[n].mod, 8)) ++n;
    }
    fclose(f);
    return n;
}

static void put_ent(uint8_t *o, const char *name, int isdir, uint32_t size, const McManEnt *me) {
    memset(o, 0, 64);
    if (me) { memcpy(o, me->cre, 8); memcpy(o + 8, me->mod, 8); }
    else { o[3] = 12; o[4] = 1; o[5] = 1; o[6] = 0x26; o[7] = 0xD8; memcpy(o + 8, o, 8); } /* 2000-01-01 */
    uint32_t sz = isdir ? 0 : size;
    uint16_t at = me ? me->mode : (isdir ? 0x8427 : 0x8497);
    memcpy(o + 16, &sz, 4); memcpy(o + 20, &at, 2);
    snprintf((char *)o + 32, 32, "%s", name);
}

int sceMcGetDir(int port, int slot, void *name, unsigned mode, unsigned maxent, unsigned table) {
    (void)mode;
    char dirp[512], pat[256];
    const char *n = (const char *)name;
    const char *sl = strrchr(n, '/');
    snprintf(pat, sizeof pat, "%s", sl ? sl + 1 : n);
    if (sl) { char d[256]; snprintf(d, sizeof d, "%.*s", (int)(sl - n) ? (int)(sl - n) : 1, n); host_path(port, slot, d, dirp, sizeof dirp); }
    else host_path(port, slot, ".", dirp, sizeof dirp);
    ensure_root(port, slot);
    static McManEnt man[MC_MAN_MAX];
    int nman = load_manifest(dirp, man);
    uint8_t *t = (uint8_t *)(uintptr_t)table;
    int cnt = 0;
    for (int i = 0; i < nman && cnt < (int)maxent; ++i) {
        if (!match(pat, man[i].name)) continue;
        int isdots = !strcmp(man[i].name, ".") || !strcmp(man[i].name, "..");
        char fp[800]; snprintf(fp, sizeof fp, "%s/%s", dirp, man[i].name);
        int kind = isdots ? 1 : path_kind(fp);
        if (kind < 0) continue; /* deleted since extraction */
        uint32_t sz = 0;
        if (kind == 0) { FILE *f = fopen(fp, "rb"); if (f) { fseek(f, 0, SEEK_END); sz = (uint32_t)ftell(f); fclose(f); } }
        put_ent(t + cnt * 64, man[i].name, kind == 1, sz, &man[i]);
        ++cnt;
    }
    char pat_path[800]; snprintf(pat_path, sizeof pat_path, "%s/*", dirp);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat_path, &fd);
    if (h == INVALID_HANDLE_VALUE) return done(9, cnt ? cnt : -4);
    do {
        if (cnt >= (int)maxent) break;
        if (!strcmp(fd.cFileName, ".mcdir") || !match(pat, fd.cFileName)) continue;
        int listed = 0;
        for (int i = 0; i < nman && !listed; ++i) listed = !strcmp(man[i].name, fd.cFileName);
        if (listed) continue;
        put_ent(t + cnt * 64, fd.cFileName, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, (uint32_t)fd.nFileSizeLow, 0);
        ++cnt;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return done(9, cnt);
}
