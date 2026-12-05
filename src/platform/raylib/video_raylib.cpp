// Raylib is only allowed inside src/platform/raylib/ (see docs/MIGRATION_PLAN.md 2.2).
#include "rr/platform/video.h"

#include "raylib.h"

#include "rlgl.h"

#include <cmath>
#include <unordered_map>

namespace rr::platform {

namespace {
const char* kVs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
uniform mat4 mvp;
out vec2 fragTexCoord;
out vec4 fragColor;
out float viewDepth;
void main() {
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    viewDepth = gl_Position.w; // perspective: w == view-space depth
}
)";
const char* kFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
in float viewDepth;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float colorScale;
uniform int alphaMode;   // 0 always,1 >,2 >=,3 <,4 !=
uniform float alphaRef;
uniform int fogOn;
uniform vec4 fogColor;
uniform vec2 fogRange;   // near, far
out vec4 finalColor;
void main() {
    vec4 c = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
    c.rgb *= colorScale;
    if (alphaMode == 1 && !(c.a > alphaRef)) discard;
    if (alphaMode == 2 && !(c.a >= alphaRef)) discard;
    if (alphaMode == 3 && !(c.a < alphaRef)) discard;
    if (alphaMode == 4 && !(c.a != alphaRef)) discard;
    if (fogOn != 0) {
        float f = clamp((viewDepth - fogRange.x) / max(fogRange.y - fogRange.x, 1e-4), 0.0, 1.0);
        c.rgb = mix(c.rgb, fogColor.rgb, f);
    }
    finalColor = vec4(min(c.rgb, vec3(1.0)), c.a); // GS framebuffer clamps overbright
}
)";
} // namespace

struct Video::Impl {
    RenderState rs;
    Shader base{};
    int loc_scale = -1, loc_amode = -1, loc_aref = -1, loc_fogon = -1, loc_fogcol = -1,
        loc_fogrange = -1;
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
    impl_->base = LoadShaderFromMemory(kVs, kFs);
    impl_->loc_scale = GetShaderLocation(impl_->base, "colorScale");
    impl_->loc_amode = GetShaderLocation(impl_->base, "alphaMode");
    impl_->loc_aref = GetShaderLocation(impl_->base, "alphaRef");
    impl_->loc_fogon = GetShaderLocation(impl_->base, "fogOn");
    impl_->loc_fogcol = GetShaderLocation(impl_->base, "fogColor");
    impl_->loc_fogrange = GetShaderLocation(impl_->base, "fogRange");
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
    UnloadShader(impl_->base);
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

void Video::set_render_state(const RenderState& rs) { impl_->rs = rs; }
const RenderState& Video::render_state() const { return impl_->rs; }

void Video::draw_debug_cube(float angle_rad) {
    const float a = angle_rad;
    Camera3D cam = impl_->cam;
    cam.position = {4.5f * std::sin(a * 0.5f), 3.0f, 4.5f * std::cos(a * 0.5f)};
    const RenderState& rs = impl_->rs;
    BeginMode3D(cam);
    DrawGrid(10, 1.0f);
    switch (rs.blend) {
        case BlendMode::Opaque:   break;
        case BlendMode::Alpha:    BeginBlendMode(BLEND_ALPHA); break;
        case BlendMode::Additive: BeginBlendMode(BLEND_ADDITIVE); break;
        case BlendMode::Multiply: BeginBlendMode(BLEND_MULTIPLIED); break;
    }
    BeginShaderMode(impl_->base);
    const int amode = static_cast<int>(rs.alpha_test);
    const int fogon = rs.fog ? 1 : 0;
    const float fc[4] = {rs.fog_color.r / 255.f, rs.fog_color.g / 255.f, rs.fog_color.b / 255.f, 1.f};
    const float fr[2] = {rs.fog_near, rs.fog_far};
    SetShaderValue(impl_->base, impl_->loc_scale, &rs.color_scale, SHADER_UNIFORM_FLOAT);
    SetShaderValue(impl_->base, impl_->loc_amode, &amode, SHADER_UNIFORM_INT);
    SetShaderValue(impl_->base, impl_->loc_aref, &rs.alpha_ref, SHADER_UNIFORM_FLOAT);
    SetShaderValue(impl_->base, impl_->loc_fogon, &fogon, SHADER_UNIFORM_INT);
    SetShaderValue(impl_->base, impl_->loc_fogcol, fc, SHADER_UNIFORM_VEC4);
    SetShaderValue(impl_->base, impl_->loc_fogrange, fr, SHADER_UNIFORM_VEC2);
    DrawCube({0, 0.5f, 0}, 1, 1, 1, ::Color{230, 90, 40, 255});
    DrawCubeWires({0, 0.5f, 0}, 1, 1, 1, ::Color{255, 255, 255, 255});
    EndShaderMode();
    if (rs.blend != BlendMode::Opaque) EndBlendMode();
    EndMode3D();
}

uint32_t Video::width() const { return impl_->w; }
uint32_t Video::height() const { return impl_->h; }

} // namespace rr::platform
