#include "rr/platform/fs.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <vector>

namespace rr::platform {

namespace {

bool iequals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// "cdrom0:\DATA\X.TRK;1" -> ["DATA", "X.TRK"]
std::vector<std::string> split_game_path(const char* game_path) {
    std::string s(game_path ? game_path : "");
    if (const auto colon = s.find(':'); colon != std::string::npos) {
        s.erase(0, colon + 1); // device prefix (cdrom0:, host0:)
    }
    if (const auto semi = s.find(';'); semi != std::string::npos) {
        s.resize(semi); // ISO-9660 version suffix
    }
    std::vector<std::string> parts;
    std::string cur;
    for (char c : s) {
        if (c == '/' || c == '\\') {
            if (!cur.empty()) {
                parts.push_back(cur);
            }
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        parts.push_back(cur);
    }
    return parts;
}

} // namespace

bool FileSystem::mount_dir(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return false;
    }
    asset_root = dir;
    return true;
}

bool FileSystem::resolve(const char* game_path, std::filesystem::path& out) const {
    namespace fsys = std::filesystem;
    if (!game_path || asset_root.empty()) {
        return false;
    }
    fsys::path cur = asset_root;
    for (const auto& part : split_game_path(game_path)) {
        if (part == "." || part == "..") {
            return false; // never escape the mounted root
        }
        std::error_code ec;
        // Always scan: on case-insensitive hosts (Windows) exists() would succeed but keep
        // the caller's casing; scanning returns the real on-disk name on every host.
        bool found = false;
        for (const auto& e : fsys::directory_iterator(cur, ec)) {
            if (iequals(e.path().filename().string(), part)) {
                cur = e.path();
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    out = cur;
    return true;
}

bool FileSystem::exists(const char* game_path) const {
    std::filesystem::path p;
    return resolve(game_path, p);
}

bool FileSystem::read_all(const char* game_path, std::vector<uint8_t>& out) const {
    std::filesystem::path p;
    if (!resolve(game_path, p)) {
        return false;
    }
    std::ifstream f(p, std::ios::binary | std::ios::ate);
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
