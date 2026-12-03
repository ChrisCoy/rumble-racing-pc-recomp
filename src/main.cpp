#include "rr/hal/audio.h"
#include "rr/hal/dma.h"
#include "rr/hal/fs.h"
#include "rr/hal/input.h"
#include "rr/hal/mem.h"
#include "rr/hal/video.h"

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

    rr::hal::MemorySystem mem;
    if (!mem.init()) {
        std::cerr << "[rr] Failed to allocate EE RAM (32 MiB) + Scratchpad (16 KiB).\n";
        return 1;
    }

    rr::hal::FileSystemBackend fs;
    if (!disc_dir.empty()) {
        if (!fs.mount_extracted_dir(disc_dir)) {
            std::cerr << "[rr] Failed to mount disc directory: " << disc_dir << "\n";
            mem.shutdown();
            return 1;
        }
        std::cout << "[rr] Mounted BYOD disc directory: " << disc_dir << "\n";
    } else {
        std::cout << "[rr] Runtime skeleton initialized (no --disc-dir supplied).\n";
    }

    rr::hal::VideoBackend video;
    rr::hal::AudioBackend audio;
    rr::hal::InputBackend input;
    rr::hal::DmaController dma;

    video.init({});
    audio.init(48000);
    input.init();
    dma.reset();

    // TODO: Wire native-compiled game modules from ps2-decomp/src/ here.

    input.shutdown();
    audio.shutdown();
    video.shutdown();
    mem.shutdown();
    return 0;
}
