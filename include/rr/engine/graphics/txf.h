#pragma once
// Native decoder for 'txf ' texture banks (port of tex_bank_load, ps2-decomp/src/engine/graphics/texture).
// Pixel data is stored in linear raster order in GS pixel formats (it was sent to VRAM with
// sceGsExecLoadImage), so no GS page swizzle is needed here; only the 8-bit CLUT order is swizzled.
//
// Bank layout (offsets from payload start):
//   +0x10 s16 vram_blocks, s16 n_textures, s8 n_cluts, s8 n_groups, s8 n_words
//   +0x18 words[n_words] u32, then n_groups x { 0xC-byte group hdr (count @+8), count x 0x48 texture records },
//   then CLUT section {tag, size, 12-byte records..}, pixel blob {tag, size, data}, CLUT blob {tag, size, data}.
// Texture record (0x48): 4 x 12-byte mip entries {u32 data_off, u16 ?, s16 height, s16 tbp, s16 tbw},
//   +0x30 psm, +0x31 mip count, +0x33/+0x34 id, +0x3E u16 width, +0x40 u16 height, +0x42/43 log2 w/h, +0x44 u8 clut index.
// CLUT record (12): u32 data_off, u16 width, s16 cbp, s16 entries, s16 psm (0 = CT32, 2 = CT16).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rr::engine {

// GS pixel storage modes seen in texture banks.
enum : uint8_t { PSM_CT32 = 0x00, PSM_CT24 = 0x01, PSM_CT16 = 0x02, PSM_T8 = 0x13, PSM_T4 = 0x14 };

struct TxfMip {
    uint32_t data_offset = 0; // into the pixel blob
    uint16_t width = 0, height = 0;
};

struct TxfTexture {
    uint16_t id = 0;
    uint8_t  psm = 0;
    uint8_t  clut_index = 0;
    uint16_t width = 0, height = 0;
    std::vector<TxfMip> mips;
};

struct TxfClut {
    uint32_t data_offset = 0; // into the CLUT blob
    uint16_t entries = 0;
    uint8_t  psm = 0;         // PSM_CT32 / PSM_CT16
};

struct TxfBank {
    std::vector<TxfTexture> textures;
    std::vector<TxfClut> cluts;
    std::vector<uint8_t> pixels; // pixel blob payload
    std::vector<uint8_t> clut_data;
};

// Parse a 'txf ' chunk payload. Returns false (and fills `err`) on malformed/truncated input.
bool txf_parse(const uint8_t* data, size_t size, TxfBank& out, std::string* err = nullptr);

// Decode one mip level to RGBA8 (row-major, top-down), size = mip.width*mip.height*4.
// Applies GS conventions: alpha 0x80 == opaque (CT32), TEXA TA0=0x80/TA1=0x40/AEM=1 (CT16/CT24).
bool txf_decode_rgba8(const TxfBank& bank, const TxfTexture& tex, size_t mip, std::vector<uint8_t>& rgba);

} // namespace rr::engine
