/* Host libpad: the SDK pad library (scePad*, ps2-decomp/src/sdk/libpad) for one DualShock 2 per port.
 *
 * The game's own pad layer (engine/platform/pad: pad_init, pad_poll_all, pad_poll_port, pad_get_*, vibration)
 * runs from the decomp, so PadState D_001EF390[2], the read buffers D_001EF600[2] and the tick/frame counters
 * evolve exactly as on PS2 (memdiff #21). Only the boundary below it is host: padman's answers are those of a
 * DualShock 2 in analog + pressure mode (ID 7, mode byte 0x79, 2 actuators: small = type 0, large = type 1),
 * the same answers PCSX2 gives, and scePadRead builds the raw padman frame from rr::platform::Input
 * (rr_pad_set_poll_cb, tests/rr_game.cpp): active-low buttons, sticks, 12 pressure bytes. The libpad DMA areas
 * the game passes to scePadPortOpen (gp-0x22F0, 0x1EF400..0x1EF5FF) are padman/SIF state and stay untouched. */
#include <stdint.h>
#include <string.h>

typedef uint32_t (*rr_pad_poll_fn)(int port, uint8_t analog_out[4]);

static rr_pad_poll_fn g_pad_poll_cb = 0;

void rr_pad_set_poll_cb(rr_pad_poll_fn cb) {
    g_pad_poll_cb = cb;
}

#define RR_PAD_ID_DS2      7    /* PAD_MODECURID / PAD_MODECUREXID of a DualShock 2 */
#define RR_PAD_MODE_BYTE   0x79 /* ID 7, 9 halfwords of data (analog + pressure) */
#define RR_PAD_NUM_ACT     2

static int pad_port_ok(int port, int slot) {
    return (port == 0 || port == 1) && slot == 0;
}

int scePadInit(int mode) { (void)mode; return 1; }
int scePadEnd(void) { return 1; }
/* padman's connect sequence as PCSX2 shows it at boot (memdiff #60: PadState 0x1EF390.. in boot_menu f0001/f0005
 * and a watch on it): the pad of a freshly opened port is stable in DIGITAL mode (ID 4), so the first
 * pad_poll_port (frame 1) asks scePadSetMainMode(analog, lock) and stays at mode 0 with ID 4/4 and the actuator
 * map; padman then answers scePadStateFindPad for 18 polls (frames 2..19, pad_poll_port does nothing), poll 20 is
 * stable with ID 7 (mode 0x46 -> SetActAlign -> 0x47) and the align request stays busy for 4 polls, so mode 99 /
 * type 4 and the first scePadRead come at frame 25, as on PS2. */
#define RR_PAD_ID_DIGITAL       4
#define RR_PAD_FINDPAD_POLLS    18
#define RR_PAD_REQ_BUSY_POLLS   4
static int g_pad_digital[2];  /* still in the power-on digital mode */
static int g_pad_findpad[2];  /* polls left answering FindPad after the mode switch */
static int g_pad_req_busy[2]; /* polls left answering ReqStateBusy */

int scePadPortOpen(int port, int slot, void *addr) {
    (void)addr;
    if (!pad_port_ok(port, slot)) return 0;
    g_pad_digital[port] = 1;
    g_pad_findpad[port] = 0;
    g_pad_req_busy[port] = 0;
    return 1;
}
int scePadPortClose(int port, int slot) { return pad_port_ok(port, slot); }

/* scePadStateStable = 6 (else the game auto-pauses / reports no controller). */
int scePadGetState(int port, int slot) {
    if (!pad_port_ok(port, slot)) return 0;
    if (g_pad_findpad[port] > 0) {
        --g_pad_findpad[port];
        return 1; /* scePadStateFindPad */
    }
    return 6;
}

/* scePadReqStateComplete = 0 once the request has been busy (2) for RR_PAD_REQ_BUSY_POLLS polls. */
int scePadGetReqState(int port, int slot) {
    if (!pad_port_ok(port, slot)) return 0;
    if (g_pad_req_busy[port] > 0) {
        --g_pad_req_busy[port];
        return 2; /* scePadReqStateBusy */
    }
    return 0;
}

int scePadInfoMode(int port, int slot, int term, int offs) {
    if (!pad_port_ok(port, slot)) return 0;
    switch (term) {
    case 1: /* PAD_MODECURID */
    case 2: /* PAD_MODECUREXID */
        return g_pad_digital[port] ? RR_PAD_ID_DIGITAL : RR_PAD_ID_DS2;
    case 3: /* PAD_MODECUROFFS: index of the current mode in the table */
        return g_pad_digital[port] ? 0 : 1;
    case 4: /* PAD_MODETABLE: {4 digital, 7 analog}; offs -1 = count */
        if (offs == -1) return 2;
        return offs == 0 ? 4 : offs == 1 ? RR_PAD_ID_DS2 : 0;
    default:
        return 0;
    }
}

int scePadInfoAct(int port, int slot, int actno, int term) {
    if (!pad_port_ok(port, slot)) return 0;
    if (actno == -1) return RR_PAD_NUM_ACT;
    if (actno < 0 || actno >= RR_PAD_NUM_ACT) return -1;
    /* term 3 = actuator type as pad_poll_port reads it: actuator 0 the small motor (0), 1 the large one (1) */
    return term == 3 ? actno : 1;
}

int scePadInfoPressMode(int port, int slot) { return pad_port_ok(port, slot) ? 1 : 0; }
int scePadSetMainMode(int port, int slot, int offs, int lock) {
    (void)lock;
    if (!pad_port_ok(port, slot)) return 0;
    g_pad_digital[port] = offs == 0;
    g_pad_findpad[port] = RR_PAD_FINDPAD_POLLS;
    return 1;
}
int scePadSetActAlign(int port, int slot, const unsigned char *data) {
    (void)data;
    if (!pad_port_ok(port, slot)) return 0;
    g_pad_req_busy[port] = RR_PAD_REQ_BUSY_POLLS;
    return 1;
}
int scePadSetActDirect(int port, int slot, const unsigned char *data) { (void)data; return pad_port_ok(port, slot); }

/* Pressure bytes 8..19 of the raw frame (Right Left Up Down Triangle Circle Cross Square L1 R1 L2 R2) by the
 * game-side button bit (pad_poll_port: buttons = ~(raw[2] << 8 | raw[3])). */
static const uint16_t kPressureBit[12] = {
    0x2000, 0x8000, 0x1000, 0x4000, 0x0010, 0x0020, 0x0040, 0x0080, 0x0004, 0x0008, 0x0001, 0x0002,
};

int scePadRead(int port, int slot, unsigned char *rdata) {
    if (!pad_port_ok(port, slot) || !rdata) return 0;
    uint8_t analog[4] = {0x80, 0x80, 0x80, 0x80};
    uint16_t btns = (uint16_t)(g_pad_poll_cb ? g_pad_poll_cb(port, analog) : 0u);
    memset(rdata, 0, 0x20);
    rdata[0] = 0;                 /* success */
    rdata[1] = RR_PAD_MODE_BYTE;
    rdata[2] = (uint8_t)~(btns >> 8);
    rdata[3] = (uint8_t)~btns;
    memcpy(rdata + 4, analog, 4); /* right X, Y, left X, Y */
    for (int i = 0; i < 12; ++i) rdata[8 + i] = (btns & kPressureBit[i]) ? 0xFF : 0x00;
    return 0x20;
}
