#pragma once
// Debug model viewer: loads a retail resource file (.TRK), builds textured meshes from its
// 'txf ' banks + 'obf ' trees and flies a free camera around it.
#include "rr/platform/fs.h"

namespace rr::engine {

struct ViewerOptions {
    bool hidden = false;
    int  max_frames = -1; // < 0: run until the window closes
    const char* screenshot = nullptr; // save a PNG of the last frame (needs max_frames)
};

// Returns a process exit code. `game_path` is a PS2-style or relative path under the mounted disc.
int run_viewer(const rr::platform::FileSystem& fs, const char* game_path, const ViewerOptions& opt);

} // namespace rr::engine
