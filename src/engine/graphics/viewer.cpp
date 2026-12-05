#include "rr/engine/graphics/viewer.h"

#include "rr/engine/graphics/o3d.h"
#include "rr/engine/graphics/obf.h"
#include "rr/engine/graphics/txf.h"
#include "rr/engine/resource/chunk_file.h"
#include "rr/platform/input.h"
#include "rr/platform/time.h"
#include "rr/platform/video.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace rr::engine {
namespace {

using rr::platform::MeshHandle;
using rr::platform::MeshVertex;
using rr::platform::TextureHandle;

struct Group {
    int bank = -1;       // index into banks (txf chunk), -1 = untextured
    uint32_t key = 0;
    bool blend = false;
    bool sky = false;
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> idx;
    MeshHandle mesh;
    TextureHandle tex;
};

// One drawable model: an obf tree plus where its textures come from and where to put it.
struct Source {
    const ObfModel* model = nullptr;
    size_t chunk_index = 0; // position of the owning chunk in the file (texture bank lookup)
    bool sky = false;
    float offset[3] = {0, 0, 0};
};

uint8_t scale2(uint8_t v) { return uint8_t(std::min(255, int(v) * 2)); } // GS colour 0x80 == 1.0

bool ends_with_ci(const std::string& s, const char* suffix) {
    const size_t n = std::char_traits<char>::length(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != std::tolower(static_cast<unsigned char>(suffix[i]))) return false;
    }
    return true;
}

void model_bounds(const ObfModel& m, float lo[3], float hi[3]) {
    lo[0] = lo[1] = lo[2] = 1e30f;
    hi[0] = hi[1] = hi[2] = -1e30f;
    for (const ObfNode& n : m.nodes)
        for (const ObfItem& it : n.items)
            for (const ObfVertex& v : it.verts) {
                const float p[3] = {v.x, v.y, v.z};
                for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], p[a]); hi[a] = std::max(hi[a], p[a]); }
            }
}

} // namespace

int run_viewer(const rr::platform::FileSystem& fs, const char* game_path, const ViewerOptions& opt) {
    std::vector<uint8_t> bytes;
    if (!fs.read_all(game_path, bytes)) {
        std::cerr << "[viewer] cannot read " << game_path << "\n";
        return 1;
    }
    const std::string path_str = game_path;
    const bool is_track = ends_with_ci(path_str, ".TRK");
    const ChunkFile cf = parse_chunk_file(bytes.data(), bytes.size());

    // Texture banks, in file order.
    struct Bank { size_t chunk_index; uint32_t slot; TxfBank bank; };
    std::vector<Bank> banks;
    for (size_t ci = 0; ci < cf.chunks.size(); ++ci) {
        const Chunk& c = cf.chunks[ci];
        if (c.tag != tag::TXF) continue;
        TxfBank b;
        std::string err;
        if (txf_parse(c.data.data(), c.data.size(), b, &err)) banks.push_back({ci, c.param, std::move(b)});
        else std::cerr << "[viewer] txf " << c.param << ": " << err << "\n";
    }
    // The bank a model uses: last bank with this slot before the model, else the last bank before it.
    auto bank_for = [&](size_t chunk_index, int32_t slot) -> int {
        int by_slot = -1, any = -1;
        for (size_t i = 0; i < banks.size(); ++i) {
            if (banks[i].chunk_index > chunk_index) break;
            any = int(i);
            if (int32_t(banks[i].slot) == slot) by_slot = int(i);
        }
        return by_slot >= 0 ? by_slot : any;
    };

    // Collect models.
    std::vector<std::unique_ptr<ObfModel>> world_models;
    std::vector<std::unique_ptr<O3dFile>> o3d_files;
    std::vector<Source> sources;
    bool have_world = false;
    for (size_t ci = 0; ci < cf.chunks.size(); ++ci) {
        const Chunk& c = cf.chunks[ci];
        if (c.tag != tag::OBF) continue;
        if (opt.select >= 0 && int(c.param) != opt.select) continue;
        auto m = std::make_unique<ObfModel>();
        std::string err;
        if (!obf_parse(c.data.data(), c.data.size(), *m, &err)) {
            std::cerr << "[viewer] obf " << c.param << ": " << err << "\n";
            continue;
        }
        have_world = true;
        Source s;
        s.model = m.get();
        s.chunk_index = ci;
        s.sky = is_track && c.param == 2; // table 2 = sky/backdrop in track files
        sources.push_back(s);
        world_models.push_back(std::move(m));
    }
    // Object models: gallery when the file has no world, or just the selected one.
    if (opt.select >= 0 || !have_world) {
        std::vector<Source> objs;
        for (size_t ci = 0; ci < cf.chunks.size(); ++ci) {
            const Chunk& c = cf.chunks[ci];
            if (c.tag != tag::O3D && c.tag != tag::O3DA) continue;
            if (opt.select >= 0 && int(c.param) != opt.select) continue;
            auto of = std::make_unique<O3dFile>();
            std::string err;
            if (!o3d_parse(c.data.data(), c.data.size(), *of, &err)) {
                std::cerr << "[viewer] o3d " << c.param << ": " << err << "\n";
                continue;
            }
            for (const O3dModel& m : of->models) {
                if (opt.select >= 0) {
                    for (const O3dTree& t : m.trees)
                        std::cout << "[viewer]   o3d " << c.param << " tree id " << t.obf_id << ": " << t.model.nodes.size()
                                  << " nodes, " << t.model.triangle_count() << " tris" << std::endl;
                }
                if (m.trees.empty()) continue;
                Source s;
                size_t ti = 0;
                if (opt.tree >= 0 && size_t(opt.tree) < m.trees.size()) ti = size_t(opt.tree);
                s.model = &m.trees[ti].model; // one tree per model (others are alternate LOD/damage states)
                s.chunk_index = ci;
                objs.push_back(s);
            }
            o3d_files.push_back(std::move(of));
        }
        // Lay the objects out in a grid.
        float cursor_x = 0, row_z = 0, row_depth = 0;
        int in_row = 0;
        for (Source& s : objs) {
            float lo[3], hi[3];
            model_bounds(*s.model, lo, hi);
            if (lo[0] > hi[0]) continue;
            const float w = hi[0] - lo[0], d = hi[2] - lo[2];
            const float pad = std::max(0.5f, std::max(w, d) * 0.15f);
            if (in_row == 12) { in_row = 0; cursor_x = 0; row_z += row_depth + 2.0f; row_depth = 0; }
            s.offset[0] = cursor_x - lo[0];
            s.offset[1] = -lo[1];
            s.offset[2] = row_z - lo[2];
            cursor_x += w + pad;
            row_depth = std::max(row_depth, d + pad);
            ++in_row;
            sources.push_back(s);
        }
    }
    if (sources.empty()) {
        std::cerr << "[viewer] no models in " << game_path << (opt.select >= 0 ? " for that --select" : "") << "\n";
        return 1;
    }

    // Group all geometry by material.
    std::map<std::tuple<bool, int, uint32_t, bool>, Group> groups;
    for (const Source& s : sources) {
        for (const ObfNode& n : s.model->nodes) {
            for (const ObfItem& it : n.items) {
                const bool textured = (it.prmode & 0x10) != 0 && it.texture_ref >= 0;
                const int bank = textured ? bank_for(s.chunk_index, it.texture_ref) : -1;
                const uint32_t key = bank >= 0 ? it.texture_key : 0u;
                const bool blend = (it.prmode & 0x40) != 0;
                Group& g = groups[{s.sky, bank, key, blend}];
                g.bank = bank; g.key = key; g.blend = blend; g.sky = s.sky;
                for (const ObfStrip& st : it.strips) {
                    const uint32_t base = uint32_t(g.verts.size());
                    for (uint32_t i = 0; i < st.count; ++i) {
                        const ObfVertex& v = it.verts[st.first + i];
                        MeshVertex o;
                        o.x = v.x + (s.sky ? 0.0f : s.offset[0]);
                        o.y = v.y + (s.sky ? 0.0f : s.offset[1]);
                        o.z = v.z + (s.sky ? 0.0f : s.offset[2]);
                        o.u = v.s; o.v = v.t;
                        o.r = scale2(v.r); o.g = scale2(v.g); o.b = scale2(v.b); o.a = scale2(v.a);
                        if (st.lit) { // lit objects carry normals instead of colours: fixed-light Lambert for form
                            const float d = std::max(0.0f, v.nx * 0.35f + v.ny * 0.80f + v.nz * 0.50f);
                            const float sh = 0.45f + 0.55f * std::min(1.0f, d);
                            o.r = uint8_t(255.0f * sh); o.g = o.r; o.b = o.r;
                        }
                        g.verts.push_back(o);
                    }
                    for (uint32_t i = 0; i + 2 < st.count; ++i) {
                        if (i & 1) { g.idx.push_back(base + i + 1); g.idx.push_back(base + i); }
                        else       { g.idx.push_back(base + i);     g.idx.push_back(base + i + 1); }
                        g.idx.push_back(base + i + 2);
                    }
                }
            }
        }
    }
    if (groups.empty()) {
        std::cerr << "[viewer] no geometry in " << game_path << "\n";
        return 1;
    }

    rr::platform::Video video;
    rr::platform::Input input;
    rr::platform::VideoConfig vcfg;
    vcfg.hidden = opt.hidden;
    vcfg.title = "Rumble Racing (native port) - viewer";
    if (!video.init(vcfg)) {
        std::cerr << "[viewer] video init failed\n";
        return 1;
    }
    input.init();

    // Upload textures + meshes; collect samples for framing.
    std::map<std::pair<int, uint32_t>, TextureHandle> tex_cache;
    float sky_lo[2] = {1e30f, 1e30f}, sky_hi[2] = {-1e30f, -1e30f};
    std::vector<std::array<float, 3>> samples;
    size_t tris = 0, missing = 0;
    for (auto& [k, g] : groups) {
        for (size_t vi = 0; vi < g.verts.size(); ++vi) {
            const MeshVertex& v = g.verts[vi];
            if (g.sky) {
                sky_lo[0] = std::min(sky_lo[0], v.x); sky_hi[0] = std::max(sky_hi[0], v.x);
                sky_lo[1] = std::min(sky_lo[1], v.z); sky_hi[1] = std::max(sky_hi[1], v.z);
            } else if (vi % 8 == 0) {
                samples.push_back({v.x, v.y, v.z});
            }
        }
        tris += g.idx.size() / 3;
        if (g.bank >= 0) {
            const auto ck = std::make_pair(g.bank, g.key);
            auto it = tex_cache.find(ck);
            if (it == tex_cache.end()) {
                TextureHandle th;
                const TxfBank& b = banks[size_t(g.bank)].bank;
                for (const TxfTexture& t : b.textures) {
                    std::vector<uint8_t> rgba;
                    if (t.id == g.key && txf_decode_rgba8(b, t, 0, rgba)) {
                        th = video.create_texture_rgba8(t.mips[0].width, t.mips[0].height, rgba.data());
                        break;
                    }
                }
                if (th.id == 0) ++missing;
                it = tex_cache.emplace(ck, th).first;
            }
            g.tex = it->second;
        }
        g.mesh = video.create_mesh(g.verts.data(), g.verts.size(), g.idx.data(), g.idx.size());
        g.verts.clear(); g.verts.shrink_to_fit();
        g.idx.clear(); g.idx.shrink_to_fit();
    }
    std::cout << "[viewer] " << game_path << ": " << sources.size() << " models, " << banks.size() << " txf banks, "
              << groups.size() << " material groups, " << tris << " triangles, " << tex_cache.size()
              << " textures (" << missing << " unresolved)\n";

    // Robust framing: 2%..98% range of vertex coordinates so huge sky domes / outliers don't dominate.
    float plo[3] = {0, 0, 0}, phi[3] = {1, 1, 1};
    for (int a = 0; a < 3 && !samples.empty(); ++a) {
        std::vector<float> c;
        c.reserve(samples.size());
        for (const auto& s : samples) c.push_back(s[size_t(a)]);
        std::sort(c.begin(), c.end());
        plo[a] = c[c.size() * 2 / 100];
        phi[a] = c[std::min(c.size() - 1, c.size() * 98 / 100)];
    }
    const float cx = (plo[0] + phi[0]) * 0.5f, cz = (plo[2] + phi[2]) * 0.5f;
    const float extent = std::max(0.5f, std::max(phi[0] - plo[0], phi[2] - plo[2]));
    float pos[3] = {cx, phi[1] + extent * 0.35f, cz + extent * 0.45f};
    float yaw = -1.5707963f, pitch = -0.7f; // looking toward -z, down
    if (sources.size() == 1 && !have_world) { // single object: orbit-style framing from its 3D bounds
        const float e3 = std::max(extent, phi[1] - plo[1]);
        pos[1] = (plo[1] + phi[1]) * 0.5f + e3 * 0.5f;
        pos[2] = cz + e3 * 1.4f;
        pitch = -0.35f;
    }
    if (opt.has_cam) {
        for (int i = 0; i < 3; ++i) pos[i] = opt.cam[i];
        yaw = opt.cam[3];
        pitch = opt.cam[4];
    }
    rr::platform::RenderState rs;
    rs.alpha_test = rr::platform::AlphaTest::Greater;
    rs.alpha_ref = 0.02f;

    // Replay feed (RR_VIEW_DUMP): rows of frame,cam xyz,car xyz.
    // The file is tailed every frame, so a still-running `rr_legacy_exp --race` (RR_VIEW_DUMP) feeds it live.
    std::vector<std::array<float, 6>> replay;
    std::ifstream rf;
    std::string rpartial;
    auto pump_replay = [&]() {
        if (opt.feed) { std::array<float, 6> row; if (opt.feed(row)) replay.push_back(row); }
        if (!rf.is_open()) return;
        rf.clear();
        std::string chunk;
        char buf[4096];
        while (rf.read(buf, sizeof buf), rf.gcount() > 0) chunk.append(buf, size_t(rf.gcount()));
        rpartial += chunk;
        size_t nl;
        while ((nl = rpartial.find('\n')) != std::string::npos) {
            const std::string line = rpartial.substr(0, nl);
            rpartial.erase(0, nl + 1);
            float fr, a[6];
            if (std::sscanf(line.c_str(), "%f,%f,%f,%f,%f,%f,%f", &fr, &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) == 7)
                replay.push_back({a[0], a[1], a[2], a[3], a[4], a[5]});
        }
    };
    if (opt.replay) {
        rf.open(opt.replay, std::ios::binary);
        pump_replay();
        std::cout << "[viewer] replay " << replay.size() << " frames from " << opt.replay << "\n";
    }
    rr::platform::MeshHandle car_mesh{};
    std::vector<rr::platform::MeshVertex> car_base_v;
    std::vector<uint32_t> car_idx;
    float car_heading = 0.0f;
    if (rf.is_open() || opt.feed) { // marker for the car in both file replay and in-process live feed
        const float hx = 0.45f, hy = 0.3f, hz = 1.0f; // placeholder car (~1 lane = 1.8 units), sits on its origin
        std::vector<rr::platform::MeshVertex> bv;
        std::vector<uint32_t> bi;
        for (int ax = 0; ax < 3; ++ax)
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                const float h[3] = {hx, hy, hz};
                const int u = (ax + 1) % 3, v = (ax + 2) % 3;
                const uint32_t base = uint32_t(bv.size());
                for (int k = 0; k < 4; ++k) {
                    float p[3];
                    p[ax] = sgn * h[ax];
                    p[u] = ((k & 1) ? 1 : -1) * h[u];
                    p[v] = ((k & 2) ? 1 : -1) * h[v];
                    rr::platform::MeshVertex mv;
                    mv.x = p[0]; mv.y = p[1] + hy; mv.z = p[2];
                    mv.r = 230; mv.g = uint8_t(60 + 40 * ax); mv.b = 40;
                    bv.push_back(mv);
                }
                for (uint32_t t : {0u, 1u, 2u, 1u, 3u, 2u, 0u, 2u, 1u, 1u, 2u, 3u}) bi.push_back(base + t);
            }
        car_base_v = bv;
        car_idx = bi;
        car_mesh = video.create_mesh(bv.data(), bv.size(), bi.data(), bi.size());
    }

    double last = rr::platform::time_now_seconds();
    int frame = 0;
    while (!video.should_close() && (opt.max_frames < 0 || frame < opt.max_frames)) {
        const double now = rr::platform::time_now_seconds();
        const float dt = float(std::min(0.1, now - last));
        last = now;
        pump_replay();
        const auto f = input.poll_debug_fly();
        yaw += f.look_dx * 0.003f;
        pitch = std::clamp(pitch - f.look_dy * 0.003f, -1.55f, 1.55f);
        const float fwd[3] = {std::cos(pitch) * std::cos(yaw), std::sin(pitch), std::cos(pitch) * std::sin(yaw)};
        const float right[3] = {-std::sin(yaw), 0.0f, std::cos(yaw)};
        const float speed = (f.boost ? 4.0f : 1.0f) * std::max(2.0f, extent * 0.08f);
        for (int i = 0; i < 3; ++i) pos[i] += (fwd[i] * f.move_forward + right[i] * f.move_right) * speed * dt;
        pos[1] += f.move_up * speed * dt;

        rr::platform::Camera3 cam;
        for (int i = 0; i < 3; ++i) { cam.pos[i] = pos[i]; cam.target[i] = pos[i] + fwd[i]; }
        const std::array<float, 6>* rp = replay.empty() ? nullptr : &replay[std::min(size_t(frame), replay.size() - 1)];
        if (rp) for (int i = 0; i < 3; ++i) { cam.pos[i] = pos[i] = (*rp)[i]; cam.target[i] = (*rp)[3 + i]; }
        cam.near_plane = std::clamp(extent * 0.0005f, 0.02f, 0.5f);
        cam.far_plane = std::max(3000.0f, extent * 4.0f);

        video.begin_frame({110, 150, 200, 255});
        video.begin_3d(cam);
        // Sky first (follows the camera in XZ, no depth), then world opaque, then alpha-blended.
        const float sky_off[3] = {pos[0] - (sky_lo[0] + sky_hi[0]) * 0.5f, 0.0f, pos[2] - (sky_lo[1] + sky_hi[1]) * 0.5f};
        for (int pass = 0; pass < 3; ++pass) {
            for (auto& [k, g] : groups) {
                if (pass == 0 ? !g.sky : (g.sky || g.blend != (pass == 2))) continue;
                rs.blend = g.blend ? rr::platform::BlendMode::Alpha : rr::platform::BlendMode::Opaque;
                rs.depth_test = !g.sky;
                rs.depth_write = !g.sky;
                video.set_render_state(rs);
                video.draw_mesh(g.mesh, g.tex, g.sky ? sky_off : nullptr);
            }
        }
        if (rp && car_mesh.id) {
            // Heading from motion (XZ plane, +Z = box length axis); keep last when stationary.
            const size_t fi = std::min(size_t(frame), replay.size() - 1);
            const auto& a = replay[fi > 0 ? fi - 1 : 0];
            const auto& b = replay[std::min(fi + 1, replay.size() - 1)];
            const float dx = b[3] - a[3], dz = b[5] - a[5];
            if (dx * dx + dz * dz > 1e-6f) car_heading = std::atan2(dx, dz);
            const float c = std::cos(car_heading), sn = std::sin(car_heading);
            auto rv = car_base_v;
            for (auto& v : rv) { const float x = v.x, z = v.z; v.x = c * x + sn * z; v.z = -sn * x + c * z; }
            video.destroy_mesh(car_mesh);
            car_mesh = video.create_mesh(rv.data(), rv.size(), car_idx.data(), car_idx.size());
            rs.blend = rr::platform::BlendMode::Opaque;
            rs.depth_test = rs.depth_write = true;
            video.set_render_state(rs);
            video.draw_mesh(car_mesh, {}, &(*rp)[3]);
        }
        video.end_3d();
        if (opt.screenshot && opt.max_frames >= 0 && frame == opt.max_frames - 1) {
            std::cout << "[viewer] screenshot " << opt.screenshot
                      << (video.save_screenshot(opt.screenshot) ? " saved" : " FAILED") << std::endl;
        }
        video.end_frame();
        ++frame;
    }
    if (car_mesh.id) video.destroy_mesh(car_mesh);
    for (auto& [k, g] : groups) video.destroy_mesh(g.mesh);
    return 0;
}

} // namespace rr::engine
