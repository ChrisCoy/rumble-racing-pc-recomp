#pragma once

#include <cstddef>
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

struct MeshHandle { uint32_t id = 0; };

struct MeshVertex {
    float   x = 0, y = 0, z = 0;
    float   u = 0, v = 0;
    uint8_t r = 255, g = 255, b = 255, a = 255; // already in 0..255 display scale
};

struct Camera3 {
    float pos[3]    = {0, 5, 10};
    float target[3] = {0, 0, 0};
    float fov_deg   = 60.0f;
    float near_plane = 0.1f;
    float far_plane  = 3000.0f;
};

struct Color8 { uint8_t r = 255, g = 255, b = 255, a = 255; };

struct Vertex2D {
    float   x = 0, y = 0, z = 0;
    float   u = 0, v = 0, q = 1.0f;
    uint8_t r = 255, g = 255, b = 255, a = 255;
};

enum class BlendMode : uint8_t { Opaque, Alpha, Additive, Multiply, Subtract /* dst - src (GS ALPHA (0-Cs)*FIX+Cd) */ };
enum class AlphaTest : uint8_t { Always, Greater, GreaterEqual, Less, NotEqual, Never, LessEqual, Equal };

// PS2 GS-style fixed state applied by the base shader. GS colour scale: 128 == 1.0, so a PS2
// vertex colour of 0x80 maps to 1.0 when `color_scale` == 2.0 (stock 0-255 colours are /255).
struct RenderState {
    BlendMode blend       = BlendMode::Opaque;
    float     color_scale = 1.0f;          // 2.0 for PS2-authored vertex colours
    AlphaTest alpha_test  = AlphaTest::Always;
    float     alpha_ref   = 0.0f;          // 0..1
    bool      alpha_test_invert = false;   // draw_triangles_2d: keep the pixels that FAIL the test (GS AFAIL pass)
    bool      color_write = true;          // false: depth-only pass (GS AFAIL ZB_ONLY)
    bool      tex_clamp_s = false;         // draw_triangles_2d: GS CLAMP WMS/WMT (true = clamp, false = repeat)
    bool      tex_clamp_t = false;
    bool      depth_test  = true;
    bool      depth_write = true;
    bool      fog         = false;
    Color8    fog_color   = {128, 128, 128, 255};
    float     fog_near    = 10.0f;         // view-space depth where fog starts
    float     fog_far     = 100.0f;        // view-space depth where fog is total
    bool      scissor     = false;
    int       scissor_x   = 0;
    int       scissor_y   = 0;
    int       scissor_w   = 0;
    int       scissor_h   = 0;
};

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
    void               begin_render_target(RenderTargetHandle rt, bool clear = true, Color8 clear_color = {0, 0, 0, 255});
    void               end_render_target();
    TextureHandle      render_target_texture(RenderTargetHandle rt) const;

    // 2D (pixel coordinates).
    void draw_quad_2d(float x, float y, float w, float h, Color8 c);
    void draw_texture_2d(TextureHandle t, float x, float y, float w, float h, Color8 tint = {});
    void draw_triangles_2d(const Vertex2D* verts, size_t vertex_count, TextureHandle tex = {});

    // Static triangle-list meshes (any vertex count) + 3D pass. Drawing uses the current RenderState.
    MeshHandle create_mesh(const MeshVertex* v, size_t vertex_count, const uint32_t* indices, size_t index_count);
    void       destroy_mesh(MeshHandle m);
    void       begin_3d(const Camera3& cam);
    void       end_3d();
    void       draw_mesh(MeshHandle m, TextureHandle tex = {}, const float* offset = nullptr); // tex.id == 0 -> white; offset = xyz translation

    // GS-style state (blend / alpha test / fog / colour scale) for subsequent 3D draws.
    void set_render_state(const RenderState& rs);
    const RenderState& render_state() const;

    // 3D debug (M0 test scene). Real mesh API arrives in M1.
    void draw_debug_cube(float angle_rad);

    // Save the current backbuffer as a PNG (call before end_frame()). Returns false if unsupported.
    bool save_screenshot(const char* path);

    uint32_t width() const;
    uint32_t height() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace rr::platform
