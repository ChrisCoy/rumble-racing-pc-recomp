#include "rr/engine/resource/chunk_file.h"
#include "rr/platform/fs.h"

#include <cstdlib>
#include <cstring>
#include <iostream>

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

using namespace rr::engine;

namespace {
void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i)));
}
} // namespace

int main() {
    // --- LZ: literal run + fill + forward match -------------------------------------------
    {
        // literal "ABCD" (0x8800|4), fill: high=1 -> offset 1, len=(0x05)+3=8 => 8x 'D'
        // match: offset 4, len_tag 0 -> 3 bytes copied from 4 back.
        const uint8_t src[] = {0x88, 0x04, 'A', 'B', 'C', 'D', 0x98, 0x05, 0x00, 0x04};
        uint8_t dst[64 + 15] = {};
        lz_decompress(src, dst, 15);
        RR_CHECK(std::memcmp(dst, "ABCD", 4) == 0);
        for (int i = 4; i < 12; ++i) RR_CHECK(dst[i] == 'D');
        RR_CHECK(std::memcmp(dst + 12, "DDD", 3) == 0); // match from offset 4 => 'D','D','D'
    }

    // --- Container: CTRL + SHDR + SDAT, then FILL -------------------------------------------
    {
        std::vector<uint8_t> f;
        put32(f, fourcc('C', 'T', 'R', 'L')); put32(f, 0x18);
        put32(f, 0); put32(f, 0x100); put32(f, 0x200); put32(f, 0x6000);
        // SHDR (0x3c): SHOC,size,0,0,SHDR, heap_mode=2, tag 'RPNS', param=1, size=8, reloc*3, 0
        put32(f, fourcc('S', 'H', 'O', 'C')); put32(f, 0x3C); put32(f, 0); put32(f, 0);
        put32(f, fourcc('S', 'H', 'D', 'R')); put32(f, 2); put32(f, fourcc('R', 'P', 'N', 'S'));
        put32(f, 1); put32(f, 8); put32(f, ~0u); put32(f, ~0u); put32(f, ~0u); put32(f, 0); put32(f, 0);
        put32(f, 0); // condition: empty
        // SDAT: 8 bytes
        put32(f, fourcc('S', 'H', 'O', 'C')); put32(f, 0x14 + 8); put32(f, 0); put32(f, 0);
        put32(f, fourcc('S', 'D', 'A', 'T'));
        for (int i = 0; i < 8; ++i) f.push_back(uint8_t(0x10 + i));
        put32(f, fourcc('F', 'I', 'L', 'L')); put32(f, 8);
        f.resize(0x6000);

        const ChunkFile cf = parse_chunk_file(f.data(), f.size());
        RR_CHECK(cf.has_ctrl && cf.ctrl_total_size == 0x6000 && cf.ctrl_chunk_len == 0x200);
        RR_CHECK(cf.chunks.size() == 1);
        const Chunk& c = cf.chunks[0];
        RR_CHECK(c.tag == fourcc('R', 'P', 'N', 'S') && c.param == 1 && c.size == 8 && c.complete);
        RR_CHECK(!c.has_condition && c.data.size() == 8 && c.data[7] == 0x17);
        RR_CHECK(fourcc_str(c.tag) == "RPNS");
    }

    // --- Real retail file (optional): RR_DISC_DIR=<extracted disc> ----------------------------
    if (const char* dir = std::getenv("RR_DISC_DIR")) {
        rr::platform::FileSystem fs;
        std::vector<uint8_t> bytes;
        if (fs.mount_dir(dir) && fs.read_all("\DATA\LOCSE\SE1.TRK;1", bytes)) {
            const ChunkFile cf = parse_chunk_file(bytes.data(), bytes.size());
            RR_CHECK(!cf.chunks.empty());
            for (const Chunk& c : cf.chunks) RR_CHECK(c.complete);
            std::cout << "SE1.TRK: " << cf.chunks.size() << " resources\n";
        }
    }
    std::cout << "rr_engine_chunk_file: PASS\n";
    return 0;
}
