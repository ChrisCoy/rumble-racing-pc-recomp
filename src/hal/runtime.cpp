#include "rr/hal/audio.h"
#include "rr/hal/dma.h"
#include "rr/hal/fs.h"
#include "rr/hal/input.h"
#include "rr/hal/mem.h"
#include "rr/hal/video.h"

#include <cstring>
#include <new>
#include <string>

namespace rr::hal {

bool MemorySystem::init() {
    shutdown();
    ee_ram = new (std::nothrow) uint8_t[kEeRamSizeBytes];
    scratchpad = new (std::nothrow) uint8_t[kScratchpadSizeBytes];
    if (!ee_ram || !scratchpad) {
        shutdown();
        return false;
    }
    std::memset(ee_ram, 0, kEeRamSizeBytes);
    std::memset(scratchpad, 0, kScratchpadSizeBytes);
    return true;
}

void MemorySystem::shutdown() {
    delete[] ee_ram;
    delete[] scratchpad;
    ee_ram = nullptr;
    scratchpad = nullptr;
}

uint8_t* MemorySystem::translate(uint32_t guest_addr) const {
    if (guest_addr >= kScratchpadBase && guest_addr < kScratchpadBase + kScratchpadSizeBytes) {
        return scratchpad ? (scratchpad + (guest_addr - kScratchpadBase)) : nullptr;
    }
    // Mirror uncached/cached KSEG0/KSEG1 aliases (0x20000000 / 0x30000000) into 32 MiB EE RAM.
    const uint32_t phys = guest_addr & 0x1FFFFFFFu;
    if (phys < kEeRamSizeBytes) {
        return ee_ram ? (ee_ram + phys) : nullptr;
    }
    return nullptr;
}

bool VideoBackend::init(const VideoConfig&) { return true; }
void VideoBackend::shutdown() {}
void VideoBackend::present_frame() {}

bool AudioBackend::init(uint32_t) { return true; }
void AudioBackend::shutdown() {}

bool InputBackend::init() { return true; }
void InputBackend::shutdown() {}
PadState InputBackend::poll(uint32_t) const { return PadState{}; }

bool FileSystemBackend::mount_extracted_dir(const std::filesystem::path& dir) {
    if (!std::filesystem::exists(dir) || !std::filesystem::is_directory(dir)) {
        return false;
    }
    disc_root = dir;
    return true;
}

bool FileSystemBackend::exists(const char* ps2_path) const {
    if (!ps2_path || disc_root.empty()) {
        return false;
    }
    std::string rel(ps2_path);
    // Strip ISO-9660 version suffix ";1" and leading slashes.
    if (const auto semi = rel.find(';'); semi != std::string::npos) {
        rel.resize(semi);
    }
    while (!rel.empty() && (rel.front() == '\\' || rel.front() == '/')) {
        rel.erase(rel.begin());
    }
    return std::filesystem::exists(disc_root / rel);
}

void DmaController::reset() {}
void DmaController::submit(DmaChannel, uint32_t, uint32_t, uint32_t) {}

} // namespace rr::hal
