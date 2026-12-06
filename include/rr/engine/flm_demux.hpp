// EA .FLM (MGAV/2GPM/LLIF) demuxer: extracts the MPEG-2 video elementary stream from "2GPM" chunks
// and stereo 22,050 Hz PS2 SPU2 ADPCM (VAG) audio spans from "MGAV" chunks.
// Layout: interleaved chunks of:
//   - "MGAV" (size 0x5fc0): 0x40 hdr + 2 * 0x2fc0 stereo VAG ADPCM @ 22,050 Hz (AUDIO.IRX @ 0x81ec)
//   - "LLIF" (size 0x40):   sector padding / filler
//   - "2GPM" (size 0x1000): u32 tag, u32 chunk_size, ..., payload_len @+0x14, MPEG-2 ES payload @+0x40
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace rr::flm {

inline constexpr uint32_t kMgavSampleRate = 22050u;

struct AudioChunk {
    size_t offset = 0;
    uint32_t size = 0;
    size_t picture_index = 0; // MPEG pictures preceding this MGAV chunk in the multiplexed stream
};

struct VagStereoState {
    int32_t s1[2] = {0, 0};
    int32_t s2[2] = {0, 0};
};

struct Info {
    size_t chunks = 0;
    size_t audio_chunks = 0;
    size_t pictures = 0;   // 00 00 01 00 start codes
    unsigned width = 0, height = 0;  // from first sequence header
    size_t pictures_i = 0, pictures_p = 0, pictures_b = 0;  // picture_coding_type counts
    bool mpeg2 = false;              // sequence_extension (00 00 01 B5, id 1) present
};

inline uint32_t decode_vag_channel(const uint8_t *vag, uint32_t num_blocks,
                                   std::vector<int16_t> &out_mono, int32_t &s1, int32_t &s2) {
    static constexpr int32_t kVagF0[5] = {0, 60, 115, 98, 122};
    static constexpr int32_t kVagF1[5] = {0, 0, -52, -55, -60};
    out_mono.clear();
    out_mono.reserve(static_cast<size_t>(num_blocks) * 28u);
    for (uint32_t b = 0; b < num_blocks; ++b) {
        const uint8_t *blk = vag + b * 16u;
        const uint8_t sf = blk[0];
        const uint8_t flags = blk[1];
        if (flags == 7) break;
        int shift = sf & 0x0F;
        int filter = (sf >> 4) & 0x0F;
        if (filter > 4) filter = 0;
        if (shift > 12) shift = 9;
        const int32_t f0 = kVagF0[filter];
        const int32_t f1 = kVagF1[filter];
        for (int i = 0; i < 14; ++i) {
            const uint8_t byte = blk[2 + i];
            for (int nib = 0; nib < 2; ++nib) {
                const int32_t raw = (nib == 0) ? (byte & 0x0F) : (byte >> 4);
                const int32_t d = (raw << 28) >> 16;
                int32_t sample = (d >> shift) + ((s1 * f0 + s2 * f1 + 32) >> 6);
                if (sample > 32767) sample = 32767;
                if (sample < -32768) sample = -32768;
                s2 = s1;
                s1 = sample;
                out_mono.push_back(static_cast<int16_t>(sample));
            }
        }
    }
    return static_cast<uint32_t>(out_mono.size());
}

inline uint32_t decode_mgav_stereo(const uint8_t *chunk, uint32_t size, VagStereoState &state,
                                   std::vector<int16_t> &out_l, std::vector<int16_t> &out_r) {
    out_l.clear();
    out_r.clear();
    if (!chunk || size <= 0x40u) return 0;
    const uint32_t half_blocks = ((size - 0x40u) / 2u) / 16u;
    if (half_blocks == 0 || half_blocks > 2048u) return 0;
    const uint8_t *pay = chunk + 0x40u;
    const uint32_t nl = decode_vag_channel(pay, half_blocks, out_l, state.s1[0], state.s2[0]);
    const uint32_t nr = decode_vag_channel(pay + half_blocks * 16u, half_blocks, out_r, state.s1[1], state.s2[1]);
    const uint32_t n = (nl < nr) ? nl : nr;
    out_l.resize(n);
    out_r.resize(n);
    return n;
}

inline Info demux_mpeg(const uint8_t *d, size_t n, std::vector<uint8_t> &es,
                       std::vector<AudioChunk> *audio_chunks = nullptr) {
    Info info;
    if (audio_chunks) audio_chunks->clear();
    size_t o = 0;
    size_t es_pic_scan = 0;
    size_t pics_so_far = 0;
    while (o + 8 <= n) {
        uint32_t sz = 0;
        std::memcpy(&sz, d + o + 4, 4);
        if (std::memcmp(d + o, "2GPM", 4) == 0) {
            uint32_t len = 0;
            if (o + 0x40 > n || sz < 0x40 || o + sz > n) break;
            std::memcpy(&len, d + o + 0x14, 4);
            if (len > sz - 0x40) break;
            es.insert(es.end(), d + o + 0x40, d + o + 0x40 + len);
            while (es_pic_scan + 4 <= es.size()) {
                if (es[es_pic_scan] == 0 && es[es_pic_scan + 1] == 0 &&
                    es[es_pic_scan + 2] == 1 && es[es_pic_scan + 3] == 0x00) {
                    ++pics_so_far;
                }
                ++es_pic_scan;
            }
            ++info.chunks;
            o += sz;
        } else if (std::memcmp(d + o, "MGAV", 4) == 0) {
            if (sz < 8 || o + sz > n) break;
            ++info.audio_chunks;
            if (audio_chunks && sz > 0x40u) {
                audio_chunks->push_back(AudioChunk{o, sz, pics_so_far});
            }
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
