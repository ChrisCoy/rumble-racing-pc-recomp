#include "rr/engine/graphics/txf.h"
#include "rr/engine/resource/chunk_file.h"
#include "rr/platform/fs.h"

#include <cstdlib>
#include <iostream>

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

using namespace rr::engine;

int main() {
    // Malformed input must fail cleanly, not crash.
    TxfBank b;
    std::string err;
    uint8_t tiny[8] = {};
    RR_CHECK(!txf_parse(tiny, sizeof tiny, b, &err));

    // Hand-built T4 bank: 1 texture 2x1, CT32 CLUT of 16 entries.
    {
        std::vector<uint8_t> d(0x18, 0);
        auto w16 = [&](size_t o, uint16_t v) { d[o] = uint8_t(v); d[o + 1] = uint8_t(v >> 8); };
        auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back(uint8_t(v >> (8 * i))); };
        w16(0x10, 1); w16(0x12, 1); d[0x14] = 1; d[0x15] = 1; d[0x16] = 0;
        // group header (12) with count=1 at +8
        for (int i = 0; i < 2; ++i) put32(0);
        put32(1);
        // texture record (0x48)
        std::vector<uint8_t> r(0x48, 0);
        r[0x30] = PSM_T4; r[0x31] = 1; r[0x3E] = 2; r[0x41] = 0; r[0x40] = 1; r[0x44] = 0;
        r[6] = 1; // mip0 height
        d.insert(d.end(), r.begin(), r.end());
        // CLUT section: tag(4) + off_to_pixel_blob(4) + 1 record(12); blob header at p+8+off.
        const size_t cs = d.size();
        put32(0); put32(12); // pixel blob header lies right after the 12-byte record
        put32(0); // data_off
        d.push_back(16); d.push_back(0); d.push_back(0); d.push_back(0); // width, cbp
        d.push_back(16); d.push_back(0); d.push_back(0); d.push_back(0); // entries=16, psm=0
        (void)cs;
        put32(0); put32(1); // pixel blob: tag, size=1
        d.push_back(0x21);  // pixels: idx0=1 (low nibble), idx1=2 (high nibble)
        put32(0); put32(16 * 4); // CLUT blob header
        for (int i = 0; i < 16; ++i) { d.push_back(uint8_t(i * 16)); d.push_back(0); d.push_back(0); d.push_back(0x80); }

        RR_CHECK(txf_parse(d.data(), d.size(), b, &err));
        RR_CHECK(b.textures.size() == 1 && b.cluts.size() == 1);
        std::vector<uint8_t> rgba;
        RR_CHECK(txf_decode_rgba8(b, b.textures[0], 0, rgba));
        RR_CHECK(rgba.size() == 8);
        RR_CHECK(rgba[0] == 16 && rgba[3] == 255);   // idx 1 -> r=16, alpha 0x80*2 clamp 255
        RR_CHECK(rgba[4] == 32);                     // idx 2 -> r=32
    }

    // Real retail data (optional): every txf bank in SE1.TRK must decode fully.
    if (const char* dir = std::getenv("RR_DISC_DIR")) {
        rr::platform::FileSystem fs;
        std::vector<uint8_t> bytes;
        if (fs.mount_dir(dir) && fs.read_all("DATA/LOCSE/SE1.TRK", bytes)) {
            const ChunkFile cf = parse_chunk_file(bytes.data(), bytes.size());
            size_t tex = 0;
            for (const Chunk& c : cf.chunks) {
                if (c.tag != tag::TXF) continue;
                RR_CHECK(txf_parse(c.data.data(), c.data.size(), b, &err));
                for (const TxfTexture& t : b.textures) {
                    for (size_t m = 0; m < t.mips.size(); ++m) {
                        std::vector<uint8_t> rgba;
                        RR_CHECK(txf_decode_rgba8(b, t, m, rgba));
                        ++tex;
                    }
                }
            }
            RR_CHECK(tex > 0);
            std::cout << "SE1.TRK: decoded " << tex << " mip levels\n";
        }
    }
    std::cout << "rr_engine_txf: PASS\n";
    return 0;
}
