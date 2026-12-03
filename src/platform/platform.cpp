#include "rr/platform/audio.h"
#include "rr/platform/fs.h"
#include "rr/platform/input.h"
#include "rr/platform/video.h"

#include <fstream>
#include <string>

namespace rr::platform {

namespace {

std::filesystem::path resolve_game_path(const std::filesystem::path& root, const char* game_path) {
    std::string rel(game_path ? game_path : "");
    // Strip ISO-9660 ";1" version suffix and leading slashes.
    if (const auto semi = rel.find(';'); semi != std::string::npos) {
        rel.resize(semi);
    }
    while (!rel.empty() && (rel.front() == '\\' || rel.front() == '/')) {
        rel.erase(rel.begin());
    }
    return root / rel;
}

} // namespace

bool Video::init(const VideoConfig&) { return true; }
void Video::shutdown() {}
void Video::begin_frame() {}
void Video::end_frame() {}

bool Audio::init(uint32_t) { return true; }
void Audio::shutdown() {}

bool Input::init() { return true; }
void Input::shutdown() {}
ControllerState Input::poll(uint32_t) const { return ControllerState{}; }

bool FileSystem::mount_dir(const std::filesystem::path& dir) {
    if (!std::filesystem::exists(dir) || !std::filesystem::is_directory(dir)) {
        return false;
    }
    asset_root = dir;
    return true;
}

bool FileSystem::exists(const char* game_path) const {
    if (!game_path || asset_root.empty()) {
        return false;
    }
    return std::filesystem::exists(resolve_game_path(asset_root, game_path));
}

bool FileSystem::read_all(const char* game_path, std::vector<uint8_t>& out) const {
    if (!game_path || asset_root.empty()) {
        return false;
    }
    std::ifstream f(resolve_game_path(asset_root, game_path), std::ios::binary | std::ios::ate);
    if (!f) {
        return false;
    }
    const auto size = f.tellg();
    if (size < 0) {
        return false;
    }
    out.resize(static_cast<size_t>(size));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), size));
}

} // namespace rr::platform
