// EA .FLM (MGAV/2GPM/LLIF) demuxer: extracts the MPEG-2 video elementary stream from "2GPM" chunks.
// Layout: interleaved chunks of:
//   - "MGAV" (size 0x5fc0): stereo VAG ADPCM audio (same layout as VAGM)
//   - "LLIF" (size 0x40):   sector padding / filler
//   - "2GPM" (size 0x1000): u32 tag, u32 chunk_size, ..., payload_len @+0x14, MPEG-2 ES payload @+0x40
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace rr::flm {

struct Info {
    size_t chunks = 0;
    size_t audio_chunks = 0;
    size_t pictures = 0;   // 00 00 01 00 start codes
    unsigned width = 0, height = 0;  // from first sequence header
    size_t pictures_i = 0, pictures_p = 0, pictures_b = 0;  // picture_coding_type counts
    bool mpeg2 = false;              // sequence_extension (00 00 01 B5, id 1) present
};

inline Info demux_mpeg(const uint8_t *d, size_t n, std::vector<uint8_t> &es) {
    Info info;
    size_t o = 0;
    while (o + 8 <= n) {
        uint32_t sz = 0;
        std::memcpy(&sz, d + o + 4, 4);
        if (std::memcmp(d + o, "2GPM", 4) == 0) {
            uint32_t len = 0;
            if (o + 0x40 > n || sz < 0x40 || o + sz > n) break;
            std::memcpy(&len, d + o + 0x14, 4);
            if (len > sz - 0x40) break;
            es.insert(es.end(), d + o + 0x40, d + o + 0x40 + len);
            ++info.chunks;
            o += sz;
        } else if (std::memcmp(d + o, "MGAV", 4) == 0) {
            if (sz < 8 || o + sz > n) break;
            ++info.audio_chunks;
            o += sz;
        } else if (std::memcmp(d + o, "LLIF", 4) == 0) {
            if (sz < 8 || o + sz > n) break;
            o += sz;
        } else {
            // Skip unknown/padding 16-byte block
            o += 16;
        }
    }
    for (size_t i = 0; i + 8 <= es.size(); ++i) {
        if (es[i] || es[i + 1] || es[i + 2] != 1) continue;
        if (es[i + 3] == 0x00) {
            ++info.pictures;
            switch ((es[i + 5] >> 3) & 7) { case 1: ++info.pictures_i; break; case 2: ++info.pictures_p; break; case 3: ++info.pictures_b; break; }
        } else if (es[i + 3] == 0xB5 && (es[i + 4] >> 4) == 1) info.mpeg2 = true;
        if (es[i + 3] == 0x00) {}
        else if (es[i + 3] == 0xB3 && !info.width) {
            info.width = (es[i + 4] << 4) | (es[i + 5] >> 4);
            info.height = ((es[i + 5] & 0xF) << 8) | es[i + 6];
        }
    }
    return info;
}

}  // namespace rr::flm
