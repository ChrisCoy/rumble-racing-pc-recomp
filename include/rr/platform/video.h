#pragma once

#include <cstdint>

namespace rr::platform {

struct VideoConfig {
    uint32_t    width  = 1280;
    uint32_t    height = 720;
    bool        vsync  = true;
    uint32_t    target_fps = 60;
    const char* title  = "Rumble Racing (native port)";
    bool        hidden = false; // headless-friendly (tests / CI)
};

// Opaque handles: no third-party (Raylib) types ever cross this boundary.
struct TextureHandle      { uint32_t id = 0; };
struct RenderTargetHandle { uint32_t id = 0; };

struct Color8 { uint8_t r = 255, g = 255, b = 255, a = 255; };

// Portable rendering / window backend (Desktop today, WebGL/WebGPU via Emscripten later).
// Pimpl: backend selected at build time via RR_VIDEO_BACKEND (RAYLIB | NULL).
class Video {
public:
    Video();
    ~Video();
    Video(const Video&)            = delete;
    Video& operator=(const Video&) = delete;

    bool init(const VideoConfig& cfg);
    void shutdown();
    bool is_ready() const;
    bool should_close() const;

    void begin_frame(Color8 clear = {20, 24, 32, 255});
    void end_frame();

    // Textures (RGBA8, row-major, top-down).
    TextureHandle create_texture_rgba8(uint32_t w, uint32_t h, const uint8_t* rgba);
    void          destroy_texture(TextureHandle t);

    // Off-screen render targets (split-screen / mirror cam / previews).
    RenderTargetHandle create_render_target(uint32_t w, uint32_t h);
    void               destroy_render_target(RenderTargetHandle rt);
    void               begin_render_target(RenderTargetHandle rt);
    void               end_render_target();
    TextureHandle      render_target_texture(RenderTargetHandle rt) const;

    // 2D (pixel coordinates).
    void draw_quad_2d(float x, float y, float w, float h, Color8 c);
    void draw_texture_2d(TextureHandle t, float x, float y, float w, float h, Color8 tint = {});

    // 3D debug (M0 test scene). Real mesh API arrives in M1.
    void draw_debug_cube(float angle_rad);

    uint32_t width() const;
    uint32_t height() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace rr::platform
