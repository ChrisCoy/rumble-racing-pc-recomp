#pragma once

#include <cstdint>
#include <filesystem>

namespace rr::hal {

// CDVD / ISO-9660 BYOD disc filesystem HAL interface.
struct FileSystemBackend {
    std::filesystem::path disc_root;

    bool mount_extracted_dir(const std::filesystem::path& dir);
    bool exists(const char* ps2_path) const;
};

} // namespace rr::hal
