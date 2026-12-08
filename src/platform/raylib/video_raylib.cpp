// Raylib is only allowed inside src/platform/raylib/ (see docs/MIGRATION_PLAN.md 2.2).
#include <cstdlib>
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
const char* kGs2dVs = R"(#version 330
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexSTQ;
layout(location = 2) in vec4 vertexColor;
uniform mat4 mvp;
out vec3 fragSTQ;
out vec4 fragColor;
void main() {
    fragSTQ = vertexSTQ;
    fragColor = vertexColor;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";
const char* kGs2dFs = R"(#version 330
in vec3 fragSTQ;
in vec4 fragColor;
uniform sampler2D texture0;
uniform int alphaMode;    // rr::platform::AlphaTest
uniform float alphaRef;   // GS units: AREF / 128
uniform int alphaInvert;  // 1: keep the pixels that fail (GS AFAIL pass)
out vec4 finalColor;
void main() {
    vec2 uv = (abs(fragSTQ.z) > 1e-12) ? (fragSTQ.xy / fragSTQ.z) : fragSTQ.xy;
    vec4 c = texture(texture0, uv) * fragColor;
    if (alphaMode != 0) {
        // GS alpha test: compare the fragment alpha in GS steps (0x80 == 1.0) against AREF
        float a = floor(c.a * 128.0 + 0.5) / 128.0;
        bool pass = true;
        if (alphaMode == 1) pass = a > alphaRef;
        else if (alphaMode == 2) pass = a >= alphaRef;
        else if (alphaMode == 3) pass = a < alphaRef;
        else if (alphaMode == 4) pass = a != alphaRef;
        else if (alphaMode == 5) pass = false;
        else if (alphaMode == 6) pass = a <= alphaRef;
        else if (alphaMode == 7) pass = a == alphaRef;
        if (pass == (alphaInvert != 0)) discard;
    }
    finalColor = c;
}
)";

Matrix mat_mul(Matrix left, Matrix right) {
    Matrix r{};
    r.m0  = left.m0*right.m0  + left.m1*right.m4  + left.m2*right.m8   + left.m3*right.m12;
    r.m1  = left.m0*right.m1  + left.m1*right.m5  + left.m2*right.m9   + left.m3*right.m13;
    r.m2  = left.m0*right.m2  + left.m1*right.m6  + left.m2*right.m10  + left.m3*right.m14;
    r.m3  = left.m0*right.m3  + left.m1*right.m7  + left.m2*right.m11  + left.m3*right.m15;
    r.m4  = left.m4*right.m0  + left.m5*right.m4  + left.m6*right.m8   + left.m7*right.m12;
    r.m5  = left.m4*right.m1  + left.m5*right.m5  + left.m6*right.m9   + left.m7*right.m13;
    r.m6  = left.m4*right.m2  + left.m5*right.m6  + left.m6*right.m10  + left.m7*right.m14;
    r.m7  = left.m4*right.m3  + left.m5*right.m7  + left.m6*right.m11  + left.m7*right.m15;
    r.m8  = left.m8*right.m0  + left.m9*right.m4  + left.m10*right.m8  + left.m11*right.m12;
    r.m9  = left.m8*right.m1  + left.m9*right.m5  + left.m10*right.m9  + left.m11*right.m13;
    r.m10 = left.m8*right.m2  + left.m9*right.m6  + left.m10*right.m10 + left.m11*right.m14;
    r.m11 = left.m8*right.m3  + left.m9*right.m7  + left.m10*right.m11 + left.m11*right.m15;
    r.m12 = left.m12*right.m0 + left.m13*right.m4 + left.m14*right.m8  + left.m15*right.m12;
    r.m13 = left.m12*right.m1 + left.m13*right.m5 + left.m14*right.m9  + left.m15*right.m13;
    r.m14 = left.m12*right.m2 + left.m13*right.m6 + left.m14*right.m10 + left.m15*right.m14;
    r.m15 = left.m12*right.m3 + left.m13*right.m7 + left.m14*right.m11 + left.m15*right.m15;
    return r;
}
} // namespace

struct Video::Impl {
    RenderState rs;
    Shader base{};
    Shader gs2d{};
    int loc_gs2d_mvp = -1, loc_gs2d_tex = -1, loc_gs2d_amode = -1, loc_gs2d_aref = -1, loc_gs2d_ainv = -1;
    unsigned int gs2d_vao = 0, gs2d_vbo = 0;
    size_t gs2d_vbo_cap = 0;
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
    impl_->gs2d = LoadShaderFromMemory(kGs2dVs, kGs2dFs);
    impl_->loc_gs2d_mvp = GetShaderLocation(impl_->gs2d, "mvp");
    impl_->loc_gs2d_tex = GetShaderLocation(impl_->gs2d, "texture0");
    impl_->loc_gs2d_amode = GetShaderLocation(impl_->gs2d, "alphaMode");
    impl_->loc_gs2d_aref = GetShaderLocation(impl_->gs2d, "alphaRef");
    impl_->loc_gs2d_ainv = GetShaderLocation(impl_->gs2d, "alphaInvert");
    impl_->gs2d_vao = rlLoadVertexArray();
    impl_->gs2d_vbo_cap = 65536;
    rlEnableVertexArray(impl_->gs2d_vao);
    impl_->gs2d_vbo = rlLoadVertexBuffer(nullptr, static_cast<int>(impl_->gs2d_vbo_cap * sizeof(Vertex2D)), true);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, sizeof(Vertex2D), 0);
    rlEnableVertexAttribute(0);
    rlSetVertexAttribute(1, 3, RL_FLOAT, false, sizeof(Vertex2D), 12);
    rlEnableVertexAttribute(1);
    rlSetVertexAttribute(2, 4, RL_UNSIGNED_BYTE, true, sizeof(Vertex2D), 24);
    rlEnableVertexAttribute(2);
    rlDisableVertexArray();
    rlDisableVertexBuffer();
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
    UnloadShader(impl_->gs2d);
    if (impl_->gs2d_vbo) rlUnloadVertexBuffer(impl_->gs2d_vbo);
    if (impl_->gs2d_vao) rlUnloadVertexArray(impl_->gs2d_vao);
    impl_->gs2d_vbo = 0;
    impl_->gs2d_vao = 0;
    impl_->gs2d_vbo_cap = 0;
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
    if (!std::getenv("RR_NO_MIPS")) { GenTextureMipmaps(&t); SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR); }
    else SetTextureFilter(t, TEXTURE_FILTER_BILINEAR); // GS TEX1.MMAG/MMIN=linear (what the game programs; PCSX2 honours it)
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
    SetTextureWrap(impl_->targets[id].texture, TEXTURE_WRAP_CLAMP);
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
            rlTextureParameters(rl_tex_id, RL_TEXTURE_WRAP_S, impl_->rs.tex_clamp_s ? RL_TEXTURE_WRAP_CLAMP : RL_TEXTURE_WRAP_REPEAT);
            rlTextureParameters(rl_tex_id, RL_TEXTURE_WRAP_T, impl_->rs.tex_clamp_t ? RL_TEXTURE_WRAP_CLAMP : RL_TEXTURE_WRAP_REPEAT);
        } else if (auto rt = impl_->targets.find(tex.id); rt != impl_->targets.end()) {
            rl_tex_id = rt->second.texture.id;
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
        case BlendMode::Subtract: rlEnableColorBlend(); rlSetBlendFactors(RL_ONE, RL_ONE, RL_FUNC_REVERSE_SUBTRACT); BeginBlendMode(BLEND_CUSTOM); break;
    }
    rlDisableBackfaceCulling();
    if (rs.scissor) BeginScissorMode(rs.scissor_x, rs.scissor_y, rs.scissor_w, rs.scissor_h);
    if (n > impl_->gs2d_vbo_cap) {
        while (impl_->gs2d_vbo_cap < n) impl_->gs2d_vbo_cap *= 2;
        if (impl_->gs2d_vbo) rlUnloadVertexBuffer(impl_->gs2d_vbo);
        rlEnableVertexArray(impl_->gs2d_vao);
        impl_->gs2d_vbo = rlLoadVertexBuffer(nullptr, static_cast<int>(impl_->gs2d_vbo_cap * sizeof(Vertex2D)), true);
        rlSetVertexAttribute(0, 3, RL_FLOAT, false, sizeof(Vertex2D), 0);
        rlEnableVertexAttribute(0);
        rlSetVertexAttribute(1, 3, RL_FLOAT, false, sizeof(Vertex2D), 12);
        rlEnableVertexAttribute(1);
        rlSetVertexAttribute(2, 4, RL_UNSIGNED_BYTE, true, sizeof(Vertex2D), 24);
        rlEnableVertexAttribute(2);
        rlDisableVertexArray();
        rlDisableVertexBuffer();
    }
    rlUpdateVertexBuffer(impl_->gs2d_vbo, verts, static_cast<int>(n * sizeof(Vertex2D)), 0);
    rlEnableShader(impl_->gs2d.id);
    const Matrix mvp = mat_mul(rlGetMatrixModelview(), rlGetMatrixProjection());
    rlSetUniformMatrix(impl_->loc_gs2d_mvp, mvp);
    const int tex_slot = 0;
    rlSetUniform(impl_->loc_gs2d_tex, &tex_slot, RL_SHADER_UNIFORM_INT, 1);
    const int amode = static_cast<int>(rs.alpha_test);
    const int ainv = rs.alpha_test_invert ? 1 : 0;
    rlSetUniform(impl_->loc_gs2d_amode, &amode, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(impl_->loc_gs2d_aref, &rs.alpha_ref, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(impl_->loc_gs2d_ainv, &ainv, RL_SHADER_UNIFORM_INT, 1);
    if (!rs.color_write) rlColorMask(false, false, false, false);
    rlActiveTextureSlot(0);
    rlEnableTexture(rl_tex_id != 0 ? rl_tex_id : rlGetTextureIdDefault());
    rlEnableVertexArray(impl_->gs2d_vao);
    rlDrawVertexArray(0, static_cast<int>(n));
    rlDisableVertexArray();
    rlDisableVertexBuffer();
    rlDisableTexture();
    rlEnableShader(rlGetShaderIdDefault());
    if (!rs.color_write) rlColorMask(true, true, true, true);
    if (rs.scissor) EndScissorMode();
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
        case BlendMode::Subtract: rlSetBlendFactors(RL_ONE, RL_ONE, RL_FUNC_REVERSE_SUBTRACT); BeginBlendMode(BLEND_CUSTOM); break;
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
        case BlendMode::Subtract: rlSetBlendFactors(RL_ONE, RL_ONE, RL_FUNC_REVERSE_SUBTRACT); BeginBlendMode(BLEND_CUSTOM); break;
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
