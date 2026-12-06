// Parity scenario interpreter (native side). The same scenario file is executed by tools/parity/ps2_run.py against the
// original game in PCSX2; both sides tick once per gs_swap_buffers and sync on game RAM (identity arena => same
// addresses), so loading-time differences do not desync the captures. Format: tools/parity/README.md.
#pragma once

#include <cstdint>

namespace rr::platform { class Video; }

namespace rr_scn {

// Loads RR_SCENARIO into RR_PARITY_OUT (creates shots/, timeline.csv, trace.csv). False when no scenario is set.
bool load_from_env();
bool active();
// Once per presented frame, after drawing and before end_frame (so a shot captures this frame).
void tick(uint64_t frame, rr::platform::Video* video, uint64_t audio_frames);
// PS2 PadReadBuf button mask (active-high, byte-swapped: 0x0040 cross ...) the scenario currently holds on `port`.
uint32_t pad_mask(int port);
// Scenario reached `end` (or failed: timeout / parse error). exit_code() 0 = completed.
bool finished();
int exit_code();

} // namespace rr_scn
