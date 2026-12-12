/*
 * Rumble Racing (SLUS_201.74) — Custom Debug Sandbox Arena Map
 *
 * Builds an engine-native 240x240 flat plain + 8 stunt ramps + outer barrier walls
 * directly inside the game's collision mesh (GrIn/GrVx/GrPi/GrFi), renders the
 * arena in 3D via FUN_0016FD80 with hardware Z-buffering, and populates it with:
 *   - All 12 dedicated Power-Up Pickups (each grants its exact Power-Up 0..11!)
 *   - 4 Random Power-Up Pickups
 *   - All 4 Droppable Debuff Mines live on the ground (Bad Gas, Oil, Freeze, Bomb), auto-respawning
 *   - 6 Golden Easter Eggs (native DA1 o3d #2, smashable & auto-respawning)
 *   - 6 Stunt Time Bonus Pickups (native DA1 o3d #5, spinning & respawning)
 *   - 8 Destructible Track Props (native DA1 o3d #3, smashable bowling lane)
 */

#ifndef SANDBOX_MAP_H
#define SANDBOX_MAP_H

/* ---- Arena Geometry Constants ---- */
#define ARENA_MIN_X  (-120)
#define ARENA_MAX_X  ( 120)
#define ARENA_MIN_Z  (-120)
#define ARENA_MAX_Z  ( 120)
#define ARENA_W      (ARENA_MAX_X - ARENA_MIN_X) /* 240 */
#define ARENA_H      (ARENA_MAX_Z - ARENA_MIN_Z) /* 240 */

#define WALL_MIN_X   (-116)
#define WALL_MAX_X   ( 116)
#define WALL_MIN_Z   (-116)
#define WALL_MAX_Z   ( 116)

/* ---- Additional Native Game Functions for Custom Map (PS2 address -> native name, floats first) ---- */
extern u32  heap_alloc(u32 size, s32 pool_type, s32 align);                        /* 0x00120E60 */
extern u32  res_find(u32 fourcc, u32 id);                                           /* 0x00127C90 */
extern u32  actor_create(const void *desc);                                         /* 0x0016C150 */
extern void actor_destroy(u32 actor);                                               /* 0x0016C5F0 */
extern void prim_draw(u32 gs_prim, const void *verts16, const void *colors16, const void *uvs, s32 count); /* 0x0016FD80 */
extern void render_flush_dirty_state(void);                                         /* 0x0012DF70 */
extern void gs_ot_add_copy(u32 ptr, u32 qwc);                                       /* 0x0012C340 */
extern void camera_set_model_matrix(u32 cam, const float *mtx);                     /* 0x00154E30 */
extern void scene_vis_submit_sector(u32 pkt_arr, u32 cam);                          /* 0x0016E1B0 */
extern void audio_play_3d_sfx(float vol, float pitch, u32 sfx_id, u32 pos_ptr);     /* 0x001AC1C0 */
extern void __real_race_spawn_starting_grid(void);                                  /* 0x0017B500 */
extern void __real_scene_vis_draw_sectors(u32 a0, u32 a1, u32 a2);                  /* 0x0016F6C0 */
extern s32  __real_actor_pickup_on_collect(u32 actor, u32 car);                     /* 0x00180C00 */

#define game_arena_alloc(sz, pool, al) heap_alloc((sz), (pool), (s32)(al))
#define game_find_res      res_find
#define game_spawn_actor   actor_create
#define game_kill_actor    actor_destroy
#define game_render_3d     prim_draw
#define game_gs_flush      render_flush_dirty_state
#define game_gs_send       gs_ot_add_copy
#define game_cam_setup(cam, m)   camera_set_model_matrix((cam), (const float *)(m))
#define game_vif_cam_setup scene_vis_submit_sector
#define game_sfx_3d(v, p, id, pos) audio_play_3d_sfx((v), (p), (u32)(id), (pos))
#define orig_spawn_cars     __real_race_spawn_starting_grid
#define orig_world_render   __real_scene_vis_draw_sectors
#define orig_pickup_collect(a, c) ((void)__real_actor_pickup_on_collect((a), (c)))

/* ---- Ramp / Surface Quad Descriptor (shared 1:1 between Collision GrPi & 3D Renderer!) ---- */
typedef struct {
    float x0, x1;
    float z0, z1;
    float y00; /* Y at (x0, z0) SW */
    float y01; /* Y at (x0, z1) NW */
    float y11; /* Y at (x1, z1) NE */
    float y10; /* Y at (x1, z0) SE */
    float r, g, b;       /* Deck color */
    float sr, sg, sb;    /* Side skirt color */
    u8    is_steep_back; /* Visual hint */
} RampQuad;

/*
 * All ramp segments live on integer XZ bounds so GrIn cells map 1:1 with zero cracks!
 * Car spawns at (0, 0, -60) facing +Z (North).
 */
static const RampQuad kRamps[] = {
    /* 1. Center Warmup Stunt Kicker (right ahead of spawn!) */
    {  -7.0f,  7.0f, -20.0f,  -4.0f,  0.0f, 2.8f, 2.8f, 0.0f,  0.95f, 0.55f, 0.10f,  0.60f, 0.30f, 0.05f, 0 },
    {  -7.0f,  7.0f,  -4.0f,   2.0f,  2.8f, 0.0f, 0.0f, 2.8f,  0.70f, 0.35f, 0.08f,  0.50f, 0.25f, 0.05f, 1 },

    /* 2. MEGA STUNT RAMP (3-segment curved launch ramp straight North!) */
    { -12.0f, 12.0f,  24.0f,  38.0f,  0.0f, 1.8f, 1.8f, 0.0f,  0.95f, 0.20f, 0.15f,  0.55f, 0.10f, 0.08f, 0 },
    { -12.0f, 12.0f,  38.0f,  52.0f,  1.8f, 4.6f, 4.6f, 1.8f,  1.00f, 0.35f, 0.12f,  0.60f, 0.18f, 0.08f, 0 },
    { -12.0f, 12.0f,  52.0f,  64.0f,  4.6f, 8.0f, 8.0f, 4.6f,  1.00f, 0.65f, 0.10f,  0.65f, 0.35f, 0.08f, 0 },
    { -12.0f, 12.0f,  64.0f,  78.0f,  8.0f, 0.0f, 0.0f, 8.0f,  0.65f, 0.18f, 0.15f,  0.45f, 0.10f, 0.08f, 1 },

    /* 3. Left Barrel-Roll Corkscrew Kicker (asymmetric tilted lip!) */
    { -42.0f,-24.0f, -12.0f,   8.0f,  0.0f, 4.6f, 1.4f, 0.0f,  0.15f, 0.80f, 0.95f,  0.08f, 0.45f, 0.60f, 0 },
    { -42.0f,-24.0f,   8.0f,  16.0f,  4.6f, 0.0f, 0.0f, 1.4f,  0.10f, 0.55f, 0.70f,  0.06f, 0.35f, 0.50f, 1 },

    /* 4. Right High-Speed Tabletop Jump (up-ramp + flat deck + down-ramp) */
    {  24.0f, 42.0f, -14.0f,   2.0f,  0.0f, 3.6f, 3.6f, 0.0f,  0.20f, 0.88f, 0.30f,  0.10f, 0.50f, 0.16f, 0 },
    {  24.0f, 42.0f,   2.0f,  16.0f,  3.6f, 3.6f, 3.6f, 3.6f,  0.30f, 0.95f, 0.45f,  0.14f, 0.55f, 0.22f, 0 },
    {  24.0f, 42.0f,  16.0f,  32.0f,  3.6f, 0.0f, 0.0f, 3.6f,  0.20f, 0.80f, 0.28f,  0.10f, 0.45f, 0.16f, 0 },

    /* 5. Far-North Giant Return Half-Pipe (curved 3-segment monster!) */
    { -36.0f, 36.0f,  88.0f,  98.0f,  0.0f, 2.2f, 2.2f, 0.0f,  0.70f, 0.25f, 0.95f,  0.40f, 0.12f, 0.60f, 0 },
    { -36.0f, 36.0f,  98.0f, 106.0f,  2.2f, 5.4f, 5.4f, 2.2f,  0.82f, 0.32f, 1.00f,  0.48f, 0.16f, 0.65f, 0 },
    { -36.0f, 36.0f, 106.0f, 113.0f,  5.4f, 9.5f, 9.5f, 5.4f,  0.95f, 0.45f, 1.00f,  0.55f, 0.22f, 0.70f, 0 },

    /* 6. West Double-Sided Spine Jump */
    { -76.0f,-56.0f,  18.0f,  34.0f,  0.0f, 4.8f, 4.8f, 0.0f,  0.95f, 0.85f, 0.12f,  0.55f, 0.48f, 0.06f, 0 },
    { -76.0f,-56.0f,  34.0f,  50.0f,  4.8f, 0.0f, 0.0f, 4.8f,  0.95f, 0.85f, 0.12f,  0.55f, 0.48f, 0.06f, 0 },

    /* 7. East Triple Rhythm Whoops (3 rolling bumps!) */
    {  58.0f, 76.0f,  10.0f,  18.0f,  0.0f, 2.2f, 2.2f, 0.0f,  0.95f, 0.35f, 0.65f,  0.55f, 0.18f, 0.38f, 0 },
    {  58.0f, 76.0f,  18.0f,  26.0f,  2.2f, 0.0f, 0.0f, 2.2f,  0.85f, 0.28f, 0.58f,  0.50f, 0.14f, 0.34f, 0 },
    {  58.0f, 76.0f,  28.0f,  36.0f,  0.0f, 2.4f, 2.4f, 0.0f,  0.95f, 0.35f, 0.65f,  0.55f, 0.18f, 0.38f, 0 },
    {  58.0f, 76.0f,  36.0f,  44.0f,  2.4f, 0.0f, 0.0f, 2.4f,  0.85f, 0.28f, 0.58f,  0.50f, 0.14f, 0.34f, 0 },
    {  58.0f, 76.0f,  46.0f,  54.0f,  0.0f, 2.6f, 2.6f, 0.0f,  0.95f, 0.35f, 0.65f,  0.55f, 0.18f, 0.38f, 0 },
    {  58.0f, 76.0f,  54.0f,  62.0f,  2.6f, 0.0f, 0.0f, 2.6f,  0.85f, 0.28f, 0.58f,  0.50f, 0.14f, 0.34f, 0 },

    /* 8. South Return Kicker (behind spawn for driving South -> North loops!) */
    { -10.0f, 10.0f, -96.0f, -86.0f,  0.0f, 3.8f, 3.8f, 0.0f,  0.25f, 0.60f, 1.00f,  0.12f, 0.32f, 0.60f, 0 },
    { -10.0f, 10.0f, -86.0f, -74.0f,  3.8f, 0.0f, 0.0f, 3.8f,  0.25f, 0.60f, 1.00f,  0.12f, 0.32f, 0.60f, 0 },
};
#define NUM_RAMPS ((int)(sizeof(kRamps) / sizeof(kRamps[0])))

/* ---- Tracked Sandbox Interactive Objects ---- */
#define NUM_FIXED_PUPS  12
#define NUM_HAZARD_PADS 8
#define NUM_EGG_PADS    6

typedef struct {
    u32   actor;
    float x, y, z;
    u8    pup_id;
    float r, g, b;
} FixedPickupSlot;

typedef struct {
    u32   actor;
    float x, y, z;
    u8    debuff_id; /* 0=BadGas, 7=Oil, 2=Freeze, 3=Bomb */
    int   respawn_cd;
    float r, g, b;
} HazardPadSlot;

typedef struct {
    u32   actor;
    float x, y, z;
    int   respawn_cd;
} EggPadSlot;

static FixedPickupSlot g_fixed_pups[NUM_FIXED_PUPS];
static HazardPadSlot   g_hazard_pads[NUM_HAZARD_PADS];
static EggPadSlot      g_egg_pads[NUM_EGG_PADS];
static u16             g_next_actor_id = 3000;

/* 16-byte aligned scratch buffers for clipped 3D rendering via FUN_0016FD80 */
#define MAX_BATCH_VERTS 192 /* 64 triangles per draw call */
static float g_vbuf[MAX_BATCH_VERTS * 4] __attribute__((aligned(16)));
static float g_cbuf[MAX_BATCH_VERTS * 4] __attribute__((aligned(16)));
static const float kIdentityMtx[16] __attribute__((aligned(16))) = {
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f,
};
static int   g_batch_count = 0;

/* ============================================================================
 * 1. Native GrIn / GrVx / GrPi / GrFi Collision Mesh Builder
 * ============================================================================ */
/* Gallery tracks (is_custom 2): a launched prop can fly over the south wall (z -116) past the grid edge (-120).
   track_collide_obb_terrain walks the grid cells under a body's AABB without bounds checks, so such a prop read
   memory past the cell table (native: float 25.0 used as a cell pointer -> access violation; PS2: garbage). The
   gallery arena gets GRID_PAD empty (NULL) cells on every side: inside the arena nothing changes, outside the
   game's own "c == NULL -> skip" applies. Built at ARENA_W stride, then moved in place (last row first). */
#define GRID_PAD 16
static void gallery_pad_grid(u8 *grin, u32 grin_sz) {
    u32 *cells = (u32 *)(grin + 0x50);
    const int W2 = ARENA_W + 2 * GRID_PAD, H2 = ARENA_H + 2 * GRID_PAD;
    for (int iz = ARENA_H - 1; iz >= 0; iz--) {
        u32 *src = cells + iz * ARENA_W;
        u32 *dst = cells + (iz + GRID_PAD) * W2 + GRID_PAD;
        for (int ix = ARENA_W - 1; ix >= 0; ix--) dst[ix] = src[ix];
    }
    for (int iz = 0; iz < H2; iz++) {
        for (int ix = 0; ix < W2; ix++) {
            if (iz < GRID_PAD || iz >= GRID_PAD + ARENA_H || ix < GRID_PAD || ix >= GRID_PAD + ARENA_W)
                cells[ix + iz * W2] = 0;
        }
    }
    *(u32 *)(grin + 0x04) = grin_sz;
    *(u16 *)(grin + 0x10) = (u16)W2;
    *(u16 *)(grin + 0x12) = (u16)H2;
    *(float *)(grin + 0x20) = (float)(ARENA_MIN_X - GRID_PAD);
    *(float *)(grin + 0x28) = (float)(ARENA_MIN_Z - GRID_PAD);
    *(float *)(grin + 0x30) = (float)(ARENA_MAX_X + GRID_PAD);
    *(float *)(grin + 0x38) = (float)(ARENA_MAX_Z + GRID_PAD);
}

static u32 g_arena_floor_poly = 0;   /* GrPi quad 0 (the flat plain) of the current arena collision mesh */
static void build_custom_collision_mesh(void) {
    u32 trck = *(volatile u32 *)0x001F1EBC;
    g_arena_floor_poly = 0;
    if (trck == 0) return;

    /* Total quads: 1 base flat floor quad (idx 0) + NUM_RAMPS ramp quads (idx 1..NUM_RAMPS) */
    const int num_quads = 1 + NUM_RAMPS;
    /* Total vertices: 4 (floor) + 4*NUM_RAMPS (ramps) + 8 (4 overlapping perimeter wall edges) */
    const int num_verts = 4 + NUM_RAMPS * 4 + 8;
    const int num_walls = 4;

    /* Allocate from game race arena (auto-freed on race exit/reload!) */
    const int pad = (g_custom_map_active == 2) ? GRID_PAD : 0;   /* gallery tracks: empty margin (see above) */
    u32 grin_sz = 0x50u + (u32)((ARENA_W + 2 * pad) * (ARENA_H + 2 * pad)) * 4u;
    u8 *grin    = (u8 *)game_arena_alloc(grin_sz, 2, 0x10);
    float *grvx = (float *)game_arena_alloc((u32)num_verts * 16u, 2, 0x10);
    u16 *grpi   = (u16 *)game_arena_alloc((u32)num_quads * 16u, 2, 0x10);
    u16 *grfi   = (u16 *)game_arena_alloc((u32)num_walls * 8u, 2, 0x10);

    /* Cell list pool:
     *   - 1 shared flat-only cell record: {1, 0, q=0} (4 bytes)
     *   - NUM_RAMPS shared ramp cell records: {2, 0, q=ramp_idx, q=0} (6 bytes -> padded 8 bytes)
     *   - 4 shared wall-only edge records: {1, 1, q=0, w=wall_idx} (6 bytes -> padded 8 bytes)
     *   - 4 corner wall records: {1, 2, q=0, wA, wB} (8 bytes)
     */
    u8 *cell_pool = (u8 *)game_arena_alloc(512u, 2, 0x10);
    if (!grin || !grvx || !grpi || !grfi || !cell_pool) return;
    g_arena_floor_poly = (u32)grpi;

    /* Zero GrIn header */
    for (u32 i = 0; i < 0x50u; i++) grin[i] = 0;

    /* Fill GrIn header fields (verified from FUN_001609C0 / FUN_00162670 / FUN_00163120) */
    *(u32 *)(grin + 0x00) = 0x4772496Eu; /* 'GrIn' */
    *(u32 *)(grin + 0x04) = grin_sz;
    *(u16 *)(grin + 0x10) = (u16)ARENA_W;
    *(u16 *)(grin + 0x12) = (u16)ARENA_H;
    *(float *)(grin + 0x20) = (float)ARENA_MIN_X;
    *(float *)(grin + 0x24) = -50.0f;
    *(float *)(grin + 0x28) = (float)ARENA_MIN_Z;
    *(float *)(grin + 0x2C) = 1.0f;
    *(float *)(grin + 0x30) = (float)ARENA_MAX_X;
    *(float *)(grin + 0x34) = 100.0f;
    *(float *)(grin + 0x38) = (float)ARENA_MAX_Z;
    *(float *)(grin + 0x3C) = 1.0f;
    *(u32 *)(grin + 0x40) = (u32)grvx;
    *(u32 *)(grin + 0x44) = (u32)cell_pool;
    *(u32 *)(grin + 0x48) = (u32)grpi;
    *(u32 *)(grin + 0x4C) = (u32)grfi;

    /* Helper macro to write GrVx[idx] = (x, y, z, 1.0f) */
    #define SET_V(idx, vx, vy, vz) do { \
        grvx[(idx)*4 + 0] = (vx); \
        grvx[(idx)*4 + 1] = (vy); \
        grvx[(idx)*4 + 2] = (vz); \
        grvx[(idx)*4 + 3] = 1.0f; \
    } while (0)

    /* Helper macro to write GrPi[qidx] with verified SW->NW->NE->SE winding (+Y normal!) */
    #define SET_Q(qidx, v0, v1, v2, v3, qflags) do { \
        grpi[(qidx)*8 + 0] = (u16)(v0); \
        grpi[(qidx)*8 + 1] = (u16)(v1); \
        grpi[(qidx)*8 + 2] = (u16)(v2); \
        grpi[(qidx)*8 + 3] = (u16)(v3); \
        grpi[(qidx)*8 + 4] = 0x0000; /* material = asphalt */ \
        grpi[(qidx)*8 + 5] = 0x0000; /* vis zone = 0 (clean sky-only dome!) */ \
        grpi[(qidx)*8 + 6] = 0x8070; /* +0x0C=0x70 ambient, +0x0D=0x80 full bright sunlight! */ \
        grpi[(qidx)*8 + 7] = (u16)(qflags); \
    } while (0)

    /* Quad 0: Giant flat plain [-120, +120] x [-120, +120] at Y = 0.0.
     * CRITICAL: flags = 0x0001 forces FUN_00162670 to bypass its single-quad cache on Quad 0
     * so wheels ALWAYS check the GrIn cell grid and smoothly climb onto every ramp quad! */
    SET_V(0, (float)ARENA_MIN_X, 0.0f, (float)ARENA_MIN_Z); /* SW */
    SET_V(1, (float)ARENA_MIN_X, 0.0f, (float)ARENA_MAX_Z); /* NW */
    SET_V(2, (float)ARENA_MAX_X, 0.0f, (float)ARENA_MAX_Z); /* NE */
    SET_V(3, (float)ARENA_MAX_X, 0.0f, (float)ARENA_MIN_Z); /* SE */
    SET_Q(0, 0, 1, 2, 3, 0x0001);

    /* Quads 1..NUM_RAMPS: Stunt Ramps (flags = 0 -> immediate hit before Quad 0!) */
    int vbase = 4;
    for (int i = 0; i < NUM_RAMPS; i++) {
        const RampQuad *r = &kRamps[i];
        SET_V(vbase + 0, r->x0, r->y00, r->z0); /* SW */
        SET_V(vbase + 1, r->x0, r->y01, r->z1); /* NW */
        SET_V(vbase + 2, r->x1, r->y11, r->z1); /* NE */
        SET_V(vbase + 3, r->x1, r->y10, r->z0); /* SE */
        SET_Q(1 + i, vbase + 0, vbase + 1, vbase + 2, vbase + 3, 0x0000);
        vbase += 4;
    }

    /* Perimeter Wall Vertices & GrFi Edges (extend +-2u past corners so corner seams overlap tightly!) */
    int wv = vbase;
    /* Wall 0 (South, z = -116): SE(+118,-116) -> SW(-118,-116), normal (0,0,+1) */
    SET_V(wv + 0, (float)(WALL_MAX_X + 2), 0.0f, (float)WALL_MIN_Z);
    SET_V(wv + 1, (float)(WALL_MIN_X - 2), 0.0f, (float)WALL_MIN_Z);
    /* Wall 1 (North, z = +116): NW(-118,+116) -> NE(+118,+116), normal (0,0,-1) */
    SET_V(wv + 2, (float)(WALL_MIN_X - 2), 0.0f, (float)WALL_MAX_Z);
    SET_V(wv + 3, (float)(WALL_MAX_X + 2), 0.0f, (float)WALL_MAX_Z);
    /* Wall 2 (West,  x = -116): SW(-116,-118) -> NW(-116,+118), normal (+1,0,0) */
    SET_V(wv + 4, (float)WALL_MIN_X, 0.0f, (float)(WALL_MIN_Z - 2));
    SET_V(wv + 5, (float)WALL_MIN_X, 0.0f, (float)(WALL_MAX_Z + 2));
    /* Wall 3 (East,  x = +116): NE(+116,+118) -> SE(+116,-118), normal (-1,0,0) */
    SET_V(wv + 6, (float)WALL_MAX_X, 0.0f, (float)(WALL_MAX_Z + 2));
    SET_V(wv + 7, (float)WALL_MAX_X, 0.0f, (float)(WALL_MIN_Z - 2));

    grfi[0*4 + 0] = (u16)(wv + 0); grfi[0*4 + 1] = (u16)(wv + 1); grfi[0*4 + 2] = 0; grfi[0*4 + 3] = 0;
    grfi[1*4 + 0] = (u16)(wv + 2); grfi[1*4 + 1] = (u16)(wv + 3); grfi[1*4 + 2] = 0; grfi[1*4 + 3] = 0;
    grfi[2*4 + 0] = (u16)(wv + 4); grfi[2*4 + 1] = (u16)(wv + 5); grfi[2*4 + 2] = 0; grfi[2*4 + 3] = 0;
    grfi[3*4 + 0] = (u16)(wv + 6); grfi[3*4 + 1] = (u16)(wv + 7); grfi[3*4 + 2] = 0; grfi[3*4 + 3] = 0;

    #undef SET_V
    #undef SET_Q

    /* Build shared cell records in cell_pool */
    u32 pool_off = 0;
    u32 flat_cell_ptr = (u32)(cell_pool + pool_off);
    cell_pool[pool_off + 0] = 1; /* 1 ground quad */
    cell_pool[pool_off + 1] = 0; /* 0 walls */
    *(u16 *)(cell_pool + pool_off + 2) = 0; /* quad 0 (flat floor) */
    pool_off += 8;

    u32 ramp_cell_ptrs[NUM_RAMPS];
    for (int i = 0; i < NUM_RAMPS; i++) {
        ramp_cell_ptrs[i] = (u32)(cell_pool + pool_off);
        cell_pool[pool_off + 0] = 2; /* 2 ground quads: ramp FIRST, floor fallback */
        cell_pool[pool_off + 1] = 0;
        *(u16 *)(cell_pool + pool_off + 2) = (u16)(1 + i);
        *(u16 *)(cell_pool + pool_off + 4) = 0;
        pool_off += 8;
    }

    u32 wall_cell_ptrs[4];
    for (int w = 0; w < 4; w++) {
        wall_cell_ptrs[w] = (u32)(cell_pool + pool_off);
        cell_pool[pool_off + 0] = 1; /* 1 ground quad */
        cell_pool[pool_off + 1] = 1; /* 1 wall edge */
        *(u16 *)(cell_pool + pool_off + 2) = 0;
        *(u16 *)(cell_pool + pool_off + 4) = (u16)w;
        pool_off += 8;
    }

    /* 4 Corner cell records containing BOTH intersecting walls (SW, SE, NW, NE) -> ZERO corner gaps! */
    static const u16 kCornerWalls[4][2] = {
        { 0, 2 }, /* SW: South + West */
        { 0, 3 }, /* SE: South + East */
        { 1, 2 }, /* NW: North + West */
        { 1, 3 }, /* NE: North + East */
    };
    u32 corner_cell_ptrs[4];
    for (int c = 0; c < 4; c++) {
        corner_cell_ptrs[c] = (u32)(cell_pool + pool_off);
        cell_pool[pool_off + 0] = 1; /* 1 ground quad */
        cell_pool[pool_off + 1] = 2; /* 2 wall edges! */
        *(u16 *)(cell_pool + pool_off + 2) = 0;
        *(u16 *)(cell_pool + pool_off + 4) = kCornerWalls[c][0];
        *(u16 *)(cell_pool + pool_off + 6) = kCornerWalls[c][1];
        pool_off += 8;
    }

    /* Populate the 240x240 cell pointer table */
    u32 *cells = (u32 *)(grin + 0x50);
    int total_cells = ARENA_W * ARENA_H;
    for (int i = 0; i < total_cells; i++) {
        cells[i] = flat_cell_ptr;
    }

    /* Stamp solid 6-cell-deep outer barrier wall strips + all 4 double-walled corners! */
    for (int iz = 0; iz < ARENA_H; iz++) {
        int wz = ARENA_MIN_Z + iz;
        int is_s = (wz <= WALL_MIN_Z + 1);
        int is_n = (wz >= WALL_MAX_Z - 2);
        for (int ix = 0; ix < ARENA_W; ix++) {
            int wx = ARENA_MIN_X + ix;
            int is_w = (wx <= WALL_MIN_X + 1);
            int is_e = (wx >= WALL_MAX_X - 2);
            if      (is_s && is_w) cells[ix + iz * ARENA_W] = corner_cell_ptrs[0];
            else if (is_s && is_e) cells[ix + iz * ARENA_W] = corner_cell_ptrs[1];
            else if (is_n && is_w) cells[ix + iz * ARENA_W] = corner_cell_ptrs[2];
            else if (is_n && is_e) cells[ix + iz * ARENA_W] = corner_cell_ptrs[3];
            else if (is_s)         cells[ix + iz * ARENA_W] = wall_cell_ptrs[0];
            else if (is_n)         cells[ix + iz * ARENA_W] = wall_cell_ptrs[1];
            else if (is_w)         cells[ix + iz * ARENA_W] = wall_cell_ptrs[2];
            else if (is_e)         cells[ix + iz * ARENA_W] = wall_cell_ptrs[3];
        }
    }

    /* Stamp every ramp quad into the cells it covers (exact integer bounds + 1-cell border) */
    for (int i = 0; i < NUM_RAMPS; i++) {
        const RampQuad *r = &kRamps[i];
        int x_lo = (int)r->x0 - ARENA_MIN_X;
        int x_hi = (int)r->x1 - ARENA_MIN_X;
        int z_lo = (int)r->z0 - ARENA_MIN_Z;
        int z_hi = (int)r->z1 - ARENA_MIN_Z;
        if (x_lo < 0) x_lo = 0;
        if (x_hi > ARENA_W) x_hi = ARENA_W;
        if (z_lo < 0) z_lo = 0;
        if (z_hi > ARENA_H) z_hi = ARENA_H;
        for (int iz = z_lo; iz < z_hi; iz++) {
            for (int ix = x_lo; ix < x_hi; ix++) {
                cells[ix + iz * ARENA_W] = ramp_cell_ptrs[i];
            }
        }
    }

    if (pad) gallery_pad_grid(grin, grin_sz);

    /* Install custom GrIn into Trck->grin (+0x0C) and globals 0x001F1F10 / 0x001F1F00 */
    *(volatile u32 *)(trck + 0x0C) = (u32)grin;
    *(volatile u32 *)0x001F1F10    = (u32)grvx;
    *(volatile u32 *)0x001F1F00    = (u32)grpi;

    /* Set initial camera anchor point Curv[0] to car spawn (0, 0, -60) */
    u32 curv = *(volatile u32 *)trck;
    if (curv != 0) {
        *(volatile float *)(curv + 0x10) =   0.0f;
        *(volatile float *)(curv + 0x14) =   0.0f;
        *(volatile float *)(curv + 0x18) = -60.0f;
    }

    /* Hide floating DA1.TRK background buildings while keeping ONLY the sky dome/clouds/sun!
     * (FUN_00161DC0 draws sky dome layers where obj->hdr->flags (+0x5F) has bit 0x40 set.) */
    u32 zones   = *(volatile u32 *)(trck + 0x14);
    u32 bgs     = *(volatile u32 *)(trck + 0x18);
    u8  nbg     = *(volatile u8  *)(trck + 0x11);
    u32 bg_root = *(volatile u32 *)0x001F1EB0;
    u32 bg_arr  = (bg_root != 0 && *(volatile u32 *)(bg_root + 0x0C) != 0)
                  ? *(volatile u32 *)(*(volatile u32 *)(bg_root + 0x0C) + 0x18) : 0;
    if (zones != 0 && bgs != 0 && bg_arr != 0) {
        u32 sky_mask = 0;
        for (int i = 0; i < (int)nbg; i++) {
            u32 obj = *(volatile u32 *)(bg_arr + (u32)i * 4u);
            if (obj != 0) {
                u32 hdr = *(volatile u32 *)(obj + 0x10);
                u8 bit_id = *(volatile u8 *)(bgs + (u32)i * 0x40u + 0x34u);
                if (hdr != 0 && ((*(volatile u8 *)(hdr + 0x5F)) & 0x40u) != 0) {
                    sky_mask |= (1u << (bit_id & 31u));
                }
            }
        }
        /* Apply pure sky-only mask to Zone 0 */
        *(volatile u32 *)(zones + 0x3C) = sky_mask;
    }

    /* CRITICAL FIX: Expand DA1 Zone 0's visibility bounding sphere to cover the entire arena!
     * FUN_0016B160 culls cars/actors whenever Zone 0's bounding sphere leaves the camera frustum. */
    u32 obf_root = *(volatile u32 *)0x001F1EB4;
    if (obf_root != 0 && *(volatile u32 *)(obf_root + 0x0C) != 0) {
        u32 obj_arr = *(volatile u32 *)(*(volatile u32 *)(obf_root + 0x0C) + 0x18);
        if (obj_arr != 0) {
            u32 z0_obj = *(volatile u32 *)obj_arr;
            if (z0_obj != 0) {
                *(volatile float *)(z0_obj + 0x00) = 0.0f;
                *(volatile float *)(z0_obj + 0x04) = 0.0f;
                *(volatile float *)(z0_obj + 0x08) = 0.0f;
                *(volatile float *)(z0_obj + 0x0C) = 10000.0f; /* huge radius = always in frustum! */
                u32 z0_hdr = *(volatile u32 *)(z0_obj + 0x10);
                if (z0_hdr != 0) {
                    *(volatile float *)(z0_hdr + 0x58) = 10000.0f;
                }
            }
        }
    }

    /* Disable DA1's old track streetlamp point-light grid so car lighting is clean pure sunlight */
    u32 sun_ptr = *(volatile u32 *)0x001F1EC0;
    if (sun_ptr != 0) {
        *(volatile u32 *)sun_ptr = 0;
    }
}

/* ============================================================================
 * 2. Clean 16-Node Rectangular Spline Loop inside the Sandbox Arena
 *    (Required by FUN_0017B500 spawn facing, AI cars, Storm Cloud, and HUD!)
 * ============================================================================ */
static void build_custom_spline(void) {
    /* 12-node loop passing straight through spawn (0,0,-60) -> (0,0,0) -> (0,0,+78) -> East -> South */
    static const float kPts[12][2] = {
        {   0.0f, -60.0f }, /* 0: spawn point */
        {   0.0f, -25.0f }, /* 1: straight ahead -> forces facing (0, 0, +1) North! */
        {   0.0f,  15.0f }, /* 2 */
        {   0.0f,  55.0f }, /* 3 */
        {  20.0f,  78.0f }, /* 4 */
        {  50.0f,  78.0f }, /* 5 */
        {  82.0f,  60.0f }, /* 6 */
        {  82.0f,  10.0f }, /* 7 */
        {  82.0f, -45.0f }, /* 8 */
        {  60.0f, -78.0f }, /* 9 */
        {  25.0f, -78.0f }, /* 10 */
        {   0.0f, -76.0f }, /* 11 */
    };
    const int N = 12;

    /* CRITICAL: FUN_0017B500 loads spline node positions via lqc2(spl + 4 + i*0x20).
     * Because R5900 lqc2 masks off the low 4 address bits, (spl + 4) MUST be 16-byte aligned! */
    u8 *spl_raw = (u8 *)game_arena_alloc(16u + 4u + (u32)N * 0x20u, 2, 0x10);
    if (!spl_raw) return;
    u8 *spl = spl_raw + 12;

    *(s16 *)(spl + 0) = 0;      /* spline_id = 0 (main track) */
    *(s16 *)(spl + 2) = (s16)N; /* node count */

    /* Build X-sorted order for FUN_00175000 binary search (+0x18 inside each node) */
    u16 order[12];
    for (int i = 0; i < N; i++) order[i] = (u16)i;
    for (int i = 0; i < N - 1; i++) {
        for (int j = i + 1; j < N; j++) {
            if (kPts[order[j]][0] < kPts[order[i]][0]) {
                u16 tmp = order[i]; order[i] = order[j]; order[j] = tmp;
            }
        }
    }

    for (int i = 0; i < N; i++) {
        u8 *nd = spl + 4 + i * 0x20;
        for (int b = 0; b < 0x20; b++) nd[b] = 0;
        *(float *)(nd + 0x00) = kPts[i][0];
        *(float *)(nd + 0x04) = 0.0f;
        *(float *)(nd + 0x08) = kPts[i][1];
        *(float *)(nd + 0x0C) = 1.0f;
        *(s16   *)(nd + 0x10) = (s16)((i + 1) % N); /* next node 0 */
        *(s16   *)(nd + 0x12) = -1;                 /* next node 1 = none */
        *(u16   *)(nd + 0x14) = 0;                  /* flags = normal road */
        *(u8    *)(nd + 0x16) = 0;                  /* corner slowdown = 0 */
        *(u16   *)(nd + 0x18) = order[i];           /* X-sorted lookup index */
    }

    /* Install into global spline slots read by FUN_0017B500 & FUN_00175000 */
    *(volatile u32 *)0x001F2740 = (u32)spl;
    *(volatile u32 *)0x001F2870 = (u32)spl;
    *(volatile s32 *)0x001F28F0 = 1;

    /* Set start/finish spawn position & initial forward vector (+Z North) */
    *(volatile float *)0x001F27E0 =   0.0f;
    *(volatile float *)0x001F27E4 =   0.0f;
    *(volatile float *)0x001F27E8 = -60.0f;
    *(volatile float *)0x001F27EC =   1.0f;

    *(volatile float *)0x001F27F0 =   0.0f;
    *(volatile float *)0x001F27F4 =   0.0f;
    *(volatile float *)0x001F27F8 =   1.0f;
    *(volatile float *)0x001F27FC =   0.0f;
}

/* ============================================================================
 * 3. Native Actor Spawners (Power-Ups, Debuff Mines, Golden Eggs, Bonuses, Props)
 * ============================================================================ */
static void clear_default_track_actors(void) {
    u32 cur = *(volatile u32 *)0x001F25F8;
    while (cur != 0) {
        u32 next = *(volatile u32 *)(cur + 0xA0);
        /* Suppress any track death scripts before killing */
        *(volatile u32 *)(cur + 0xD4) |= 0x20000000u;
        game_kill_actor(cur);
        cur = next;
    }
    *(volatile u32 *)0x001F25F8 = 0;
    *(volatile u32 *)0x001F25F4 = 0;
}

static u32 spawn_powerup_cube(float x, float y, float z) {
    u32 desc[4];
    u32 model_wrap[5];
    u8  tact[0x34];
    for (int i = 0; i < 5; i++) model_wrap[i] = 0;
    for (int i = 0; i < 0x34; i++) tact[i] = 0;

    *(u32 *)(tact + 0x00) = (u32)(g_next_actor_id++);
    tact[0x04]            = 8; /* Actor Type 8 = Power-Up Pickup Cube */
    *(float *)(tact + 0x08) = x;
    *(float *)(tact + 0x0C) = y;
    *(float *)(tact + 0x10) = z;
    *(u32 *)(tact + 0x14) = 0;
    *(u16 *)(tact + 0x26) = 0x0120;

    desc[0] = 0x00181390u; /* FUN_00181390 */
    desc[1] = (u32)model_wrap;
    desc[2] = (u32)tact;
    desc[3] = 0;
    return game_spawn_actor(desc);
}

static u32 spawn_debuff_mine(float x, float y, float z, u8 debuff_id) {
    u32 o3d_id;
    if      (debuff_id == 0) o3d_id = 0x138Du; /* Bad Gas */
    else if (debuff_id == 7) o3d_id = 0x138Eu; /* Oil Slick */
    else if (debuff_id == 2) o3d_id = 0x1391u; /* Freeze */
    else if (debuff_id == 3) o3d_id = 0x1392u; /* Bomb */
    else return 0;

    u32 o3d_res = game_find_res(0x6F336420u, o3d_id);
    if (o3d_res == 0) return 0;

    u32 desc[4];
    u32 model_wrap[5];
    u8  tact[0x38];
    for (int i = 0; i < 5; i++) model_wrap[i] = 0;
    for (int i = 0; i < 0x38; i++) tact[i] = 0;

    model_wrap[2] = o3d_res;

    *(u32 *)(tact + 0x00) = (u32)((g_next_actor_id++) | 0x8000u);
    tact[0x04]            = 5; /* Actor Type 5 = Dropped Hazard/Mine */
    *(float *)(tact + 0x08) = x;
    *(float *)(tact + 0x0C) = y;
    *(float *)(tact + 0x10) = z;
    *(u32 *)(tact + 0x14) = 0;
    *(u16 *)(tact + 0x18) = 1;
    *(u16 *)(tact + 0x1A) = 1;
    tact[0x1C]            = 0;
    tact[0x1D]            = 0;
    *(u32 *)(tact + 0x28) = 0; /* owner = 0 (active immediately against P1!) */
    tact[0x2C]            = debuff_id;
    *(u32 *)(tact + 0x30) = 0; /* drop height/charge = 0 (sits cleanly on floor) */

    desc[0] = 0x00182B10u; /* FUN_00182B10 */
    desc[1] = (u32)model_wrap;
    desc[2] = (u32)tact;
    desc[3] = 0;
    u32 actor = game_spawn_actor(desc);
    if (actor != 0) {
        *(volatile s32 *)(actor + 0xF0) = 0; /* zero arming grace period so it works immediately */
    }
    return actor;
}

static u32 spawn_golden_egg(float x, float y, float z) {
    /* Native Golden Easter Egg model in DA1.TRK is o3d ID 2! */
    u32 o3d_res = game_find_res(0x6F336420u, 2u);
    if (o3d_res == 0) return 0;

    u32 desc[4];
    u32 model_wrap[5];
    u8  tact[0x38];
    for (int i = 0; i < 5; i++) model_wrap[i] = 0;
    for (int i = 0; i < 0x38; i++) tact[i] = 0;

    model_wrap[2] = o3d_res;

    /* Exact Golden Easter Egg tACT parameters verified from DA1.TRK id=52 */
    *(u32 *)(tact + 0x00) = (u32)(g_next_actor_id++);
    tact[0x04]            = 2; /* Actor Type 2 = Smashable Egg/Prop */
    *(float *)(tact + 0x08) = x;
    *(float *)(tact + 0x0C) = y;
    *(float *)(tact + 0x10) = z;
    *(u32 *)(tact + 0x14) = 0x00000480u; /* P1 smashable + env shiny */
    *(u16 *)(tact + 0x18) = 1; /* HP = 1 */
    *(u16 *)(tact + 0x1A) = 1;
    *(u16 *)(tact + 0x24) = 0x0006; /* align/smash flags from DA1 id=52 */
    *(s16 *)(tact + 0x26) = 0;
    tact[0x28]            = 1;
    tact[0x29]            = 0xFF;
    *(s16 *)(tact + 0x2A) = 8;
    *(s16 *)(tact + 0x2C) = 0;
    *(s16 *)(tact + 0x2E) = 0;

    desc[0] = 0x001BDB80u; /* FUN_001BDB80 */
    desc[1] = (u32)model_wrap;
    desc[2] = (u32)tact;
    desc[3] = 0;
    return game_spawn_actor(desc);
}

static u32 spawn_stunt_bonus(float x, float y, float z, s8 bonus_secs) {
    /* Native Stunt Time Bonus model in DA1.TRK is o3d ID 5! */
    u32 o3d_res = game_find_res(0x6F336420u, 5u);
    if (o3d_res == 0) return 0;

    u32 desc[4];
    u32 model_wrap[5];
    u8  tact[0x34];
    for (int i = 0; i < 5; i++) model_wrap[i] = 0;
    for (int i = 0; i < 0x34; i++) tact[i] = 0;

    model_wrap[2] = o3d_res;

    *(u32 *)(tact + 0x00) = (u32)(g_next_actor_id++);
    tact[0x04]            = 0x0B; /* Actor Type 0xB = Stunt Time Bonus */
    *(float *)(tact + 0x08) = x;
    *(float *)(tact + 0x0C) = y;
    *(float *)(tact + 0x10) = z;
    *(u32 *)(tact + 0x14) = 0x00000080u;
    *(u16 *)(tact + 0x26) = 0x0109; /* bit 0 = respawnable! */
    tact[0x28]            = (u8)bonus_secs;

    desc[0] = 0x001817D0u; /* LAB_001817D0 (Type 0xB dispatch) */
    desc[1] = (u32)model_wrap;
    desc[2] = (u32)tact;
    desc[3] = 0;
    return game_spawn_actor(desc);
}

static u32 spawn_destructible_prop(float x, float y, float z) {
    /* Native smashable prop in DA1.TRK is o3d ID 3! */
    u32 o3d_res = game_find_res(0x6F336420u, 3u);
    if (o3d_res == 0) return 0;

    u32 desc[4];
    u32 model_wrap[5];
    u8  tact[0x38];
    for (int i = 0; i < 5; i++) model_wrap[i] = 0;
    for (int i = 0; i < 0x38; i++) tact[i] = 0;

    model_wrap[2] = o3d_res;

    *(u32 *)(tact + 0x00) = (u32)(g_next_actor_id++);
    tact[0x04]            = 2;
    *(float *)(tact + 0x08) = x;
    *(float *)(tact + 0x0C) = y;
    *(float *)(tact + 0x10) = z;
    *(u32 *)(tact + 0x14) = 0x00000080u;
    *(u16 *)(tact + 0x18) = 1;
    *(u16 *)(tact + 0x1A) = 1;
    *(u16 *)(tact + 0x24) = 0x0006;
    tact[0x28]            = 1;
    tact[0x29]            = 0xFF;

    desc[0] = 0x001BDB80u;
    desc[1] = (u32)model_wrap;
    desc[2] = (u32)tact;
    desc[3] = 0;
    return game_spawn_actor(desc);
}

/* ============================================================================
 * 3b. Map Prop Gallery (Zone F): the base track's own breakable props, one per model
 * ============================================================================
 * Arena variants on another retail track (kTracks is_custom == 2, e.g. "SANDBOX ARENA + SE1 PROPS") load that
 * track's resources under the arena terrain. While the track loads, RR_HandleCact creates its actors through
 * actor_create_id(init_args = {class_fn, aRSL table, tACT, node}); gallery_capture() (PS2: JAL hook in
 * RR_HandleCact, native: --wrap=actor_create_id) copies every class-2 record (actor_prop_dispatch, smashable
 * prop) with a model set not seen yet. mod_sandbox_init_hook then kills the track actors as usual and respawns
 * the captured records in a grid in the empty south-west quadrant, unchanged except for the position (y = 0:
 * flag 0x24 bit 0 props snap to the arena floor). Smashed props respawn after 5 s like the golden eggs.
 * Nothing is copied from the disc into the source: the records come from the running game. */
#define GALLERY_MAX      30
#define GALLERY_TACT_MAX 0x78
#define GALLERY_REFS_MAX 4
#define GALLERY_COLS     10

typedef struct {
    u32   actor;          /* live actor (0 = smashed / respawning) */
    float x, z;           /* gallery position */
    int   respawn_cd;
    u32   class_fn;       /* captured init_args[0] */
    u32   tact_len;
    u32   n_refs;
    u32   ref_tag[GALLERY_REFS_MAX];
    u32   ref_node[GALLERY_REFS_MAX]; /* resolved resource nodes (valid while this track is loaded) */
    u32   table[1 + 2 * GALLERY_REFS_MAX];
    u8    tact[GALLERY_TACT_MAX] __attribute__((aligned(16)));
} GallerySlot;

static GallerySlot g_gallery[GALLERY_MAX];
static int         g_gallery_count = 0;     /* slots spawned in the current arena */
static int         g_gallery_captured = 0;  /* records captured during the current track load */
static int         g_gallery_seen = 0;      /* class-2 records seen during the current track load (incl. duplicates) */
static int         g_gallery_armed = 0;     /* 1 = next capture starts a new track load */
static int         g_gallery_reset = 0;     /* tests write 1: every gallery prop is respawned fresh in place */

static void gallery_capture(const u32 *init_args) {
    if (g_custom_map_active != 2) return;
    const u8 *tact = (const u8 *)init_args[2];
    const u32 *table = (const u32 *)init_args[1];
    if (tact == 0 || table == 0 || tact[4] != 2) return;
    if (g_gallery_armed) {   /* first capture of a new load: drop the previous track's records */
        g_gallery_armed = 0;
        g_gallery_captured = 0;
        g_gallery_seen = 0;
    }
    g_gallery_seen++;
    u32 n = table[0];
    if (n > GALLERY_REFS_MAX) n = GALLERY_REFS_MAX;
    for (int i = 0; i < g_gallery_captured; i++) {   /* one slot per model set */
        GallerySlot *s = &g_gallery[i];
        int same = (s->n_refs == n);
        for (u32 k = 0; same && k < n; k++) same = (s->ref_node[k] == table[2 + 2 * k]);
        if (same) return;
    }
    if (g_gallery_captured >= GALLERY_MAX) return;
    GallerySlot *s = &g_gallery[g_gallery_captured++];
    u32 len = *(const u32 *)(tact - 4);   /* sub-chunk size: tact = chunk + 8 */
    len = (len > 8) ? len - 8 : 0;
    if (len > GALLERY_TACT_MAX) len = GALLERY_TACT_MAX;
    for (u32 i = 0; i < GALLERY_TACT_MAX; i++) s->tact[i] = (i < len) ? tact[i] : 0;
    s->tact_len = len;
    s->class_fn = init_args[0];
    s->n_refs = n;
    for (u32 k = 0; k < GALLERY_REFS_MAX; k++) {
        s->ref_tag[k]  = (k < n) ? table[1 + 2 * k] : 0;
        s->ref_node[k] = (k < n) ? table[2 + 2 * k] : 0;
    }
    s->actor = 0;
    s->respawn_cd = 0;
}

static u32 gallery_spawn_slot(GallerySlot *s) {
    u32 desc[4];
    s->table[0] = s->n_refs;
    for (u32 k = 0; k < s->n_refs; k++) {
        s->table[1 + 2 * k] = s->ref_tag[k];
        s->table[2 + 2 * k] = s->ref_node[k];
    }
    *(u32 *)(s->tact + 0x00) = (u32)(g_next_actor_id++);
    *(float *)(s->tact + 0x08) = s->x;
    *(float *)(s->tact + 0x0C) = 0.0f;
    *(float *)(s->tact + 0x10) = s->z;
    desc[0] = s->class_fn;
    desc[1] = (u32)s->table;
    desc[2] = (u32)s->tact;
    desc[3] = 0;
    return game_spawn_actor(desc);
}

/* Zone F: 3 rows of 10 in the south-west quadrant (x -100..-41.5, z -104 / -86 / -68), clear of the AI spline
 * (east/south loop), the spawn point (0, -60) and Zones A-E. Each prop has a free 18 m lane to its south. */
static void populate_gallery(void) {
    g_gallery_count = 0;
    if (g_gallery_armed) g_gallery_captured = 0;   /* nothing captured during this load */
    if (g_custom_map_active != 2) return;
    for (int i = 0; i < g_gallery_captured; i++) {
        GallerySlot *s = &g_gallery[i];
        s->x = -100.0f + 6.5f * (float)(i % GALLERY_COLS);
        s->z = -104.0f + 18.0f * (float)(i / GALLERY_COLS);
        s->respawn_cd = 0;
        s->actor = gallery_spawn_slot(s);
        g_gallery_count++;
    }
    g_gallery_armed = 1;   /* a reload re-captures (resource nodes change) */
}

/* Actors the loaded retail track keeps spawning or driving outside the arena grid (traffic paths, DA2's cluster
   props) get last-ground-poly (+0xB4) = 0 from track_query_ground. Retail never has such an actor:
   scene_update_actor_sounds reads poly+8 / poly+0xA unchecked (PS2: kernel RAM garbage, native: access violation).
   HOOK 8 runs this right before that pass: such actors get the arena floor quad (vis zone 0) like any actor on it. */
static void gallery_fix_null_ground_polys(void) {
    if (g_custom_map_active != 2 || g_arena_floor_poly == 0) return;
    for (u32 a = *(volatile u32 *)0x001F25F8; a != 0; a = *(volatile u32 *)(a + 0xA0)) {
        if (*(volatile s32 *)(a + 0xB0) > 0 && *(volatile u32 *)(a + 0xB4) == 0)
            *(volatile u32 *)(a + 0xB4) = g_arena_floor_poly;
    }
}

static void gallery_update(void) {
    if (g_gallery_reset) {   /* fresh copies at the gallery spots (pushed / damaged props are replaced) */
        g_gallery_reset = 0;
        for (int i = 0; i < g_gallery_count; i++) {
            GallerySlot *s = &g_gallery[i];
            u32 a = s->actor;
            if (a != 0 && *(volatile s32 *)(a + 0xB0) > 0 && *(volatile s16 *)(a + 0xC4) >= 0) {
                *(volatile u32 *)(a + 0xD4) |= 0x20000000u;   /* no death script (clear_default_track_actors) */
                game_kill_actor(a);
            }
            s->respawn_cd = 0;
            s->actor = gallery_spawn_slot(s);
        }
        return;
    }
    for (int i = 0; i < g_gallery_count; i++) {
        GallerySlot *s = &g_gallery[i];
        u32 a = s->actor;
        int alive = (a != 0) && (*(volatile s32 *)(a + 0xB0) > 0) && (*(volatile s16 *)(a + 0xC4) >= 0);
        if (!alive) {
            s->actor = 0;
            if (++s->respawn_cd >= 300) {
                s->respawn_cd = 0;
                s->actor = gallery_spawn_slot(s);
            }
        }
    }
}

static void populate_sandbox_objects(void) {
    g_next_actor_id = 3000;

    /* ---- ZONE A: ALL 12 Dedicated Power-Up Pickups (2 neat rows right ahead of spawn!) ----
     * Row 1 (Z = -42): Power-Ups 0..5 (Bad Gas, Power Surge, Freeze, Bomb, Joker, Twister)
     * Row 2 (Z = -32): Power-Ups 6..11 (Nitro, Oil Slick, Shield, Shockwave, Super Grip, Storm Cloud)
     */
    static const float kPupColors[12][3] = {
        { 0.50f, 0.85f, 0.10f }, /* 0: Bad Gas (toxic green) */
        { 1.00f, 0.45f, 0.05f }, /* 1: Power Surge (orange) */
        { 0.20f, 0.85f, 1.00f }, /* 2: Freeze (ice cyan) */
        { 1.00f, 0.15f, 0.15f }, /* 3: Bomb (red) */
        { 0.90f, 0.25f, 1.00f }, /* 4: Joker (magenta) */
        { 0.70f, 0.75f, 0.85f }, /* 5: Twister (storm silver) */
        { 0.10f, 0.55f, 1.00f }, /* 6: Nitro (electric blue) */
        { 0.25f, 0.22f, 0.30f }, /* 7: Oil Slick (dark oil) */
        { 0.20f, 1.00f, 0.55f }, /* 8: Shield (emerald) */
        { 1.00f, 0.90f, 0.15f }, /* 9: Shockwave (yellow) */
        { 0.10f, 0.90f, 0.20f }, /* 10: Super Grip (green) */
        { 0.45f, 0.35f, 0.95f }, /* 11: Storm Cloud (indigo) */
    };
    static const float kRowX[6] = { -16.0f, -10.0f, -4.0f, 4.0f, 10.0f, 16.0f };

    for (int i = 0; i < NUM_FIXED_PUPS; i++) {
        float px = kRowX[i % 6];
        float pz = (i < 6) ? -42.0f : -32.0f;
        g_fixed_pups[i].x      = px;
        g_fixed_pups[i].y      = 0.0f;
        g_fixed_pups[i].z      = pz;
        g_fixed_pups[i].pup_id = (u8)i;
        g_fixed_pups[i].r      = kPupColors[i][0];
        g_fixed_pups[i].g      = kPupColors[i][1];
        g_fixed_pups[i].b      = kPupColors[i][2];
        g_fixed_pups[i].actor  = spawn_powerup_cube(px, 0.0f, pz);
    }

    /* Bonus: 4 Random Power-Up Cubes scattered near the ramps */
    spawn_powerup_cube(  0.0f, 0.0f,  14.0f);
    spawn_powerup_cube(-33.0f, 0.0f, -22.0f);
    spawn_powerup_cube( 33.0f, 0.0f, -22.0f);
    spawn_powerup_cube(  0.0f, 0.0f,  82.0f);

    /* ---- ZONE B: ALL 4 Droppable Debuff Mines live on the ground (2 sets = 8 pads!) ----
     * Set 1 (right-front of spawn, Z = -48): X = +12, +17, +22, +27
     * Set 2 (midfield speed test,  Z =  +12): X = -20, -14, +14, +20
     */
    static const struct { float x, z; u8 id; float r, g, b; } kHazDef[NUM_HAZARD_PADS] = {
        {  12.0f, -48.0f, 0, 0.55f, 0.90f, 0.10f }, /* Bad Gas */
        {  17.0f, -48.0f, 7, 0.30f, 0.25f, 0.35f }, /* Oil Slick */
        {  22.0f, -48.0f, 2, 0.20f, 0.85f, 1.00f }, /* Freeze */
        {  27.0f, -48.0f, 3, 1.00f, 0.15f, 0.10f }, /* Bomb */
        { -20.0f,  12.0f, 0, 0.55f, 0.90f, 0.10f }, /* Bad Gas #2 */
        { -14.0f,  12.0f, 7, 0.30f, 0.25f, 0.35f }, /* Oil Slick #2 */
        {  14.0f,  12.0f, 2, 0.20f, 0.85f, 1.00f }, /* Freeze #2 */
        {  20.0f,  12.0f, 3, 1.00f, 0.15f, 0.10f }, /* Bomb #2 */
    };
    for (int i = 0; i < NUM_HAZARD_PADS; i++) {
        g_hazard_pads[i].x          = kHazDef[i].x;
        g_hazard_pads[i].y          = 0.0f;
        g_hazard_pads[i].z          = kHazDef[i].z;
        g_hazard_pads[i].debuff_id  = kHazDef[i].id;
        g_hazard_pads[i].respawn_cd = 0;
        g_hazard_pads[i].r          = kHazDef[i].r;
        g_hazard_pads[i].g          = kHazDef[i].g;
        g_hazard_pads[i].b          = kHazDef[i].b;
        g_hazard_pads[i].actor      = spawn_debuff_mine(kHazDef[i].x, 0.0f, kHazDef[i].z, kHazDef[i].id);
    }

    /* Zones C-E use DA1.TRK models (o3d #2/#3/#5): only on the DA1 arena (on another base track those ids
     * are that track's own models) */
    if (g_custom_map_active != 1) return;

    /* ---- ZONE C: 6 Smashable Golden Easter Eggs (3 on plain left-front + 3 on ramps!) ---- */
    static const float kEggPos[NUM_EGG_PADS][3] = {
        { -14.0f, 0.0f, -48.0f }, /* Showcase Egg #1 (left-front of spawn) */
        { -20.0f, 0.0f, -48.0f }, /* Showcase Egg #2 */
        { -26.0f, 0.0f, -48.0f }, /* Showcase Egg #3 */
        {   0.0f, 2.8f,  -4.0f }, /* Perched on Center Warmup Ramp crest! */
        {   0.0f, 8.0f,  63.0f }, /* Perched on MEGA RAMP peak! */
        {  33.0f, 3.6f,   9.0f }, /* Perched on Right Tabletop deck! */
    };
    for (int i = 0; i < NUM_EGG_PADS; i++) {
        g_egg_pads[i].x          = kEggPos[i][0];
        g_egg_pads[i].y          = kEggPos[i][1];
        g_egg_pads[i].z          = kEggPos[i][2];
        g_egg_pads[i].respawn_cd = 0;
        g_egg_pads[i].actor      = spawn_golden_egg(kEggPos[i][0], kEggPos[i][1], kEggPos[i][2]);
    }

    /* ---- ZONE D: 6 Stunt Time Bonus Pickups (spinning +1s..+5s!) ---- */
    spawn_stunt_bonus( -6.0f, 0.0f, -48.0f, 5);
    spawn_stunt_bonus(  6.0f, 0.0f, -48.0f, 5);
    spawn_stunt_bonus(  0.0f, 0.0f,   8.0f, 3);
    spawn_stunt_bonus(-33.0f, 3.0f,   7.0f, 5); /* Mid-air off Corkscrew ramp! */
    spawn_stunt_bonus( 33.0f, 3.8f,   5.0f, 3); /* On Tabletop deck! */
    spawn_stunt_bonus(-66.0f, 4.9f,  34.0f, 5); /* Crest of West Spine! */

    /* ---- ZONE E: 8 Destructible Props (Bowling / Smash Alley on the East!) ---- */
    for (int i = 0; i < 4; i++) {
        spawn_destructible_prop(46.0f, 0.0f, -40.0f + (float)i * 6.0f);
        spawn_destructible_prop(52.0f, 0.0f, -37.0f + (float)i * 6.0f);
    }
}

/* ============================================================================
 * 4. Per-Frame Auto-Respawner & Proximity Label Helper
 * ============================================================================ */
static void mark_all_actors_always_visible(void) {
    /* Force bit 0x20 (ALWAYS_VISIBLE in FUN_0016B160) on every live actor (cars, pickups, eggs, mines)
     * so nothing can EVER be frustum-culled by DA1.TRK's old visibility zones! */
    u32 cur = *(volatile u32 *)0x001F25F8;
    int guard = 0;
    while (cur != 0 && guard < 256) {
        *(volatile u32 *)(cur + 0xD4) |= 0x20u;
        cur = *(volatile u32 *)(cur + 0xA0);
        guard++;
    }
}

static void sandbox_update_objects(void) {
    if (!g_custom_map_active) return;

    /* Keep every live actor (including dynamically spawned effects/cars/respawns) always visible */
    mark_all_actors_always_visible();

    /* Hard arena containment safety net: if P1 ever flies over a wall on a huge stunt, bounce back inside! */
    u32 p1_car = *(volatile u32 *)0x001F22A0;
    if (p1_car != 0) {
        u32 phys = *(volatile u32 *)(p1_car + 0xEC);
        u32 body = (phys != 0) ? *(volatile u32 *)(phys + 0x0C) : 0;
        if (body != 0) {
            float bx = *(volatile float *)(body + 0xD0);
            float bz = *(volatile float *)(body + 0xD8);
            int clamped = 0;
            if (bx < -114.5f) { bx = -114.5f; *(volatile float *)(body + 0x60) =  1.2f; clamped = 1; }
            if (bx >  114.5f) { bx =  114.5f; *(volatile float *)(body + 0x60) = -1.2f; clamped = 1; }
            if (bz < -114.5f) { bz = -114.5f; *(volatile float *)(body + 0x68) =  1.2f; clamped = 1; }
            if (bz >  114.5f) { bz =  114.5f; *(volatile float *)(body + 0x68) = -1.2f; clamped = 1; }
            if (clamped) {
                *(volatile float *)(body + 0xD0) = bx;
                *(volatile float *)(body + 0xD8) = bz;
                *(volatile float *)(phys + 0xA90) = bx;
                *(volatile float *)(phys + 0xA98) = bz;
            }
        }
    }

    /* Monitor the 8 droppable debuff pads: respawn 3s after being triggered */
    for (int i = 0; i < NUM_HAZARD_PADS; i++) {
        u32 a = g_hazard_pads[i].actor;
        int alive = (a != 0) && (*(volatile s32 *)(a + 0xB0) > 0) && (*(volatile s16 *)(a + 0xC4) >= 0);
        if (!alive) {
            g_hazard_pads[i].actor = 0;
            g_hazard_pads[i].respawn_cd++;
            if (g_hazard_pads[i].respawn_cd >= 180) {
                g_hazard_pads[i].respawn_cd = 0;
                g_hazard_pads[i].actor = spawn_debuff_mine(
                    g_hazard_pads[i].x, g_hazard_pads[i].y, g_hazard_pads[i].z,
                    g_hazard_pads[i].debuff_id);
            }
        }
    }

    /* Zone F map-prop gallery (arena on another base track): respawn 5s after being smashed */
    gallery_update();
    if (g_custom_map_active != 1) return;   /* the eggs are DA1-only */

    /* Monitor the 6 Golden Easter Eggs: respawn 5s after being smashed */
    for (int i = 0; i < NUM_EGG_PADS; i++) {
        u32 a = g_egg_pads[i].actor;
        int alive = (a != 0) && (*(volatile s32 *)(a + 0xB0) > 0) && (*(volatile s16 *)(a + 0xC4) >= 0);
        if (!alive) {
            g_egg_pads[i].actor = 0;
            g_egg_pads[i].respawn_cd++;
            if (g_egg_pads[i].respawn_cd >= 300) {
                g_egg_pads[i].respawn_cd = 0;
                g_egg_pads[i].actor = spawn_golden_egg(
                    g_egg_pads[i].x, g_egg_pads[i].y, g_egg_pads[i].z);
            }
        }
    }
}

/* Returns a short string describing the nearest sandbox pad within 5.5 units of car, or NULL */
static const char *sandbox_get_nearby_label(float cx, float cz) {
    if (!g_custom_map_active) return 0;

    float best_d2 = 30.0f; /* radius ~5.5 units */
    const char *best = 0;

    for (int i = 0; i < NUM_FIXED_PUPS; i++) {
        float dx = cx - g_fixed_pups[i].x;
        float dz = cz - g_fixed_pups[i].z;
        float d2 = dx * dx + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = kPowerUpNames[g_fixed_pups[i].pup_id];
        }
    }
    for (int i = 0; i < NUM_HAZARD_PADS; i++) {
        float dx = cx - g_hazard_pads[i].x;
        float dz = cz - g_hazard_pads[i].z;
        float d2 = dx * dx + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            u8 did = g_hazard_pads[i].debuff_id;
            if      (did == 0) best = "HAZARD: Bad Gas Mine (Blown Engine)";
            else if (did == 7) best = "HAZARD: Oil Slick Mine (Sliding)";
            else if (did == 2) best = "HAZARD: Freeze Mine (Ice Block)";
            else               best = "HAZARD: Explosive Bomb Mine";
        }
    }
    for (int i = 0; i < NUM_EGG_PADS; i++) {
        float dx = cx - g_egg_pads[i].x;
        float dz = cz - g_egg_pads[i].z;
        float d2 = dx * dx + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = "GOLDEN EASTER EGG (Smash Me!)";
        }
    }
    return best;
}

/* ============================================================================
 * 5. Hardware Z-Buffered 3D Arena Renderer with Exact 5-Plane Homogeneous Clipping
 *    - Clips every triangle mathematically against Near (w>=0.55) and the PS2 GS
 *      viewport guardband ([1680..2416] x [1820..2276]) BEFORE submitting to FUN_0016FD80
 *      using an Identity matrix (w=1.0).
 *    - Guarantees ZERO wrapped 16-bit coordinate artifacts, ZERO near-plane holes,
 *      ZERO Z-buffer overflows, and uses < 15 KB of the 104 KB DMA buffer!
 * ============================================================================ */
typedef struct {
    float x, y, z, w;
} ClipV4;

static void batch_flush(void) {
    if (g_batch_count <= 0) return;
    u32 imm_ctx = *(volatile u32 *)0x001EB0B0;
    if (imm_ctx != 0) {
        u32 dma_blk = *(volatile u32 *)(imm_ctx + 0x80);
        if (dma_blk != 0) {
            s32 cur_words = *(volatile s32 *)(dma_blk + 8);
            s32 need_words = 20 + g_batch_count * 12;
            if (cur_words + need_words <= 20000) {
                game_render_3d(3u, g_vbuf, g_cbuf, 0, g_batch_count);
            }
        }
    }
    g_batch_count = 0;
}

static inline ClipV4 xform_clip(const float *m, float x, float y, float z) {
    ClipV4 v;
    v.x = m[0] * x + m[4] * y + m[8]  * z + m[12];
    v.y = m[1] * x + m[5] * y + m[9]  * z + m[13];
    v.z = m[2] * x + m[6] * y + m[10] * z + m[14];
    v.w = m[3] * x + m[7] * y + m[11] * z + m[15];
    return v;
}

/* Signed distance to clipping plane (inside when >= 0):
 *   plane 0: w - 0.55f            (Near plane)
 *   plane 1: x - 1680.0f * w      (Left guardband)
 *   plane 2: 2416.0f * w - x      (Right guardband)
 *   plane 3: y - 1820.0f * w      (Top guardband)
 *   plane 4: 2276.0f * w - y      (Bottom guardband)
 */
static inline float clip_dist(const ClipV4 *v, int plane) {
    switch (plane) {
        case 0: return v->w - 0.55f;
        case 1: return v->x - 1680.0f * v->w;
        case 2: return 2416.0f * v->w - v->x;
        case 3: return v->y - 1820.0f * v->w;
        default: return 2276.0f * v->w - v->y;
    }
}

static int clip_poly_plane(const ClipV4 *in, int n_in, ClipV4 *out, int plane) {
    if (n_in <= 0) return 0;
    int n_out = 0;
    const ClipV4 *prev = &in[n_in - 1];
    float dp = clip_dist(prev, plane);

    for (int i = 0; i < n_in; i++) {
        const ClipV4 *cur = &in[i];
        float dc = clip_dist(cur, plane);
        int in_p = (dp >= 0.0f);
        int in_c = (dc >= 0.0f);

        if (in_p != in_c) {
            float denom = dp - dc;
            float t = (denom != 0.0f) ? (dp / denom) : 0.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            ClipV4 *dst = &out[n_out++];
            dst->x = prev->x + (cur->x - prev->x) * t;
            dst->y = prev->y + (cur->y - prev->y) * t;
            dst->z = prev->z + (cur->z - prev->z) * t;
            dst->w = prev->w + (cur->w - prev->w) * t;
        }
        if (in_c) {
            out[n_out++] = *cur;
        }
        prev = cur;
        dp = dc;
    }
    return n_out;
}

static inline void project_clipped_vert(const ClipV4 *v, float *dst4) {
    float inv_w = 1.0f / v->w;
    float sx = v->x * inv_w;
    float sy = v->y * inv_w;
    float sz = v->z * inv_w;
    /* Clamp strictly inside valid PS2 GS 12.4 XY and 24-bit Z range */
    if (sx < 1600.0f) sx = 1600.0f; else if (sx > 2496.0f) sx = 2496.0f;
    if (sy < 1760.0f) sy = 1760.0f; else if (sy > 2336.0f) sy = 2336.0f;
    if (sz < 2.0f)    sz = 2.0f;    else if (sz > 16700000.0f) sz = 16700000.0f;
    dst4[0] = sx;
    dst4[1] = sy;
    dst4[2] = sz;
    dst4[3] = 1.0f;
}

static void batch_push_tri(const float *cam_m,
                           float x0, float y0, float z0,
                           float x1, float y1, float z1,
                           float x2, float y2, float z2,
                           float r, float g, float b) {
    ClipV4 bufA[10], bufB[10];
    bufA[0] = xform_clip(cam_m, x0, y0, z0);
    bufA[1] = xform_clip(cam_m, x1, y1, z1);
    bufA[2] = xform_clip(cam_m, x2, y2, z2);

    /* Fast reject if all 3 vertices are behind near plane */
    if (bufA[0].w <= 0.55f && bufA[1].w <= 0.55f && bufA[2].w <= 0.55f) return;

    int n = 3;
    n = clip_poly_plane(bufA, n, bufB, 0); if (n < 3) return;
    n = clip_poly_plane(bufB, n, bufA, 1); if (n < 3) return;
    n = clip_poly_plane(bufA, n, bufB, 2); if (n < 3) return;
    n = clip_poly_plane(bufB, n, bufA, 3); if (n < 3) return;
    n = clip_poly_plane(bufA, n, bufB, 4); if (n < 3) return;

    /* Project clipped polygon vertices once */
    float p[10][4];
    for (int i = 0; i < n; i++) {
        project_clipped_vert(&bufB[i], p[i]);
    }

    /* Fan-triangulate the clipped convex polygon */
    for (int i = 1; i + 1 < n; i++) {
        if (g_batch_count + 3 > MAX_BATCH_VERTS) {
            batch_flush();
        }
        int base = g_batch_count * 4;
        g_vbuf[base + 0] = p[0][0];   g_vbuf[base + 1] = p[0][1];   g_vbuf[base + 2] = p[0][2];   g_vbuf[base + 3] = 1.0f;
        g_vbuf[base + 4] = p[i][0];   g_vbuf[base + 5] = p[i][1];   g_vbuf[base + 6] = p[i][2];   g_vbuf[base + 7] = 1.0f;
        g_vbuf[base + 8] = p[i+1][0]; g_vbuf[base + 9] = p[i+1][1]; g_vbuf[base +10] = p[i+1][2]; g_vbuf[base +11] = 1.0f;

        g_cbuf[base + 0] = r; g_cbuf[base + 1] = g; g_cbuf[base + 2] = b; g_cbuf[base + 3] = 0.5f;
        g_cbuf[base + 4] = r; g_cbuf[base + 5] = g; g_cbuf[base + 6] = b; g_cbuf[base + 7] = 0.5f;
        g_cbuf[base + 8] = r; g_cbuf[base + 9] = g; g_cbuf[base +10] = b; g_cbuf[base +11] = 0.5f;
        g_batch_count += 3;
    }
}

static void batch_push_quad(const float *cam_m,
                            float x0, float y0, float z0,
                            float x1, float y1, float z1,
                            float x2, float y2, float z2,
                            float x3, float y3, float z3,
                            float r, float g, float b) {
    batch_push_tri(cam_m, x0, y0, z0, x1, y1, z1, x2, y2, z2, r, g, b);
    batch_push_tri(cam_m, x0, y0, z0, x2, y2, z2, x3, y3, z3, r, g, b);
}

static void sandbox_render_world(u32 cam_ptr) {
    if (cam_ptr == 0) return;

    u32 gs_ctx  = *(volatile u32 *)0x001E9BA0;
    u32 imm_ctx = *(volatile u32 *)0x001EB0B0;
    if (gs_ctx == 0 || imm_ctx == 0) return;

    /* Re-enable hardware Z-test (TEST_1 = 0x5180A: ZTE=1, ZTST=GEQUAL, ATE=1, ATST=GREATER)
     * because FUN_00161DC0 (skybox) leaves GS in ZTST=ALWAYS mode! */
    *(volatile u32 *)(gs_ctx + 0x2C0) = 0x0005180Au;
    *(volatile u32 *)(gs_ctx + 0x2C4) = 0u;
    *(volatile u32 *)(gs_ctx + 0x330) |= 0x02000000u;
    *(volatile u32 *)(gs_ctx + 0x380) = 0x0005180Au;
    *(volatile u32 *)(gs_ctx + 0x384) = 0u;
    *(volatile u32 *)(gs_ctx + 0x3F0) |= 0x02000000u;
    game_gs_flush();
    s32 qwc = *(volatile s32 *)(gs_ctx + 0x608);
    if (qwc != 0) {
        game_gs_send(*(volatile u32 *)(gs_ctx + 0x574), (u32)qwc);
        *(volatile s32 *)(gs_ctx + 0x610) += qwc;
        *(volatile u32 *)(gs_ctx + 0x574) =
            *(volatile u32 *)(gs_ctx + 0x570) +
            (u32)(*(volatile s32 *)(gs_ctx + 0x614)) * 160000u +
            (u32)(*(volatile s32 *)(gs_ctx + 0x610)) * 16u;
        *(volatile s32 *)(gs_ctx + 0x608) = 0;
    }

    /* Read camera's World->GS-Screen matrix at cam_ptr + 0x140 for our CPU homogeneous clipper,
     * and hand FUN_0016FD80 an Identity matrix so our clipped (sx, sy, sz, 1.0) pass straight to GS! */
    const float *cam_m = (const float *)(cam_ptr + 0x140u);

    u32 saved_mtx = *(volatile u32 *)(imm_ctx + 0x90);
    *(volatile u32 *)(imm_ctx + 0x90) = (u32)kIdentityMtx;
    g_batch_count = 0;

    /* 0. CLEAN BLUE-SKY HORIZON BACKDROP (fills the empty band behind barriers at far Z = 10.0) */
    {
        /* Screen viewport is X: 1792..2304, Y: 1936..2160. Draw a bright sky quad at far Z! */
        int base = 0;
        float sky_r = 0.28f, sky_g = 0.58f, sky_b = 0.90f;
        float hor_r = 0.72f, hor_g = 0.84f, hor_b = 0.96f;
        /* Upper-to-horizon sky band (Y 1936..2090) */
        g_vbuf[base+ 0]=1792.0f; g_vbuf[base+ 1]=1936.0f; g_vbuf[base+ 2]=4.0f; g_vbuf[base+ 3]=1.0f;
        g_vbuf[base+ 4]=2304.0f; g_vbuf[base+ 5]=1936.0f; g_vbuf[base+ 6]=4.0f; g_vbuf[base+ 7]=1.0f;
        g_vbuf[base+ 8]=2304.0f; g_vbuf[base+ 9]=2160.0f; g_vbuf[base+10]=4.0f; g_vbuf[base+11]=1.0f;
        g_cbuf[base+ 0]=sky_r;   g_cbuf[base+ 1]=sky_g;   g_cbuf[base+ 2]=sky_b; g_cbuf[base+ 3]=0.5f;
        g_cbuf[base+ 4]=sky_r;   g_cbuf[base+ 5]=sky_g;   g_cbuf[base+ 6]=sky_b; g_cbuf[base+ 7]=0.5f;
        g_cbuf[base+ 8]=hor_r;   g_cbuf[base+ 9]=hor_g;   g_cbuf[base+10]=hor_b; g_cbuf[base+11]=0.5f;

        g_vbuf[base+12]=1792.0f; g_vbuf[base+13]=1936.0f; g_vbuf[base+14]=4.0f; g_vbuf[base+15]=1.0f;
        g_vbuf[base+16]=2304.0f; g_vbuf[base+17]=2160.0f; g_vbuf[base+18]=4.0f; g_vbuf[base+19]=1.0f;
        g_vbuf[base+20]=1792.0f; g_vbuf[base+21]=2160.0f; g_vbuf[base+22]=4.0f; g_vbuf[base+23]=1.0f;
        g_cbuf[base+12]=sky_r;   g_cbuf[base+13]=sky_g;   g_cbuf[base+14]=sky_b; g_cbuf[base+15]=0.5f;
        g_cbuf[base+16]=hor_r;   g_cbuf[base+17]=hor_g;   g_cbuf[base+18]=hor_b; g_cbuf[base+19]=0.5f;
        g_cbuf[base+20]=hor_r;   g_cbuf[base+21]=hor_g;   g_cbuf[base+22]=hor_b; g_cbuf[base+23]=0.5f;
        g_batch_count = 6;
    }

    /* 1. GIANT 240x240 CHECKERBOARD ASPHALT PLAIN (15x15 grid of 16x16 tiles — exact clipped!) */
    const float TILE = 16.0f;
    for (int tz = 0; tz < 15; tz++) {
        float z0 = -120.0f + (float)tz * TILE;
        float z1 = z0 + TILE;
        for (int tx = 0; tx < 15; tx++) {
            float x0 = -120.0f + (float)tx * TILE;
            float x1 = x0 + TILE;

            int is_runway = (tx == 7); /* center strip [-8, +8] */
            int checker = (tx + tz) & 1;
            float r, g, b;
            if (is_runway) {
                r = checker ? 0.36f : 0.28f;
                g = checker ? 0.38f : 0.30f;
                b = checker ? 0.42f : 0.34f;
            } else {
                r = checker ? 0.24f : 0.17f;
                g = checker ? 0.26f : 0.19f;
                b = checker ? 0.30f : 0.22f;
            }
            batch_push_quad(cam_m, x0, 0.0f, z0, x0, 0.0f, z1, x1, 0.0f, z1, x1, 0.0f, z0, r, g, b);
        }
    }

    /* 2. COLOR-CODED FLOOR PADS under Power-Ups, Hazards & Golden Eggs */
    for (int i = 0; i < NUM_FIXED_PUPS; i++) {
        float px = g_fixed_pups[i].x, pz = g_fixed_pups[i].z;
        batch_push_quad(cam_m,
                        px - 1.6f, 0.05f, pz - 1.6f,
                        px - 1.6f, 0.05f, pz + 1.6f,
                        px + 1.6f, 0.05f, pz + 1.6f,
                        px + 1.6f, 0.05f, pz - 1.6f,
                        g_fixed_pups[i].r, g_fixed_pups[i].g, g_fixed_pups[i].b);
    }
    for (int i = 0; i < NUM_HAZARD_PADS; i++) {
        float px = g_hazard_pads[i].x, pz = g_hazard_pads[i].z;
        batch_push_quad(cam_m,
                        px - 1.4f, 0.05f, pz - 1.4f,
                        px - 1.4f, 0.05f, pz + 1.4f,
                        px + 1.4f, 0.05f, pz + 1.4f,
                        px + 1.4f, 0.05f, pz - 1.4f,
                        g_hazard_pads[i].r, g_hazard_pads[i].g, g_hazard_pads[i].b);
    }
    for (int i = 0; i < NUM_EGG_PADS; i++) {
        if (g_egg_pads[i].y < 0.5f) {
            float px = g_egg_pads[i].x, pz = g_egg_pads[i].z;
            batch_push_quad(cam_m,
                            px - 1.5f, 0.05f, pz - 1.5f,
                            px - 1.5f, 0.05f, pz + 1.5f,
                            px + 1.5f, 0.05f, pz + 1.5f,
                            px + 1.5f, 0.05f, pz - 1.5f,
                            1.00f, 0.85f, 0.10f);
        }
    }

    /* 3. ALL STUNT RAMPS (exact 1:1 match with GrPi collision geometry + solid side skirts!) */
    for (int i = 0; i < NUM_RAMPS; i++) {
        const RampQuad *r = &kRamps[i];
        batch_push_quad(cam_m,
                        r->x0, r->y00 + 0.03f, r->z0,
                        r->x0, r->y01 + 0.03f, r->z1,
                        r->x1, r->y11 + 0.03f, r->z1,
                        r->x1, r->y10 + 0.03f, r->z0,
                        r->r, r->g, r->b);

        if (r->y00 > 0.01f || r->y01 > 0.01f) {
            batch_push_quad(cam_m,
                            r->x0, 0.0f,   r->z0,
                            r->x0, r->y00, r->z0,
                            r->x0, r->y01, r->z1,
                            r->x0, 0.0f,   r->z1,
                            r->sr, r->sg, r->sb);
        }
        if (r->y10 > 0.01f || r->y11 > 0.01f) {
            batch_push_quad(cam_m,
                            r->x1, 0.0f,   r->z1,
                            r->x1, r->y11, r->z1,
                            r->x1, r->y10, r->z0,
                            r->x1, 0.0f,   r->z0,
                            r->sr, r->sg, r->sb);
        }
        if (r->y01 > 0.1f || r->y11 > 0.1f) {
            batch_push_quad(cam_m,
                            r->x0, 0.0f,   r->z1,
                            r->x0, r->y01, r->z1,
                            r->x1, r->y11, r->z1,
                            r->x1, 0.0f,   r->z1,
                            r->sr * 0.8f, r->sg * 0.8f, r->sb * 0.8f);
        }
    }

    /* 4. RED & WHITE RACING BARRIER PERIMETER WALLS (sealed 100% from -116 to +116, ZERO corner gaps!) */
    const float WH = 2.6f;
    const float WSTEP = 14.5f; /* 16 * 14.5 = 232.0 exactly (-116 .. +116)! */
    for (int s = 0; s < 16; s++) {
        float a = -116.0f + (float)s * WSTEP;
        float b = a + WSTEP;
        int red = (s & 1);
        float cr = red ? 0.90f : 0.92f;
        float cg = red ? 0.16f : 0.92f;
        float cb = red ? 0.14f : 0.92f;
        batch_push_quad(cam_m, a, 0.0f, 116.0f, a, WH, 116.0f, b, WH, 116.0f, b, 0.0f, 116.0f, cr, cg, cb);
        batch_push_quad(cam_m, b, 0.0f,-116.0f, b, WH,-116.0f, a, WH,-116.0f, a, 0.0f,-116.0f, cr, cg, cb);
        batch_push_quad(cam_m,-116.0f, 0.0f, a,-116.0f, WH, a,-116.0f, WH, b,-116.0f, 0.0f, b, cr, cg, cb);
        batch_push_quad(cam_m, 116.0f, 0.0f, b, 116.0f, WH, b, 116.0f, WH, a, 116.0f, 0.0f, a, cr, cg, cb);
    }

    batch_flush();
    *(volatile u32 *)(imm_ctx + 0x90) = saved_mtx;
}

/* ============================================================================
 * 6. THREE NEW JAL HOOKS FOR CUSTOM MAP (wired in inject_mod.py)
 * ============================================================================ */

/* HOOK 4: FUN_001670A0 @ 0x001671B0 (jal 0x0017B500) — Init Custom Map before cars spawn! */
static void mod_sandbox_init_hook(void) {
    if (g_custom_map_active) {
        clear_default_track_actors();
        build_custom_collision_mesh();
        build_custom_spline();
    }

    /* Spawn player & AI cars on the track / custom sandbox arena! */
    orig_spawn_cars();

    if (g_custom_map_active) {
        populate_sandbox_objects();
        populate_gallery();
        mark_all_actors_always_visible();
    }
}

/* HOOK 5: FUN_00166480 @ 0x00166828 (jal 0x0016F6C0) — Replace Static Track Render! */
static void mod_sandbox_render_world_hook(u32 a0, u32 a1, u32 a2) {
    if (!g_custom_map_active) {
        orig_world_render(a0, a1, a2);
        return;
    }
    /* Keep FUN_0016F6C0's mandatory camera & VU1 packet setup so cars/actors/shadows render cleanly! */
    u32 pkt_base = a0 + (u32)(*(volatile s32 *)(a0 + 0x810)) * 0x18u;
    game_cam_setup(a1, 0);
    game_vif_cam_setup(pkt_base + 0x7D8u, a1);

    sandbox_render_world(a1); /* a1 = active camera struct */
}

/* HOOK 6: FUN_00181390 @ 0x00181488 (jal 0x00180C00) — Deterministic Power-Up Pickup! */
static void mod_pickup_collect_hook(u32 actor, u32 car) {
    if (g_custom_map_active && car != 0) {
        for (int i = 0; i < NUM_FIXED_PUPS; i++) {
            if (g_fixed_pups[i].actor == actor) {
                grant_powerup_to_slot(car, (int)g_fixed_pups[i].pup_id);
                *(volatile s32 *)(actor + 0xEC) = 2400; /* 2-second fast respawn! */
                game_sfx_3d(1.0f, 1.0f, 0x121, car + 0x40u);
                return;
            }
        }
    }
    orig_pickup_collect(actor, car);
}

#endif /* SANDBOX_MAP_H */
