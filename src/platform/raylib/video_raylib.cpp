// Raylib is only allowed inside src/platform/raylib/ (see docs/MIGRATION_PLAN.md 2.2).
#include "rr/platform/video.h"

#include "raylib.h"

#include "rlgl.h"

#include <cmath>
#include <cstring>
#include <vector>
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
    std::unordered_map<uint32_t, std::vector<Mesh>> meshes;
    Material mat{};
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
    impl_->mat = LoadMaterialDefault();
    impl_->mat.shader = impl_->base;
    impl_->ready = true;
    return true;
}

void Video::shutdown() {
    if (!impl_->ready) {
        return;
    }
    for (auto& [id, t] : impl_->textures) UnloadTexture(t);
    for (auto& [id, r] : impl_->targets) UnloadRenderTexture(r);
    for (auto& [id, ms] : impl_->meshes) for (auto& m : ms) UnloadMesh(m);
    impl_->meshes.clear();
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

void Video::begin_render_target(RenderTargetHandle rt, bool clear, Color8 clear_color) {
    if (auto it = impl_->targets.find(rt.id); it != impl_->targets.end()) {
        BeginTextureMode(it->second);
        if (clear) ClearBackground(to_rl(clear_color));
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

void Video::draw_triangles_2d(const Vertex2D* verts, size_t vertex_count, TextureHandle tex) {
    if (!verts || vertex_count < 3) return;
    const size_t n = (vertex_count / 3) * 3;
    unsigned int rl_tex_id = 0;
    if (tex.id != 0) {
        if (auto it = impl_->textures.find(tex.id); it != impl_->textures.end()) {
            rl_tex_id = it->second.id;
        }
    }
    const RenderState& rs = impl_->rs;
    rlDrawRenderBatchActive();
    if (rs.depth_test) rlEnableDepthTest(); else rlDisableDepthTest();
    if (rs.depth_write) rlEnableDepthMask(); else rlDisableDepthMask();
    switch (rs.blend) {
        case BlendMode::Opaque:   rlDisableColorBlend(); break;
        case BlendMode::Alpha:    rlEnableColorBlend(); BeginBlendMode(BLEND_ALPHA); break;
        case BlendMode::Additive: rlEnableColorBlend(); BeginBlendMode(BLEND_ADDITIVE); break;
        case BlendMode::Multiply: rlEnableColorBlend(); BeginBlendMode(BLEND_MULTIPLIED); break;
    }
    rlDisableBackfaceCulling();
    if (rs.scissor) BeginScissorMode(rs.scissor_x, rs.scissor_y, rs.scissor_w, rs.scissor_h);
    rlBegin(RL_TRIANGLES);
    rlSetTexture(rl_tex_id);
    for (size_t i = 0; i < n; i += 3) {
        rlCheckRenderBatchLimit(3);
        for (size_t k = 0; k < 3; ++k) {
            const Vertex2D& v = verts[i + k];
            rlColor4ub(v.r, v.g, v.b, v.a);
            if (rl_tex_id != 0) rlTexCoord2f(v.u, v.v);
            rlVertex3f(v.x, v.y, v.z);
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    if (rs.scissor) EndScissorMode();
    rlSetTexture(0);
    rlEnableBackfaceCulling();
    if (rs.blend == BlendMode::Opaque) rlEnableColorBlend();
    else EndBlendMode();
    rlDisableDepthTest();
    rlEnableDepthMask();
}

void Video::draw_texture_2d(TextureHandle t, float x, float y, float w, float h, Color8 tint) {
    if (auto it = impl_->textures.find(t.id); it != impl_->textures.end()) {
        const Texture2D& tex = it->second;
        DrawTexturePro(tex, {0, 0, static_cast<float>(tex.width), static_cast<float>(tex.height)},
                       {x, y, w, h}, {0, 0}, 0.0f, to_rl(tint));
    } else if (auto rt = impl_->targets.find(t.id); rt != impl_->targets.end()) {
        const Texture2D& tex = rt->second.texture;
        rlDrawRenderBatchActive();
        rlDisableColorBlend();
        DrawTexturePro(tex, {0, 0, static_cast<float>(tex.width), -static_cast<float>(tex.height)},
                       {x, y, w, h}, {0, 0}, 0.0f, to_rl(tint));
        rlDrawRenderBatchActive();
        rlEnableColorBlend();
    }
}

void Video::set_render_state(const RenderState& rs) { impl_->rs = rs; }
const RenderState& Video::render_state() const { return impl_->rs; }

MeshHandle Video::create_mesh(const MeshVertex* v, size_t nv, const uint32_t* idx, size_t ni) {
    // raylib meshes use 16-bit indices: split the triangle list into chunks of <= 65535 unique vertices.
    std::vector<Mesh> parts;
    std::vector<uint32_t> remap(nv, 0xFFFFFFFFu);
    std::vector<uint32_t> used;
    std::vector<unsigned short> tri;
    auto flush = [&]() {
        if (tri.empty()) return;
        Mesh m{};
        m.vertexCount = static_cast<int>(used.size());
        m.triangleCount = static_cast<int>(tri.size() / 3);
        m.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned>(used.size() * 3 * sizeof(float))));
        m.texcoords = static_cast<float*>(MemAlloc(static_cast<unsigned>(used.size() * 2 * sizeof(float))));
        m.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned>(used.size() * 4)));
        m.indices = static_cast<unsigned short*>(MemAlloc(static_cast<unsigned>(tri.size() * sizeof(unsigned short))));
        for (size_t i = 0; i < used.size(); ++i) {
            const MeshVertex& s = v[used[i]];
            m.vertices[i * 3 + 0] = s.x; m.vertices[i * 3 + 1] = s.y; m.vertices[i * 3 + 2] = s.z;
            m.texcoords[i * 2 + 0] = s.u; m.texcoords[i * 2 + 1] = s.v;
            m.colors[i * 4 + 0] = s.r; m.colors[i * 4 + 1] = s.g; m.colors[i * 4 + 2] = s.b; m.colors[i * 4 + 3] = s.a;
        }
        std::memcpy(m.indices, tri.data(), tri.size() * sizeof(unsigned short));
        UploadMesh(&m, false);
        parts.push_back(m);
        for (uint32_t u : used) remap[u] = 0xFFFFFFFFu;
        used.clear();
        tri.clear();
    };
    for (size_t i = 0; i + 2 < ni; i += 3) {
        if (used.size() + 3 > 65535) flush();
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t src = idx[i + k];
            if (src >= nv) continue;
            if (remap[src] == 0xFFFFFFFFu) {
                remap[src] = static_cast<uint32_t>(used.size());
                used.push_back(src);
            }
            tri.push_back(static_cast<unsigned short>(remap[src]));
        }
    }
    flush();
    const uint32_t id = impl_->next_id++;
    impl_->meshes[id] = std::move(parts);
    return {id};
}

void Video::destroy_mesh(MeshHandle h) {
    if (auto it = impl_->meshes.find(h.id); it != impl_->meshes.end()) {
        for (auto& m : it->second) UnloadMesh(m);
        impl_->meshes.erase(it);
    }
}

bool Video::save_screenshot(const char* path) {
    Image img = LoadImageFromScreen();
    // High-DPI / hidden windows can give a larger framebuffer than the logical window: keep the drawn part.
    if (img.width > GetScreenWidth() && img.height > GetScreenHeight()) {
        ImageCrop(&img, Rectangle{0, static_cast<float>(img.height - GetScreenHeight()),
                                  static_cast<float>(GetScreenWidth()), static_cast<float>(GetScreenHeight())});
    }
    const bool ok = ExportImage(img, path);
    UnloadImage(img);
    return ok;
}

void Video::begin_3d(const Camera3& c) {
    Camera3D cam{};
    cam.position = {c.pos[0], c.pos[1], c.pos[2]};
    cam.target = {c.target[0], c.target[1], c.target[2]};
    cam.up = {0.0f, 1.0f, 0.0f};
    cam.fovy = c.fov_deg;
    cam.projection = CAMERA_PERSPECTIVE;
    rlSetClipPlanes(c.near_plane, c.far_plane);
    BeginMode3D(cam);
    rlDisableBackfaceCulling(); // the GS draws both sides; strips alternate winding
}

void Video::end_3d() {
    EndMode3D();
    rlEnableBackfaceCulling();
    rlSetClipPlanes(0.01, 1000.0);
}

void Video::draw_mesh(MeshHandle h, TextureHandle tex, const float* offset) {
    auto it = impl_->meshes.find(h.id);
    if (it == impl_->meshes.end()) return;
    const RenderState& rs = impl_->rs;
    Texture2D t{};
    if (auto ti = impl_->textures.find(tex.id); ti != impl_->textures.end()) {
        t = ti->second;
    } else {
        t.id = rlGetTextureIdDefault();
        t.width = t.height = 1;
        t.mipmaps = 1;
        t.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    }
    impl_->mat.maps[MATERIAL_MAP_DIFFUSE].texture = t;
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
    switch (rs.blend) {
        case BlendMode::Opaque:   break;
        case BlendMode::Alpha:    BeginBlendMode(BLEND_ALPHA); break;
        case BlendMode::Additive: BeginBlendMode(BLEND_ADDITIVE); break;
        case BlendMode::Multiply: BeginBlendMode(BLEND_MULTIPLIED); break;
    }
    Matrix xf{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    if (offset) { xf.m12 = offset[0]; xf.m13 = offset[1]; xf.m14 = offset[2]; }
    if (!rs.depth_write) rlDisableDepthMask();
    if (!rs.depth_test) rlDisableDepthTest();
    for (const Mesh& m : it->second) DrawMesh(m, impl_->mat, xf);
    if (!rs.depth_test) rlEnableDepthTest();
    if (!rs.depth_write) rlEnableDepthMask();
    if (rs.blend != BlendMode::Opaque) EndBlendMode();
}

void Video::draw_debug_cube(float angle_rad) {
    const float a = angle_rad;
    Camera3D cam = impl_->cam;
    cam.position = {4.5f * std::sin(a * 0.5f), 3.0f, 4.5f * std::cos(a * 0.5f)};
    const RenderState& rs = impl_->rs;
    BeginMode3D(cam);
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
    DrawGrid(10, 1.0f);
    DrawCube({0, 0.5f, 0}, 1, 1, 1, ::Color{230, 90, 40, 255});
    DrawCubeWires({0, 0.5f, 0}, 1, 1, 1, ::Color{255, 255, 255, 255});
    EndShaderMode();
    if (rs.blend != BlendMode::Opaque) EndBlendMode();
    EndMode3D();
}

uint32_t Video::width() const { return impl_->w; }
uint32_t Video::height() const { return impl_->h; }

} // namespace rr::platform
