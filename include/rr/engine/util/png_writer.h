#pragma once
#include <cstdint>
#include <filesystem>

namespace rr::engine {
// Minimal dependency-free PNG writer (stored/uncompressed deflate). For debug dumps and tests.
bool write_png_rgba8(const std::filesystem::path& path, uint32_t w, uint32_t h, const uint8_t* rgba);
} // namespace rr::engine
