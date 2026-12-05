#pragma once
// Native 64-bit parser for the EA stream container used by every retail resource file
// (.TRK, car/FE archives, ...). Port of stream_process_chunks / res_node_alloc_from_stream /
// res_lz_decompress (ps2-decomp/src/engine/{stream,resource}). No PS2 addressing involved.
//
// Layout: the file is a sequence of 0x6000-byte blocks. Each block holds chunks
// `[tag u32][size u32 (incl. header)] ...`; a 'FILL' chunk ends the block. Tags are stored as
// little-endian u32 whose value equals RES_FOURCC(a,b,c,d) (so bytes on disk read reversed).
// A resource is a 'SHOC' chunk with sub-type 'SHDR' (header) followed by 'SDAT' (raw) and/or
// 'Rdat' (LZ-compressed) 'SHOC' chunks that fill its payload.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rr::engine {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return (uint32_t(uint8_t(a)) << 24) | (uint32_t(uint8_t(b)) << 16) | (uint32_t(uint8_t(c)) << 8) |
           uint32_t(uint8_t(d));
}
std::string fourcc_str(uint32_t tag);

namespace tag {
constexpr uint32_t TXF  = fourcc('t', 'x', 'f', ' ');
constexpr uint32_t TXF2 = fourcc('t', 'x', 'f', '2');
constexpr uint32_t OBF  = fourcc('o', 'b', 'f', ' ');
constexpr uint32_t O3D  = fourcc('o', '3', 'd', ' ');
constexpr uint32_t O3DA = fourcc('o', '3', 'd', 'a');
constexpr uint32_t GMD  = fourcc('g', 'm', 'd', ' ');
constexpr uint32_t CSAC = fourcc('C', 's', 'a', 'c');
} // namespace tag

struct Chunk {
    uint32_t tag = 0;        // RES_FOURCC value (see tag::)
    uint32_t heap_mode = 0;  // shdr+0x14 (allocator mode on PS2; informational)
    uint32_t param = 0;      // tag specific (txf: texture slot)
    uint32_t size = 0;       // declared payload size (ResNode.param2)
    uint32_t reloc[3] = {};  // addresses relocated by the dispatcher on PS2
    bool has_condition = false;       // non-empty load-condition script (script_eval) present
    std::vector<uint8_t> header_tail; // shdr bytes from +0x30 (sub_offset, condition scripts / Csac extra)
    std::vector<uint8_t> data;        // payload (decompressed), `size` bytes
    bool complete = false;            // payload fully received
    uint64_t file_offset = 0;         // offset of the SHDR chunk in the file
};

struct ChunkFile {
    std::vector<Chunk> chunks;
    uint32_t ctrl_chunk_offset = 0, ctrl_chunk_len = 0, ctrl_total_size = 0;
    bool has_ctrl = false;
    // Non-resource chunk counts (audio/video/padding) seen while walking, keyed by tag.
    std::vector<std::pair<uint32_t, uint32_t>> other_tags;
    std::vector<std::string> warnings;
};

// Decompress an 'Rdat' payload. `dst` must have room for dst_len bytes + 64 bytes slack.
// Faithful to the original (including its "load 8 then store 8" overlapping-copy behaviour).
void lz_decompress(const uint8_t* src, uint8_t* dst, uint32_t dst_len);

ChunkFile parse_chunk_file(const uint8_t* data, size_t size);

} // namespace rr::engine
