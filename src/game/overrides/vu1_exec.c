#include <stdio.h>
#include <stdlib.h>
/* Functional VU1 interpreter (no pipeline timing): runs rr_vu1_micro on rr_vu1_data. Opcode decode ported from
 * ps2-decomp/ps2tr/vu0.py. MSCAL/MSCNT enter through rr_vu1_run(); XGKICK calls rr_gif_xgkick() (gs_ot_kick.c). */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

extern uint32_t rr_vu1_micro[4096], rr_vu1_data[4096], rr_vu1_top;
extern void rr_gif_xgkick(const uint32_t *p);
unsigned long long rr_vu1_insns, rr_vu1_xgkicks, rr_vu1_unsup, rr_vu1_runaway, rr_vu1_unsup_op[256];

typedef union { uint32_t u; float f; int32_t s; } W;
static uint32_t vf[32][4], vi[16], acc[4], qreg = 0x3F800000, ireg, preg, rreg = 0x3F800000;
static uint32_t macf, stat, clipf, saved_pc, itop;
static int vu_init, dbg_runs;

static float fl(uint32_t b) { W w; w.u = b; return w.f; }
static uint32_t bits(float f) { W w; w.f = f; return w.u; }
/* PS2 FP: flush denormals, clamp inf/nan to +-FLT_MAX. */
static uint32_t cvt(float f, int *ovf, int *udf) {
    uint32_t b = bits(f); uint32_t e = b & 0x7F800000;
    if (e == 0x7F800000) { *ovf = 1; return (b & 0x80000000) | 0x7F7FFFFF; }
    if (e == 0) { if (b & 0x7FFFFF) *udf = 1; return b & 0x80000000; }
    return b;
}
static uint32_t in(uint32_t b) { return (b & 0x7F800000) ? b : (b & 0x80000000); }
#define F(b) fl(in(b))

static void setmac(const uint32_t *v, const int *ov, const int *ud, int dest, int clear) {
    uint32_t m = clear ? 0 : macf;
    for (int i = 0; i < 4; i++) {
        int sh = 3 - i;
        if (!(dest & (8 >> i))) continue;
        m &= ~(0x1111u << sh);
        if (v[i] & 0x80000000) m |= 0x10u << sh;
        if (ud[i]) m |= 0x101u << sh; else if (ov[i]) m |= 0x1000u << sh; else if (!(v[i] & 0x7FFFFFFF)) m |= 1u << sh;
    }
    macf = m & 0xFFFF;
    uint32_t s = 0;
    if (m & 0x000F) s |= 1; if (m & 0x00F0) s |= 2; if (m & 0x0F00) s |= 4; if (m & 0xF000) s |= 8;
    stat = (stat & 0xFC0) | s | (s << 6);
}
static int32_t ftoi(uint32_t b, int sc) {
    float v = F(b); if (sc) v *= (float)(1 << sc);
    if ((bits(v) & 0x7F800000) >= 0x4F000000) return (bits(v) & 0x80000000) ? INT32_MIN : INT32_MAX;
    return (int32_t)v;
}
static uint32_t itof(int32_t v, int sc) { float f = (float)v; if (sc) f /= (float)(1 << sc); int o = 0, u = 0; return cvt(f, &o, &u); }

static uint32_t *dmem(uint32_t qw) { return &rr_vu1_data[(qw & 0x3FF) * 4]; }
static void vset(int r, int dest, const uint32_t *v) { if (!r) return; for (int i = 0; i < 4; i++) if (dest & (8 >> i)) vf[r][i] = v[i]; }

static uint32_t fpmax(uint32_t a, uint32_t b) { int32_t x = a & 0x80000000 ? -(int32_t)(a & 0x7FFFFFFF) : (int32_t)a, y = b & 0x80000000 ? -(int32_t)(b & 0x7FFFFFFF) : (int32_t)b; return x > y ? a : b; }
static uint32_t fpmin(uint32_t a, uint32_t b) { int32_t x = a & 0x80000000 ? -(int32_t)(a & 0x7FFFFFFF) : (int32_t)a, y = b & 0x80000000 ? -(int32_t)(b & 0x7FFFFFFF) : (int32_t)b; return x < y ? a : b; }

/* Upper op; results returned via out (applied by caller after the lower half). Returns 0 = nothing, 1 = vf dest fd,
 * 2 = acc, 3 = vf dest ft(no flags) , 4 = clip. */
typedef struct { int kind, reg, dest; uint32_t v[4]; } Up;
static void upper(uint32_t ins, Up *o) {
    int fn = ins & 63, dest = (ins >> 21) & 15, ft = (ins >> 16) & 31, fs = (ins >> 11) & 31, fd = (ins >> 6) & 31;
    const uint32_t *S = vf[fs], *T = vf[ft];
    uint32_t r[4]; int ov[4] = {0}, ud[4] = {0}; int toacc = 0, flags = 1, d = dest, clear = 1;
    o->kind = 0; o->reg = fd; o->dest = dest;
    float A[4], Sf[4], Tf[4];
    for (int i = 0; i < 4; i++) { A[i] = F(acc[i]); Sf[i] = F(S[i]); Tf[i] = F(T[i]); }
    float If = F(ireg), Qf = F(qreg);
    float res[4];
    int op2 = 0;
    if (fn < 0x3C) {
        int bc = fn & 3;
        if (fn < 0x1C) {
            int g = fn >> 2;
            if (g == 4 || g == 5) { for (int i = 0; i < 4; i++) r[i] = g == 4 ? fpmax(S[i], T[bc]) : fpmin(S[i], T[bc]); o->kind = 1; memcpy(o->v, r, 16); return; }
            float t = Tf[bc];
            for (int i = 0; i < 4; i++) res[i] = g == 0 ? Sf[i] + t : g == 1 ? Sf[i] - t : g == 2 ? A[i] + Sf[i] * t : g == 3 ? A[i] - Sf[i] * t : Sf[i] * t;
        } else if (fn == 0x1D || fn == 0x1F || fn == 0x2B || fn == 0x2F) {
            for (int i = 0; i < 4; i++) { uint32_t b = fn == 0x1D || fn == 0x1F ? ireg : T[i]; r[i] = (fn & 4) || fn == 0x1F ? fpmin(S[i], b) : fpmax(S[i], b); }
            if (fn == 0x1D) for (int i = 0; i < 4; i++) r[i] = fpmax(S[i], ireg);
            if (fn == 0x2B) for (int i = 0; i < 4; i++) r[i] = fpmax(S[i], T[i]);
            if (fn == 0x2F) for (int i = 0; i < 4; i++) r[i] = fpmin(S[i], T[i]);
            o->kind = 1; memcpy(o->v, r, 16); return;
        } else if (fn == 0x2E) {
            res[0] = A[0] - Sf[1] * Tf[2]; res[1] = A[1] - Sf[2] * Tf[0]; res[2] = A[2] - Sf[0] * Tf[1]; res[3] = 0; d = 0xE; clear = 0;
        } else {
            for (int i = 0; i < 4; i++) switch (fn) {
                case 0x1C: res[i] = Sf[i] * Qf; break;           case 0x1E: res[i] = Sf[i] * If; break;
                case 0x20: res[i] = Sf[i] + Qf; break;           case 0x21: res[i] = A[i] + Sf[i] * Qf; break;
                case 0x22: res[i] = Sf[i] + If; break;           case 0x23: res[i] = A[i] + Sf[i] * If; break;
                case 0x24: res[i] = Sf[i] - Qf; break;           case 0x25: res[i] = A[i] - Sf[i] * Qf; break;
                case 0x26: res[i] = Sf[i] - If; break;           case 0x27: res[i] = A[i] - Sf[i] * If; break;
                case 0x28: res[i] = Sf[i] + Tf[i]; break;        case 0x29: res[i] = A[i] + Sf[i] * Tf[i]; break;
                case 0x2A: res[i] = Sf[i] * Tf[i]; break;        case 0x2C: res[i] = Sf[i] - Tf[i]; break;
                case 0x2D: res[i] = A[i] - Sf[i] * Tf[i]; break; default: res[i] = 0; rr_vu1_unsup_op[fn]++; }
        }
    } else {
        op2 = (fn & 3) | (((ins >> 6) & 31) << 2);
        if (op2 < 0x10) {
            float t = Tf[op2 & 3]; int g = op2 >> 2; toacc = 1;
            for (int i = 0; i < 4; i++) res[i] = g == 0 ? Sf[i] + t : g == 1 ? Sf[i] - t : g == 2 ? A[i] + Sf[i] * t : A[i] - Sf[i] * t;
        } else if (op2 <= 0x13) { static const int sc[4] = {0, 4, 12, 15}; for (int i = 0; i < 4; i++) r[i] = itof((int32_t)S[i], sc[op2 - 0x10]); o->kind = 3; o->reg = ft; memcpy(o->v, r, 16); return; }
        else if (op2 <= 0x17) { static const int sc[4] = {0, 4, 12, 15}; for (int i = 0; i < 4; i++) r[i] = (uint32_t)ftoi(S[i], sc[op2 - 0x14]); o->kind = 3; o->reg = ft; memcpy(o->v, r, 16); return; }
        else if (op2 >= 0x18 && op2 <= 0x1B) { toacc = 1; for (int i = 0; i < 4; i++) res[i] = Sf[i] * Tf[op2 & 3]; }
        else if (op2 == 0x1C) { toacc = 1; for (int i = 0; i < 4; i++) res[i] = Sf[i] * Qf; }
        else if (op2 == 0x1D) { for (int i = 0; i < 4; i++) r[i] = S[i] & 0x7FFFFFFF; o->kind = 3; o->reg = ft; memcpy(o->v, r, 16); return; }
        else if (op2 == 0x1E) { toacc = 1; for (int i = 0; i < 4; i++) res[i] = Sf[i] * If; }
        else if (op2 == 0x1F) {
            uint32_t wb = T[3]; float wf; wb = (wb & 0x7F800000) ? wb & 0x7FFFFFFF : 0; memcpy(&wf, &wb, 4); uint32_t fl2 = 0;
            for (int i = 0; i < 3; i++) { uint32_t sb = (S[i] & 0x7F800000) ? S[i] : (S[i] & 0x80000000); float sf; memcpy(&sf, &sb, 4); if (sf > wf) fl2 |= 1u << (2 * i); if (sf < -wf) fl2 |= 2u << (2 * i); }
            o->kind = 4; o->v[0] = ((clipf << 6) | fl2) & 0xFFFFFF; return;
        } else if (op2 >= 0x20 && op2 <= 0x27) {
            toacc = 1; float k = (op2 & 1) ? 0 : 0; int useq = (op2 == 0x20 || op2 == 0x21 || op2 == 0x24 || op2 == 0x25); k = useq ? Qf : If;
            for (int i = 0; i < 4; i++) switch (op2) { case 0x20: case 0x22: res[i] = Sf[i] + k; break; case 0x24: case 0x26: res[i] = Sf[i] - k; break;
                case 0x21: case 0x23: res[i] = A[i] + Sf[i] * k; break; default: res[i] = A[i] - Sf[i] * k; }
        } else if (op2 == 0x28 || op2 == 0x29 || op2 == 0x2A || op2 == 0x2C || op2 == 0x2D) {
            toacc = 1; for (int i = 0; i < 4; i++) res[i] = op2 == 0x28 ? Sf[i] + Tf[i] : op2 == 0x29 ? A[i] + Sf[i] * Tf[i] : op2 == 0x2A ? Sf[i] * Tf[i] : op2 == 0x2C ? Sf[i] - Tf[i] : A[i] - Sf[i] * Tf[i];
        } else if (op2 == 0x2E) { toacc = 1; res[0] = Sf[1] * Tf[2]; res[1] = Sf[2] * Tf[0]; res[2] = Sf[0] * Tf[1]; res[3] = 0; d = 0xE; clear = 0; }
        else if (op2 == 0x2F) return;
        else { rr_vu1_unsup_op[(op2 & 0xFF)]++; return; }
    }
    (void)flags;
    for (int i = 0; i < 4; i++) r[i] = cvt(res[i], &ov[i], &ud[i]);
    memcpy(o->v, r, 16);
    o->kind = toacc ? 2 : 1; o->dest = d;
    /* MAC/status update applied by caller together with the write */
    setmac(r, ov, ud, d, clear);
}

static uint32_t bit_dest_pick(uint32_t cur, const uint32_t *src, int dest, int i) { return (dest & (8 >> i)) ? src[i] : cur; }

/* Returns 1 if branch taken (target in *tgt), 2 if XGKICK pending handled inside. */
static int lower(uint32_t ins, uint32_t pc, uint32_t *tgt) {
    int op = ins >> 25, dest = (ins >> 21) & 15, ft = (ins >> 16) & 31, fs = (ins >> 11) & 31, it = ft & 15, is = fs & 15;
    int32_t imm11 = ins & 0x7FF; if (imm11 & 0x400) imm11 -= 0x800;
    if (op == 0x40) {
        int fn = ins & 63;
        if (fn < 0x3C) {
            int id = (ins >> 6) & 15; int a = vi[is] & 0xFFFF, b = vi[it] & 0xFFFF, v, t = id;
            switch (fn) { case 0x30: v = a + b; break; case 0x31: v = a - b; break;
                case 0x32: { int i5 = (ins >> 6) & 31; v = a + (i5 & 16 ? i5 - 32 : i5); t = it; break; }
                case 0x34: v = a & b; break; case 0x35: v = a | b; break; default: rr_vu1_unsup_op[fn]++; return 0; }
            if (t) vi[t] = v & 0xFFFF; return 0;
        }
        int op2 = (fn & 3) | (((ins >> 6) & 31) << 2);
        int fsf = (ins >> 21) & 3, ftf = (ins >> 23) & 3;
        switch (op2) {
        case 0x30: { vset(ft, dest, vf[fs]); break; }
        case 0x31: { uint32_t v[4] = {vf[fs][1], vf[fs][2], vf[fs][3], vf[fs][0]}; vset(ft, dest, v); break; }
        case 0x34: case 0x36: case 0x35: case 0x37: {
            int reg = (op2 == 0x34 || op2 == 0x36) ? is : it;
            if ((op2 == 0x36 || op2 == 0x37) && reg) vi[reg] = (vi[reg] - 1) & 0xFFFF;
            uint32_t *m = dmem(vi[reg]);
            if (op2 == 0x34 || op2 == 0x36) vset(ft, dest, m);
            else for (int i = 0; i < 4; i++) if (dest & (8 >> i)) m[i] = vf[fs][i];
            if ((op2 == 0x34 || op2 == 0x35) && reg) vi[reg] = (vi[reg] + 1) & 0xFFFF;
            break; }
        case 0x38: { uint32_t fb = vf[fs][fsf], tb = vf[ft][ftf]; stat &= ~0x30u; stat &= 0xFCF;
            if (!(tb & 0x7F800000)) { stat |= (fb & 0x7F800000) ? 0x20 : 0x10; qreg = ((fb ^ tb) & 0x80000000) | 0x7F7FFFFF; }
            else { int o = 0, u = 0; qreg = cvt(F(fb) / F(tb), &o, &u); } break; }
        case 0x39: { uint32_t tb = vf[ft][ftf]; stat &= 0xFCF; if (tb & 0x80000000) stat |= 0x10;
            qreg = (tb & 0x7F800000) ? bits(sqrtf(fabsf(F(tb)))) : 0; break; }
        case 0x3A: { uint32_t fb = vf[fs][fsf], tb = vf[ft][ftf]; stat &= 0xFCF; if (tb & 0x80000000) stat |= 0x10;
            if (!(tb & 0x7F800000)) { stat |= (fb & 0x7F800000) ? 0x20 : 0x10; qreg = (fb & 0x80000000) | 0x7F7FFFFF; }
            else { int o = 0, u = 0; qreg = cvt(F(fb) / sqrtf(fabsf(F(tb))), &o, &u); } break; }
        case 0x3B: break; /* waitq */
        case 0x3C: if (it) vi[it] = vf[fs][fsf] & 0xFFFF; break;
        case 0x3D: { uint32_t v = (uint32_t)(int32_t)(int16_t)vi[is]; uint32_t vv[4] = {v, v, v, v}; vset(ft, dest, vv); break; }
        case 0x3E: { uint32_t *m = dmem(vi[is]); if (it) { uint32_t val = vi[it]; for (int i = 0; i < 4; i++) if (dest & (8 >> i)) val = m[i] & 0xFFFF; vi[it] = val; } break; }
        case 0x3F: { uint32_t *m = dmem(vi[is]); for (int i = 0; i < 4; i++) if (dest & (8 >> i)) m[i] = vi[it] & 0xFFFF; break; }
        case 0x40: { if (ft) { uint32_t r = rreg, x = (r >> 4) & 1, y = (r >> 22) & 1; r = (((r << 1) ^ (x ^ y)) & 0x7FFFFF) | 0x3F800000; rreg = r; uint32_t v[4] = {r, r, r, r}; vset(ft, dest, v); } break; }
        case 0x41: { uint32_t r = (rreg & 0x7FFFFF) | 0x3F800000; uint32_t v[4] = {r, r, r, r}; vset(ft, dest, v); break; }
        case 0x42: rreg = (vf[fs][fsf] & 0x7FFFFF) | 0x3F800000; break;
        case 0x43: rreg = ((rreg ^ vf[fs][fsf]) & 0x7FFFFF) | 0x3F800000; break;
        case 0x68: case 0x69: if (it) vi[it] = (op2 == 0x69 ? itop : rr_vu1_top) & 0x3FF; break; /* xtop / xitop */
        case 0x6C: rr_vu1_xgkicks++;
            rr_gif_xgkick(dmem(vi[is])); break;
        case 0x64: case 0x6D: /* xgkick variants / mfp-ish */ break;
        default:
            if (op2 >= 0x70) { rr_vu1_unsup_op[op2 & 0xFF]++; if (op2 == 0x7C) { /* mfp */ uint32_t v[4] = {preg, preg, preg, preg}; vset(ft, dest, v); } break; }
            rr_vu1_unsup_op[op2 & 0xFF]++;
        }
        return 0;
    }
    if (op == 0x00 || op == 0x01 || op == 0x04 || op == 0x05) {
        int base = (op == 0x01) ? (int)vi[it] : (int)vi[is]; /* SQ: base is ITt, data VFs */
        uint32_t *m = dmem((base + imm11) & 0xFFFF);
        if (op == 0x00) vset(ft, dest, m);
        else if (op == 0x01) { for (int i = 0; i < 4; i++) if (dest & (8 >> i)) m[i] = vf[fs][i]; }
        else if (op == 0x04) { if (it) { uint32_t val = vi[it]; for (int i = 0; i < 4; i++) if (dest & (8 >> i)) val = m[i] & 0xFFFF; vi[it] = val; } }
        else { for (int i = 0; i < 4; i++) if (dest & (8 >> i)) m[i] = vi[it] & 0xFFFF; }
        return 0;
    }
    if (op == 0x08 || op == 0x09) { int imm15 = ((ins >> 10) & 0x7800) | (ins & 0x7FF); if (it) vi[it] = (vi[is] + (op == 8 ? imm15 : -imm15)) & 0xFFFF; return 0; }
    if (op >= 0x10 && op <= 0x1C) {
        uint32_t i24 = ins & 0xFFFFFF, imm12 = ((ins >> 10) & 0x800) | (ins & 0x7FF);
        switch (op) {
        case 0x10: vi[1] = (clipf & 0xFFFFFF) == i24; break;   case 0x11: clipf = i24; break;
        case 0x12: vi[1] = (clipf & i24) != 0; break;           case 0x13: vi[1] = ((clipf | i24) & 0xFFFFFF) == 0xFFFFFF; break;
        case 0x14: if (it) vi[it] = (stat & 0xFFF) == imm12; break; case 0x15: stat = (imm12 & 0xFC0) | (stat & 0x3F); break;
        case 0x16: if (it) vi[it] = stat & imm12 & 0xFFF; break;    case 0x17: if (it) vi[it] = (stat | imm12) & 0xFFF; break;
        case 0x18: if (it) vi[it] = macf == (vi[is] & 0xFFFF); break; case 0x1A: if (it) vi[it] = macf & vi[is]; break;
        case 0x1B: if (it) vi[it] = macf | vi[is]; break;       case 0x1C: if (it) vi[it] = clipf & 0xFFF; break;
        default: rr_vu1_unsup_op[op]++; }
        return 0;
    }
    if (op == 0x20 || op == 0x21) { if (op == 0x21 && it) vi[it] = (pc + 2) & 0xFFFF; *tgt = pc + 1 + imm11; return 1; }
    if (op == 0x24 || op == 0x25) { if (op == 0x25 && it) vi[it] = (pc + 2) & 0xFFFF; *tgt = vi[is] & 0x7FF; return 1; }
    if (op >= 0x28 && op <= 0x2F) {
        int a = (int16_t)vi[is], b = (int16_t)vi[it]; int c;
        switch (op) { case 0x28: c = a == b; break; case 0x29: c = a != b; break; case 0x2C: c = a < 0; break; case 0x2D: c = a > 0; break;
            case 0x2E: c = a <= 0; break; case 0x2F: c = a >= 0; break; default: rr_vu1_unsup_op[op]++; c = 0; }
        if (c) { *tgt = pc + 1 + imm11; return 1; }
        return 0;
    }
    rr_vu1_unsup_op[op]++; return 0;
}

extern uint32_t rr_vu1_itop;
void rr_vu1_run(uint32_t pc, int cont) {
    if (!vu_init) { vu_init = 1;  vf[0][3] = 0x3F800000; }
    if (cont) pc = saved_pc;
    pc &= 0x7FF; uint32_t start_pc = pc;
    itop = rr_vu1_itop;
    static unsigned long long runs; runs++; int tracing = getenv("RR_VU1_TRACE") && runs == (unsigned long long)atoi(getenv("RR_VU1_TRACE"));
    uint32_t ring[64] = {0};
    if (tracing) for (uint32_t a = 0x26c; a < 0x290; a++) fprintf(stderr, "D %03x: %08x %08x%c", a, rr_vu1_micro[a*2], rr_vu1_micro[a*2+1], 10);
    int end_after = 0, have_branch = 0; uint32_t branch_to = 0;
    for (unsigned n = 0; n < 200000; n++) {
        uint32_t lo = rr_vu1_micro[pc * 2], up = rr_vu1_micro[pc * 2 + 1];
        rr_vu1_insns++; ring[n & 63] = pc;
        if (tracing && n < 500) fprintf(stderr, "T %03x: %08x %08x q=%08x vf25=%08x %08x %08x %08x clip=%x vi1=%x vi10=%x vi12=%x\n", pc, lo, up, qreg, vf[25][0], vf[25][1], vf[25][2], vf[25][3], clipf, vi[1], vi[10], vi[12]);
        if (tracing && pc == 0x1d3 && n < 400) { for (int r = 5; r <= 8; r++) fprintf(stderr, "M vf%d=%08x %08x %08x %08x%c", r, vf[r][0], vf[r][1], vf[r][2], vf[r][3], 10); fprintf(stderr, "M vf23=%08x %08x %08x %08x%c", vf[23][0], vf[23][1], vf[23][2], vf[23][3], 10); }
        if (tracing && pc == 0x1d7 && n < 400) fprintf(stderr, "C vf26=%08x %08x %08x %08x clipf=%x%c", vf[26][0], vf[26][1], vf[26][2], vf[26][3], clipf, 10);
        Up u; uint32_t tgt = 0; int br = 0;
        if (up & 0x80000000) ireg = lo;
        upper(up & 0x07FFFFFF, &u); /* upper reads registers BEFORE the lower op of the same pair writes them */
        if (!(up & 0x80000000)) br = lower(lo, pc, &tgt);
        /* apply upper after lower */
        if (u.kind == 1 || u.kind == 3) { if (u.reg) for (int i = 0; i < 4; i++) if (u.dest & (8 >> i)) vf[u.reg][i] = u.v[i]; }
        else if (u.kind == 2) { for (int i = 0; i < 4; i++) if (u.dest & (8 >> i)) acc[i] = u.v[i]; }
        else if (u.kind == 4) clipf = u.v[0];
        vf[0][0] = vf[0][1] = vf[0][2] = 0; vf[0][3] = 0x3F800000; vi[0] = 0;
        if (end_after) { saved_pc = have_branch ? (branch_to & 0x7FF) : ((pc + 1) & 0x7FF); if (dbg_runs < 8) { dbg_runs++; fprintf(stderr, "[vu1x] run pc=%x cont=%d insns=%u\n", start_pc, cont, n + 1); } return; }
        if (up & 0x40000000) end_after = 1;
        if (have_branch) { pc = branch_to & 0x7FF; have_branch = 0; } else pc = (pc + 1) & 0x7FF;
        if (br) { have_branch = 1; branch_to = tgt; }
    }
    rr_vu1_runaway++;
    if (0) 
    if (dbg_runs < 4) {
        dbg_runs++;
        fprintf(stderr, "[vu1x] RUNAWAY start=%x cont=%d pc_now=%x\n", start_pc, cont, pc);
        for (int k = 0; k < 40; k++) { uint32_t q = ring[(199960 + k) & 63]; fprintf(stderr, " ring %03x: %08x %08x\n", q, rr_vu1_micro[q*2], rr_vu1_micro[q*2+1]); }
        for (int k = 0; k < 0; k++) fprintf(stderr, " %03x: %08x %08x\n", start_pc + k, rr_vu1_micro[(start_pc + k) * 2], rr_vu1_micro[(start_pc + k) * 2 + 1]);
        fprintf(stderr, " vi:"); for (int k = 0; k < 16; k++) fprintf(stderr, " %x", vi[k]); fprintf(stderr, "\n");
    }
}
