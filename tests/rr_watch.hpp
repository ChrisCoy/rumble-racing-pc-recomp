// Native write watchpoints for memdiff step 2 ("who wrote this word?"): x86 debug registers DR0-DR3 on the game
// thread, a vectored exception handler logs every write (frame, new value, EIP and the EBP-chain return addresses)
// to <out>/watch.csv. tools/memdiff/watchcmp.py symbolises the host addresses and aligns the log with the PS2 side
// (PCSX2 write memchecks, tools/parity/ps2_run.py), naming the first write that differs.
#pragma once

#include <cstdint>
#include <string>

namespace rr_watch {

// Arm a write watchpoint on [addr, addr+len) (len 1, 2 or 4, naturally aligned). Up to 4. Must be called on the
// game thread. Returns false when no slot is free or the range is invalid.
bool add(const std::string& name, uint32_t addr, uint32_t len, const std::string& out_dir);
void clear();
// Frame label for hits: writes after tick N belong to frame N+1 (same convention as the PS2 side).
void set_frame(uint64_t frame);

} // namespace rr_watch
