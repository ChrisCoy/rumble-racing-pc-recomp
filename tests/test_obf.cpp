#include "rr/engine/graphics/o3d.h"
#include "rr/engine/graphics/obf.h"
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
    ObfModel m;
    std::string err;
    const uint8_t junk[32] = {};
    RR_CHECK(!obf_parse(junk, sizeof junk, m, &err));       // bad magic
    uint8_t trunc[0x20] = {'O', 'B', 'F', ' '};
    trunc[0x10] = 1;                                         // 1 node but no data
    RR_CHECK(!obf_parse(trunc, sizeof trunc, m, &err));

    if (const char* dir = std::getenv("RR_DISC_DIR")) {
        rr::platform::FileSystem fs;
        std::vector<uint8_t> bytes;
        if (fs.mount_dir(dir) && fs.read_all("DATA/LOCSE/SE1.TRK", bytes)) {
            const ChunkFile cf = parse_chunk_file(bytes.data(), bytes.size());
            bool found = false;
            for (const Chunk& c : cf.chunks) {
                if (c.tag != tag::OBF || c.param != 1) continue;
                found = true;
                RR_CHECK(obf_parse(c.data.data(), c.data.size(), m, &err));
                RR_CHECK(m.nodes.size() == 738);
                RR_CHECK(m.nodes[0].parent == -1 && m.nodes[0].child_count == 239);
                RR_CHECK(m.vertex_count() == 249025);   // matches the independent python prototype
                size_t items = 0;
                for (const auto& n : m.nodes) items += n.items.size();
                std::cout << "SE1 obf: " << m.nodes.size() << " nodes, " << items << " items, "
                          << m.vertex_count() << " verts, " << m.triangle_count() << " tris\n";
            }
            RR_CHECK(found);
            // Every obf/o3d chunk in the file must parse.
            for (const Chunk& c : cf.chunks) {
                if (c.tag == tag::OBF) RR_CHECK(obf_parse(c.data.data(), c.data.size(), m, &err));
            }
        }
    }
    // Every o3d / o3da resource of several retail files must parse.
    if (const char* dir = std::getenv("RR_DISC_DIR")) {
        rr::platform::FileSystem fs;
        if (fs.mount_dir(dir)) {
            for (const char* f : {"DATA/LOCSE/SE1.TRK", "DATA/FEND/FE2.TRK", "GLBLDATA.PS2"}) {
                std::vector<uint8_t> bytes;
                if (!fs.read_all(f, bytes)) continue;
                const ChunkFile cf = parse_chunk_file(bytes.data(), bytes.size());
                size_t files = 0, models = 0, trees = 0;
                for (const Chunk& c : cf.chunks) {
                    if (c.tag != tag::O3D && c.tag != tag::O3DA) continue;
                    O3dFile of;
                    if (!o3d_parse(c.data.data(), c.data.size(), of, &err)) {
                        std::cerr << f << " o3d param " << c.param << ": " << err << "\n";
                        RR_CHECK(false);
                    }
                    ++files;
                    models += of.models.size();
                    for (const auto& mm : of.models) trees += mm.trees.size();
                }
                RR_CHECK(files > 0);
                std::cout << f << ": " << files << " o3d resources, " << models << " models, " << trees
                          << " trees\n";
            }
        }
    }
    std::cout << "rr_engine_obf: PASS\n";
    return 0;
}
