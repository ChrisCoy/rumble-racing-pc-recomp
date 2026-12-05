#include "rr/engine/graphics/txf.h"

#include <algorithm>
#include <cstring>

namespace rr::engine {
namespace {
template <class T> T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T)); // little-endian host
    return v;
}
bool fail(std::string* err, const char* msg) {
    if (err) *err = msg;
    return false;
}
} // namespace

bool txf_parse(const uint8_t* d, size_t size, TxfBank& out, std::string* err) {
    out = TxfBank{};
    if (size < 0x18) return fail(err, "txf: too small");
    const int n_tex = rd<int16_t>(d + 0x12);
    const int n_clut = rd<int8_t>(d + 0x14);
    const int n_group = rd<int8_t>(d + 0x15);
    const int n_words = rd<int8_t>(d + 0x16);
    if (n_tex < 0 || n_clut < 0 || n_group < 0 || n_words < 0) return fail(err, "txf: bad header");

    size_t p = 0x18 + size_t(n_words) * 4;
    out.textures.reserve(size_t(n_tex));
    for (int g = 0; g < n_group; ++g) {
        if (p + 0xC > size) return fail(err, "txf: truncated group header");
        const int32_t n = rd<int32_t>(d + p + 8);
        p += 0xC;
        if (n < 0 || p + size_t(n) * 0x48 > size) return fail(err, "txf: truncated texture records");
        for (int j = 0; j < n; ++j, p += 0x48) {
            const uint8_t* r = d + p;
            TxfTexture t;
            t.psm = r[0x30];
            const int mips = r[0x31];
            t.id = rd<uint16_t>(r + 0x34);
            t.width = rd<uint16_t>(r + 0x3E);
            t.height = rd<uint16_t>(r + 0x40);
            t.clut_index = r[0x44];
            if (mips < 1 || mips > 4) return fail(err, "txf: bad mip count");
            for (int m = 0; m < mips; ++m) {
                const uint8_t* e = r + m * 12;
                TxfMip mip;
                mip.data_offset = rd<uint32_t>(e);
                mip.height = uint16_t(rd<int16_t>(e + 6));
                mip.width = uint16_t(std::max<int>(1, t.width >> m));
                t.mips.push_back(mip);
            }
            out.textures.push_back(std::move(t));
        }
    }
    if (int(out.textures.size()) != n_tex) return fail(err, "txf: texture count mismatch");

    // CLUT section: {tag, blob_size_to_pixels, 12-byte records}. Pixel blob header sits at p+8+*(p+4).
    if (p + 8 + size_t(n_clut) * 12 > size) return fail(err, "txf: truncated CLUT table");
    for (int i = 0; i < n_clut; ++i) {
        const uint8_t* r = d + p + 8 + size_t(i) * 12;
        TxfClut c;
        c.data_offset = rd<uint32_t>(r);
        c.entries = uint16_t(rd<int16_t>(r + 8));
        c.psm = uint8_t(rd<int16_t>(r + 10));
        out.cluts.push_back(c);
    }
    const size_t blob = p + 8 + size_t(rd<int32_t>(d + p + 4));
    if (blob + 8 > size) return fail(err, "txf: pixel blob out of range");
    const size_t pix_size = size_t(rd<uint32_t>(d + blob + 4));
    const size_t pix = blob + 8;
    if (pix + pix_size > size) return fail(err, "txf: pixel blob truncated");
    out.pixels.assign(d + pix, d + pix + pix_size);

    const size_t cb = pix + pix_size;
    if (cb + 8 <= size) {
        const size_t cdat = cb + 8;
        out.clut_data.assign(d + cdat, d + size);
    }
    return true;
}

bool txf_decode_rgba8(const TxfBank& bank, const TxfTexture& tex, size_t mip_i, std::vector<uint8_t>& rgba) {
    if (mip_i >= tex.mips.size()) return false;
    const TxfMip& mip = tex.mips[mip_i];
    const size_t w = mip.width, h = mip.height;
    rgba.assign(w * h * 4, 0);
    const uint8_t* px = bank.pixels.data();
    const size_t px_n = bank.pixels.size();
    const size_t base = mip.data_offset;

    auto put = [&](size_t i, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        rgba[i * 4 + 0] = r; rgba[i * 4 + 1] = g; rgba[i * 4 + 2] = b; rgba[i * 4 + 3] = a;
    };
    auto ct16 = [&](uint16_t v, uint8_t o[4]) {
        o[0] = uint8_t((v & 31) * 255 / 31);
        o[1] = uint8_t(((v >> 5) & 31) * 255 / 31);
        o[2] = uint8_t(((v >> 10) & 31) * 255 / 31);
        o[3] = (v & 0x7FFF) == 0 ? 0 : (v & 0x8000 ? 0x80 : 0xFF); // TEXA TA0=0x80, TA1=0x40, AEM=1 (x2)
    };

    if (tex.psm == PSM_T8 || tex.psm == PSM_T4) {
        if (tex.clut_index >= bank.cluts.size()) return false;
        const TxfClut& cl = bank.cluts[tex.clut_index];
        uint8_t pal[256][4] = {};
        const size_t n = std::min<size_t>(cl.entries, 256);
        const size_t esz = cl.psm == PSM_CT16 ? 2 : 4;
        if (cl.data_offset + n * esz > bank.clut_data.size()) return false;
        const uint8_t* cd = bank.clut_data.data() + cl.data_offset;
        for (size_t i = 0; i < n; ++i) {
            if (cl.psm == PSM_CT16) {
                ct16(rd<uint16_t>(cd + 2 * i), pal[i]);
            } else {
                pal[i][0] = cd[4 * i]; pal[i][1] = cd[4 * i + 1]; pal[i][2] = cd[4 * i + 2];
                pal[i][3] = uint8_t(std::min(255, cd[4 * i + 3] * 2));
            }
        }
        // CSM1 8-bit CLUT: entries 8..15 and 16..23 of every 32 are swapped relative to raster order.
        const bool swz = tex.psm == PSM_T8 && n == 256;
        const size_t bytes = tex.psm == PSM_T8 ? w * h : (w * h + 1) / 2;
        if (base + bytes > px_n) return false;
        for (size_t i = 0; i < w * h; ++i) {
            unsigned idx;
            if (tex.psm == PSM_T8) {
                idx = px[base + i];
            } else {
                const uint8_t b = px[base + i / 2];
                idx = (i & 1) ? (b >> 4) : (b & 15);
            }
            if (swz) idx = (idx & 0xE7) | ((idx & 0x10) >> 1) | ((idx & 0x08) << 1);
            put(i, pal[idx][0], pal[idx][1], pal[idx][2], pal[idx][3]);
        }
        return true;
    }
    if (tex.psm == PSM_CT32) {
        if (base + w * h * 4 > px_n) return false;
        for (size_t i = 0; i < w * h; ++i) {
            const uint8_t* s = px + base + i * 4;
            put(i, s[0], s[1], s[2], uint8_t(std::min(255, s[3] * 2)));
        }
        return true;
    }
    if (tex.psm == PSM_CT16) {
        if (base + w * h * 2 > px_n) return false;
        for (size_t i = 0; i < w * h; ++i) {
            uint8_t o[4];
            ct16(rd<uint16_t>(px + base + i * 2), o);
            put(i, o[0], o[1], o[2], o[3]);
        }
        return true;
    }
    if (tex.psm == PSM_CT24) {
        if (base + w * h * 3 > px_n) return false;
        for (size_t i = 0; i < w * h; ++i) {
            const uint8_t* s = px + base + i * 3;
            const bool black = !(s[0] | s[1] | s[2]);
            put(i, s[0], s[1], s[2], black ? 0 : 0xFF);
        }
        return true;
    }
    return false; // unsupported psm (e.g. 4HL/4HH): handled when a bank needs it
}

} // namespace rr::engine
