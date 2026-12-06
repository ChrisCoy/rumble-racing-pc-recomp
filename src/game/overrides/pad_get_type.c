/* Host pad boundary replacing engine/platform/pad (pad_init, pad_poll_all, pad_get_buttons,
 * pad_get_type, pad_get_analog_data). Feeds rr::platform::Input into the game's PS2 pad state
 * (D_001EF388 tick, D_001EF640 frame, D_001EF390 PadState[2], D_001EF600 PadReadBuf[2]). */
#include <stdint.h>
#include <string.h>

typedef uint32_t (*rr_pad_poll_fn)(int port, uint8_t analog_out[4]);

static rr_pad_poll_fn g_pad_poll_cb = 0;
static uint16_t g_pad_buttons[2] = {0, 0};

void rr_pad_set_poll_cb(rr_pad_poll_fn cb) {
    g_pad_poll_cb = cb;
}

static uint8_t *pad_state_ptr(int port) {
    return (uint8_t *)(uintptr_t)(0x001EF390u + (uint32_t)port * 0x2Cu);
}

static uint8_t *pad_buf_ptr(int port) {
    return (uint8_t *)(uintptr_t)(0x001EF600u + (uint32_t)port * 0x20u);
}

void pad_init(void) {
    for (int port = 0; port < 2; ++port) {
        uint8_t *st = pad_state_ptr(port);
        uint8_t *buf = pad_buf_ptr(port);
        memset(st, 0, 0x2C);
        st[0x02] = 1; /* connected */
        st[0x0C] = 4; /* DualShock 2 */
        memset(buf, 0, 0x20);
        buf[0x04] = 0x80; buf[0x05] = 0x80; /* right stick X, Y */
        buf[0x06] = 0x80; buf[0x07] = 0x80; /* left stick X, Y */
        g_pad_buttons[port] = 0;
    }
}

void pad_poll_all(void) {
    *(volatile int32_t *)(uintptr_t)0x001EF388u += 5;
    *(volatile int32_t *)(uintptr_t)0x001EF640u += 1;
    for (int port = 0; port < 2; ++port) {
        uint8_t *st = pad_state_ptr(port);
        uint8_t *buf = pad_buf_ptr(port);
        st[0x02] = 1;
        st[0x0C] = 4;
        uint8_t analog[4] = {0x80, 0x80, 0x80, 0x80};
        uint32_t btns = g_pad_poll_cb ? g_pad_poll_cb(port, analog) : 0u;
        g_pad_buttons[port] = (uint16_t)(btns & 0xFFFFu);
        *(uint16_t *)(buf + 0x00) = 0;
        *(uint16_t *)(buf + 0x02) = g_pad_buttons[port];
        buf[0x04] = analog[0];
        buf[0x05] = analog[1];
        buf[0x06] = analog[2];
        buf[0x07] = analog[3];
    }
}

unsigned int pad_get_buttons(int port) {
    if (port < 0 || port >= 2) return 0;
    return g_pad_buttons[port];
}

unsigned char pad_get_type(int port) {
    if (port < 0 || port >= 2) return 0;
    return 4;
}

void *pad_get_analog_data(int port) {
    if (port < 0 || port >= 2) return 0;
    return pad_buf_ptr(port) + 0x04;
}

int scePadGetState(int port, int slot) {
    (void)slot;
    return (port == 0 || port == 1) ? 6 : 0; /* scePadStateStable = 6 */
}
