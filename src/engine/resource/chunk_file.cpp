#include "rr/engine/resource/chunk_file.h"

#include <algorithm>
#include <cstring>

namespace rr::engine {

std::string fourcc_str(uint32_t t) {
    std::string s(4, '?');
    for (int i = 0; i < 4; ++i) {
        const char c = char((t >> (24 - 8 * i)) & 0xFF);
        s[i] = (c >= 32 && c < 127) ? c : '?';
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// LZ (port of res_lz_decompress). Pointers are indices into `dst` (node data is 64-byte aligned
// on PS2, so index parity == address parity, which selects the original's copy strategy).
// ---------------------------------------------------------------------------------------------
void lz_decompress(const uint8_t* src, uint8_t* dst0, uint32_t dst_len) {
    uint8_t* dst = dst0;
    uint8_t* const dst_end = dst0 + dst_len;
    do {
        uint32_t tag = uint32_t(*src++) << 8;
        tag |= *src++;

        if ((tag & 0x8800) == 0x8800) {
            const uint32_t high = (tag >> 12) & 7;
            if (high == 0) { // literal run
                for (int32_t n = int32_t(tag & 0x7FF); n > 0; --n) *dst++ = *src++;
            } else { // fill with a previous byte
                const uint32_t offset = high | ((tag >> 5) & 0x38);
                const uint8_t val = *(dst - offset);
                const uint32_t len = (tag & 0xFF) + 3;
                for (uint32_t i = 0; i < len; ++i) *dst++ = val;
            }
        } else { // match copy
            uint32_t len_tag = (tag >> 12) & 7;
            const uint32_t offset = tag & 0xFFF;
            if (len_tag == 7) len_tag += *src++;
            const uint32_t copy_len = len_tag + 3;
            uint8_t* m = dst - offset;
            const size_t di = size_t(dst - dst0), mi = size_t(m - dst0);
            if ((tag & 0x8000) == 0) { // forward
                uint8_t* d = dst;
                uint32_t rem = copy_len;
                if ((di & mi & 1) != 0) { *d++ = *m++; --rem; }
                if ((((size_t(d - dst0)) | size_t(m - dst0)) & 1) == 0) { // both even: halfwords
                    int32_t unroll = int32_t(rem >> 1);
                    while (unroll >= 8) { // load 8 halfwords BEFORE storing (overlap semantics)
                        uint8_t t[16];
                        std::memcpy(t, m, 16);
                        std::memcpy(d, t, 16);
                        d += 16; m += 16; unroll -= 8;
                    }
                    while (unroll > 0) { // halfword at a time
                        uint8_t t[2] = {m[0], m[1]};
                        d[0] = t[0]; d[1] = t[1];
                        d += 2; m += 2; --unroll;
                    }
                    if (rem & 1) *d = *m;
                } else { // mixed parity: bytes, 8 loaded before stored
                    while (rem >= 8) {
                        uint8_t t[8];
                        std::memcpy(t, m, 8);
                        std::memcpy(d, t, 8);
                        d += 8; m += 8; rem -= 8;
                    }
                    while (rem != 0) { *d++ = *m++; --rem; }
                }
                dst += copy_len;
            } else { // reverse
                m += 2;
                int32_t blocks = int32_t(copy_len >> 3);
                while (blocks > 0) {
                    uint8_t t[8];
                    for (int i = 0; i < 8; ++i) t[i] = m[-i];
                    std::memcpy(dst, t, 8);
                    dst += 8; m -= 8; --blocks;
                }
                for (int32_t rem = int32_t(copy_len & 7); rem > 0; --rem) *dst++ = *m--;
            }
        }
    } while (dst < dst_end);
}

// ---------------------------------------------------------------------------------------------
// Container walker (port of stream_process_chunks + res_node_alloc_from_stream)
// ---------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t kBlock = 0x6000;
constexpr uint32_t T_FILL = fourcc('F', 'I', 'L', 'L');
constexpr uint32_t T_CTRL = fourcc('C', 'T', 'R', 'L');
constexpr uint32_t T_SHOC = fourcc('S', 'H', 'O', 'C');
constexpr uint32_t S_SHDR = fourcc('S', 'H', 'D', 'R');
constexpr uint32_t S_SDAT = fourcc('S', 'D', 'A', 'T');
constexpr uint32_t S_RDAT = fourcc('R', 'd', 'a', 't');

uint32_t rd32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4); // little-endian host (x86/ARM/WASM)
    return v;
}
} // namespace

ChunkFile parse_chunk_file(const uint8_t* data, size_t size) {
    ChunkFile out;
    int64_t cur = -1;          // index of the chunk being assembled
    uint32_t filled = 0;
    auto bump_other = [&](uint32_t t) {
        for (auto& p : out.other_tags) if (p.first == t) { ++p.second; return; }
        out.other_tags.emplace_back(t, 1u);
    };

    for (size_t block = 0; block < size; block += kBlock) {
        const size_t block_end = std::min(size, block + kBlock);
        size_t pos = block;
        while (pos + 8 <= block_end) {
            const uint8_t* c = data + pos;
            const uint32_t magic = rd32(c);
            uint32_t csize = rd32(c + 4);
            if (magic == T_FILL) break;
            if (csize < 8 || pos + csize > block_end) {
                out.warnings.push_back("bad chunk size at 0x" + std::to_string(pos));
                break;
            }
            if (magic == T_CTRL) {
                if (!out.has_ctrl && csize >= 0x18) {
                    out.has_ctrl = true;
                    out.ctrl_chunk_offset = rd32(c + 12);
                    out.ctrl_chunk_len = rd32(c + 16);
                    out.ctrl_total_size = rd32(c + 20);
                }
            } else if (magic == T_SHOC && csize >= 0x14) {
                const uint32_t sub = rd32(c + 16);
                if (sub == S_SHDR && csize >= 0x38) {
                    Chunk ch;
                    ch.heap_mode = rd32(c + 0x14);
                    ch.tag = rd32(c + 0x18);
                    ch.param = rd32(c + 0x1C);
                    ch.size = rd32(c + 0x20);
                    for (int i = 0; i < 3; ++i) ch.reloc[i] = rd32(c + 0x24 + 4 * i);
                    ch.file_offset = pos;
                    ch.header_tail.assign(c + 0x30, c + csize);
                    if (ch.tag != tag::CSAC && csize > 0x38) {
                        const uint32_t sub_off = rd32(c + 0x30);
                        ch.has_condition = c[0x38] != 0 ||
                                           (0x38u + sub_off < csize && c[0x38 + sub_off] != 0);
                    }
                    ch.data.assign(size_t(ch.size) + 64, 0); // slack for LZ batch copies
                    out.chunks.push_back(std::move(ch));
                    cur = int64_t(out.chunks.size()) - 1;
                    filled = 0;
                } else if ((sub == S_SDAT || sub == S_RDAT) && cur >= 0) {
                    Chunk& ch = out.chunks[size_t(cur)];
                    const uint32_t body = csize - 0x14;
                    if (sub == S_SDAT) {
                        const uint32_t n = std::min(body, ch.size - filled);
                        std::memcpy(ch.data.data() + filled, c + 0x14, n);
                        filled += n;
                    } else if (csize >= 0x18) {
                        const uint32_t dl = rd32(c + 0x14);
                        if (filled + dl <= ch.size) {
                            lz_decompress(c + 0x18, ch.data.data() + filled, dl);
                            filled += dl;
                        } else {
                            out.warnings.push_back("Rdat overruns payload at 0x" + std::to_string(pos));
                        }
                    }
                    if (filled >= ch.size) {
                        ch.data.resize(ch.size);
                        ch.complete = true;
                        cur = -1;
                    }
                }
            } else {
                bump_other(magic);
            }
            pos += csize;
        }
    }
    if (cur >= 0) { // truncated resource
        Chunk& ch = out.chunks[size_t(cur)];
        ch.data.resize(ch.size);
        out.warnings.push_back("incomplete resource " + fourcc_str(ch.tag));
    }
    return out;
}

} // namespace rr::engine
