/* Host memory-card SDK boundary: sceMc* backed by a directory (RR_MC_DIR, default local/memcard0/<slot>).
 * Calls complete immediately; sceMcSync reports the stored result. Pointers are identity-mapped u32. */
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

static int done(int cmd, int res) { g_last_cmd = cmd; g_last_res = res; g_pending = 1; if (getenv("RR_MC_TRACE")) fprintf(stderr, "[mc] cmd=%d res=%d\n", cmd, res); return 0; }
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

int sceMcGetInfo(int port, int slot, int *type, int *free_kb, int *format) {
    (void)slot;
    if (port != 0 && port != 1) return done(1, -1);
    if (type) *type = 2;
    if (free_kb) *free_kb = 7000;
    if (format) *format = 1;
    ensure_root(port, slot);
    return done(1, 0);
}

int sceMcSync(int mode, int *cmd, int *result) {
    if (!g_pending && !g_last_cmd) return -1;
    if (cmd) *cmd = g_last_cmd;
    if (result) *result = g_last_res;
    (void)mode;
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
    for (int i = 0; i < MC_MAXFD; ++i) if (!g_fd[i]) { g_fd[i] = f; return done(2, i + 1); }
    fclose(f);
    return done(2, -5);
}

static FILE *fdget(unsigned fd) { return (fd >= 1 && fd <= MC_MAXFD) ? g_fd[fd - 1] : 0; }

int sceMcClose(unsigned fd) {
    FILE *f = fdget(fd);
    if (!f) return done(3, -3);
    fclose(f); g_fd[fd - 1] = 0;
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

/* sceMcTblGetDir: 64 bytes {create[8], modify[8], u32 size, u16 attr, u16, u32, u8 pda[2], char name[32]} */
int sceMcGetDir(int port, int slot, void *name, unsigned mode, unsigned maxent, unsigned table) {
    (void)mode;
    char dirp[512], pat[256];
    const char *n = (const char *)name;
    const char *sl = strrchr(n, '/');
    snprintf(pat, sizeof pat, "%s", sl ? sl + 1 : n);
    if (sl) { char d[256]; snprintf(d, sizeof d, "%.*s", (int)(sl - n) ? (int)(sl - n) : 1, n); host_path(port, slot, d, dirp, sizeof dirp); }
    else host_path(port, slot, ".", dirp, sizeof dirp);
    ensure_root(port, slot);
    char pat_path[800]; snprintf(pat_path, sizeof pat_path, "%s/*", dirp);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat_path, &fd);
    if (h == INVALID_HANDLE_VALUE) return done(9, -4);
    uint8_t *t = (uint8_t *)(uintptr_t)table;
    int cnt = 0;
    do {
        if (cnt >= (int)maxent) break;
        if (!match(pat, fd.cFileName)) continue;
        int isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        uint8_t *o = t + cnt * 64;
        memset(o, 0, 64);
        o[1] = 0; o[2] = 0; o[3] = 12; o[4] = 1; o[5] = 1; o[6] = 0x26; o[7] = 0xD8; /* 2000-01-01 */
        memcpy(o + 8, o, 8);
        uint32_t sz = isdir ? 0 : (uint32_t)fd.nFileSizeLow;
        uint16_t at = isdir ? 0x8427 : 0x8497;
        memcpy(o + 16, &sz, 4); memcpy(o + 20, &at, 2);
        snprintf((char *)o + 32, 32, "%s", fd.cFileName);
        ++cnt;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return done(9, cnt);
}
