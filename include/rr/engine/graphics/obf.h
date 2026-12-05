#pragma once
// Native parser for 'Obf ' model trees (port of obf_load_tree / obf_parse_node,
// ps2-decomp/src/engine/graphics/scene). Used by 'obf ' (track world) and o3d/o3da models.
//
// Stream: 'OBF ' magic block, 'HEAD' (+0x10 s16 node count), then per node, depth-first:
//   [tag,size=0x60][ObfHeader 0x60]  [tag,size][item offset list]  [tag,size][item block, header.item_block_words*4 bytes]
// The item block holds, per item, a 0x40-byte material record followed by the item's geometry as a
// raw VIF packet stream: per batch `STMASK`, `UNPACK V3-32` positions, `STMASK`, `UNPACK V2-32` ST,
// `UNPACK V4-8` RGBA (colour 0x80 == 1.0). Each batch is ONE TRIANGLE STRIP (verified by plotting SE1).
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rr::engine {

struct ObfVertex {
    float x = 0, y = 0, z = 0;
    float s = 0, t = 0;
    uint8_t r = 0, g = 0, b = 0, a = 0; // GS scale: 0x80 == 1.0
};

struct ObfStrip {
    uint32_t first = 0; // index into ObfItem::verts
    uint32_t count = 0; // >= 3 vertices; triangles (i, i+1, i+2) with alternating winding
};

struct ObfItem {
    int32_t  texture_ref = -1; // resource slot offset (-1 = untextured)
    uint32_t texture_key = 0;  // texture id inside the bank (TxfTexture::id)
    uint32_t prmode = 0;       // PRMODE low word: 0x10 TME (textured), 0x40 ABE (alpha blend)
    std::vector<ObfVertex> verts;
    std::vector<ObfStrip> strips;
};

struct ObfNode {
    float   sphere[4] = {}; // bounding sphere: centre xyz, radius
    int32_t parent = -1;    // index into ObfModel::nodes
    int16_t child_count = 0;
    uint8_t flags = 0;      // header +0x5F
    std::vector<ObfItem> items;
};

struct ObfModel {
    std::vector<ObfNode> nodes; // depth-first order (node 0 is the root)
    size_t vertex_count() const;
    size_t triangle_count() const;
};

// `data` points at the 'OBF ' magic. Returns false (with `err`) on malformed input; never reads out of range.
bool obf_parse(const uint8_t* data, size_t size, ObfModel& out, std::string* err = nullptr);

} // namespace rr::engine
