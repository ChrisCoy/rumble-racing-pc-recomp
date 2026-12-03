# Plano de Migração Nativa para PC — *Rumble Racing* (`SLUS_201.74`)

Este documento apresenta a análise técnica da descompilação de PS2 presente em `ps2-decomp/` e define o plano completo de migração para um **port nativo portátil** (PC primeiro, preparado para **Web/WASM** e **Multiplayer**), utilizando **Raylib** (gráficos/janela/input inicial) e **miniaudio** (áudio) isolados por uma **camada de adaptação (RHI / Platform Layer)** que permite trocar qualquer API no futuro sem tocar na lógica do jogo ou da engine.

---

## 1. Análise do Código da Descompilação (`ps2-decomp/`)

### 1.1 Inventário Real do Código-Fonte

A descompilação contém **2.172 funções em C** (~125.009 linhas), divididas em três camadas muito bem organizadas:

| Camada (`ps2-decomp/src/`) | Arquivos | Linhas | `__asm__` | `GP*()` | Globais `D_*` | Destino no Port Nativo |
|---|---:|---:|---:|---:|---:|---|
| **`sdk/`** (`libc`, `libm`, `libgraph`, `libcdvd`, `libpad`, `libmc`, `libsif`, `libkernel`, `libipu`, `libmpeg`, `libdeci2`, `libgcc`, `crt0`) | 543 | 22.955 | 712 | 0 | 2.653 | **Descartar / Substituir** por C/C++ stdlib + `src/platform/` |
| **`engine/`** (`graphics`, `audio`, `resource`, `stream`, `video`, `core`, `math`, `platform`) | 857 | 41.967 | 175 | 326 | 3.433 | **Híbrido:** substituir hardware (GS/VU1/DMA/IOP/CDVD/PAD) e portar alto nível (assets, cena, FX, texto, áudio 3D) |
| **`game/`** (`physics`, `car`, `track`, `ai`, `actor`, `camera`, `race`, `hud`, `frontend`, `ui`, `script`, `replay`, `main`) | 772 | 60.087 | 424 | 1.024 | 4.329 | **Portar Nativamente** para C/C++ moderno (64-bit / WASM) |
| **Total** | **2.172** | **125.009** | **1.311** | **1.350** | **10.415** | **~80–90k linhas efetivas a portar/adaptar** |

### 1.2 Descobertas Arquiteturais Importantes

1. **Loop Principal Limpo (`src/game/main/`):**
   - `game_main` chama `engine_init()` → `game_main_loop()` → `engine_shutdown()`.
   - `game_main_loop()` alterna de forma limpa entre **Frontend** (`game_run_frontend_mode`) e **Corrida** (`game_run_race_mode`).
   - Dentro de `game_run_race_mode()`, cada frame executa um pipeline bem separado:
     `res_dispatch_chunks` → `race_select_frame_buffers` → `race_update_timing_and_pause` → `race_sim_update_frame` → `race_render_frame` → `race_present_and_profile_frame` → `race_check_pause_and_finish`.
   - Isso facilita muito desacoplar **simulação (60 Hz fixo)** de **renderização (taxa livre / VSync)**.

2. **Assembly Inline (`__asm__`) é Muito Menos Assustador do que Parece:**
   - A grande maioria dos 424 `__asm__` em `src/game/` são apenas *hints* de alocação de registradores do GCC (`register u32 rs0 __asm__("$16")`, `__asm__ volatile("")`) usados para gerar binário idêntico ao compilador Metrowerks original. No port nativo, **todos esses desaparecem**.
   - As operações matemáticas de VU0 (`ps2_vadd4`, `ps2_vmul_mat3x4_v4`, `ps2_vmul_mat4x4`, `ps2_vinv_mat4x4`, `ps2_vcross_norm`, `ps2_rsqrt_div_rz`) já estão implementadas em **C puro** em `ps2-decomp/include/ps2types.h`.

3. **Pipeline de Assets Baseado em Chunks 4CC (`include/engine/resource/res.h`):**
   - O disco retail possui 71 arquivos (`.LSC` = 30, `.TRK` = 16, `.AV` = 7, `.AV2` = 2, `.FLM` = 4, `.PS2` = 1, `.IRX` = 8, `.IMG` = 1, etc.).
   - Quase todo conteúdo é carregado via `res_dispatch_chunks`, que despacha **32 tipos de chunks 4CC**:
     - **Modelos 3D:** `'o3d '`, `'o3da'`, `'obf '` (árvore de nós/materiais), `'gmd '`, `'ExpF'` (pacotes de vértices).
     - **Texturas:** `'txf '`, `'txf2'` (bancos `TexBank` com mipmaps e CLUTs/paletas), `'Gimg'`, `'Cimg'`, `'Timg'`, `'Limg'`, `'Bimg'`, `'Mask'`, `'RleD'`.
     - **Áudio:** `'Cvkh'`, `'Cvkb'`, `'Cshd'`, `'Ceng'` (bancos ADPCM/VAG e perfis de motor).
     - **Gameplay / Pista / Atores:** `'Ctos'`, `'Cfun'`, `'Csac'`, `'Cact'`, `'Cctr'`, `'CarI'`, `'Cnet'`, `'sfn '`, `'RPNS'`, `'RLst'`.

4. **Pipeline Gráfico do PS2 (`gs_ot.h`, `render.h`, `scene.h`, `o3d.h`, `obf.h`, `text.h`):**
   - **Cena (`SceneMgr`):** suporta até **2 viewports** (`SCENE_MAX_VIEWS = 2` — usado tanto para **split-screen 2P** quanto para a **câmera de retrovisor** `race_create_mirror_cam`), com até 300 itens desenháveis por view e 3 níveis de LOD dinâmico.
   - **Ordering Table (`GsOtMgr`):** 4 camadas por frame com 1.023 bins de profundidade (`GS_OT_BINS = 0x3FF`) em listas DMA para VIF1/GS. No PC, substituímos isso por **Z-buffer de hardware** (opacos) + fila ordenada de transparência (alpha/aditivo/HUD).
   - **Texturas (`tex_bank_load.c`):** usam formatos indexados do PS2 (`PSMT4`, `PSMT8`, `PSMT4HL`, `PSMT4HH` para fontes, `PSMCT32`) com paletas CLUT e mipmaps.
   - **Texto (`TextManager`):** 10 slots de fontes bitmap com suporte a alinhamento, quebra de linha, gradiente horizontal/vertical (até 6 stops) e drop-shadow.
   - **VU1 (`gVu1_code`):** realiza transformação de vértices, iluminação e efeitos de superfície dos carros/pistas — será traduzido diretamente para **shaders GLSL**.

5. **Pipeline de Áudio (`audio_3d.h`, `audio_iop.h`, `AUDIO.IRX`):**
   - Gerenciador de **64 canais 3D em loop** (`AUDIO_3D_MAX_CHANNELS = 64`), 5 barramentos de volume (`ch1..ch5`), slots de som de motor (pitch/RPM) e streaming de música (`.AV`/`.AV2`).
   - No PS2, o EE envia comandos via fila SIF de 8 slots (`AudioIopJob`) para o módulo IOP `AUDIO.IRX` tocar no hardware SPU2 (ADPCM 4-bit / VAG). No PC, substituímos a ponte SIF/IOP por um **mixer nativo em software**.

---

## 2. Escolha das Bibliotecas e Arquitetura de Adaptação

### 2.1 Avaliação da Stack Recomendada

| Subsistema | Biblioteca Recomendada (Backend #1) | Por quê? | Alternativa Futura (Drop-in) |
|---|---|---|---|
| **Gráficos + Janela** | **Raylib** (usando `rlgl` + shaders customizados + `RenderTexture2D`) | Extremamente leve (C puro), compila fácil via CMake/Ninja, suporte nativo a **Windows/Linux/macOS e Emscripten (WebGL 2)**, entrega produtividade imediata sem boilerplate de Vulkan/DX12. `rlgl` dá acesso direto a VBOs, blend modes, scissor, depth e shaders. | **SDL3 + sokol_gfx** ou **SDL3 + WebGPU (`wgpu-native`/Dawn)** para DX12/Vulkan/Metal/WebGPU |
| **Áudio** | **`miniaudio`** (header-only, usado diretamente — **independente do Raylib**) | Apenas 1 arquivo `.h`, latência baixíssima, backends WASAPI/CoreAudio/ALSA/WebAudio prontos. Usar um callback PCM 48 kHz estéreo desacopla o áudio do Raylib: trocar a API gráfica no futuro **não afeta o áudio**. | **SDL3 Audio** ou **PortAudio** |
| **Input** | **Raylib Input** (fase inicial) → **SDL3 Gamepad** (opcional depois) | Raylib já lê teclado e controles básicos de imediato. *Ressalva:* Raylib/GLFW não expõe vibração (rumble do DualShock 2 em `pad.h`). Por estar atrás de `input.h`, podemos migrar só o backend de input para SDL3/XInput depois sem mudar o jogo. | **SDL3 Gamepad/Haptics** (suporte completo a DualSense, Xbox, Steam Deck + rumble) |
| **Vídeo / FMV (`.FLM` / `.LSC`)** | **FFmpeg (`libavcodec` + `libswscale`)** | Caminho mais simples e confiável para decodificar MPEG-2 nos 4 `.FLM` (removendo o header `2GPM` de `0x40` bytes e alimentando o bitstream MPEG-2 direto no `avcodec`) e converter YUV→RGBA8 para upload via `TextureHandle`. Também pode decodificar os quadros intra MPEG-2/IPU dos `.LSC` (ou usar um helper IPU mínimo). | No Web/WASM: **WebCodecs** ou elemento `<video>` atrás da mesma interface `rr::platform::VideoDecoder` |
| **Matemática** | **C/C++ puro (`src/engine/math/`)** compatível com `ps2types.h` | Mantém compatibilidade exata com os vetores/matrizes column-major do jogo e permite validação bit-a-bit contra `ps2tr/` e `PCSX2`. | SIMD (SSE2 / NEON / WASM SIMD) atrás da mesma API |

### 2.2 Pontos de Atenção no Uso do Raylib (Como Evitar Acoplamento)

O Raylib é excelente para acelerar o projeto, desde que sigamos **4 regras de ouro**:

1. **Regra da Fronteira Estrita:** `raylib.h` e `rlgl.h` **NUNCA** podem ser incluídos em `src/game/`, `src/engine/` ou `include/rr/`. Eles só existem dentro de `src/platform/raylib/`.
2. **Não usar `Model` de alto nível do Raylib para tudo:** o sistema `O3D`/`ExpF`, partículas, trilhas, marcas de pneu, sombras e HUD do *Rumble Racing* precisam de controle fino de blend, depth-write, vertex colors e buffers dinâmicos. Dentro de `video_raylib.cpp`, usaremos **`rlgl` + `Mesh`/`Shader`/`RenderTexture2D`**, expondo apenas handles opacos na interface.
3. **Shader Customizado para Fidelidade PS2 (GLSL 330 desktop / GLSL 300 es Web):**
   - **Escala de cor de vértice do PS2:** no GS, `128` equivale a `1.0` (e `255` equivale a `~2.0`, overbright). O shader multiplica `vertexColor.rgb * 2.0` (ou usa uniform de escala) para reproduzir o brilho original.
   - **Modos de Blend do GS (`ALPHA_1`):** suporte explícito a *Opaque*, *Alpha Blend*, *Additive* (boost, fogo, faíscas, faróis) e *Subtractive* (sombras projetadas).
   - **Alpha Test (`TEST_1`) e Fog:** replicados diretamente no fragment shader.
4. **Render Targets (`RenderTexture2D`) desde o dia 1:** necessários para o **retrovisor** (`race_create_mirror_cam`) e transições/fade de tela.

### 2.3 Arquitetura da Camada de Adaptação (`include/rr/platform/`)

```text
+-------------------------------------------------------------------------+
|  src/main.cpp            — Entrypoint portátil (PC / Emscripten)        |
+-------------------------------------------------------------------------+
|  src/game/               — Física, Carros, Pistas, IA, Atores, Câmera,  |
|                            Corrida, HUD, Frontend, Replay, Scripts      |
+-------------------------------------------------------------------------+
|  src/engine/             — Chunks 4CC, O3D/OBF/TRK, TXF->RGBA8, Cena,   |
|                            Texto, FX/Partículas, Mixer 3D + VAG ADPCM   |
+-------------------------------------------------------------------------+
|  include/rr/platform/    — CONTRATO PORTÁTIL (sem tipos de terceiros)   |
|    • video.h  (RHI: TextureHandle, MeshHandle, RenderTargetHandle,      |
|                ShaderHandle, BlendMode, Passes, DrawMesh, DrawDynamic)  |
|    • audio.h  (Callback PCM 48kHz estéreo)                              |
|    • input.h  (ControllerState abstrato + rumble + suporte a rede)      |
|    • fs.h     (Paths PS2 -> disco BYOD / Virtual FS + Save Data)        |
|    • media.h  (Decodificador de vídeo/FMV -> frames RGBA8)              |
|    • time.h   (Relógio monotônico + passo fixo 60Hz)                    |
+-------------------------------------------------------------------------+
|  src/platform/           — BACKENDS TROCÁVEIS                           |
|    • raylib/    (video_raylib.cpp, input_raylib.cpp)   [Backend #1]     |
|    • miniaudio/ (audio_miniaudio.cpp)                  [Independente]   |
|    • ffmpeg/    (media_ffmpeg.cpp)                     [Independente]   |
|    • common/    (fs_native.cpp, time_native.cpp)                        |
|    • (futuro)   sdl_sokol/ ou sdl_wgpu/                [Backend #2]     |
+-------------------------------------------------------------------------+
```

#### Esboço da Interface Gráfica (`include/rr/platform/video.h`)

A interface deve ser orientada a **handles opacos** e **estados explícitos**, fácil de implementar em Raylib hoje e em `sokol_gfx`/WebGPU/SDL3 amanhã:

- **Handles:** `TextureHandle`, `MeshHandle`, `RenderTargetHandle`, `ShaderHandle` (wrappers de `uint32_t`).
- **Recursos:**
  - `create_texture(w, h, rgba8_data, mipmaps, wrap_u, wrap_v, filter)` / `update_texture(...)` / `destroy_texture(...)`
  - `create_mesh(vertices, v_count, indices, i_count)` / `destroy_mesh(...)`
  - `create_render_target(w, h, has_depth)` / `destroy_render_target(...)`
- **Comandos de Frame:**
  - `begin_frame()` / `end_frame()` / `should_close()`
  - `begin_pass(RenderTargetHandle target, Viewport vp, ClearFlags clear, Color4 clear_color)` / `end_pass()`
  - `set_camera(const Mat4& view, const Mat4& proj)`
  - `set_render_state(BlendMode, DepthMode, CullMode, FogParams)`
  - `draw_mesh(MeshHandle, const Mat4& model, const MaterialParams&)`
  - `draw_dynamic_3d(const Vertex3D*, count, PrimType, const MaterialParams&)` *(partículas, trilhas, decals, sombras)*
  - `draw_quad_2d(Rect dst, Rect uv, TextureHandle, Color4 corners[4], BlendMode)` *(HUD, menus, texto com gradiente, splash/FMV)*

---

## 3. Os 5 Principais Desafios Técnicos da Migração

| # | Desafio no `ps2-decomp/` | Solução no Port Nativo |
|---|---|---|
| **1** | **Ponteiros 32-bit e `_Static_assert(sizeof(void*) == 4)`** em structs como `Actor`, `O3dPart`, `ObfNode`, `ResNode`, `SceneView` | **Estratégia híbrida (Strangler Fig):** na **engine/assets** (`txf`, `obf`, `o3d`, `SceneMgr`, `AudioEngine`), nascer 100% nativo em 64-bit com `BinaryReader` desde o dia 1. No **miolo de `src/game/`** (~60k linhas), usar inicialmente uma **camada de transição (`rr_compat.h` + arena contígua de 32–64 MB)** com offsets relativos `uint32_t` e tabela de IDs para callbacks, permitindo colocar o jogo rodando rápido e refatorar módulo por módulo ao vivo (ver Seção 3.1). |
| **2** | **Acesso global via `$gp` (`GP32(off)`) e 7.700+ referências `D_XXXXXXXX`** | Na fase de transição, `GP32(off)` e `D_XXXXXXXX` mapeiam para offsets em um bloco contíguo dentro da arena nativa (**zero endereço fixo de EE RAM**, funciona em x64 e WASM). Gradualmente, são migrados para structs de contexto explícitos (`GameContext`, `RaceContext`, `SceneMgr`, `TextManager`, `AudioEngine`). |
| **3** | **Pacotes GIF/VIF/DMA (`GsOtMgr`, `O3dPacket`, `RenderState`)** | Interceptar na fronteira de **carregamento de assets** (`txf_load`, `obf_load_tree`, `o3d_parse_chunks`) e na **submissão de cena** (`race_render_frame`). Converter pacotes `O3dPacket` em `MeshHandle` na carga; substituir `GsOtMgr` por Z-buffer + fila de transparência. |
| **4** | **Microcódigo VU1 (`gVu1_code`)** | Usar o MCP **`ghydra`** para inspecionar as rotinas de `gVu1_code` (transformação, iluminação direcional/ambiente, reflexo especular/env-map dos carros) e portar a matemática diretamente para os shaders GLSL. |
| **5** | **Áudio IOP (`AUDIO.IRX`) + SPU2 ADPCM (VAG) + `.AV`/`.AV2`** | Substituir `audio_iop_*` pelo mixer nativo sobre `miniaudio`. Implementar o decodificador SPU2 ADPCM 4-bit (algoritmo padrão de 16 bytes → 28 amostras PCM, ~60 linhas de C). Usar **`ghydra`** em `AUDIO.IRX` para confirmar os opcodes RPC de pitch de motor e streaming. |

### 3.1 Camada de Transição para `src/game/` (Padrão *Strangler Fig*)

Para evitar semanas de reescrita manual "no escuro" nos ~772 arquivos de `src/game/` antes de ter algo jogável, adotamos uma **camada fina de compatibilidade de memória** (`include/rr/compat/rr_compat.h`) — **sem nenhuma emulação de hardware de PS2**:

1. **Arena Contígua Nativa (32–64 MB):**
   - Todo "ponteiro legado" `u32` usado por funções ainda não refatoradas de `src/game/` representa um **offset relativo** dentro de uma arena nativa alocada na heap (`g_rr_arena + off`), compatível com Windows x64, Linux, macOS e Emscripten/WASM.
   - Leituras e escritas em offsets crus (`*(u32*)(ptr + 0x2c)`) passam por helpers portáteis sem UB (`rr_read_u32`, `rr_write_f32`, `rr_ptr<T>(off)`), que o compilador otimiza para uma única instrução `mov`.
   - `GP32(off)` e globais `D_XXXXXXXX` apontam para regiões nomeadas dentro desse mesmo bloco contíguo (zero endereços fixos do PS2).
2. **Tabela de Callbacks (`rr_fn_id`):**
   - Como ponteiros de função têm 8 bytes em 64-bit, campos de callback dentro de structs legados (`Actor.class_fn`, `PhysBody.step_fn`, `ResNode.handler`) armazenam um `uint32_t` que indexa uma tabela estática de ponteiros de função nativos.
3. **Disciplina de Fronteira (Não Espalhar):**
   - `src/platform/` e a nova `src/engine/` (`video`, `audio`, `input`, `media`, `txf`/`o3d`/`obf`, `SceneMgr`, `TextManager`) **nascem 100% nativas em C++20**, sem usar a arena legada.
   - Conforme o jogo já estiver rodando e jogável, cada subsistema de `src/game/` é gradualmente convertido para structs C++ nativos limpos e validado ao vivo contra o oráculo.
   - **Bônus para Multiplayer / Replay:** manter o estado legado em uma arena contígua facilita snapshots e rollback determinístico desde cedo.

---

## 4. Roadmap de Migração em Fases (M0 a M7)

A estratégia é **vertical e incremental**: chegar a resultados visuais e jogáveis o mais cedo possível, validando cada subsistema contra o oráculo (`ps2-decomp/ps2tr/` e `PCSX2-MCP`).

> **Atalho para Jogável Rápido:** após a **M1**, podemos executar a **M3** antes da **M2** (com uma flag `--quick-race` entrando direto em `SE1.TRK`) para ter um carro dirigível com física real antes mesmo de portar todos os menus e FMVs.

### Fase M0 — Fundação da Plataforma (Raylib + Miniaudio + CMake)
- **Objetivo:** Montar a camada `rr::platform` funcional e isolada.
- **Entregas:**
  - Adicionar **Raylib** (via CMake `FetchContent` ou `third_party/`, com opção `RR_VIDEO_BACKEND=RAYLIB`) e **`miniaudio.h`** (header-only).
  - Expandir `include/rr/platform/{video.h, audio.h, input.h, fs.h, time.h}` com a API de handles opacos descrita na Seção 2.3.
  - Implementar `src/platform/raylib/{video_raylib.cpp, input_raylib.cpp}`, `src/platform/miniaudio/audio_miniaudio.cpp` e `src/platform/common/{fs_native.cpp, time_native.cpp}`.
  - Shader base GLSL 330/300es com suporte a escala de cor PS2 (`0..128`), alpha test, fog e blend modes.
  - Normalização de caminhos PS2 no `FileSystem` (`\DATA\LOCSE\SE1.TRK;1` → `<disc_dir>/DATA/LOCSE/SE1.TRK`, case-insensitive).
- **Critério de Pronto:** Executável abre janela 1280×720 a 60 FPS, renderiza um cubo 3D + quad 2D + `RenderTarget` (mini-tela de teste), emite tom de teste via `miniaudio`, lê teclado/gamepad e valida a presença dos arquivos BYOD via `--disc-dir`.

### Fase M1 — Pipeline de Assets & Visualizador 3D de Pistas/Carros *(Primeiro Marco Visual)*
- **Objetivo:** Carregar e exibir assets reais do disco retail nativamente no PC.
- **Entregas:**
  - Portar o sistema de chunks 4CC (`src/engine/resource/`) sem ponteiros 32-bit.
  - Implementar decodificador nativo de texturas `txf` / `txf2` (`PSMT4`, `PSMT8`, `PSMT4HL`, `PSMT4HH`, `PSMCT32` + deswizzle + CLUT → RGBA8 + mipmaps).
  - Portar parsers de geometria `obf `, `o3d `, `o3da` e o carregador de pista `.TRK` (`SE1.TRK`).
  - Criar modo de debug `--viewer <arquivo>` com câmera livre para inspecionar qualquer carro ou pista.
- **Critério de Pronto:** Visualizar um carro e a pista `SE1.TRK` com texturas, transparências e UVs corretos rodando nativamente no Raylib.

### Fase M2 — Boot, Imagens `.LSC`, Texto/Fontes e Menus Frontend
- **Objetivo:** Trazer à vida o fluxo completo de entrada até os menus.
- **Entregas:**
  - Implementar `src/platform/ffmpeg/media_ffmpeg.cpp` (usando `libavcodec` + `libswscale`) para reproduzir os `.FLM` (removendo o header EA `2GPM` de `0x40` bytes e enviando o stream MPEG-2 para o FFmpeg → `TextureHandle`) e decodificar as telas `.LSC` (`MC_STATE.LSC`, `SPLASH1.LSC`, telas de menu).
  - Portar `engine/graphics/text` (fontes bitmap, alinhamento, wrap, gradientes e drop-shadow) usando `draw_quad_2d`.
  - Portar `game/frontend/` (70 funcs) e `game/ui/` (48 funcs).
  - Substituir `memcard/` por save local nativo (`save.json` / binário em pasta de usuário).
- **Critério de Pronto:** Jogo inicia, reproduz FMVs `.FLM` e telas `.LSC` via FFmpeg, entra no menu principal, permite escolher carro/pista e salva configurações localmente.

### Fase M3 — Física, Colisão de Pista, Carro Dirigível e Câmera *(Marco Jogável)*
- **Objetivo:** Colocar um carro dirigível na pista com física idêntica ao PS2.
- **Entregas:**
  - Portar `engine/math/` (mantendo helpers compatíveis com `ps2types.h` e passo fixo de 60 Hz).
  - Portar `game/physics/` (72 funcs), `game/track/` (40 funcs — `track_query_ground`, curvas, setores), `game/car/` (83 funcs) e `game/camera/` (101 funcs).
  - Integrar `ControllerState` (`input.h`) no controle do carro do jogador.
- **Validação (Oráculo):**
  - Comparar trajetórias, suspensão, aceleração, drift e stunts contra `ps2-decomp/ps2tr/` (`difftest.py`) e `PCSX2-MCP` rodando os cenários de `ps2-decomp/mods/debug_sandbox/`.
- **Critério de Pronto:** Dirigir um carro completo em `SE1.TRK` com física, câmera e colisões validadas contra o PS2.

### Fase M4 — Loop de Corrida, IA, Atores, Power-ups, HUD e Split-Screen
- **Objetivo:** Corrida completa jogável do início ao fim.
- **Entregas:**
  - Portar `game/race/` (40 funcs), `game/ai/` (29 funcs), `game/actor/` (98 funcs), `game/script/` (10 funcs) e `game/replay/` (5 funcs).
  - Portar `game/hud/` (158 funcs) + `minimap/` (11 funcs).
  - Ativar renderização multi-viewport (`SceneMgr`): **retrovisor** via `RenderTargetHandle` e **split-screen 2P**.
- **Critério de Pronto:** Corrida completa com oponentes de IA, power-ups, atalhos, stunts, HUD, minimapa, replay e tela de resultados.

### Fase M5 — Efeitos Visuais (FX, Partículas, Trails, Decals, Sombras) e Shaders VU1
- **Objetivo:** Alcançar paridade visual completa com o PS2 (e melhorias opcionais como widescreen 16:9 e resolução HD/4K).
- **Entregas:**
  - Portar `engine/graphics/fx/{effects, emitter, particles, trails}` (195 funcs), `decal/` (30 funcs), `shadow/` (25 funcs) e `prim/` (12 funcs).
  - Inspecionar `gVu1_code` no `ghydra` MCP para portar exatamente a iluminação de pista, reflexos metálicos da lataria, névoa e clima (`fx_weather_start`).
  - Suporte nativo a resoluções modernas (1080p/1440p/4K), aspecto 16:9 (ajustando FOV/HUD sem distorção) e interpolação de renderização para 120+ Hz.

### Fase M6 — Áudio Nativo Completo (Mixer 64 Canais 3D, Motores, Música)
- **Objetivo:** Áudio completo sem depender de `AUDIO.IRX` ou emulação SPU2.
- **Entregas:**
  - Implementar decodificador PS2 SPU2 ADPCM (VAG) e carregador dos bancos `'Cvkh'` / `'Cvkb'` / `'Cshd'` / `'Ceng'`.
  - Implementar mixer de 64 canais 3D (`AUDIO_3D_MAX_CHANNELS`) com atenuação por distância, panning estéreo e controle de pitch/RPM em tempo real no callback do `miniaudio`.
  - Portar `engine/audio/` (101 funcs) e `engine/stream/` (42 funcs) para streaming das trilhas `.AV`/`.AV2`.
  - Inspecionar `AUDIO.IRX` via `ghydra` MCP para garantir equivalência exata de volumes, curvas de pitch e loops.

### Fase M7 — Portabilidade Web (Emscripten/WASM), Multiplayer e Backends Alternativos
- **Objetivo:** Colher os frutos da arquitetura desacoplada.
- **Entregas:**
  - **Web/WASM:** Configurar toolchain Emscripten no CMake (Raylib WebGL 2 + `miniaudio` WebAudio + BYOD via drag-and-drop no navegador para Virtual FS + saves em IndexedDB).
  - **Multiplayer Online:** Como o estado de simulação está em structs de contexto e o input passa por `ControllerState`, adicionar camada de rede (UDP/WebRTC) com sincronização determinística (lockstep ou rollback).
  - **Segundo Backend Gráfico/Input (opcional):** Implementar `src/platform/sdl3_sokol/` ou `src/platform/sdl3_wgpu/` caso desejemos rumble avançado DualSense/Xbox, Vulkan/DX12/Metal ou WebGPU nativo — validando que **nenhuma linha de `src/game/` ou `src/engine/` precisa mudar**.

---

## 5. Estratégia de Validação e Qualidade Contínua

1. **Testes Automatizados (`ctest`):**
   - Testes unitários de matemática (`ps2_vmul_mat4x4`, `ps2_rsqrt_div_rz`), decodificação de texturas `txf`, decodificação ADPCM (VAG) e determinismo da física.
2. **Oráculo Offline (`ps2-decomp/ps2tr/`):**
   - Usar `difftest.py` para validar funções críticas de física, colisão e IA contra estados gravados do binário retail.
3. **Oráculo Vivo (`PCSX2-MCP`) e Análise Estática (`GhydraMCP`):**
   - Usar `PCSX2-MCP` para comparar visualmente e numericamente o comportamento do jogo rodando no emulador vs. port nativo.
   - Usar `GhydraMCP` para decifrar tabelas de dados, microcódigo VU1 e opcodes do `AUDIO.IRX`.
4. **Instrumentação Nativa (`REA` / Frida):**
   - Usar scripts em `tools/rea/frida/` para profiling e debugging em tempo de execução no `rumble_racing_pc.exe`.

---

## 6. Próximo Passo Imediato (Início da M0)

1. Adicionar **Raylib** (via `FetchContent` no `CMakeLists.txt`) e **`miniaudio.h`** (em `third_party/miniaudio/`).
2. Expandir `include/rr/platform/{video.h, audio.h, input.h, fs.h, time.h}` com a API de adaptação completa.
3. Implementar o primeiro backend em `src/platform/raylib/` + `src/platform/miniaudio/` e validar o build com `cmake --build build` e `ctest`.
