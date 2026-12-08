/* Functional SSE2 pre-decoded VU1 interpreter (no pipeline timing): runs rr_vu1_micro on rr_vu1_data.
 * Opcode decode ported from ps2-decomp/ps2tr/vu0.py. MSCAL/MSCNT enter through rr_vu1_run();
 * XGKICK calls rr_gif_xgkick() (gs_ot_kick.c). */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <xmmintrin.h>
#include <emmintrin.h>

extern uint32_t rr_vu1_micro[4096], rr_vu1_data[4096], rr_vu1_top, rr_vu1_itop;
extern void rr_gif_xgkick(const uint32_t *p);
unsigned long long rr_vu1_insns, rr_vu1_xgkicks, rr_vu1_unsup, rr_vu1_runaway, rr_vu1_unsup_op[256];

typedef union __attribute__((aligned(16))) {
    __m128 m;
    float f[4];
    uint32_t u[4];
    int32_t s[4];
} Vec;

typedef union { uint32_t u; float f; int32_t s; } W;

static Vec vf[32], acc;
static uint32_t vi[16], qreg = 0x3F800000, q_pending = 0x3F800000, ireg, preg, rreg = 0x3F800000;
static int q_delay = 0;
static uint32_t macf, stat, clipf, saved_pc, itop;
/* 4-cycle FMAC pipeline latency ring for MAC flags (PS2 VU1 FMAC writes MACF 4 cycles after issue). */
typedef struct { Vec v; uint8_t dest; uint8_t valid; } MacSlot;
static MacSlot mac_pipe[4];
static uint32_t mac_pos = 0;
static Vec committed_mac_vec;
static uint8_t committed_mac_dest;
static int mac_dirty;
static int vu_init, dbg_runs;
static int xgk_mode, xgk_n;   /* RR_VU1_VERIFY: 1 = record XGKICKs without sending, 2 = record and send */
static uint64_t xgk_log[64];
static uint32_t vu_micro_gen = 1, vu_decoded_gen = 0;

void rr_vu1_invalidate_micro(void) { vu_micro_gen++; }

static Vec dest_mask[16];
static void init_tables(void) {
    for (int d = 0; d < 16; d++) {
        for (int i = 0; i < 4; i++)
            dest_mask[d].u[i] = (d & (8 >> i)) ? 0xFFFFFFFFu : 0u;
    }
    vf[0].u[0] = 0; vf[0].u[1] = 0; vf[0].u[2] = 0; vf[0].u[3] = 0x3F800000u;
}

static inline float fl(uint32_t b) { W w; w.u = b; return w.f; }
static inline uint32_t bits(float f) { W w; w.f = f; return w.u; }
static inline uint32_t in_f(uint32_t b) { return (b & 0x7F800000u) ? b : (b & 0x80000000u); }
#define F(b) fl(in_f(b))

static inline uint32_t cvt(float f, int *ovf, int *udf) {
    uint32_t b = bits(f); uint32_t e = b & 0x7F800000u;
    if (e == 0x7F800000u) { *ovf = 1; return (b & 0x80000000u) | 0x7F7FFFFFu; }
    if (e == 0) { if (b & 0x7FFFFFu) *udf = 1; return b & 0x80000000u; }
    return b;
}

static void flush_mac(void) {
    if (!mac_dirty) return;
    mac_dirty = 0;
    uint32_t m = 0;
    int d = committed_mac_dest;
    for (int i = 0; i < 4; i++) {
        if (!(d & (8 >> i))) continue;
        uint32_t rv = committed_mac_vec.u[i];
        int sh = 3 - i;
        if (rv & 0x80000000u) m |= 0x10u << sh;
        if ((rv & 0x7F800000u) == 0x7F800000u) m |= 0x1000u << sh;
        else if (!(rv & 0x7FFFFFFFu)) m |= 1u << sh;
    }
    macf = m & 0xFFFFu;
    uint32_t s = 0;
    if (m & 0x000Fu) s |= 1u;
    if (m & 0x00F0u) s |= 2u;
    if (m & 0x0F00u) s |= 4u;
    if (m & 0xF000u) s |= 8u;
    stat = (stat & 0xFC0u) | s | (s << 6);
}

static inline void commit_mac_slot(const MacSlot *ms) {
    if (ms->valid) {
        committed_mac_vec.m = ms->v.m;
        committed_mac_dest = ms->dest;
        mac_dirty = 1;
    }
}

static void drain_mac_pipe(void) {
    for (int i = 0; i < 4; i++) {
        uint32_t idx = (mac_pos + (uint32_t)i) & 3u;
        commit_mac_slot(&mac_pipe[idx]);
        mac_pipe[idx].valid = 0;
    }
}

static inline void setmac_partial(const Vec *v, int d) {
    flush_mac();
    uint32_t m = macf;
    for (int i = 0; i < 4; i++) {
        if (!(d & (8 >> i))) continue;
        uint32_t rv = v->u[i];
        int sh = 3 - i;
        m &= ~(0x1111u << sh);
        if (rv & 0x80000000u) m |= 0x10u << sh;
        if ((rv & 0x7F800000u) == 0x7F800000u) m |= 0x1000u << sh;
        else if (!(rv & 0x7FFFFFFFu)) m |= 1u << sh;
    }
    macf = m & 0xFFFFu;
    uint32_t s = 0;
    if (m & 0x000Fu) s |= 1u;
    if (m & 0x00F0u) s |= 2u;
    if (m & 0x0F00u) s |= 4u;
    if (m & 0xF000u) s |= 8u;
    stat = (stat & 0xFC0u) | s | (s << 6);
}

static inline uint32_t fpmax(uint32_t a, uint32_t b) {
    int32_t x = (a & 0x80000000u) ? -(int32_t)(a & 0x7FFFFFFFu) : (int32_t)a;
    int32_t y = (b & 0x80000000u) ? -(int32_t)(b & 0x7FFFFFFFu) : (int32_t)b;
    return x > y ? a : b;
}
static inline uint32_t fpmin(uint32_t a, uint32_t b) {
    int32_t x = (a & 0x80000000u) ? -(int32_t)(a & 0x7FFFFFFFu) : (int32_t)a;
    int32_t y = (b & 0x80000000u) ? -(int32_t)(b & 0x7FFFFFFFu) : (int32_t)b;
    return x < y ? a : b;
}

static inline int32_t ftoi(uint32_t b, int sc) {
    float v = F(b);
    if (sc) v *= (float)(1 << sc);
    if ((bits(v) & 0x7F800000u) >= 0x4F000000u) return (bits(v) & 0x80000000u) ? INT32_MIN : INT32_MAX;
    return (int32_t)v;
}
static inline uint32_t itof(int32_t v, int sc) {
    float f = (float)v;
    if (sc) f *= (sc == 4 ? (1.0f / 16.0f) : sc == 12 ? (1.0f / 4096.0f) : (1.0f / 32768.0f));
    return bits(f);
}

static inline uint32_t *dmem(uint32_t qw) { return &rr_vu1_data[(qw & 0x3FFu) * 4u]; }

static inline void vset_m(int r, int dest, __m128 v) {
    if (!r) return;
    if (dest == 0xF) vf[r].m = v;
    else {
        __m128 m = dest_mask[dest].m;
        vf[r].m = _mm_or_ps(_mm_and_ps(v, m), _mm_andnot_ps(m, vf[r].m));
    }
}

static inline void vset_u(int r, int dest, const uint32_t *v) {
    if (!r) return;
    if (dest == 0xF) {
        vf[r].m = _mm_loadu_ps((const float *)v);
    } else {
        __m128 vm = _mm_loadu_ps((const float *)v);
        __m128 m = dest_mask[dest].m;
        vf[r].m = _mm_or_ps(_mm_and_ps(vm, m), _mm_andnot_ps(m, vf[r].m));
    }
}

/* Pre-decoded instruction representation */
enum {
    UP_NOP = 0,
    UP_ADD_BC, UP_SUB_BC, UP_MADD_BC, UP_MSUB_BC, UP_MUL_BC, UP_MAX_BC, UP_MIN_BC,
    UP_ADD, UP_SUB, UP_MUL, UP_MADD, UP_MSUB,
    UP_ADDQ, UP_ADDI, UP_SUBQ, UP_SUBI, UP_MULQ, UP_MULI, UP_MADDQ, UP_MADDI, UP_MSUBQ, UP_MSUBI,
    UP_MAX, UP_MIN, UP_MAXI, UP_MINI, UP_OPMSUB,
    UP_ADDA_BC, UP_SUBA_BC, UP_MADDA_BC, UP_MSUBA_BC, UP_MULA_BC,
    UP_ADDA, UP_SUBA, UP_MULA, UP_MADDA, UP_MSUBA,
    UP_ADDAQ, UP_ADDAI, UP_SUBAQ, UP_SUBAI, UP_MULAQ, UP_MULAI, UP_MADDAQ, UP_MADDAI, UP_MSUBAQ, UP_MSUBAI,
    UP_OPMULA, UP_ITOF, UP_FTOI, UP_ABS, UP_CLIP, UP_UNSUP
};

enum {
    LO_NOP = 0,
    LO_LQ, LO_SQ, LO_ILW, LO_ISW,
    LO_LQI, LO_SQI, LO_LQD, LO_SQD,
    LO_MOVE, LO_MR32,
    LO_DIV, LO_SQRT, LO_RSQRT,
    LO_MTIR, LO_MFIR, LO_ILWR, LO_ISWR,
    LO_IADD, LO_ISUB, LO_IADDI, LO_IAND, LO_IOR,
    LO_IADDIU, LO_ISUBIU,
    LO_B, LO_BAL, LO_JR, LO_JALR,
    LO_IBEQ, LO_IBNE, LO_IBLTZ, LO_IBGTZ, LO_IBLEZ, LO_IBGEZ,
    LO_FC_FS_FM,
    LO_RNEXT, LO_RGET, LO_RINIT, LO_RXOR,
    LO_XTOP, LO_XITOP, LO_XGKICK, LO_WAITQ, LO_WAITP, LO_MFP,
    LO_ESADD, LO_ERSADD, LO_ELENG, LO_ERLENG, LO_EATANxy, LO_EATANxz, LO_ESUM,
    LO_ESQRT, LO_ERSQRT, LO_ERCPR, LO_ESIN, LO_EATAN, LO_EEXP, LO_UNSUP
};

typedef struct {
    uint8_t up_op, up_dest, up_fs, up_ft, up_fd, up_aux;
    uint8_t flags; /* bit0 = I-bit, bit1 = E-bit */
    uint8_t lo_op, lo_dest, lo_fs, lo_ft, lo_id, lo_aux;
    int16_t lo_imm;
    uint32_t lo_raw;
} Vu1Op;

static Vu1Op decoded[2048];

static inline __attribute__((always_inline)) void vu1_decode_one(Vu1Op *o, uint32_t lo, uint32_t up_full, uint32_t pc) {
    static const uint8_t sc_tbl[4] = {0, 4, 12, 15};
    memset(o, 0, sizeof(*o));
    o->flags = ((up_full >> 31) & 1u) | (((up_full >> 30) & 1u) << 1);
    o->lo_raw = lo;

    /* Decode upper */
    uint32_t ins = up_full & 0x07FFFFFFu;
    if ((ins & 0x7FFu) == 0x2FFu) {
        o->up_op = UP_NOP;
    } else {
        int fn = ins & 63, dest = (ins >> 21) & 15, ft = (ins >> 16) & 31, fs = (ins >> 11) & 31, fd = (ins >> 6) & 31;
        o->up_dest = (uint8_t)dest; o->up_fs = (uint8_t)fs; o->up_ft = (uint8_t)ft; o->up_fd = (uint8_t)fd;
        if (fn < 0x3C) {
            int bc = fn & 3;
            if (fn < 0x1C) {
                static const uint8_t g_tbl[7] = {UP_ADD_BC, UP_SUB_BC, UP_MADD_BC, UP_MSUB_BC, UP_MAX_BC, UP_MIN_BC, UP_MUL_BC};
                o->up_op = g_tbl[fn >> 2]; o->up_aux = (uint8_t)bc;
            } else {
                switch (fn) {
                    case 0x1C: o->up_op = UP_MULQ; break;  case 0x1D: o->up_op = UP_MAXI; break;
                    case 0x1E: o->up_op = UP_MULI; break;  case 0x1F: o->up_op = UP_MINI; break;
                    case 0x20: o->up_op = UP_ADDQ; break;  case 0x21: o->up_op = UP_MADDQ; break;
                    case 0x22: o->up_op = UP_ADDI; break;  case 0x23: o->up_op = UP_MADDI; break;
                    case 0x24: o->up_op = UP_SUBQ; break;  case 0x25: o->up_op = UP_MSUBQ; break;
                    case 0x26: o->up_op = UP_SUBI; break;  case 0x27: o->up_op = UP_MSUBI; break;
                    case 0x28: o->up_op = UP_ADD;  break;  case 0x29: o->up_op = UP_MADD; break;
                    case 0x2A: o->up_op = UP_MUL;  break;  case 0x2B: o->up_op = UP_MAX; break;
                    case 0x2C: o->up_op = UP_SUB;  break;  case 0x2D: o->up_op = UP_MSUB; break;
                    case 0x2E: o->up_op = UP_OPMSUB; o->up_dest = 0xE; break;
                    case 0x2F: o->up_op = UP_MIN;  break;
                    default:   o->up_op = UP_UNSUP; o->up_aux = (uint8_t)fn; break;
                }
            }
        } else {
            int op2 = (fn & 3) | (((ins >> 6) & 31) << 2);
            if (op2 < 0x10) {
                static const uint8_t a_tbl[4] = {UP_ADDA_BC, UP_SUBA_BC, UP_MADDA_BC, UP_MSUBA_BC};
                o->up_op = a_tbl[op2 >> 2]; o->up_aux = (uint8_t)(op2 & 3);
            } else if (op2 <= 0x13) { o->up_op = UP_ITOF; o->up_aux = sc_tbl[op2 - 0x10]; }
            else if (op2 <= 0x17)   { o->up_op = UP_FTOI; o->up_aux = sc_tbl[op2 - 0x14]; }
            else if (op2 <= 0x1B)   { o->up_op = UP_MULA_BC; o->up_aux = (uint8_t)(op2 & 3); }
            else if (op2 == 0x1C)   { o->up_op = UP_MULAQ; }
            else if (op2 == 0x1D)   { o->up_op = UP_ABS; }
            else if (op2 == 0x1E)   { o->up_op = UP_MULAI; }
            else if (op2 == 0x1F)   { o->up_op = UP_CLIP; }
            else if (op2 == 0x20)   { o->up_op = UP_ADDAQ; }
            else if (op2 == 0x21)   { o->up_op = UP_MADDAQ; }
            else if (op2 == 0x22)   { o->up_op = UP_ADDAI; }
            else if (op2 == 0x23)   { o->up_op = UP_MADDAI; }
            else if (op2 == 0x24)   { o->up_op = UP_SUBAQ; }
            else if (op2 == 0x25)   { o->up_op = UP_MSUBAQ; }
            else if (op2 == 0x26)   { o->up_op = UP_SUBAI; }
            else if (op2 == 0x27)   { o->up_op = UP_MSUBAI; }
            else if (op2 == 0x28)   { o->up_op = UP_ADDA; }
            else if (op2 == 0x29)   { o->up_op = UP_MADDA; }
            else if (op2 == 0x2A)   { o->up_op = UP_MULA; }
            else if (op2 == 0x2C)   { o->up_op = UP_SUBA; }
            else if (op2 == 0x2D)   { o->up_op = UP_MSUBA; }
            else if (op2 == 0x2E)   { o->up_op = UP_OPMULA; o->up_dest = 0xE; }
            else if (op2 == 0x2F)   { o->up_op = UP_NOP; }
            else                    { o->up_op = UP_UNSUP; o->up_aux = (uint8_t)(op2 & 0xFF); }
        }
    }

    /* Decode lower */
    if ((o->flags & 1u) || lo == 0x8000033Cu) {
        o->lo_op = LO_NOP;
        return;
    }
    int op = lo >> 25, dest = (lo >> 21) & 15, ft = (lo >> 16) & 31, fs = (lo >> 11) & 31;
    int32_t imm11 = lo & 0x7FF; if (imm11 & 0x400) imm11 -= 0x800;
    o->lo_dest = (uint8_t)dest; o->lo_fs = (uint8_t)fs; o->lo_ft = (uint8_t)ft; o->lo_imm = (int16_t)imm11;
    if (op == 0x40) {
        int fn = lo & 63;
        if (fn < 0x3C) {
            o->lo_id = (uint8_t)((lo >> 6) & 15);
            switch (fn) {
                case 0x30: o->lo_op = LO_IADD; break;
                case 0x31: o->lo_op = LO_ISUB; break;
                case 0x32: { int i5 = (lo >> 6) & 31; o->lo_imm = (int16_t)(i5 & 16 ? i5 - 32 : i5); o->lo_id = (uint8_t)(ft & 15); o->lo_op = LO_IADDI; break; }
                case 0x34: o->lo_op = LO_IAND; break;
                case 0x35: o->lo_op = LO_IOR;  break;
                default:   o->lo_op = LO_UNSUP; o->lo_aux = (uint8_t)fn; break;
            }
        } else {
            int op2 = (fn & 3) | (((lo >> 6) & 31) << 2);
            o->lo_aux = (uint8_t)(((lo >> 21) & 3) | (((lo >> 23) & 3) << 2));
            switch (op2) {
                case 0x30: o->lo_op = ft ? LO_MOVE : LO_NOP; break;
                case 0x31: o->lo_op = ft ? LO_MR32 : LO_NOP; break;
                case 0x34: o->lo_op = LO_LQI; break;   case 0x35: o->lo_op = LO_SQI; break;
                case 0x36: o->lo_op = LO_LQD; break;   case 0x37: o->lo_op = LO_SQD; break;
                case 0x38: o->lo_op = LO_DIV; break;   case 0x39: o->lo_op = LO_SQRT; break;
                case 0x3A: o->lo_op = LO_RSQRT; break; case 0x3B: o->lo_op = LO_WAITQ; break;
                case 0x3C: o->lo_op = LO_MTIR; break;  case 0x3D: o->lo_op = LO_MFIR; break;
                case 0x3E: o->lo_op = LO_ILWR; break;  case 0x3F: o->lo_op = LO_ISWR; break;
                case 0x40: o->lo_op = LO_RNEXT; break; case 0x41: o->lo_op = LO_RGET; break;
                case 0x42: o->lo_op = LO_RINIT; break; case 0x43: o->lo_op = LO_RXOR; break;
                case 0x64: o->lo_op = ft ? LO_MFP : LO_NOP; break;
                case 0x68: o->lo_op = LO_XTOP; break;  case 0x69: o->lo_op = LO_XITOP; break;
                case 0x6C: o->lo_op = LO_XGKICK; break;
                case 0x6D: o->lo_op = LO_NOP; break;
                case 0x70: o->lo_op = LO_ESADD; break;   case 0x71: o->lo_op = LO_ERSADD; break;
                case 0x72: o->lo_op = LO_ELENG; break;   case 0x73: o->lo_op = LO_ERLENG; break;
                case 0x74: o->lo_op = LO_EATANxy; break; case 0x75: o->lo_op = LO_EATANxz; break;
                case 0x76: o->lo_op = LO_ESUM; break;
                case 0x78: o->lo_op = LO_ESQRT; break;   case 0x79: o->lo_op = LO_ERSQRT; break;
                case 0x7A: o->lo_op = LO_ERCPR; break;   case 0x7B: o->lo_op = LO_WAITP; break;
                case 0x7C: o->lo_op = LO_ESIN; break;    case 0x7D: o->lo_op = LO_EATAN; break;
                case 0x7E: o->lo_op = LO_EEXP; break;
                default:   o->lo_op = LO_UNSUP; o->lo_aux = (uint8_t)(op2 & 0xFF); break;
            }
        }
    } else if (op == 0x00) o->lo_op = LO_LQ;
    else if (op == 0x01) o->lo_op = LO_SQ;
    else if (op == 0x04) o->lo_op = LO_ILW;
    else if (op == 0x05) o->lo_op = LO_ISW;
    else if (op == 0x08 || op == 0x09) {
        o->lo_op = (op == 0x08) ? LO_IADDIU : LO_ISUBIU;
        o->lo_imm = (int16_t)(((lo >> 10) & 0x7800u) | (lo & 0x7FFu));
    } else if (op >= 0x10 && op <= 0x1C) {
        o->lo_op = LO_FC_FS_FM; o->lo_aux = (uint8_t)op;
    } else if (op == 0x20) { o->lo_op = LO_B;    o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x21)   { o->lo_op = LO_BAL;  o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x24)   { o->lo_op = LO_JR; }
    else if (op == 0x25)   { o->lo_op = LO_JALR; }
    else if (op == 0x28)   { o->lo_op = LO_IBEQ;  o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x29)   { o->lo_op = LO_IBNE;  o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x2C)   { o->lo_op = LO_IBLTZ; o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x2D)   { o->lo_op = LO_IBGTZ; o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x2E)   { o->lo_op = LO_IBLEZ; o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else if (op == 0x2F)   { o->lo_op = LO_IBGEZ; o->lo_imm = (int16_t)((pc + 1 + imm11) & 0x7FF); }
    else { o->lo_op = LO_UNSUP; o->lo_aux = (uint8_t)op; }
}

static void decode_micro(void) {
    for (uint32_t pc = 0; pc < 2048; pc++) vu1_decode_one(&decoded[pc], rr_vu1_micro[pc * 2], rr_vu1_micro[pc * 2 + 1], pc);
    vu_decoded_gen = vu_micro_gen;
}

/* Lazy form of the MAC pipeline and Q delay for the AOT translation (rec=1), same observable results as the eager
 * per-pair ring/countdown of the interpreter: FMAC uppers log (value, dest, pair index n) and a write counts as
 * committed once 4 pairs have started after it (t + 4 <= n), resolved only where MAC/status is read and at the end of
 * the run. Q from DIV/SQRT/RSQRT at pair d becomes visible to the upper of pair d + 2. */
static Vec mw_v[8];
static uint8_t mw_d[8];
static unsigned mw_t[8], mw_i, mw_done;   /* writes [mw_done, mw_i) not committed yet (ring index & 7) */
static unsigned q_ready_n;
static inline void rec_mac_write(__m128 v, int dest, unsigned n) {
    const unsigned k = mw_i++ & 7u;
    mw_v[k].m = v; mw_d[k] = (uint8_t)dest; mw_t[k] = n;
}
static inline void rec_mac_commit(unsigned n, int all) {
    unsigned j = mw_i;
    while (j > mw_done && !(all || mw_t[(j - 1u) & 7u] + 4u <= n)) j--;   /* at most 4 writes are still in flight */
    if (j > mw_done) {
        const unsigned k = (j - 1u) & 7u;
        committed_mac_vec.m = mw_v[k].m; committed_mac_dest = mw_d[k]; mac_dirty = 1;
        mw_done = j;
    }
}
static inline void rec_q_sync(unsigned n) { if (q_delay > 0 && n >= q_ready_n) { qreg = q_pending; q_delay = 0; } }

/* One VU1 instruction pair: upper reads its sources before the lower op writes, upper result written last.
 * Shared by the interpreter (op = decoded[pc], rec=0) and the AOT translation (op = constant-folded vu1_decode_one,
 * rec=1 with n = 1-based pair index in the run: lazy MAC/Q bookkeeping above). */
static inline __attribute__((always_inline)) void vu1_exec_pair(const Vu1Op *op, uint32_t pc, int *br_out, uint32_t *tgt_out,
                                                                const int rec, const unsigned n) {
    if (op->flags & 1u) ireg = op->lo_raw;

    if (!rec) {
        /* Commit the MAC slot that was issued 4 cycles ago before lower reads FMAND/FSAND. */
        commit_mac_slot(&mac_pipe[mac_pos]);
        mac_pipe[mac_pos].valid = 0;
        /* Advance pending Q timer (DIV/SQRT/RSQRT take >1 cycle; 0x048 DIV -> 0x049 MULq reads old Q). */
        if (q_delay > 0 && --q_delay == 0) qreg = q_pending;
    } else {
        switch (op->up_op) {
        case UP_ADDQ: case UP_SUBQ: case UP_MULQ: case UP_MADDQ: case UP_MSUBQ:
        case UP_ADDAQ: case UP_SUBAQ: case UP_MULAQ: case UP_MADDAQ: case UP_MSUBAQ:
            rec_q_sync(n); break;
        case UP_OPMSUB: case UP_OPMULA:
            rec_mac_commit(n, 0); break;   /* setmac_partial reads the committed MAC */
        default: break;
        }
    }

    /* Execute upper (reads registers BEFORE lower writes them) */
    int u_kind = 0, u_reg = op->up_fd, u_dest = op->up_dest;
    Vec u_val;
    uint32_t u_clip = 0;
    const uint8_t uop = op->up_op;
    if (uop != UP_NOP) {
        const Vec *S = &vf[op->up_fs], *T = &vf[op->up_ft];
        switch (uop) {
        case UP_ADD_BC:   u_val.m = _mm_add_ps(S->m, _mm_set1_ps(T->f[op->up_aux])); u_kind = 1; break;
        case UP_SUB_BC:   u_val.m = _mm_sub_ps(S->m, _mm_set1_ps(T->f[op->up_aux])); u_kind = 1; break;
        case UP_MUL_BC:   u_val.m = _mm_mul_ps(S->m, _mm_set1_ps(T->f[op->up_aux])); u_kind = 1; break;
        case UP_MADD_BC:  u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(T->f[op->up_aux]))); u_kind = 1; break;
        case UP_MSUB_BC:  u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(T->f[op->up_aux]))); u_kind = 1; break;
        case UP_ADDA_BC:  u_val.m = _mm_add_ps(S->m, _mm_set1_ps(T->f[op->up_aux])); u_kind = 2; break;
        case UP_SUBA_BC:  u_val.m = _mm_sub_ps(S->m, _mm_set1_ps(T->f[op->up_aux])); u_kind = 2; break;
        case UP_MULA_BC:  u_val.m = _mm_mul_ps(S->m, _mm_set1_ps(T->f[op->up_aux])); u_kind = 2; break;
        case UP_MADDA_BC: u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(T->f[op->up_aux]))); u_kind = 2; break;
        case UP_MSUBA_BC: u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(T->f[op->up_aux]))); u_kind = 2; break;
        case UP_ADD:      u_val.m = _mm_add_ps(S->m, T->m); u_kind = 1; break;
        case UP_SUB:      u_val.m = _mm_sub_ps(S->m, T->m); u_kind = 1; break;
        case UP_MUL:      u_val.m = _mm_mul_ps(S->m, T->m); u_kind = 1; break;
        case UP_MADD:     u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, T->m)); u_kind = 1; break;
        case UP_MSUB:     u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, T->m)); u_kind = 1; break;
        case UP_ADDA:     u_val.m = _mm_add_ps(S->m, T->m); u_kind = 2; break;
        case UP_SUBA:     u_val.m = _mm_sub_ps(S->m, T->m); u_kind = 2; break;
        case UP_MULA:     u_val.m = _mm_mul_ps(S->m, T->m); u_kind = 2; break;
        case UP_MADDA:    u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, T->m)); u_kind = 2; break;
        case UP_MSUBA:    u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, T->m)); u_kind = 2; break;
        case UP_ADDQ:     u_val.m = _mm_add_ps(S->m, _mm_set1_ps(fl(qreg))); u_kind = 1; break;
        case UP_SUBQ:     u_val.m = _mm_sub_ps(S->m, _mm_set1_ps(fl(qreg))); u_kind = 1; break;
        case UP_MULQ:     u_val.m = _mm_mul_ps(S->m, _mm_set1_ps(fl(qreg))); u_kind = 1; break;
        case UP_MADDQ:    u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(qreg)))); u_kind = 1; break;
        case UP_MSUBQ:    u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(qreg)))); u_kind = 1; break;
        case UP_ADDI:     u_val.m = _mm_add_ps(S->m, _mm_set1_ps(fl(ireg))); u_kind = 1; break;
        case UP_SUBI:     u_val.m = _mm_sub_ps(S->m, _mm_set1_ps(fl(ireg))); u_kind = 1; break;
        case UP_MULI:     u_val.m = _mm_mul_ps(S->m, _mm_set1_ps(fl(ireg))); u_kind = 1; break;
        case UP_MADDI:    u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(ireg)))); u_kind = 1; break;
        case UP_MSUBI:    u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(ireg)))); u_kind = 1; break;
        case UP_ADDAQ:    u_val.m = _mm_add_ps(S->m, _mm_set1_ps(fl(qreg))); u_kind = 2; break;
        case UP_SUBAQ:    u_val.m = _mm_sub_ps(S->m, _mm_set1_ps(fl(qreg))); u_kind = 2; break;
        case UP_MULAQ:    u_val.m = _mm_mul_ps(S->m, _mm_set1_ps(fl(qreg))); u_kind = 2; break;
        case UP_MADDAQ:   u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(qreg)))); u_kind = 2; break;
        case UP_MSUBAQ:   u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(qreg)))); u_kind = 2; break;
        case UP_ADDAI:    u_val.m = _mm_add_ps(S->m, _mm_set1_ps(fl(ireg))); u_kind = 2; break;
        case UP_SUBAI:    u_val.m = _mm_sub_ps(S->m, _mm_set1_ps(fl(ireg))); u_kind = 2; break;
        case UP_MULAI:    u_val.m = _mm_mul_ps(S->m, _mm_set1_ps(fl(ireg))); u_kind = 2; break;
        case UP_MADDAI:   u_val.m = _mm_add_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(ireg)))); u_kind = 2; break;
        case UP_MSUBAI:   u_val.m = _mm_sub_ps(acc.m, _mm_mul_ps(S->m, _mm_set1_ps(fl(ireg)))); u_kind = 2; break;
        case UP_MAX_BC:   { uint32_t tb = T->u[op->up_aux]; for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = fpmax(S->u[i], tb); u_kind = 3; break; }
        case UP_MIN_BC:   { uint32_t tb = T->u[op->up_aux]; for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = fpmin(S->u[i], tb); u_kind = 3; break; }
        case UP_MAX:      { for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = fpmax(S->u[i], T->u[i]); u_kind = 3; break; }
        case UP_MIN:      { for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = fpmin(S->u[i], T->u[i]); u_kind = 3; break; }
        case UP_MAXI:     { for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = fpmax(S->u[i], ireg); u_kind = 3; break; }
        case UP_MINI:     { for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = fpmin(S->u[i], ireg); u_kind = 3; break; }
        case UP_ITOF:     { int sc = op->up_aux; for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = itof(S->s[i], sc); u_reg = op->up_ft; u_kind = 3; break; }
        case UP_FTOI:     { int sc = op->up_aux; for (int i = 0; i < 4; i++) if (u_dest & (8 >> i)) u_val.u[i] = (uint32_t)ftoi(S->u[i], sc); u_reg = op->up_ft; u_kind = 3; break; }
        case UP_ABS:      { u_val.m = _mm_and_ps(S->m, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); u_reg = op->up_ft; u_kind = 3; break; }
        case UP_CLIP: {
            float wf = fabsf(T->f[3]);
            uint32_t fl2 = 0;
            if (S->f[0] > wf) fl2 |= 1u;  if (S->f[0] < -wf) fl2 |= 2u;
            if (S->f[1] > wf) fl2 |= 4u;  if (S->f[1] < -wf) fl2 |= 8u;
            if (S->f[2] > wf) fl2 |= 16u; if (S->f[2] < -wf) fl2 |= 32u;
            u_clip = ((clipf << 6) | fl2) & 0xFFFFFFu;
            u_kind = 4;
            break;
        }
        case UP_OPMSUB: {
            u_val.f[0] = acc.f[0] - S->f[1] * T->f[2];
            u_val.f[1] = acc.f[1] - S->f[2] * T->f[0];
            u_val.f[2] = acc.f[2] - S->f[0] * T->f[1];
            u_val.f[3] = 0.0f;
            setmac_partial(&u_val, 0xE);
            u_kind = 3; /* MAC already updated */
            break;
        }
        case UP_OPMULA: {
            u_val.f[0] = S->f[1] * T->f[2];
            u_val.f[1] = S->f[2] * T->f[0];
            u_val.f[2] = S->f[0] * T->f[1];
            u_val.f[3] = 0.0f;
            setmac_partial(&u_val, 0xE);
            u_kind = 5; /* acc write, MAC already updated */
            break;
        }
        default:
            rr_vu1_unsup_op[op->up_aux]++;
            break;
        }
        if (u_kind == 1 || u_kind == 2) {
            if (rec) rec_mac_write(u_val.m, u_dest, n);
            else {
                mac_pipe[mac_pos].v.m = u_val.m;
                mac_pipe[mac_pos].dest = (uint8_t)u_dest;
                mac_pipe[mac_pos].valid = 1;
            }
        }
    }
    if (!rec) mac_pos = (mac_pos + 1u) & 3u;

    /* Execute lower */
    int br = 0; uint32_t tgt = 0;
    const uint8_t lop = op->lo_op;
    if (lop != LO_NOP) {
        const int is = op->lo_fs & 15, it = op->lo_ft & 15;
        switch (lop) {
        case LO_LQ:    vset_u(op->lo_ft, op->lo_dest, dmem((vi[is] + op->lo_imm) & 0xFFFFu)); break;
        case LO_SQ: {
            uint32_t *m = dmem((vi[it] + op->lo_imm) & 0xFFFFu);
            const uint32_t *s = vf[op->lo_fs].u;
            if (op->lo_dest == 0xF) { m[0] = s[0]; m[1] = s[1]; m[2] = s[2]; m[3] = s[3]; }
            else { for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) m[i] = s[i]; }
            break;
        }
        case LO_LQI: {
            vset_u(op->lo_ft, op->lo_dest, dmem(vi[is]));
            if (is) vi[is] = (vi[is] + 1u) & 0xFFFFu;
            break;
        }
        case LO_SQI: {
            uint32_t *m = dmem(vi[it]);
            const uint32_t *s = vf[op->lo_fs].u;
            if (op->lo_dest == 0xF) { m[0] = s[0]; m[1] = s[1]; m[2] = s[2]; m[3] = s[3]; }
            else { for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) m[i] = s[i]; }
            if (it) vi[it] = (vi[it] + 1u) & 0xFFFFu;
            break;
        }
        case LO_LQD: {
            if (is) vi[is] = (vi[is] - 1u) & 0xFFFFu;
            vset_u(op->lo_ft, op->lo_dest, dmem(vi[is]));
            break;
        }
        case LO_SQD: {
            if (it) vi[it] = (vi[it] - 1u) & 0xFFFFu;
            uint32_t *m = dmem(vi[it]);
            const uint32_t *s = vf[op->lo_fs].u;
            if (op->lo_dest == 0xF) { m[0] = s[0]; m[1] = s[1]; m[2] = s[2]; m[3] = s[3]; }
            else { for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) m[i] = s[i]; }
            break;
        }
        case LO_ILW: {
            if (it) {
                const uint32_t *m = dmem((vi[is] + op->lo_imm) & 0xFFFFu);
                uint32_t val = vi[it];
                for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) val = m[i] & 0xFFFFu;
                vi[it] = val;
            }
            break;
        }
        case LO_ISW: {
            uint32_t *m = dmem((vi[is] + op->lo_imm) & 0xFFFFu);
            uint32_t val = vi[it] & 0xFFFFu;
            for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) m[i] = val;
            break;
        }
        case LO_ILWR: {
            if (it) {
                const uint32_t *m = dmem(vi[is]);
                uint32_t val = vi[it];
                for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) val = m[i] & 0xFFFFu;
                vi[it] = val;
            }
            break;
        }
        case LO_ISWR: {
            uint32_t *m = dmem(vi[is]);
            uint32_t val = vi[it] & 0xFFFFu;
            for (int i = 0; i < 4; i++) if (op->lo_dest & (8 >> i)) m[i] = val;
            break;
        }
        case LO_MOVE: vset_m(op->lo_ft, op->lo_dest, vf[op->lo_fs].m); break;
        case LO_MR32: vset_m(op->lo_ft, op->lo_dest, _mm_shuffle_ps(vf[op->lo_fs].m, vf[op->lo_fs].m, _MM_SHUFFLE(0, 3, 2, 1))); break;
        case LO_DIV: {
            if (q_delay > 0) { qreg = q_pending; q_delay = 0; }
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3], tb = vf[op->lo_ft].u[op->lo_aux >> 2];
            stat &= 0xFCFu;
            if (!(tb & 0x7F800000u)) { stat |= (fb & 0x7F800000u) ? 0x20u : 0x10u; q_pending = ((fb ^ tb) & 0x80000000u) | 0x7F7FFFFFu; }
            else { int ov = 0, ud = 0; q_pending = cvt(F(fb) / F(tb), &ov, &ud); }
            q_delay = 2; if (rec) q_ready_n = n + 2u;
            break;
        }
        case LO_SQRT: {
            if (q_delay > 0) { qreg = q_pending; q_delay = 0; }
            uint32_t tb = vf[op->lo_ft].u[op->lo_aux >> 2]; stat &= 0xFCFu;
            if (tb & 0x80000000u) stat |= 0x10u;
            q_pending = (tb & 0x7F800000u) ? bits(sqrtf(fabsf(F(tb)))) : 0;
            q_delay = 2; if (rec) q_ready_n = n + 2u;
            break;
        }
        case LO_RSQRT: {
            if (q_delay > 0) { qreg = q_pending; q_delay = 0; }
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3], tb = vf[op->lo_ft].u[op->lo_aux >> 2];
            stat &= 0xFCFu; if (tb & 0x80000000u) stat |= 0x10u;
            if (!(tb & 0x7F800000u)) { stat |= (fb & 0x7F800000u) ? 0x20u : 0x10u; q_pending = (fb & 0x80000000u) | 0x7F7FFFFFu; }
            else { int ov = 0, ud = 0; q_pending = cvt(F(fb) / sqrtf(fabsf(F(tb))), &ov, &ud); }
            q_delay = 2; if (rec) q_ready_n = n + 2u;
            break;
        }
        case LO_WAITQ:
            if (q_delay > 0) { qreg = q_pending; q_delay = 0; }
            break;
        case LO_WAITP:
            if (q_delay > 0) { qreg = q_pending; q_delay = 0; }
            break;
        case LO_MTIR: if (it) vi[it] = vf[op->lo_fs].u[op->lo_aux & 3] & 0xFFFFu; break;
        case LO_MFIR: { uint32_t v = (uint32_t)(int32_t)(int16_t)vi[is]; vset_m(op->lo_ft, op->lo_dest, _mm_castsi128_ps(_mm_set1_epi32((int)v))); break; }
        case LO_IADD:   if (op->lo_id) vi[op->lo_id] = (vi[is] + vi[it]) & 0xFFFFu; break;
        case LO_ISUB:   if (op->lo_id) vi[op->lo_id] = (vi[is] - vi[it]) & 0xFFFFu; break;
        case LO_IADDI:  if (op->lo_id) vi[op->lo_id] = (vi[is] + op->lo_imm) & 0xFFFFu; break;
        case LO_IAND:   if (op->lo_id) vi[op->lo_id] = (vi[is] & vi[it]) & 0xFFFFu; break;
        case LO_IOR:    if (op->lo_id) vi[op->lo_id] = (vi[is] | vi[it]) & 0xFFFFu; break;
        case LO_IADDIU: if (it) vi[it] = (vi[is] + (uint16_t)op->lo_imm) & 0xFFFFu; break;
        case LO_ISUBIU: if (it) vi[it] = (vi[is] - (uint16_t)op->lo_imm) & 0xFFFFu; break;
        case LO_B:     tgt = (uint16_t)op->lo_imm; br = 1; break;
        case LO_BAL:   if (it) vi[it] = (pc + 2u) & 0xFFFFu; tgt = (uint16_t)op->lo_imm; br = 1; break;
        case LO_JR:    tgt = vi[is] & 0x7FFu; br = 1; break;
        case LO_JALR:  if (it) vi[it] = (pc + 2u) & 0xFFFFu; tgt = vi[is] & 0x7FFu; br = 1; break;
        case LO_IBEQ:  if ((int16_t)vi[is] == (int16_t)vi[it]) { tgt = (uint16_t)op->lo_imm; br = 1; } break;
        case LO_IBNE:  if ((int16_t)vi[is] != (int16_t)vi[it]) { tgt = (uint16_t)op->lo_imm; br = 1; } break;
        case LO_IBLTZ: if ((int16_t)vi[is] < 0)  { tgt = (uint16_t)op->lo_imm; br = 1; } break;
        case LO_IBGTZ: if ((int16_t)vi[is] > 0)  { tgt = (uint16_t)op->lo_imm; br = 1; } break;
        case LO_IBLEZ: if ((int16_t)vi[is] <= 0) { tgt = (uint16_t)op->lo_imm; br = 1; } break;
        case LO_IBGEZ: if ((int16_t)vi[is] >= 0) { tgt = (uint16_t)op->lo_imm; br = 1; } break;
        case LO_FC_FS_FM: {
            if (rec && op->lo_aux >= 0x14 && op->lo_aux <= 0x1B) rec_mac_commit(n, 0);   /* FSxxx / FMxxx read status/MAC */
            uint32_t i24 = op->lo_raw & 0xFFFFFFu, imm12 = ((op->lo_raw >> 10) & 0x800u) | (op->lo_raw & 0x7FFu);
            switch (op->lo_aux) {
            case 0x10: vi[1] = (clipf & 0xFFFFFFu) == i24; break;
            case 0x11: clipf = i24; break;
            case 0x12: vi[1] = (clipf & i24) != 0; break;
            case 0x13: vi[1] = ((clipf | i24) & 0xFFFFFFu) == 0xFFFFFFu; break;
            case 0x14: flush_mac(); if (it) vi[it] = (stat & 0xFFFu) == imm12; break;
            case 0x15: flush_mac(); stat = (imm12 & 0xFC0u) | (stat & 0x3Fu); break;
            case 0x16: flush_mac(); if (it) vi[it] = stat & imm12 & 0xFFFu; break;
            case 0x17: flush_mac(); if (it) vi[it] = (stat | imm12) & 0xFFFu; break;
            case 0x18: flush_mac(); if (it) vi[it] = macf == (vi[is] & 0xFFFFu); break;
            case 0x1A: flush_mac(); if (it) vi[it] = macf & vi[is]; break;
            case 0x1B: flush_mac(); if (it) vi[it] = macf | vi[is]; break;
            case 0x1C: if (it) vi[it] = clipf & 0xFFFu; break;
            default: rr_vu1_unsup_op[op->lo_aux]++; break;
            }
            break;
        }
        case LO_RNEXT: {
            if (op->lo_ft) {
                uint32_t r = rreg, x = (r >> 4) & 1u, y = (r >> 22) & 1u;
                r = (((r << 1) ^ (x ^ y)) & 0x7FFFFFu) | 0x3F800000u; rreg = r;
                vset_m(op->lo_ft, op->lo_dest, _mm_castsi128_ps(_mm_set1_epi32((int)r)));
            }
            break;
        }
        case LO_RGET:  { uint32_t r = (rreg & 0x7FFFFFu) | 0x3F800000u; vset_m(op->lo_ft, op->lo_dest, _mm_castsi128_ps(_mm_set1_epi32((int)r))); break; }
        case LO_RINIT: rreg = (vf[op->lo_fs].u[op->lo_aux & 3] & 0x7FFFFFu) | 0x3F800000u; break;
        case LO_RXOR:  rreg = ((rreg ^ vf[op->lo_fs].u[op->lo_aux & 3]) & 0x7FFFFFu) | 0x3F800000u; break;
        case LO_XTOP:  if (it) vi[it] = rr_vu1_top & 0x3FFu; break;
        case LO_XITOP: if (it) vi[it] = itop & 0x3FFu; break;
        case LO_XGKICK:
            if (__builtin_expect(xgk_mode, 0)) {   /* RR_VU1_VERIFY: record (address, data memory) per kick */
                uint64_t h = 1469598103934665603ull ^ (vi[is] & 0x3FFu);
                for (int i = 0; i < 4096; i++) { h ^= rr_vu1_data[i]; h *= 1099511628211ull; }
                if (xgk_n < 64) xgk_log[xgk_n] = h;
                xgk_n++;
                if (xgk_mode == 1) break;
            }
            rr_vu1_xgkicks++;
            rr_gif_xgkick(dmem(vi[is]));
            break;
        case LO_MFP:
            vset_m(op->lo_ft, op->lo_dest, _mm_castsi128_ps(_mm_set1_epi32((int)preg)));
            break;
        case LO_ESADD: {
            const Vec *S = &vf[op->lo_fs];
            float d = S->f[0] * S->f[0] + S->f[1] * S->f[1] + S->f[2] * S->f[2];
            int ov = 0, ud = 0; preg = cvt(d, &ov, &ud);
            break;
        }
        case LO_ERSADD: {
            const Vec *S = &vf[op->lo_fs];
            float d = S->f[0] * S->f[0] + S->f[1] * S->f[1] + S->f[2] * S->f[2];
            if (d == 0.0f) preg = 0x7F7FFFFFu;
            else { int ov = 0, ud = 0; preg = cvt(1.0f / d, &ov, &ud); }
            break;
        }
        case LO_ELENG: {
            const Vec *S = &vf[op->lo_fs];
            float d = S->f[0] * S->f[0] + S->f[1] * S->f[1] + S->f[2] * S->f[2];
            int ov = 0, ud = 0; preg = cvt(sqrtf(d), &ov, &ud);
            break;
        }
        case LO_ERLENG: {
            const Vec *S = &vf[op->lo_fs];
            float d = S->f[0] * S->f[0] + S->f[1] * S->f[1] + S->f[2] * S->f[2];
            if (d == 0.0f) preg = 0x7F7FFFFFu;
            else { int ov = 0, ud = 0; preg = cvt(1.0f / sqrtf(d), &ov, &ud); }
            break;
        }
        case LO_EATANxy: {
            const Vec *S = &vf[op->lo_fs];
            int ov = 0, ud = 0; preg = cvt(atan2f(S->f[1], S->f[0]), &ov, &ud);
            break;
        }
        case LO_EATANxz: {
            const Vec *S = &vf[op->lo_fs];
            int ov = 0, ud = 0; preg = cvt(atan2f(S->f[2], S->f[0]), &ov, &ud);
            break;
        }
        case LO_ESUM: {
            const Vec *S = &vf[op->lo_fs];
            int ov = 0, ud = 0; preg = cvt(S->f[0] + S->f[1] + S->f[2] + S->f[3], &ov, &ud);
            break;
        }
        case LO_ESQRT: {
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3];
            preg = (fb & 0x7F800000u) ? bits(sqrtf(fabsf(F(fb)))) : 0u;
            break;
        }
        case LO_ERSQRT: {
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3];
            if (!(fb & 0x7F800000u)) preg = 0x7F7FFFFFu;
            else { int ov = 0, ud = 0; preg = cvt(1.0f / sqrtf(fabsf(F(fb))), &ov, &ud); }
            break;
        }
        case LO_ERCPR: {
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3];
            if (!(fb & 0x7F800000u)) preg = (fb & 0x80000000u) | 0x7F7FFFFFu;
            else { int ov = 0, ud = 0; preg = cvt(1.0f / F(fb), &ov, &ud); }
            break;
        }
        case LO_ESIN: {
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3];
            int ov = 0, ud = 0; preg = cvt(sinf(F(fb)), &ov, &ud);
            break;
        }
        case LO_EATAN: {
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3];
            int ov = 0, ud = 0; preg = cvt(atanf(F(fb)), &ov, &ud);
            break;
        }
        case LO_EEXP: {
            uint32_t fb = vf[op->lo_fs].u[op->lo_aux & 3];
            int ov = 0, ud = 0; preg = cvt(expf(-F(fb)), &ov, &ud);
            break;
        }
        default:
            rr_vu1_unsup_op[op->lo_aux]++;
            break;
        }
    }

    /* Apply upper write after lower */
    if (u_kind == 1 || u_kind == 3) {
        vset_m(u_reg, u_dest, u_val.m);
    } else if (u_kind == 2 || u_kind == 5) {
        if (u_dest == 0xF) acc.m = u_val.m;
        else { __m128 m = dest_mask[u_dest].m; acc.m = _mm_or_ps(_mm_and_ps(u_val.m, m), _mm_andnot_ps(m, acc.m)); }
    } else if (u_kind == 4) {
        clipf = u_clip;
    }
    *br_out = br; *tgt_out = tgt;
}

#ifdef RR_VU1_REC
/* AOT translation of the game's microcode (tools/gen_vu1_rec.py, generated into the build tree from the user's ELF).
 * Used only while rr_vu1_micro matches the words it was generated from; RR_VU1_INTERP=1 forces the interpreter. */
#include "vu1_rec.inc"
static uint32_t vu1_rec_checked_gen;
static int vu1_rec_usable;
static int vu1_rec_ok(void) {
    if (__builtin_expect(vu1_rec_checked_gen != vu_micro_gen, 0)) {
        vu1_rec_checked_gen = vu_micro_gen;
        vu1_rec_usable = VU1_REC_AVAILABLE && getenv("RR_VU1_INTERP") == NULL && memcmp(rr_vu1_micro, vu1_rec_words, sizeof vu1_rec_words) == 0;
        fprintf(stderr, "[vu1x] microcode %s the AOT translation -> %s\n", vu1_rec_usable ? "matches" : "differs from",
                vu1_rec_usable ? "translated" : "interpreter");
    }
    return vu1_rec_usable;
}
#endif

static void vu1_interp_run(uint32_t pc, uint32_t start_pc, int cont, int tracing) {
    int end_after = 0, have_branch = 0; uint32_t branch_to = 0;
    for (unsigned n = 0; n < 200000; n++) {
        const Vu1Op *op = &decoded[pc];
        if (__builtin_expect(tracing, 0)) {
            uint32_t lo = rr_vu1_micro[pc * 2], up = rr_vu1_micro[pc * 2 + 1];
            if (n < 500) fprintf(stderr, "T %03x: %08x %08x q=%08x vf25=%08x %08x %08x %08x clip=%x vi1=%x vi10=%x vi12=%x\n",
                                 pc, lo, up, qreg, vf[25].u[0], vf[25].u[1], vf[25].u[2], vf[25].u[3], clipf, vi[1], vi[10], vi[12]);
            if (pc == 0x1d3 && n < 400) {
                for (int r = 5; r <= 8; r++) fprintf(stderr, "M vf%d=%08x %08x %08x %08x\n", r, vf[r].u[0], vf[r].u[1], vf[r].u[2], vf[r].u[3]);
                fprintf(stderr, "M vf23=%08x %08x %08x %08x\n", vf[23].u[0], vf[23].u[1], vf[23].u[2], vf[23].u[3]);
            }
            if (pc == 0x1d7 && n < 400) fprintf(stderr, "C vf26=%08x %08x %08x %08x clipf=%x\n", vf[26].u[0], vf[26].u[1], vf[26].u[2], vf[26].u[3], clipf);
        }

        int br = 0; uint32_t tgt = 0;
        vu1_exec_pair(op, pc, &br, &tgt, 0, 0);

        if (end_after) {
            if (q_delay > 0) { qreg = q_pending; q_delay = 0; }
            drain_mac_pipe();
            rr_vu1_insns += (unsigned long long)(n + 1);
            saved_pc = have_branch ? (branch_to & 0x7FFu) : ((pc + 1u) & 0x7FFu);
            if (__builtin_expect(dbg_runs < 8, 0)) { dbg_runs++; fprintf(stderr, "[vu1x] run pc=%x cont=%d insns=%u\n", start_pc, cont, n + 1); }
            return;
        }
        if (op->flags & 2u) end_after = 1;
        if (have_branch) { pc = branch_to & 0x7FFu; have_branch = 0; } else pc = (pc + 1u) & 0x7FFu;
        if (br) { have_branch = 1; branch_to = tgt; }
    }
    rr_vu1_insns += 200000ull;
    rr_vu1_runaway++;
}

#ifdef RR_VU1_REC
/* RR_VU1_VERIFY=1: every run executes on the interpreter first (XGKICKs recorded, not sent), the state is restored,
 * then the translation runs for real; all VU1 state, data memory and the XGKICK packet sequence must be identical. */
typedef struct {
    Vec vf[32], acc, committed_mac_vec;
    uint32_t vi[16], qreg, q_pending, ireg, preg, rreg, macf, stat, clipf, saved_pc, itop, mac_pos;
    int q_delay, mac_dirty;
    uint8_t committed_mac_dest;
    Vec mp_v[4]; uint8_t mp_dest[4], mp_valid[4];
    uint32_t data[4096];
    int xgk_n; uint64_t xgk[64];
} Vu1Snap;
static Vu1Snap vsnap_before, vsnap_interp, vsnap_rec;
static void vu1_snap(Vu1Snap *s) {
    memset(s, 0, sizeof *s);
    memcpy(s->vf, vf, sizeof vf); s->acc = acc; s->committed_mac_vec = committed_mac_vec;
    memcpy(s->vi, vi, sizeof vi);
    s->qreg = qreg; s->q_pending = q_pending; s->ireg = ireg; s->preg = preg; s->rreg = rreg; s->macf = macf; s->stat = stat;
    s->clipf = clipf; s->saved_pc = saved_pc; s->itop = itop; s->mac_pos = mac_pos; s->q_delay = q_delay; s->mac_dirty = mac_dirty;
    s->committed_mac_dest = committed_mac_dest;
    for (int i = 0; i < 4; i++) { s->mp_v[i] = mac_pipe[i].v; s->mp_dest[i] = mac_pipe[i].dest; s->mp_valid[i] = mac_pipe[i].valid; }
    memcpy(s->data, rr_vu1_data, sizeof s->data);
    s->xgk_n = xgk_n; memcpy(s->xgk, xgk_log, sizeof xgk_log);
}
static void vu1_restore(const Vu1Snap *s) {
    memcpy(vf, s->vf, sizeof vf); acc = s->acc; committed_mac_vec = s->committed_mac_vec;
    memcpy(vi, s->vi, sizeof vi);
    qreg = s->qreg; q_pending = s->q_pending; ireg = s->ireg; preg = s->preg; rreg = s->rreg; macf = s->macf; stat = s->stat;
    clipf = s->clipf; saved_pc = s->saved_pc; itop = s->itop; mac_pos = s->mac_pos; q_delay = s->q_delay; mac_dirty = s->mac_dirty;
    committed_mac_dest = s->committed_mac_dest;
    for (int i = 0; i < 4; i++) { mac_pipe[i].v = s->mp_v[i]; mac_pipe[i].dest = s->mp_dest[i]; mac_pipe[i].valid = s->mp_valid[i]; }
    memcpy(rr_vu1_data, s->data, sizeof s->data);
}
static void vu1_verify_report(uint32_t start_pc, int cont) {
    static unsigned long long checked, bad;
    checked++;
    /* the translation keeps the MAC pipeline lazily (mw_* ring): the interpreter's ring position and the payload of
     * its drained (invalid) slots are not state */
    vsnap_interp.mac_pos = vsnap_rec.mac_pos = 0;
    memset(vsnap_interp.mp_v, 0, sizeof vsnap_interp.mp_v); memset(vsnap_rec.mp_v, 0, sizeof vsnap_rec.mp_v);
    memset(vsnap_interp.mp_dest, 0, sizeof vsnap_interp.mp_dest); memset(vsnap_rec.mp_dest, 0, sizeof vsnap_rec.mp_dest);
    if (memcmp(&vsnap_interp, &vsnap_rec, sizeof vsnap_rec) != 0) {
        bad++;
        if (bad <= 10) {
            fprintf(stderr, "[vu1-verify] MISMATCH run #%llu pc=%x cont=%d:", checked, start_pc, cont);
            for (int r = 0; r < 32; r++) if (memcmp(&vsnap_interp.vf[r], &vsnap_rec.vf[r], 16)) fprintf(stderr, " vf%d", r);
            for (int r = 0; r < 16; r++) if (vsnap_interp.vi[r] != vsnap_rec.vi[r]) fprintf(stderr, " vi%d(%x/%x)", r, vsnap_interp.vi[r], vsnap_rec.vi[r]);
            if (memcmp(&vsnap_interp.acc, &vsnap_rec.acc, 16)) fprintf(stderr, " acc");
            if (vsnap_interp.saved_pc != vsnap_rec.saved_pc) fprintf(stderr, " saved_pc(%x/%x)", vsnap_interp.saved_pc, vsnap_rec.saved_pc);
            if (vsnap_interp.macf != vsnap_rec.macf || vsnap_interp.stat != vsnap_rec.stat || vsnap_interp.clipf != vsnap_rec.clipf) fprintf(stderr, " flags");
            if (vsnap_interp.qreg != vsnap_rec.qreg || vsnap_interp.preg != vsnap_rec.preg) fprintf(stderr, " q/p");
            if (memcmp(vsnap_interp.data, vsnap_rec.data, sizeof vsnap_rec.data)) fprintf(stderr, " data");
            if (vsnap_interp.xgk_n != vsnap_rec.xgk_n || memcmp(vsnap_interp.xgk, vsnap_rec.xgk, sizeof vsnap_rec.xgk)) fprintf(stderr, " xgkick(%d/%d)", vsnap_interp.xgk_n, vsnap_rec.xgk_n);
            fputc('\n', stderr);
        }
    }
    if ((checked & 0xFFFFull) == 0) fprintf(stderr, "[vu1-verify] %llu runs checked, %llu mismatches\n", checked, bad);
}
#endif

void rr_vu1_run(uint32_t pc, int cont) {
    if (!vu_init) { vu_init = 1; init_tables(); }
    if (__builtin_expect(vu_decoded_gen != vu_micro_gen, 0)) decode_micro();
    if (cont) pc = saved_pc;
    pc &= 0x7FFu; uint32_t start_pc = pc;
    itop = rr_vu1_itop;

    static unsigned long long runs; runs++;
    static int64_t trace_target = -2;
    if (trace_target == -2) {
        const char *e = getenv("RR_VU1_TRACE");
        trace_target = e ? (int64_t)strtoll(e, NULL, 10) : -1;
    }
    int tracing = (trace_target >= 0 && runs == (unsigned long long)trace_target);
    if (__builtin_expect(tracing, 0)) {
        for (uint32_t a = 0x26c; a < 0x290; a++)
            fprintf(stderr, "D %03x: %08x %08x\n", a, rr_vu1_micro[a * 2], rr_vu1_micro[a * 2 + 1]);
    }

    /* Enable SSE2 Flush-To-Zero + Denormals-Are-Zero (PS2 VU1 FP semantics) */
    unsigned int old_mxcsr = _mm_getcsr();
    _mm_setcsr(old_mxcsr | 0x8040u);

#ifdef RR_VU1_REC
    if (!tracing && vu1_rec_ok()) {
        static int verify = -1;
        if (verify < 0) verify = getenv("RR_VU1_VERIFY") != NULL;
        if (__builtin_expect(verify, 0)) {
            vu1_snap(&vsnap_before);
            xgk_mode = 1; xgk_n = 0;
            vu1_interp_run(pc, start_pc, cont, 0);
            vu1_snap(&vsnap_interp);
            vu1_restore(&vsnap_before);
            xgk_mode = 2; xgk_n = 0;
            vu1_rec_run(pc, start_pc, cont);
            xgk_mode = 0;
            vu1_snap(&vsnap_rec);
            vu1_verify_report(start_pc, cont);
        } else {
            vu1_rec_run(pc, start_pc, cont);
        }
        _mm_setcsr(old_mxcsr);
        return;
    }
#endif
    vu1_interp_run(pc, start_pc, cont, tracing);
    _mm_setcsr(old_mxcsr);
}
