#include "rr/platform/audio.h"
#include "rr/platform/fs.h"
#include "rr/platform/input.h"
#include "rr/platform/video.h"

#include <filesystem>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    std::filesystem::path disc_dir;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "--disc-dir" && i + 1 < argc) {
            disc_dir = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: rumble_racing_pc [--disc-dir <path-to-extracted-disc>]\n";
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
    } else {
        std::cout << "[rr] Portable native port skeleton initialized (no --disc-dir supplied).\n";
    }

    rr::platform::Video video;
    rr::platform::Audio audio;
    rr::platform::Input input;

    video.init({});
    audio.init(48000);
    input.init();

    // TODO: Wire ported engine/game loop (src/engine/, src/game/) here.

    input.shutdown();
    audio.shutdown();
    video.shutdown();
    return 0;
}
