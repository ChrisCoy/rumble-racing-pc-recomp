# Native PC Migration Plan — *Rumble Racing* (`SLUS_201.74`)

This document presents a technical analysis of the PS2 decompilation in `ps2-decomp/` and defines the complete migration plan for a **portable native port** (PC first, designed for **Web/WASM** and **Multiplayer**), using **Raylib** (initial graphics/windowing/input), **miniaudio** (audio), and **FFmpeg** (video/FMV) isolated behind a **platform adaptation layer (RHI / Platform Layer)** so any backend API can be swapped in the future without touching game or engine logic.

---

## 1. Analysis of the PS2 Decompilation (`ps2-decomp/`)

### 1.1 Codebase Inventory

The decompilation contains **2,172 verified C functions** (~125,009 lines), organized into three clean layers:

| Layer (`ps2-decomp/src/`) | Files | Lines | `__asm__` | `GP*()` | `D_*` Globals | Destination in Native Port |
|---|---:|---:|---:|---:|---:|---|
| **`sdk/`** (`libc`, `libm`, `libgraph`, `libcdvd`, `libpad`, `libmc`, `libsif`, `libkernel`, `libipu`, `libmpeg`, `libdeci2`, `libgcc`, `crt0`) | 543 | 22,955 | 712 | 0 | 2,653 | **Discard / Replace** with C/C++ stdlib + `src/platform/` |
| **`engine/`** (`graphics`, `audio`, `resource`, `stream`, `video`, `core`, `math`, `platform`) | 857 | 41,967 | 175 | 326 | 3,433 | **Hybrid:** replace hardware boundaries (GS/VU1/DMA/IOP/CDVD/PAD) and port high-level systems (assets, scene, FX, text, 3D audio) |
| **`game/`** (`physics`, `car`, `track`, `ai`, `actor`, `camera`, `race`, `hud`, `frontend`, `ui`, `script`, `replay`, `main`) | 772 | 60,087 | 424 | 1,024 | 4,329 | **Port Natively** to modern C/C++ (64-bit / WASM) |
| **Total** | **2,172** | **125,009** | **1,311** | **1,350** | **10,415** | **~80–90k effective lines to port/adapt** |

### 1.2 Key Architectural Findings

1. **Clean Main Loop (`src/game/main/`):**
   - `game_main` calls `engine_init()` → `game_main_loop()` → `engine_shutdown()`.
   - `game_main_loop()` cleanly alternates between **Frontend** (`game_run_frontend_mode`) and **Race** (`game_run_race_mode`).
   - Inside `game_run_race_mode()`, each frame follows a well-structured pipeline:
     `res_dispatch_chunks` → `race_select_frame_buffers` → `race_update_timing_and_pause` → `race_sim_update_frame` → `race_render_frame` → `race_present_and_profile_frame` → `race_check_pause_and_finish`.
   - This makes it straightforward to decouple **fixed-timestep simulation (60 Hz)** from **rendering (variable refresh / VSync)**.

2. **Inline Assembly (`__asm__`) Is Much Smaller Than It Looks:**
   - Most of the 424 `__asm__` occurrences in `src/game/` are merely GCC register-pinning hints (`register u32 rs0 __asm__("$16")`, `__asm__ volatile("")`) used to match the original Metrowerks register allocation. In the native port, **all of these are removed**.
   - The actual VU0 math operations (`ps2_vadd4`, `ps2_vmul_mat3x4_v4`, `ps2_vmul_mat4x4`, `ps2_vinv_mat4x4`, `ps2_vcross_norm`, `ps2_rsqrt_div_rz`) are already implemented in **pure C** inside `ps2-decomp/include/ps2types.h`.

3. **4CC Chunk-Based Asset Pipeline (`include/engine/resource/res.h`):**
   - The retail disc contains 71 files (`.LSC` = 30, `.TRK` = 16, `.AV` = 7, `.AV2` = 2, `.FLM` = 4, `.PS2` = 1, `.IRX` = 8, `.IMG` = 1, etc.).
   - Almost all content is loaded through `res_dispatch_chunks`, which dispatches **32 4CC chunk types**:
     - **3D Models:** `'o3d '`, `'o3da'`, `'obf '` (node/material tree), `'gmd '`, `'ExpF'` (vertex draw packets).
     - **Textures:** `'txf '`, `'txf2'` (`TexBank` banks with mipmaps and CLUT palettes), `'Gimg'`, `'Cimg'`, `'Timg'`, `'Limg'`, `'Bimg'`, `'Mask'`, `'RleD'`.
     - **Audio:** `'Cvkh'`, `'Cvkb'`, `'Cshd'`, `'Ceng'` (ADPCM/VAG sound banks and engine profiles).
     - **Gameplay / Track / Actors:** `'Ctos'`, `'Cfun'`, `'Csac'`, `'Cact'`, `'Cctr'`, `'CarI'`, `'Cnet'`, `'sfn '`, `'RPNS'`, `'RLst'`.

4. **PS2 Graphics Pipeline (`gs_ot.h`, `render.h`, `scene.h`, `o3d.h`, `obf.h`, `text.h`):**
   - **Scene (`SceneMgr`):** supports up to **2 viewports** (`SCENE_MAX_VIEWS = 2` — used for both **2P split-screen** and the **rear-view mirror camera** `race_create_mirror_cam`), up to 300 draw items per view, and 3 dynamic LOD distances.
   - **Ordering Table (`GsOtMgr`):** 4 layers per frame with 1,023 depth bins (`GS_OT_BINS = 0x3FF`) built as VIF1/GS DMA lists. On PC, this is replaced by a hardware **Z-buffer** (opaque geometry) + sorted transparent draw queue (alpha/additive/HUD).
   - **Textures (`tex_bank_load.c`):** use PS2 indexed formats (`PSMT4`, `PSMT8`, `PSMT4HL`, `PSMT4HH` for fonts, `PSMCT32`) with CLUT palettes and mipmaps.
   - **Text (`TextManager`):** 10 bitmap font slots supporting alignment, word wrapping, horizontal/vertical gradients (up to 6 stops), and drop shadows.
   - **VU1 (`gVu1_code`):** performs vertex transformation, lighting, and car/track surface effects — to be translated directly into **GLSL shaders**.

5. **Audio Pipeline (`audio_3d.h`, `audio_iop.h`, `AUDIO.IRX`):**
   - Manages a **64-channel 3D looping pool** (`AUDIO_3D_MAX_CHANNELS = 64`), 5 volume buses (`ch1..ch5`), car engine RPM pitch slots, and streamed music (`.AV`/`.AV2`).
   - On PS2, the EE sends commands via an 8-slot SIF queue (`AudioIopJob`) to the IOP module `AUDIO.IRX` driving SPU2 hardware (4-bit ADPCM / VAG). On PC, the SIF/IOP bridge is replaced by a **native software mixer**.

---

## 2. Library Selection & Adaptation Architecture

### 2.1 Recommended Stack

| Subsystem | Recommended Library (Backend #1) | Why? | Future Drop-In Alternative |
|---|---|---|---|
| **Graphics + Windowing** | **Raylib** (using `rlgl` + custom shaders + `RenderTexture2D`) | Extremely lightweight (pure C), builds cleanly with CMake/Ninja, first-class **Windows/Linux/macOS and Emscripten (WebGL 2)** support, fast bring-up without Vulkan/DX12 boilerplate. `rlgl` exposes low-level VBOs, blend modes, scissor, depth, and shaders. | **SDL3 + sokol_gfx** or **SDL3 + WebGPU (`wgpu-native`/Dawn)** for DX12/Vulkan/Metal/WebGPU |
| **Audio** | **`miniaudio`** (header-only, used directly — **independent of Raylib**) | Single header file, low latency, built-in WASAPI/CoreAudio/ALSA/WebAudio backends. Using a 48 kHz stereo PCM callback decouples audio from Raylib: swapping the graphics API later **does not affect audio**. | **SDL3 Audio** or **PortAudio** |
| **Input** | **Raylib Input** (initial phase) → **SDL3 Gamepad** (optional later) | Raylib handles keyboard and basic gamepads out of the box. *Note:* Raylib/GLFW does not natively expose controller rumble (DualShock 2 actuators in `pad.h`). Since input lives behind `input.h`, we can swap only the input backend to SDL3/XInput later without touching game code. | **SDL3 Gamepad/Haptics** (full DualSense, Xbox, Steam Deck + rumble support) |
| **Video / FMV (`.FLM` / `.LSC`)** | **FFmpeg (`libavcodec` + `libswscale`)** | Simplest, most reliable path to decode MPEG-2 in the 4 `.FLM` files (stripping the `0x40`-byte EA `2GPM` chunk headers and feeding the MPEG-2 bitstream directly to `avcodec`) and convert YUV→RGBA8 for upload via `TextureHandle`. Can also decode MPEG-2/IPU intra frames from `.LSC` files (or use a small IPU helper). | On Web/WASM: **WebCodecs** or HTML `<video>` behind the same `rr::platform::MediaDecoder` interface |
| **Math** | **Pure C/C++ (`src/engine/math/`)** compatible with `ps2types.h` | Preserves exact column-major vector/matrix semantics and enables bit-exact validation against `ps2tr/` and `PCSX2`. | SIMD (SSE2 / NEON / WASM SIMD) behind the same API |

### 2.2 Raylib Guardrails (Preventing API Coupling)

Raylib accelerates bring-up significantly as long as we enforce **4 strict rules**:

1. **Strict Boundary Rule:** `raylib.h` and `rlgl.h` must **NEVER** be included in `src/game/`, `src/engine/`, or `include/rr/`. They exist solely inside `src/platform/raylib/`.
2. **Do not rely on Raylib's high-level `Model` for everything:** `O3D`/`ExpF` geometry, particles, trails, decals, shadows, and HUD require fine-grained control over blending, depth writes, vertex colors, and dynamic buffers. Inside `video_raylib.cpp`, use **`rlgl` + `Mesh`/`Shader`/`RenderTexture2D`**, exposing only opaque handles through the platform interface.
3. **Custom Shaders for PS2 Fidelity (GLSL 330 desktop / GLSL 300 es Web):**
   - **PS2 vertex color scaling:** on the GS, `128` equals `1.0` (and `255` equals `~2.0`, overbright). The shader scales `vertexColor.rgb * 2.0` (or uses a uniform multiplier) to match original brightness.
   - **GS Blend Modes (`ALPHA_1`):** explicit support for *Opaque*, *Alpha Blend*, *Additive* (boost, fire, sparks, headlights), and *Subtractive* (projected shadows).
   - **Alpha Test (`TEST_1`) and Fog:** replicated directly in the fragment shader.
4. **Render Targets (`RenderTexture2D`) from Day 1:** required for the **rear-view mirror** (`race_create_mirror_cam`) and screen fades/transitions.

### 2.3 Adaptation Layer Architecture (`include/rr/platform/`)

```text
+-------------------------------------------------------------------------+
|  src/main.cpp            — Portable Entrypoint (PC / Emscripten)        |
+-------------------------------------------------------------------------+
|  src/game/               — Physics, Cars, Tracks, AI, Actors, Camera,   |
|                            Race Loop, HUD, Frontend, Replay, Scripts    |
+-------------------------------------------------------------------------+
|  src/engine/             — 4CC Chunks, O3D/OBF/TRK, TXF->RGBA8, Scene,  |
|                            Text, FX/Particles, 3D Mixer + VAG ADPCM     |
+-------------------------------------------------------------------------+
|  include/rr/platform/    — PORTABLE CONTRACT (zero third-party types)   |
|    • video.h  (RHI: TextureHandle, MeshHandle, RenderTargetHandle,      |
|                ShaderHandle, BlendMode, Passes, DrawMesh, DrawDynamic)  |
|    • audio.h  (48 kHz stereo PCM callback)                              |
|    • input.h  (Abstract ControllerState + rumble + network-ready)       |
|    • fs.h     (PS2 paths -> BYOD disc dir / Virtual FS + Save Data)     |
|    • media.h  (Video/FMV decoder -> RGBA8 frames)                       |
|    • time.h   (Monotonic clock + 60 Hz fixed-timestep helper)           |
+-------------------------------------------------------------------------+
|  src/platform/           — SWAPPABLE BACKENDS                           |
|    • raylib/    (video_raylib.cpp, input_raylib.cpp)   [Backend #1]     |
|    • miniaudio/ (audio_miniaudio.cpp)                  [Independent]    |
|    • ffmpeg/    (media_ffmpeg.cpp)                     [Independent]    |
|    • common/    (fs_native.cpp, time_native.cpp)                        |
|    • (future)   sdl_sokol/ or sdl_wgpu/                [Backend #2]     |
+-------------------------------------------------------------------------+
```

#### Graphics Interface Sketch (`include/rr/platform/video.h`)

The RHI should be based on **opaque handles** and **explicit render state**, straightforward to implement on Raylib today and on `sokol_gfx`/WebGPU/SDL3 tomorrow:

- **Handles:** `TextureHandle`, `MeshHandle`, `RenderTargetHandle`, `ShaderHandle` (`uint32_t` wrappers).
- **Resources:**
  - `create_texture(w, h, rgba8_data, mipmaps, wrap_u, wrap_v, filter)` / `update_texture(...)` / `destroy_texture(...)`
  - `create_mesh(vertices, v_count, indices, i_count)` / `destroy_mesh(...)`
  - `create_render_target(w, h, has_depth)` / `destroy_render_target(...)`
- **Frame Commands:**
  - `begin_frame()` / `end_frame()` / `should_close()`
  - `begin_pass(RenderTargetHandle target, Viewport vp, ClearFlags clear, Color4 clear_color)` / `end_pass()`
  - `set_camera(const Mat4& view, const Mat4& proj)`
  - `set_render_state(BlendMode, DepthMode, CullMode, FogParams)`
  - `draw_mesh(MeshHandle, const Mat4& model, const MaterialParams&)`
  - `draw_dynamic_3d(const Vertex3D*, count, PrimType, const MaterialParams&)` *(particles, trails, decals, shadows)*
  - `draw_quad_2d(Rect dst, Rect uv, TextureHandle, Color4 corners[4], BlendMode)` *(HUD, menus, gradient text, splash/FMV)*

---

## 3. The 5 Core Technical Challenges

| # | Challenge in `ps2-decomp/` | Native Port Solution |
|---|---|---|
| **1** | **32-bit pointers & `_Static_assert(sizeof(void*) == 4)`** in structs such as `Actor`, `O3dPart`, `ObfNode`, `ResNode`, `SceneView` | **Hybrid strategy (Strangler Fig):** in **engine/assets** (`txf`, `obf`, `o3d`, `SceneMgr`, `AudioEngine`), start 100% native 64-bit with `BinaryReader` from Day 1. In the **`src/game/` core** (~60k lines), initially use a **transition layer (`rr_compat.h` + contiguous 32–64 MB arena)** with `uint32_t` relative offsets and a callback ID table, getting the game playable fast and refactoring module by module live (see Section 3.1). |
| **2** | **Global `$gp` accesses (`GP32(off)`) & 7,700+ `D_XXXXXXXX` references** | During transition, `GP32(off)` and `D_XXXXXXXX` map to offsets inside a contiguous globals block in the native arena (**zero hardcoded EE RAM addresses**, works on x64 and WASM). Gradually migrate them into explicit context structs (`GameContext`, `RaceContext`, `SceneMgr`, `TextManager`, `AudioEngine`). |
| **3** | **GIF/VIF/DMA packets (`GsOtMgr`, `O3dPacket`, `RenderState`)** | Intercept at **asset load time** (`txf_load`, `obf_load_tree`, `o3d_parse_chunks`) and **scene submission** (`race_render_frame`). Convert `O3dPacket` streams into `MeshHandle` at load time; replace `GsOtMgr` with a hardware Z-buffer + sorted transparent queue. |
| **4** | **VU1 Microcode (`gVu1_code`)** | Inspect `gVu1_code` via the **`ghydra`** MCP to document exact transformation, directional/ambient lighting, and car reflection/env-map math, then implement directly in GLSL shaders. |
| **5** | **IOP Audio (`AUDIO.IRX`) + SPU2 ADPCM (VAG) + `.AV`/`.AV2`** | Replace `audio_iop_*` with a native software mixer over `miniaudio`. Implement the standard PS2 SPU2 4-bit ADPCM decoder (16-byte blocks → 28 PCM samples, ~60 lines of C). Inspect `AUDIO.IRX` via **`ghydra`** MCP to verify RPC opcodes for engine RPM pitch and music streaming. |

### 3.1 Transition Layer for `src/game/` (*Strangler Fig* Pattern)

To avoid weeks of blind manual refactoring across ~772 files in `src/game/` before anything runs, we use a **thin memory compatibility layer** (`include/rr/compat/rr_compat.h`) — **with zero PS2 hardware emulation**:

1. **Contiguous Native Arena (32–64 MB):**
   - Any legacy `u32` pointer in unrefactored `src/game/` code represents a **relative offset** inside a heap-allocated native arena (`g_rr_arena + off`), portable across Windows x64, Linux, macOS, and Emscripten/WASM.
   - Raw offset reads/writes (`*(u32*)(ptr + 0x2c)`) go through UB-free helpers (`rr_read_u32`, `rr_write_f32`, `rr_ptr<T>(off)`), which compilers lower to a single `mov` instruction.
   - `GP32(off)` and `D_XXXXXXXX` globals resolve to named regions inside this same contiguous block (no hardcoded PS2 addresses).
2. **Callback Table (`rr_fn_id`):**
   - Because function pointers are 8 bytes on 64-bit targets, callback fields inside legacy structs (`Actor.class_fn`, `PhysBody.step_fn`, `ResNode.handler`) store a `uint32_t` index into a static table of native function pointers.
   - **Implementation (2026-12-05): identity-mapped arena.** Instead of translating offsets, `rr_compat` reserves the EE RAM range at the *same* virtual addresses the game used (`[0x00100000, 0x02000000)`; `arena_init`, `arena_load_elf` for the retail `.data`/`.bss`). A legacy `u32` pointer, `GP32(off)` (gp = `0x001F16F0`) and `D_XXXXXXXX` are therefore valid host pointers after zero-extension, and the decomp's raw `*(u32 *)(base + off)` code compiles unchanged (54 of 72 `game/physics` files compile as-is with the generated host `ps2types.h`, see `tools/gen_host_shim.py`). Remaining work: struct headers with pointer/function-pointer fields (layout changes on 64-bit) are hand-ported or overridden, `extern D_XXXXXXXX` symbols become fixed-address accessors, callbacks go through `rr_fn_register/rr_fn_get`. Verified on Windows x64 (VirtualAlloc at `0x00100000`).
3. **Strict Boundary Discipline:**
   - `src/platform/` and the new `src/engine/` (`video`, `audio`, `input`, `media`, `txf`/`o3d`/`obf`, `SceneMgr`, `TextManager`) **start 100% native C++20** and never touch the legacy arena.
   - Once the game is running and playable, each `src/game/` subsystem is incrementally converted to clean native C++ structs and verified live against the oracle.
   - **Multiplayer / Replay Bonus:** keeping legacy simulation state inside a contiguous arena makes state snapshots and deterministic rollback straightforward from the start.

---

## 4a. Revised Roadmap (2026-12-05): Real Game Main Loop + High-Level GS Backend (supersedes M2–M5 ordering)

**Why:** M0/M1/M3 produced working decoders, a viewer and a hand-assembled `--race` scene, but the game's own main
loop never ran and every renderer (world, cars, HUD, FX, text, menus) would have to be rewritten by hand. The game
already produces its draw data (GIF/VIF1 packets, VU1 microprograms); translating that output at a high level gives
all renderers at once. See `docs/ARCHITECTURE.md`. Section 3 row 3/4 (intercept at asset load, rewrite VU1 as GLSL)
is replaced by the GS backend below; GLSL replacements become an optimization (N5).

| Phase | Goal | Done criteria |
|---|---|---|
| **N1 — Real boot** | `rr_game` (32-bit) calls the real `game_main` on the identity arena with disc files mounted; stub hits logged with counts; first fault/hang diagnosed | `engine_init` + first `game_main_loop` iterations run; a ranked stub-hit list + the first blocking point are recorded in `memory/NEXT.md` |
| **N2 — SDK boundary** | Replace what boot needs: CD/file reads (`sceCd*`/stream), `sceSif`/IOP RPC (audio no-op first), pad (`ControllerState`), vsync/timers, threads/semaphores | the game reaches its frontend loop (`game_run_frontend_mode`) without faults, frame counter advancing |
| **N3 — GS backend v1** | `src/engine/gs/`: DMA-kick hook, GIF PACKED/REGLIST/IMAGE, GS regs (PRIM, RGBAQ, ST/UV, XYZ2/3, TEX0/1, ALPHA, TEST, FRAME, ZBUF, SCISSOR, XYOFFSET), GS local memory + PSM swizzles, present on vsync | frontend/loading screens drawn by the game's own packets appear in the window (2D first) |
| **N4 — VIF1 + VU1** | VIF1 command decoder (UNPACK/STCYCL/STMASK/STROW/MSCAL/MSCNT/DIRECT/FLUSH) + native VU1 interpreter (ISA as VU0, cf. `ps2tr/vu0.py`) feeding GIF output to N3; verify microprogram outputs vs `ps2tr` | menus with 3D cars and an SE1 race render through the game's own path |
| **N5 — Playable & polish** | real pad -> race playable; FMV (FFmpeg) at the SDK video boundary; native audio (VAG/miniaudio) at the `sceSif` audio RPC; oracle-driven bug fixing; GLSL replacements for hot VU1 programs; widescreen/HD | full race start -> finish -> results from the real frontend |

Older M-phases below stay as history and as the source of reusable pieces (decoders, platform layer, viewer).

## 4. Phased Migration Roadmap (M0 – M7)

The roadmap is **vertical and incremental**: reach visual and playable milestones as early as possible while validating each subsystem against the oracle (`ps2-decomp/ps2tr/` and `PCSX2-MCP`).

> **Fast-Path to Playable:** after **M1**, we can execute **M3** before **M2** (adding a `--quick-race` flag that boots straight into `SE1.TRK`) to get a drivable car with real PS2 physics before porting all menus and FMVs.

### Phase M0 — Platform Foundation (Raylib + miniaudio + CMake)
- **Goal:** Establish a working, isolated `rr::platform` layer.
- **Deliverables:**
  - Integrate **Raylib** (via CMake `FetchContent` or `third_party/`, behind `RR_VIDEO_BACKEND=RAYLIB`) and **`miniaudio.h`** (header-only).
  - Expand `include/rr/platform/{video.h, audio.h, input.h, fs.h, media.h, time.h}` with the opaque-handle API from Section 2.3.
  - Implement `src/platform/raylib/{video_raylib.cpp, input_raylib.cpp}`, `src/platform/miniaudio/audio_miniaudio.cpp`, and `src/platform/common/{fs_native.cpp, time_native.cpp}`.
  - **Addressing adaptation layer (`include/rr/compat/rr_compat.h` + `src/compat/`):** contiguous native arena, `rr_read_*/rr_write_*/rr_ptr<T>`, `GP*()`/`D_XXXXXXXX` region mapping, `rr_fn_id` callback table, arena-backed `heap_alloc` replacement, snapshot/restore, plus unit tests. Built here so every later `src/game/` port builds on it (see Section 3.1).
  - Base GLSL 330/300es shader supporting PS2 vertex color scaling (`0..128`), alpha test, fog, and blend modes.
  - PS2 disc path normalization in `FileSystem` (`\DATA\LOCSE\SE1.TRK;1` → `<disc_dir>/DATA/LOCSE/SE1.TRK`, case-insensitive).
- **Done Criteria:** Executable opens a 1280×720 60 FPS window, renders a 3D test cube + 2D quad + `RenderTarget` preview, plays a test tone via `miniaudio`, reads keyboard/gamepad input, and verifies BYOD files via `--disc-dir`.

### Phase M1 — Asset Pipeline & 3D Track/Car Viewer *(First Visual Milestone)*
- **Goal:** Load and render real retail disc assets natively on PC.
- **Deliverables:**
  - Port the 4CC chunk dispatcher (`src/engine/resource/`) with native 64-bit types.
  - Implement native `txf` / `txf2` texture decoder (`PSMT4`, `PSMT8`, `PSMT4HL`, `PSMT4HH`, `PSMCT32` + deswizzle + CLUT → RGBA8 + mipmaps).
  - Port `obf `, `o3d `, `o3da` geometry parsers and `.TRK` track loader (`SE1.TRK`).
  - Add a `--viewer <file>` debug mode with a free-fly camera to inspect any car or track.
- **Done Criteria:** Render a car and the `SE1.TRK` track with accurate textures, transparency, and UVs natively in Raylib.

### Phase M2 — Boot, `.FLM`/`.LSC` Media (FFmpeg), Text/Fonts & Frontend Menus
- **Goal:** Bring up the complete boot-to-menu flow.
- **Deliverables:**
  - Implement `src/platform/ffmpeg/media_ffmpeg.cpp` (using `libavcodec` + `libswscale`) to play `.FLM` FMVs (stripping the `0x40`-byte EA `2GPM` header and decoding MPEG-2 → `TextureHandle`) and decode `.LSC` screens (`MC_STATE.LSC`, `SPLASH1.LSC`, menu backgrounds).
  - Port `engine/graphics/text` (bitmap fonts, alignment, wrap, gradients, drop shadow) over `draw_quad_2d`.
  - Port `game/frontend/` (70 funcs) and `game/ui/` (48 funcs).
  - Replace `memcard/` with native local saves (`save.json` / binary in user data directory).
- **Done Criteria:** Game boots, plays `.FLM` FMVs and `.LSC` screens via FFmpeg, enters the main menu, allows selecting cars/tracks, and persists save data locally.

### Phase M3 — Physics, Track Collision, Drivable Car & Camera *(First Playable Milestone)*
- **Goal:** Drive a car on track with authentic PS2 physics.
- **Deliverables:**
  - Port `engine/math/` (preserving `ps2types.h`-compatible helpers and fixed 60 Hz step).
  - Port `game/physics/` (72 funcs), `game/track/` (40 funcs — `track_query_ground`, curves, sectors), `game/car/` (83 funcs), and `game/camera/` (101 funcs), on top of the `rr_compat.h` layer built in M0 (copy decomp code with minimal edits, refactor later).
  - Wire `ControllerState` (`input.h`) to player car controls.
- **Oracle Validation:**
  - Compare trajectories, suspension, acceleration, drift, and stunts against `ps2-decomp/ps2tr/` (`difftest.py`) and `PCSX2-MCP` using `ps2-decomp/mods/debug_sandbox/`.
- **Done Criteria:** Drive a car on `SE1.TRK` with physics, camera, and collisions validated against PS2 ground truth.

### Phase M4 — Race Loop, AI, Actors, Power-Ups, HUD & Split-Screen
- **Goal:** Full playable race from start grid to finish line.
- **Deliverables:**
  - Port `game/race/` (40 funcs), `game/ai/` (29 funcs), `game/actor/` (98 funcs), `game/script/` (10 funcs), and `game/replay/` (5 funcs).
  - Port `game/hud/` (158 funcs) + `minimap/` (11 funcs).
  - Enable multi-viewport rendering (`SceneMgr`): **rear-view mirror** via `RenderTargetHandle` and **2P split-screen**.
- **Done Criteria:** Complete playable race with AI opponents, power-ups, shortcuts, stunts, HUD, minimap, replay, and results screen.

### Phase M5 — Visual Effects (FX, Particles, Trails, Decals, Shadows) & VU1 Shaders
- **Goal:** Visual parity with PS2 (plus optional modern enhancements like 16:9 widescreen and HD/4K rendering).
- **Deliverables:**
  - Port `engine/graphics/fx/{effects, emitter, particles, trails}` (195 funcs), `decal/` (30 funcs), `shadow/` (25 funcs), and `prim/` (12 funcs).
  - Inspect `gVu1_code` via `ghydra` MCP to accurately replicate track lighting, metallic car reflections, fog, and weather (`fx_weather_start`).
  - Native support for modern resolutions (1080p/1440p/4K), 16:9 aspect ratio (proper FOV/HUD scaling), and optional render interpolation for 120+ Hz displays.

### Phase M6 — Full Native Audio (64-Channel 3D Mixer, Engine SFX, Streamed Music)
- **Goal:** Complete audio without `AUDIO.IRX` or SPU2 hardware emulation.
- **Deliverables:**
  - Implement PS2 SPU2 ADPCM (VAG) decoder and loaders for `'Cvkh'` / `'Cvkb'` / `'Cshd'` / `'Ceng'` banks.
  - Implement a 64-channel 3D mixer (`AUDIO_3D_MAX_CHANNELS`) with distance attenuation, stereo panning, and real-time RPM pitch shifting inside the `miniaudio` callback.
  - Port `engine/audio/` (101 funcs) and `engine/stream/` (42 funcs) for `.AV`/`.AV2` music streaming.
  - Inspect `AUDIO.IRX` via `ghydra` MCP to verify exact volume curves, pitch tables, and looping behavior.

### Phase M7 — Web/WASM (Emscripten), Multiplayer & Alternative Backends
- **Goal:** Realize the full benefits of the decoupled architecture.
- **Deliverables:**
  - **Web/WASM:** Add Emscripten CMake toolchain (Raylib WebGL 2 + `miniaudio` WebAudio + BYOD drag-and-drop Virtual FS + IndexedDB saves + WebCodecs/`<video>` media backend).
  - **Online Multiplayer:** Leverage the decoupled simulation state and abstract `ControllerState` to add networking (UDP/WebRTC) with deterministic sync (lockstep or rollback).
  - **Second Graphics/Input Backend (optional):** Implement `src/platform/sdl3_sokol/` or `src/platform/sdl3_wgpu/` for advanced DualSense/Xbox haptics, Vulkan/DX12/Metal, or native WebGPU — proving that **zero lines in `src/game/` or `src/engine/` need to change**.

---

## 5. Continuous Verification Strategy

1. **Automated Tests (`ctest`):**
   - Unit tests for math (`ps2_vmul_mat4x4`, `ps2_rsqrt_div_rz`), `txf` texture decoding, ADPCM (VAG) decoding, and physics determinism.
2. **Offline Oracle (`ps2-decomp/ps2tr/`):**
   - Run `difftest.py` to validate physics, collision, and AI functions against recorded retail states.
3. **Live Oracle (`PCSX2-MCP`) & Static Analysis (`GhydraMCP`):**
   - Use `PCSX2-MCP` for side-by-side visual and numeric checks against retail PS2 execution.
   - Use `GhydraMCP` to inspect raw data tables, VU1 microcode (`gVu1_code`), and `AUDIO.IRX` RPCs.
4. **Native Runtime Instrumentation (`REA` / Frida):**
   - Use `tools/rea/frida/` scripts for runtime profiling and debugging on `build/rumble_racing_pc.exe`.

---

## 6. Immediate Next Steps (Start of M0)

1. Add **Raylib** (via `FetchContent` in `CMakeLists.txt`) and **`miniaudio.h`** (in `third_party/miniaudio/`).
2. Expand `include/rr/platform/{video.h, audio.h, input.h, fs.h, media.h, time.h}` with the full adaptation layer API.
3. Implement the first backend in `src/platform/raylib/` + `src/platform/miniaudio/` and verify the build with `cmake --build build` and `ctest`.
