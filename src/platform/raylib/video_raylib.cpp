// Raylib is only allowed inside src/platform/raylib/ (see docs/MIGRATION_PLAN.md 2.2).
#include "rr/platform/video.h"

#include "raylib.h"

#include <cmath>
#include <unordered_map>

namespace rr::platform {

struct Video::Impl {
    uint32_t w = 0, h = 0;
    uint32_t next_id = 1;
    bool ready = false;
    Camera3D cam{};
    std::unordered_map<uint32_t, Texture2D> textures;
    std::unordered_map<uint32_t, RenderTexture2D> targets;
};

namespace {
::Color to_rl(Color8 c) { return ::Color{c.r, c.g, c.b, c.a}; }
}

Video::Video() : impl_(new Impl) {}
Video::~Video() {
    shutdown();
    delete impl_;
}

bool Video::init(const VideoConfig& cfg) {
    if (impl_->ready) {
        return true;
    }
    SetTraceLogLevel(LOG_WARNING);
    unsigned flags = 0;
    if (cfg.vsync) flags |= FLAG_VSYNC_HINT;
    if (cfg.hidden) flags |= FLAG_WINDOW_HIDDEN;
    SetConfigFlags(flags);
    InitWindow(static_cast<int>(cfg.width), static_cast<int>(cfg.height), cfg.title);
    if (!IsWindowReady()) {
        return false;
    }
    SetTargetFPS(static_cast<int>(cfg.target_fps));
    SetExitKey(KEY_NULL); // ESC handled by the game, not the backend
    impl_->w = cfg.width;
    impl_->h = cfg.height;
    impl_->cam.position = {4.0f, 3.5f, 4.0f};
    impl_->cam.target = {0.0f, 0.5f, 0.0f};
    impl_->cam.up = {0.0f, 1.0f, 0.0f};
    impl_->cam.fovy = 45.0f;
    impl_->cam.projection = CAMERA_PERSPECTIVE;
    impl_->ready = true;
    return true;
}

void Video::shutdown() {
    if (!impl_->ready) {
        return;
    }
    for (auto& [id, t] : impl_->textures) UnloadTexture(t);
    for (auto& [id, r] : impl_->targets) UnloadRenderTexture(r);
    impl_->textures.clear();
    impl_->targets.clear();
    CloseWindow();
    impl_->ready = false;
}

bool Video::is_ready() const { return impl_->ready; }
bool Video::should_close() const { return impl_->ready && WindowShouldClose(); }

void Video::begin_frame(Color8 clear) {
    BeginDrawing();
    ClearBackground(to_rl(clear));
}
void Video::end_frame() { EndDrawing(); }

TextureHandle Video::create_texture_rgba8(uint32_t w, uint32_t h, const uint8_t* rgba) {
    Image img{const_cast<uint8_t*>(rgba), static_cast<int>(w), static_cast<int>(h), 1,
              PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    Texture2D t = LoadTextureFromImage(img); // copies to GPU
    const uint32_t id = impl_->next_id++;
    impl_->textures[id] = t;
    return {id};
}

void Video::destroy_texture(TextureHandle t) {
    if (auto it = impl_->textures.find(t.id); it != impl_->textures.end()) {
        UnloadTexture(it->second);
        impl_->textures.erase(it);
    }
}

RenderTargetHandle Video::create_render_target(uint32_t w, uint32_t h) {
    const uint32_t id = impl_->next_id++;
    impl_->targets[id] = LoadRenderTexture(static_cast<int>(w), static_cast<int>(h));
    return {id};
}

void Video::destroy_render_target(RenderTargetHandle rt) {
    if (auto it = impl_->targets.find(rt.id); it != impl_->targets.end()) {
        UnloadRenderTexture(it->second);
        impl_->targets.erase(it);
    }
}

void Video::begin_render_target(RenderTargetHandle rt) {
    if (auto it = impl_->targets.find(rt.id); it != impl_->targets.end()) {
        BeginTextureMode(it->second);
        ClearBackground(::Color{40, 20, 60, 255});
    }
}
void Video::end_render_target() { EndTextureMode(); }

TextureHandle Video::render_target_texture(RenderTargetHandle rt) const {
    // Render-target color textures are addressed by the target's own id; draw_texture_2d
    // looks them up in `targets` too (and flips Y, as GL FBOs are bottom-up).
    return {rt.id};
}

void Video::draw_quad_2d(float x, float y, float w, float h, Color8 c) {
    DrawRectangleV({x, y}, {w, h}, to_rl(c));
}

void Video::draw_texture_2d(TextureHandle t, float x, float y, float w, float h, Color8 tint) {
    if (auto it = impl_->textures.find(t.id); it != impl_->textures.end()) {
        const Texture2D& tex = it->second;
        DrawTexturePro(tex, {0, 0, static_cast<float>(tex.width), static_cast<float>(tex.height)},
                       {x, y, w, h}, {0, 0}, 0.0f, to_rl(tint));
    } else if (auto rt = impl_->targets.find(t.id); rt != impl_->targets.end()) {
        const Texture2D& tex = rt->second.texture;
        DrawTexturePro(tex, {0, 0, static_cast<float>(tex.width), -static_cast<float>(tex.height)},
                       {x, y, w, h}, {0, 0}, 0.0f, to_rl(tint));
    }
}

void Video::draw_debug_cube(float angle_rad) {
    const float a = angle_rad;
    Camera3D cam = impl_->cam;
    cam.position = {4.5f * std::sin(a * 0.5f), 3.0f, 4.5f * std::cos(a * 0.5f)};
    BeginMode3D(cam);
    DrawGrid(10, 1.0f);
    DrawCube({0, 0.5f, 0}, 1, 1, 1, ::Color{230, 90, 40, 255});
    DrawCubeWires({0, 0.5f, 0}, 1, 1, 1, ::Color{255, 255, 255, 255});
    EndMode3D();
}

uint32_t Video::width() const { return impl_->w; }
uint32_t Video::height() const { return impl_->h; }

} // namespace rr::platform
