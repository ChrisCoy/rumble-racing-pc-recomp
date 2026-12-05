#include "rr/engine/graphics/txf.h"
#include "rr/engine/graphics/viewer.h"
#include "rr/engine/resource/chunk_file.h"
#include "rr/engine/util/png_writer.h"
#include "rr/platform/audio.h"
#include "rr/platform/fs.h"
#include "rr/platform/input.h"
#include "rr/platform/time.h"
#include "rr/platform/video.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

// 8x8 checkerboard used as the texture/RenderTarget preview content.
std::vector<uint8_t> make_checker() {
    std::vector<uint8_t> px(64 * 64 * 4);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const bool on = ((x / 8) + (y / 8)) & 1;
            uint8_t* p = &px[(y * 64 + x) * 4];
            p[0] = on ? 240 : 40;
            p[1] = on ? 200 : 40;
            p[2] = on ? 60 : 90;
            p[3] = 255;
        }
    }
    return px;
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path disc_dir;
    bool demo = false;
    int demo_frames = -1; // unlimited
    bool hidden = false;
    int view_select = -1, view_tree = -1;
    bool view_has_cam = false;
    float view_cam[5] = {};
    std::string replay_path, screenshot, viewer_path, dump_chunks, dump_txf, dump_out = "txf_out";
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "--disc-dir" && i + 1 < argc) {
            disc_dir = argv[++i];
        } else if (arg == "--platform-demo") {
            demo = true;
        } else if (arg == "--demo-frames" && i + 1 < argc) {
            demo_frames = std::atoi(argv[++i]);
        } else if (arg == "--dump-chunks" && i + 1 < argc) {
            dump_chunks = argv[++i];
        } else if (arg == "--dump-txf" && i + 1 < argc) {
            dump_txf = argv[++i];
        } else if (arg == "--out" && i + 1 < argc) {
            dump_out = argv[++i];
        } else if (arg == "--screenshot" && i + 1 < argc) {
            screenshot = argv[++i];
        } else if (arg == "--select" && i + 1 < argc) {
            view_select = std::atoi(argv[++i]);
        } else if (arg == "--tree" && i + 1 < argc) {
            view_tree = std::atoi(argv[++i]);
        } else if (arg == "--cam" && i + 5 < argc) {
            view_has_cam = true;
            for (float& c : view_cam) c = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--viewer" && i + 1 < argc) {
            viewer_path = argv[++i];
        } else if (arg == "--replay" && i + 1 < argc) {
            replay_path = argv[++i];
        } else if (arg == "--hidden") {
            hidden = true;
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: rumble_racing_pc [--disc-dir <extracted-disc>] [--platform-demo]\n"
                         "                        [--demo-frames N] [--hidden]\n";
            return 0;
        }
    }

    rr::platform::FileSystem fs;
    if (!disc_dir.empty()) {
        if (!fs.mount_dir(disc_dir)) {
            std::cerr << "[rr] Failed to mount BYOD disc directory: " << disc_dir << "\n";
            return 1;
        }
        std::cout << "[rr] Mounted BYOD disc directory: " << disc_dir << "\n";
        for (const char* f : {"\\SLUS_201.74;1", "\\DATA\\LOCSE\\SE1.TRK;1"}) {
            std::cout << "[rr]   " << f << (fs.exists(f) ? " : found\n" : " : MISSING\n");
        }
    } else {
        std::cout << "[rr] No --disc-dir supplied.\n";
    }

    if (!dump_chunks.empty()) {
        std::vector<uint8_t> bytes;
        if (!fs.read_all(dump_chunks.c_str(), bytes)) {
            std::cerr << "[rr] cannot read " << dump_chunks << " (need --disc-dir)\n";
            return 1;
        }
        const auto cf = rr::engine::parse_chunk_file(bytes.data(), bytes.size());
        std::cout << "[rr] " << dump_chunks << ": " << bytes.size() << " bytes, " << cf.chunks.size()
                  << " resources\n";
        if (cf.has_ctrl) {
            std::cout << "[rr]   CTRL chunk_offset=0x" << std::hex << cf.ctrl_chunk_offset << " len=0x"
                      << cf.ctrl_chunk_len << " total=0x" << cf.ctrl_total_size << std::dec << "\n";
        }
        for (const auto& c : cf.chunks) {
            std::cout << "  @0x" << std::hex << c.file_offset << std::dec << " '"
                      << rr::engine::fourcc_str(c.tag) << "' param=" << c.param << " size=" << c.size
                      << (c.has_condition ? " cond" : "") << (c.complete ? "" : " INCOMPLETE") << "\n";
        }
        for (const auto& [t, n] : cf.other_tags) {
            std::cout << "  other '" << rr::engine::fourcc_str(t) << "' x" << n << "\n";
        }
        for (const auto& w : cf.warnings) std::cout << "  WARN " << w << "\n";
        return 0;
    }

    if (!viewer_path.empty()) {
        rr::engine::ViewerOptions vo;
        vo.hidden = hidden;
        vo.replay = replay_path.empty() ? nullptr : replay_path.c_str();
        vo.max_frames = demo_frames;
        vo.select = view_select;
        vo.tree = view_tree;
        vo.has_cam = view_has_cam;
        for (int i = 0; i < 5; ++i) vo.cam[i] = view_cam[i];
        vo.screenshot = screenshot.empty() ? nullptr : screenshot.c_str();
        return rr::engine::run_viewer(fs, viewer_path.c_str(), vo);
    }

    if (!dump_txf.empty()) {
        std::vector<uint8_t> bytes;
        if (!fs.read_all(dump_txf.c_str(), bytes)) {
            std::cerr << "[rr] cannot read " << dump_txf << " (need --disc-dir)\n";
            return 1;
        }
        const auto cf = rr::engine::parse_chunk_file(bytes.data(), bytes.size());
        std::filesystem::create_directories(dump_out);
        int banks = 0, ok = 0, bad = 0;
        for (const auto& c : cf.chunks) {
            if (c.tag != rr::engine::tag::TXF) continue;
            rr::engine::TxfBank bank;
            std::string err;
            if (!rr::engine::txf_parse(c.data.data(), c.data.size(), bank, &err)) {
                std::cerr << "[rr] txf bank " << c.param << ": " << err << "\n";
                continue;
            }
            for (size_t i = 0; i < bank.textures.size(); ++i) {
                const auto& t = bank.textures[i];
                std::vector<uint8_t> rgba;
                if (rr::engine::txf_decode_rgba8(bank, t, 0, rgba)) {
                    ++ok;
                    const auto path = std::filesystem::path(dump_out) /
                                      ("b" + std::to_string(banks) + "_t" + std::to_string(i) + ".png");
                    rr::engine::write_png_rgba8(path, t.mips[0].width, t.mips[0].height, rgba.data());
                } else {
                    ++bad;
                    std::cerr << "[rr]   bank " << banks << " tex " << i << " psm=0x" << std::hex
                              << int(t.psm) << std::dec << " undecodable" << "\n";
                }
            }
            ++banks;
        }
        std::cout << "[rr] txf: " << banks << " banks, " << ok << " textures decoded, " << bad
                  << " failed -> " << dump_out << "\n";
        return 0;
    }

    if (!demo) {
        return 0;
    }

    rr::platform::Video video;
    rr::platform::Audio audio;
    rr::platform::Input input;

    rr::platform::VideoConfig vcfg;
    vcfg.hidden = hidden;
    if (!video.init(vcfg)) {
        std::cerr << "[rr] video init failed\n";
        return 1;
    }
    if (!audio.init(48000)) {
        std::cerr << "[rr] audio init failed (continuing silent)\n";
    } else {
        audio.play_test_tone(440.0f);
    }
    input.init();

    const auto checker = make_checker();
    const auto tex = video.create_texture_rgba8(64, 64, checker.data());
    const auto rt = video.create_render_target(256, 256);

    const double t0 = rr::platform::time_now_seconds();
    int frame = 0;
    while (!video.should_close() && (demo_frames < 0 || frame < demo_frames)) {
        const float angle = static_cast<float>(rr::platform::time_now_seconds() - t0);
        const auto pad = input.poll(0);

        // Off-screen pass -> preview.
        video.begin_render_target(rt);
        video.draw_debug_cube(angle * 2.0f);
        video.end_render_target();

        video.begin_frame();
        rr::platform::RenderState rs; // exercise base shader: fog + alpha test
        rs.fog = true;
        rs.fog_color = {20, 24, 32, 255}; // matches clear colour
        rs.fog_near = 3.0f;
        rs.fog_far = 8.0f;
        rs.alpha_test = rr::platform::AlphaTest::Greater;
        rs.alpha_ref = 0.5f;
        video.set_render_state(rs);
        video.draw_debug_cube(angle);
        video.draw_quad_2d(20, 20, 120, 60, {80, 200, 120, 255});
        video.draw_texture_2d(tex, 160, 20, 64, 64);
        video.draw_texture_2d({rt.id}, static_cast<float>(video.width()) - 276, 20, 256, 256);
        // Input indicator bar: width follows steering, color follows throttle/brake.
        video.draw_quad_2d(20, 100, 200.0f * (0.5f + 0.5f * pad.steer), 10,
                           {static_cast<uint8_t>(255 * pad.brake), static_cast<uint8_t>(255 * pad.throttle), 80, 255});
        video.end_frame();
        ++frame;
    }

    std::cout << "[rr] demo done: " << frame << " frames, audio frames pulled: "
              << audio.frames_rendered() << "\n";

    video.destroy_render_target(rt);
    video.destroy_texture(tex);
    input.shutdown();
    audio.shutdown();
    video.shutdown();
    return 0;
}
