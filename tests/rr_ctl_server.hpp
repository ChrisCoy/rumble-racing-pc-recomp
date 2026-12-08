// rr_game control server (RR_CTL_PORT=<tcp port>): the native counterpart of the PCSX2 DebugServer + pad mailbox
// that the decomp's sandbox A/B harness drives (ps2-decomp/tests/sandbox/harness.py). Used by tools/sandbox/.
//
// One client at a time, localhost only, one ASCII command per line, one reply line ("ok ..." / "err ..."):
//   ping                         -> ok
//   r ADDR N                     -> ok <hex>        read N bytes (any readable address: arena or mod variables)
//   w ADDR HEX                   -> ok              write bytes (immediately, like the DebugServer while running)
//   pad PORT MASK [LX LY RX RY]  -> ok              hold PS2 buttons (PadReadBuf active-high mask, 0x0040 = cross)
//                                                   and analog sticks (0..255, 128 = centre) until the next `pad`
//   sym NAME                     -> ok <hex addr>   mod variable (src/mods: g_menu_open, rr_mod_flags, ...)
//   frame                        -> ok <presented frames> <audio frames rendered>
//   shot PATH                    -> ok              save the next presented frame (PNG); err after 5 s without one
//   quit                         -> (process exits)
// ADDR / MASK are hex (0x optional); N, PORT and the analog values are decimal.
#pragma once

#include <cstdint>

namespace rr::platform { class Video; }

namespace rr_ctl {

// Starts the listener thread when RR_CTL_PORT is set. Returns false when disabled.
bool start_from_env();
bool active();
// Pad override from the client (ORed into the host pad). Returns true when the client holds a pad state for `port`
// and fills the analog bytes (rx, ry, lx, ly) from it.
uint32_t pad_mask(int port);
bool pad_analog(int port, uint8_t analog_out[4]);
// Once per presented frame (after drawing, before end_frame): serves pending `shot` requests.
void on_present(uint64_t frame, rr::platform::Video* video, uint64_t audio_frames);

} // namespace rr_ctl
