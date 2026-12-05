#include "rr/engine/graphics/viewer.h"

#include "rr/engine/graphics/obf.h"
#include "rr/engine/graphics/txf.h"
#include "rr/engine/resource/chunk_file.h"
#include "rr/platform/input.h"
#include "rr/platform/time.h"
#include "rr/platform/video.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <tuple>
#include <vector>

namespace rr::engine {
namespace {

using rr::platform::MeshHandle;
using rr::platform::MeshVertex;
using rr::platform::TextureHandle;

struct Group {
    int32_t slot = -1;
    uint32_t key = 0;
    bool blend = false;
    bool sky = false;
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> idx;
    MeshHandle mesh;
    TextureHandle tex;
};

uint8_t scale2(uint8_t v) { return uint8_t(std::min(255, int(v) * 2)); } // GS colour 0x80 == 1.0

} // namespace

int run_viewer(const rr::platform::FileSystem& fs, const char* game_path, const ViewerOptions& opt) {
    std::vector<uint8_t> bytes;
    if (!fs.read_all(game_path, bytes)) {
        std::cerr << "[viewer] cannot read " << game_path << "\n";
        return 1;
    }
    const ChunkFile cf = parse_chunk_file(bytes.data(), bytes.size());

    // Texture banks by slot (txf chunk param).
    std::map<uint32_t, TxfBank> banks;
    for (const Chunk& c : cf.chunks) {
        if (c.tag != tag::TXF) continue;
        TxfBank b;
        std::string err;
        if (txf_parse(c.data.data(), c.data.size(), b, &err)) banks[c.param] = std::move(b);
        else std::cerr << "[viewer] txf " << c.param << ": " << err << "\n";
    }

    // Group all obf geometry by material.
    std::map<std::tuple<bool, int32_t, uint32_t, bool>, Group> groups;
    size_t models = 0;
    for (const Chunk& c : cf.chunks) {
        if (c.tag != tag::OBF) continue;
        ObfModel m;
        std::string err;
        if (!obf_parse(c.data.data(), c.data.size(), m, &err)) {
            std::cerr << "[viewer] obf " << c.param << ": " << err << "\n";
            continue;
        }
        ++models;
        const bool is_sky = c.param == 2; // 'obf ' table 2 = sky / backdrop (drawn camera-relative, no depth)
        for (const ObfNode& n : m.nodes) {
            for (const ObfItem& it : n.items) {
                const bool textured = (it.prmode & 0x10) != 0 && it.texture_ref >= 0;
                const bool blend = (it.prmode & 0x40) != 0;
                Group& g = groups[{is_sky, textured ? it.texture_ref : -1, textured ? it.texture_key : 0u, blend}];
                g.sky = is_sky;
                g.slot = textured ? it.texture_ref : -1;
                g.key = textured ? it.texture_key : 0;
                g.blend = blend;
                for (const ObfStrip& s : it.strips) {
                    const uint32_t base = uint32_t(g.verts.size());
                    for (uint32_t i = 0; i < s.count; ++i) {
                        const ObfVertex& v = it.verts[s.first + i];
                        MeshVertex o;
                        o.x = v.x; o.y = v.y; o.z = v.z; o.u = v.s; o.v = v.t;
                        o.r = scale2(v.r); o.g = scale2(v.g); o.b = scale2(v.b); o.a = scale2(v.a);
                        g.verts.push_back(o);
                    }
                    for (uint32_t i = 0; i + 2 < s.count; ++i) {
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

    // Upload textures + meshes; compute bounds.
    std::map<std::pair<int32_t, uint32_t>, TextureHandle> tex_cache;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    size_t tris = 0, missing = 0;
    float sky_lo[3] = {1e30f, 0, 1e30f}, sky_hi[3] = {-1e30f, 0, -1e30f};
    std::vector<std::array<float, 3>> samples;
    for (auto& [k, g] : groups) {
        for (size_t vi = 0; vi < g.verts.size(); ++vi) {
            const MeshVertex& v = g.verts[vi];
            if (g.sky) {
                sky_lo[0] = std::min(sky_lo[0], v.x); sky_hi[0] = std::max(sky_hi[0], v.x);
                sky_lo[2] = std::min(sky_lo[2], v.z); sky_hi[2] = std::max(sky_hi[2], v.z);
                continue;
            }
            if (vi % 16 == 0) samples.push_back({v.x, v.y, v.z});
            lo[0] = std::min(lo[0], v.x); hi[0] = std::max(hi[0], v.x);
            lo[1] = std::min(lo[1], v.y); hi[1] = std::max(hi[1], v.y);
            lo[2] = std::min(lo[2], v.z); hi[2] = std::max(hi[2], v.z);
        }
        tris += g.idx.size() / 3;
        if (g.slot >= 0) {
            const auto ck = std::make_pair(g.slot, g.key);
            auto it = tex_cache.find(ck);
            if (it == tex_cache.end()) {
                TextureHandle th;
                if (auto b = banks.find(uint32_t(g.slot)); b != banks.end()) {
                    for (const TxfTexture& t : b->second.textures) {
                        std::vector<uint8_t> rgba;
                        if (t.id == g.key && txf_decode_rgba8(b->second, t, 0, rgba)) {
                            th = video.create_texture_rgba8(t.mips[0].width, t.mips[0].height, rgba.data());
                            break;
                        }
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
    std::cout << "[viewer] " << game_path << ": " << models << " obf models, " << banks.size() << " txf banks, "
              << groups.size() << " material groups, " << tris << " triangles, " << tex_cache.size()
              << " textures (" << missing << " unresolved)\n";

    // Robust framing: use the 2%..98% range of vertex coordinates so huge sky domes don't dominate.
    float plo[3], phi[3];
    for (int a = 0; a < 3; ++a) {
        std::vector<float> c;
        for (const auto& s : samples) c.push_back(s[a]);
        std::sort(c.begin(), c.end());
        plo[a] = c.empty() ? 0.0f : c[c.size() * 2 / 100];
        phi[a] = c.empty() ? 0.0f : c[std::min(c.size() - 1, c.size() * 98 / 100)];
    }
    const float cx = (plo[0] + phi[0]) * 0.5f, cz = (plo[2] + phi[2]) * 0.5f;
    const float extent = std::max(phi[0] - plo[0], phi[2] - plo[2]);
    float pos[3] = {cx, phi[1] + extent * 0.35f, cz + extent * 0.45f};
    float yaw = -1.5707963f, pitch = -0.7f; // looking toward -z, down
    rr::platform::RenderState rs;
    rs.alpha_test = rr::platform::AlphaTest::Greater;
    rs.alpha_ref = 0.02f;

    double last = rr::platform::time_now_seconds();
    int frame = 0;
    while (!video.should_close() && (opt.max_frames < 0 || frame < opt.max_frames)) {
        const double now = rr::platform::time_now_seconds();
        const float dt = float(std::min(0.1, now - last));
        last = now;
        const auto f = input.poll_debug_fly();
        yaw += f.look_dx * 0.003f;
        pitch = std::clamp(pitch - f.look_dy * 0.003f, -1.55f, 1.55f);
        const float fwd[3] = {std::cos(pitch) * std::cos(yaw), std::sin(pitch), std::cos(pitch) * std::sin(yaw)};
        const float right[3] = {-std::sin(yaw), 0.0f, std::cos(yaw)};
        const float speed = (f.boost ? 4.0f : 1.0f) * std::max(5.0f, extent * 0.08f);
        for (int i = 0; i < 3; ++i) {
            pos[i] += (fwd[i] * f.move_forward + right[i] * f.move_right) * speed * dt;
        }
        pos[1] += f.move_up * speed * dt;

        rr::platform::Camera3 cam;
        for (int i = 0; i < 3; ++i) { cam.pos[i] = pos[i]; cam.target[i] = pos[i] + fwd[i]; }
        cam.far_plane = std::max(3000.0f, extent * 4.0f);

        video.begin_frame({110, 150, 200, 255});
        video.begin_3d(cam);
        // Sky first: follows the camera horizontally, no depth test/write. Then the world: opaque, then blended.
        const float sky_off[3] = {pos[0] - (sky_lo[0] + sky_hi[0]) * 0.5f, 0.0f, pos[2] - (sky_lo[2] + sky_hi[2]) * 0.5f};
        for (int pass = 0; pass < 3; ++pass) {
            for (auto& [k, g] : groups) {
                const bool sky = g.sky;
                if (pass == 0 ? !sky : (sky || g.blend != (pass == 2))) continue;
                rs.blend = g.blend ? rr::platform::BlendMode::Alpha : rr::platform::BlendMode::Opaque;
                rs.depth_test = !sky;
                rs.depth_write = !sky;
                video.set_render_state(rs);
                video.draw_mesh(g.mesh, g.tex, sky ? sky_off : nullptr);
            }
        }
        video.end_3d();
        if (opt.screenshot && opt.max_frames >= 0 && frame == opt.max_frames - 1) {
            std::cout << "[viewer] screenshot " << opt.screenshot << (video.save_screenshot(opt.screenshot) ? " saved" : " FAILED") << std::endl;
        }
        video.end_frame();
        ++frame;
    }
    for (auto& [k, g] : groups) video.destroy_mesh(g.mesh);
    return 0;
}

} // namespace rr::engine
