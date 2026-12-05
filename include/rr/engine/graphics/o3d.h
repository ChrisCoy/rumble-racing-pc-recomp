#pragma once
// Native walker for 'o3d ' / 'o3da' model resources (port of o3d_parse_chunks / RR_HandleO3da,
// ps2-decomp/src/engine/graphics/scene). A model is a stream of chunks [tag u32][size u32]:
//   'Gmd '  part descriptor (+0x10: four Obf ids, +0x20: four more; negative = none)
//   'Obf '  node tree: id at +8, tree body ('OBF ' magic) at +0x10 -> see obf.h
//   'Part'  starts a part, index at +8
//   'ExpF'  extra draw packets (different layout, only counted for now)
// 'o3da' is a container: header {tag, data_start @+4, count @+8, count x (size, result) from +0x10}
// followed by `count` such streams.
#include "rr/engine/graphics/obf.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rr::engine {

struct O3dPart {
    int32_t part_index = -1;
    int32_t obf_ids[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    bool    has_expf = false;
};

struct O3dTree {
    uint32_t obf_id = 0;
    ObfModel model;
};

struct O3dModel {
    std::vector<O3dTree> trees;
    std::vector<O3dPart> parts;
    size_t expf_chunks = 0;
};

struct O3dFile {
    std::vector<O3dModel> models; // 1 for 'o3d ', `count` for 'o3da'
};

bool o3d_parse(const uint8_t* data, size_t size, O3dFile& out, std::string* err = nullptr);

} // namespace rr::engine
