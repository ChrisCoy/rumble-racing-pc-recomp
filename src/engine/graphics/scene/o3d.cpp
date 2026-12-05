#include "rr/engine/graphics/o3d.h"

#include "rr/engine/resource/chunk_file.h"

#include <cstring>

namespace rr::engine {
namespace {

template <class T> T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}

constexpr uint32_t T_OBF  = fourcc('O', 'b', 'f', ' ');
constexpr uint32_t T_GMD  = fourcc('G', 'm', 'd', ' ');
constexpr uint32_t T_PART = fourcc('P', 'a', 'r', 't');
constexpr uint32_t T_EXPF = fourcc('E', 'x', 'p', 'F');
constexpr uint32_t T_O3DA = fourcc('o', '3', 'd', 'a');

bool walk_stream(const uint8_t* d, size_t size, O3dModel& m, std::string* err) {
    size_t p = 0;
    int32_t cur_part = -1;
    O3dPart pending;
    bool have_gmd = false, have_expf = false;
    auto close_part = [&]() {
        if (have_gmd) {
            pending.part_index = cur_part;
            pending.has_expf = have_expf;
            m.parts.push_back(pending);
        }
        pending = O3dPart{};
        have_gmd = have_expf = false;
    };
    while (p + 8 <= size) {
        const uint32_t tag = rd<uint32_t>(d + p);
        const size_t csize = rd<uint32_t>(d + p + 4);
        if (csize < 8 || csize > size - p) {
            if (err) *err = "o3d: bad chunk size";
            return false;
        }
        if (tag == T_OBF && csize >= 0x18) {
            O3dTree t;
            t.obf_id = rd<uint32_t>(d + p + 8);
            if (!obf_parse(d + p + 0x10, csize - 0x10, t.model, err)) return false;
            m.trees.push_back(std::move(t));
        } else if (tag == T_GMD && csize >= 0x30) {
            have_gmd = true;
            for (int i = 0; i < 4; ++i) {
                pending.obf_ids[i] = rd<int32_t>(d + p + 0x10 + 4 * i);
                pending.obf_ids[4 + i] = rd<int32_t>(d + p + 0x20 + 4 * i);
            }
        } else if (tag == T_EXPF) {
            have_expf = true;
            ++m.expf_chunks;
        } else if (tag == T_PART) {
            close_part();
            cur_part = rd<int32_t>(d + p + 8);
        }
        p += csize;
    }
    close_part();
    return true;
}

} // namespace

bool o3d_parse(const uint8_t* data, size_t size, O3dFile& out, std::string* err) {
    out = O3dFile{};
    if (size < 8) {
        if (err) *err = "o3d: too small";
        return false;
    }
    if (rd<uint32_t>(data) == T_O3DA) {
        if (size < 0x10) { if (err) *err = "o3da: truncated header"; return false; }
        const size_t start = rd<uint32_t>(data + 4);
        const size_t count = rd<uint32_t>(data + 8);
        if (start > size || count > (size - 0x10) / 8) { if (err) *err = "o3da: bad header"; return false; }
        size_t at = start;
        for (size_t i = 0; i < count; ++i) {
            const size_t esz = rd<uint32_t>(data + 0x10 + i * 8);
            if (esz > size - at) { if (err) *err = "o3da: entry out of range"; return false; }
            O3dModel m;
            if (!walk_stream(data + at, esz, m, err)) return false;
            out.models.push_back(std::move(m));
            at += esz;
        }
        return true;
    }
    O3dModel m;
    if (!walk_stream(data, size, m, err)) return false;
    out.models.push_back(std::move(m));
    return true;
}

} // namespace rr::engine
