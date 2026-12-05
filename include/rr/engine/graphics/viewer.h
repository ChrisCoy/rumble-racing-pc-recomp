#pragma once
// Debug model viewer: loads a retail resource file (.TRK), builds textured meshes from its
// 'txf ' banks + 'obf ' trees and flies a free camera around it.
#include "rr/platform/fs.h"

#include <array>
#include <functional>

namespace rr::engine {

struct ViewerOptions {
    bool hidden = false;
    int  max_frames = -1; // < 0: run until the window closes
    int  select = -1;     // only the obf/o3d resource with this chunk param (-1: whole file)
    int  tree = -1;       // with an o3d: which Obf tree of the model to show (default: first)
    bool has_cam = false; // start camera: x y z yaw pitch (radians)
    float cam[5] = {};
    const char* replay = nullptr; // RR_VIEW_DUMP csv (frame,cam xyz,car xyz): camera follows the recorded chase cam, a box marks the car
    // In-process live feed: called once per viewer frame; fill row (cam xyz, car xyz) and return true to append it to the replay.
    std::function<bool(std::array<float, 6>&)> feed;
    const char* screenshot = nullptr; // save a PNG of the last frame (needs max_frames)
};

// Returns a process exit code. `game_path` is a PS2-style or relative path under the mounted disc.
int run_viewer(const rr::platform::FileSystem& fs, const char* game_path, const ViewerOptions& opt);

} // namespace rr::engine
