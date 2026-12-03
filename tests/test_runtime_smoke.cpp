#include "rr/hal/mem.h"

#include <cstdlib>
#include <iostream>

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

int main() {
    rr::hal::MemorySystem mem;
    RR_CHECK(mem.init());

    uint8_t* p_ram = mem.translate(0x00100008u);
    uint8_t* p_uncached = mem.translate(0x20100008u);
    RR_CHECK(p_ram != nullptr);
    RR_CHECK(p_ram == p_uncached);

    *p_ram = 0x5Au;
    RR_CHECK(*p_uncached == 0x5Au);

    uint8_t* p_spr = mem.translate(rr::hal::kScratchpadBase + 0x10u);
    RR_CHECK(p_spr != nullptr);
    *p_spr = 0xA5u;
    RR_CHECK(*mem.translate(rr::hal::kScratchpadBase + 0x10u) == 0xA5u);

    RR_CHECK(mem.translate(0x12000000u) == nullptr);

    mem.shutdown();
    std::cout << "rr_runtime_smoke: PASS\n";
    return 0;
}
