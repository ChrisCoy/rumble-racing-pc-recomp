#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace rr::platform {

// Portable BYOD asset loader (reads extracted disc files; adaptable to virtual FS on Web).
// PS2 paths such as "\DATA\LOCSE\SE1.TRK;1" are normalized (separators, ";1", leading
// "cdrom0:") and resolved case-insensitively under asset_root.
struct FileSystem {
    std::filesystem::path asset_root;

    bool mount_dir(const std::filesystem::path& dir);
    bool exists(const char* game_path) const;
    bool read_all(const char* game_path, std::vector<uint8_t>& out) const;

    // Resolve to a real on-disk path; returns false if not found.
    bool resolve(const char* game_path, std::filesystem::path& out) const;
};

} // namespace rr::platform
