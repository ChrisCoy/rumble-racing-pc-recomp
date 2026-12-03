#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace rr::platform {

// Portable BYOD asset loader (reads extracted disc files; adaptable to virtual FS on Web).
struct FileSystem {
    std::filesystem::path asset_root;

    bool mount_dir(const std::filesystem::path& dir);
    bool exists(const char* game_path) const;
    bool read_all(const char* game_path, std::vector<uint8_t>& out) const;
};

} // namespace rr::platform
