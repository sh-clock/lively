/* ==================================================================== */
/* SH1 ENV SYSTEM — NIGHT SEQUENCE + FLASHLIGHT (v4)                     */
/*                                                                      */
/* Verbatim from the decompilation (side-by-side references inline):    */
/*   src/bodyprog/sys/map_info.c          WORLD_ENV_PRESETS presets     */
/*   src/bodyprog/world/effects.c   WorldEnv_PresetsSet/TransitionStart/Update,     */
/*                                         WorldEnvRender_FogParamsSet (the :913 apply),        */
/*                                         WorldEnv_Update,           */
/*                                         func_8003F838/F838 blends,   */
/*                                         Game_TurnFlashlightOn/Off,   */
/*                                         Game_FlashlightToggle,       */
/*                                         func_8003F4DC light dir,     */
/*                                         func_8003FEC0, WorldEnv_*    */
/*   src/bodyprog/gfx/bodyprog_80055028.c WorldEnv_LightTransform-      */
/*                                         equivalent (field_28/30),    */
/*                                         func_80055648 (light table), */
/*                                         func_80055D78 (pos query)    */
/*   src/bodyprog/gfx/bodyprog_80056D8C.c func_80057658 (per-vertex     */
/*                                         MESH flashlight light),      */
/*                                         Gfx_MeshDraw DPCL/DPCS paths */
/*   src/maps/map0_s01/map0_s01_events.c:979  WorldEnv_PresetsSet(6,3) — the  */
/*                                         authentic NIGHT street pair  */
/*   GTE opcode semantics: DPCS/DPCL/RTPS/UNRDivide verified against    */
/*   DuckStation's cycle-accurate implementation (see AUDIT.md).        */
/*                                                                      */
/* Coordinate-system adaptation (documented, math-preserving): the      */
/* engine world is y-DOWN (PSX); the GLB is glTF y-UP. The whole light  */
/* computation runs in glTF world space with the light direction and    */
/* offset mapped once from Harry's bone frame to the live camera frame: */
/* per the task spec, HERO (Harry) corresponds to the virtual camera    */
/* in this viewer, so the light rides the CAMERA like it rides Harry's  */
/* torso in the engine (Game_FlashlightAttribsSet):                  */
/*   engine-local (x,y,z) -> camera-local (x,-y,-z)                     */
/*     (+Z engine forward  -> -Z camera forward (three.js),             */
/*      +Y engine down    -> -Y camera up)                             */
/* A global axis reflection preserves every dot product, so the engine  */
/* math is bit-equivalent in the reflected frame.                      */
/* Engine mesh normals point INTO the surface (verified: both the       */
/* enum-1 mesh light and the enum-2 N.L light are only correct with     */
/* into-surface normals — glTF normals point outward and are NEGATED    */
/* at the boundary; quantized to s8 with 127 = 1.0, then <<5).          */
/* ==================================================================== */

/* e_WorldEnvFlags — include/bodyprog/world/effects.h:16-24 */
#define SHENV_FLAG_DARKENV       (1 << 0)
#define SHENV_FLAG_FLASHLIGHT    (1 << 1)
#define SHENV_FLAG_BRIGHTNESS    (1 << 2)
#define SHENV_FLAG_USELIGHTER    (1 << 3)
#define SHENV_FLAG_LENSFLARE     (1 << 4)
/* e_WorldEnvLightMode — include/bodyprog/world/effects.h:26-34 */
#define SHENUM_0 0   /* no per-vertex light                      */
#define SHENUM_1 1   /* per-vertex flashlight (func_80057658)    */
#define SHENUM_2 2   /* directional N.L    (func_80057A3C)       */

#define CHUNK_SIZE_Q12 163840  /* Q12(40.0f) — include/bodyprog/formats/ipd.h:19 CHUNK_SIZE = 40.0f
                               * (v9 correction: v8 had 32768 = Q12(8.0), a
                               * mis-reading of the decomp CHUNK_SIZE macro) */

/* s_WorldEnvPreset — include/bodyprog/game.h:272-293 + map_info.c (verbatim
 * fields, widths AND order: q3_12 = s16 for spotLightIntensity/
 * worldLightIntensity/worldTint (game.h:278-282), q19_12 = s32 fogDistance
 * (:284), 4-byte CVECTOR colors (:285-290); with natural alignment this
 * port is layout-identical to the decomp's 44-byte s_WorldEnvPreset
 * (STATIC_ASSERT_SIZEOF(s_WorldEnvPreset, 44), game.h:293) — the former
 * int32/uint8_t[3] widening carried the same VALUES but not the widths) */
typedef struct {
    uint8_t  flags[4];        /* [0]=flags (e_WorldEnvFlags, effects.h:16-24)
                               * [1]=lightLevelMax [2]=lightMode
                               * (e_WorldEnvLightMode) [3]=0 (game.h:274-277)  */
    int16_t  spotLightIntensity;  /* Q12 q3_12 */
    int16_t  worldLightIntensity; /* Q12 q3_12 */
    int16_t  worldTintQ12[3];    /* Q12 q3_12 */
    uint8_t  field_E;         /* 0/1 fog off/on (2 zero-dist, 3 dynamic) */
    int32_t  fogDistance;     /* Q12 q19_12 (stays wide — decomp q19_12 s32) */
    uint8_t  fogColor[4];         /* CVECTOR */
    uint8_t  enableTintLightOverlap;
    uint8_t  pointLightTint[4];  /* CVECTOR */
    uint8_t  worldTint8[4];      /* CVECTOR */
    uint8_t  field_21[4];    /* particle base color (snow)              */
    uint8_t  field_25[4];    /* particle secondary color                */
} ShEffectsInfo;

/* WORLD_ENV_PRESETS — map_info.c: the COMPLETE 21-preset table, VERBATIM
 * (v8: ALL presets embedded; values 1:1 incl. the Q12 truncation semantics
 * Q12(x) = (s32)(x*4096) — TO_FIXED truncates toward zero, so e.g. Q12(1.1f)
 * = 4505, Q12(9.29987f) = 38092). The array index IS the decomp
 * WORLD_ENV_PRESETS index (0..20) everywhere in this PoC (v8: the former
 * local-index indirection was removed — the five v7 presets keep their exact
 * values and indices 1/6/3/7/4, so all existing pair behavior is unchanged).
 *
 * Preset roles (from the decomp call sites):
 *   [0]  fog-off ambient room          [1]  THR day street (fog 13.5m)
 *   [2]  interior day (enum-2 N.L!)    [3]  night street, flashlight (spot 1.3)
 *   [4]  nightmare flashlight (0.7)    [5]  interior flashlight, DYNAMIC fog
 *   [6]  night street (fog 14m black)  [7]  night THICK (fog 9.3m black)
 *   [8]  lightning flash env           [9]  map7_s03 nowheres (red tint)
 *   [10] lighter-equipped env          [11] red darkness env
 *   [12] interior flashlight (wLI .1)  [13] dusk street (blue-grey fog)
 *   [14] rust/brown flashlight (0x38)  [15] dark red flashlight (0xC4)
 *   [16] dim flashlight (1.4)          [17] THICK fog room (6.5m)
 *   [18] bright spotlight (2.5)        [19] blue night (fog 15m)
 *   [20] map4_s03 flashlight (0.8)
 *   (v9 correction: [16..20] re-ordered to the decomp source order — see
 *   the LOUD comment at the table tail + MODES_GUIDE.md)                 */
/* the engine table: WORLD_ENV_PRESETS (map_info.c:8, s_WorldEnvPreset game.h:292);
 * this port symbol predates the rename audit — kept (consumers in
 * sh1_billboard.c/sh1_hud.c/sh1_main.c) */
static const ShEffectsInfo SH_MAP_EFFECTS_INFOS[21] = {
    { { 0,                                            0xFF, SHENUM_0, 0 },
          0,  4710, {  4096,  4096,  4096 }, 0, 409600,
      {  60,  60,  68 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  64,  64 }, {  12,  12,  28 } },
    { { 0,                                            0xFF, SHENUM_0, 0 },
          0,  4505, {  3891,  4096,  4423 }, 1,  55296,
      { 108, 100, 116 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  14,  14,  30 } },
    { { 0,                                            0xFF, SHENUM_2, 0 },
       2457,  2457, {  3686,  4096,  4300 }, 1,  57344,
      { 100,  92, 108 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  13,  13,  29 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0xFF, SHENUM_1, 0 },
       5324,     0, {  3891,  4096,  4423 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  12,  12,  12 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0xFF, SHENUM_1, 0 },
       2867,     0, {  3686,  4096,  4300 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  12,  12,  12 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0xFF, SHENUM_1, 0 },
       5324,   409, {  3891,  4096,  4423 }, 3,  55296,
      {  68,  60,  76 }, 1, {  24,  16,  32 }, {  85,  75,  75 },
      {  32,  32,  40 }, {  12,  12,  28 } },
    { { SHENV_FLAG_DARKENV | SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xFF, SHENUM_0, 0 },
          0,  1802, {  1638,  2867,  4096 }, 1,  57344,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  16,  16,  24 }, {   8,   8,  20 } },
    { { SHENV_FLAG_DARKENV | SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xFF, SHENUM_0, 0 },
          0,  1802, {  1638,  2867,  4096 }, 1,  38092,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  16,  16,  24 }, {   8,   8,  20 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0x50, SHENUM_1, 0 },
       1433,  1638, {  2867,  3276,  4096 }, 1, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  64,  64 }, {  12,  12,  12 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xFF, SHENUM_1, 0 },
       7372,   614, {  4096,  2867,  2457 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  32,  16 }, {  24,  12,  12 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_USELIGHTER, 0x92, SHENUM_1, 0 },
       2048,     0, {  4096,  3276,  2457 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  32,  24,  16 }, {  18,   8,   8 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xFF, SHENUM_1, 0 },
       7372,   614, {  5324,  1638,   819 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  32,  16 }, {  24,  12,  12 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0xFF, SHENUM_1, 0 },
       5324,   409, {  3891,  4096,  4423 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  12,  12,  12 } },
    { { 0,                                            0xFF, SHENUM_0, 0 },
          0,  3194, {  3031,  3481,  4096 }, 1,  55296,
      {  92,  84, 100 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  16,  16,  24 }, {   8,   8,  20 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0x38, SHENUM_1, 0 },
       2867,   204, {  4505,  2457,  2662 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  12,  12,  12 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xC4, SHENUM_1, 0 },
       4915,   819, {  2867,  1843,  1843 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  32,  16 }, {  24,  12,  12 } },
    /* ---- v9 CORRECTION (decomp-fidelity fix — LOUD) -------------------
     * v8 had the last five entries ROTATED one slot (its [16..20] read
     * THICK, spotlight, blue-night, s06, dim). The decomp source order
     * (map_info.c raw lines 297..387) is [16]=dim(1.4) [17]=THICK(6.5m)
     * [18]=spotlight(2.5) [19]=blue-night(15m) [20]=map4_s03(0.8) — proven by
     * the entry order AND the call-site literals: {16,16} at
     * map3_s02_2.c:330 / map6_s01_2.c:268, {18,18} at map7_s03_3.c:5274,
     * {17,17} blends at map7_s03_3.c:7452/7557/7788 (+:7779), {19,4} at
     * map1_s06.c:92, {6,20} at map4_s03.c:1830. Additionally every
     * flashlight preset with fogDistance = Q12(CHUNK_SIZE) is 40 m
     * (include/bodyprog/formats/ipd.h:19 CHUNK_SIZE = 40.0f -> 163840), NOT 8 m/32768. All
     * other fields byte-identical; engine math/state machines untouched. */
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xFF, SHENUM_1, 0 },
       5734,   204, {  3481,  2457,  2457 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  32,  16 }, {  24,  12,  12 } },
    { { 0,                                            0xFF, SHENUM_0, 0 },
          0,  4096, {  3891,  3686,  3686 }, 1,  26624,
      { 108, 100, 100 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  14,  14,  30 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0xFF, SHENUM_1, 0 },
      10240,   614, {  4096,  2867,  2867 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  64,  32,  16 }, {  24,  12,  12 } },
    { { SHENV_FLAG_DARKENV | SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS, 0xFF, SHENUM_0, 0 },
          0,  2252, {  2048,  3604,  5120 }, 1,  61440,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  16,  16,  24 }, {   8,   8,  20 } },
    { { SHENV_FLAG_FLASHLIGHT | SHENV_FLAG_BRIGHTNESS | SHENV_FLAG_LENSFLARE, 0xFF, SHENUM_1, 0 },
       3276,   819, {  3891,  4096,  4423 }, 0, 163840,
      {   0,   0,   0 }, 0, {   0,   0,   0 }, {   0,   0,   0 },
      {  48,  48,  48 }, {  12,  12,  12 } },
};

/* preset indices are now the DECOMP indices directly (v8) */
#define SH_PRESET_COUNT  21
#define SH_PRESET_DAY_IDX 1    /* decomp WORLD_ENV_PRESETS[1] */
#define SH_PRESET_6_IDX   6
#define SH_PRESET_3_IDX   3
#define SH_PRESET_7_IDX   7
#define SH_PRESET_4_IDX   4

/* decomp WORLD_ENV_PRESETS index -> table index (identity; bounds-checked) */
static int sh_preset_local_from_decomp(int decompIdx) {
    return (decompIdx >= 0 && decompIdx < SH_PRESET_COUNT) ? decompIdx : -1;
}
/* table index -> decomp index (identity since v8) */
#define SH_PRESET_DECOMP_IDX(localIdx) (localIdx)

/* The engine's authentic env-pair modes (world/effects.c):
 *   - WorldEnv_MapPresetSet map-default table D_800A9F80..A4:
 *       {1,1} default exterior day      {2,2} interior w/ active chunk (enum-2)
 *       {6,3} night street              {7,4} nightmare street
 *       {6,10} {6,5} {9,9} {6,6} {3,3} {5,5}
 *   - plus every WorldEnv_PresetsSet call across the maps (43 sites in 16
 *     map files, deduped to literal pairs):
 *       {18,18} {9,9} {4,4} {16,16} {7,4} {2,2} {13,13} {1,1} {6,3}
 *       {6,12} {15,15} {19,4} {6,20} {14,14} {17,17}
 * --envpair A,B accepts any pair of the 21; --worldstage N applies the
 * WorldEnv_MapPresetSet switch (field_16: 1=day 2=night 3={9,9}; our room is
 * exterior so hasActiveChunk=false: {1,1} / {6,3} / {9,9}).                     */


/* s_WorldEnvState — include/bodyprog/game.h:296-303 (the env slot state;
 * VERBATIM field order and widths: s_WorldEnvPreset params, then
 * flashlightLensFlareIntensity (0x2C) BEFORE brightnessIntensity (0x2E) —
 * both q3_12 s16 — then fogDistance (0x30, q19_12 s32, stays wide);
 * layout-identical to the decomp's 52-byte s_WorldEnvState
 * (STATIC_ASSERT_SIZEOF(s_WorldEnvState, 52), game.h:303); the pre-port
 * name s_StructUnk3 predates the decomp rename audit and does not exist
 * in the current tree) */
typedef struct {
    ShEffectsInfo effectsInfo;
    int16_t flashlightLensFlareIntensity; /* Q12 0/1  */
    int16_t brightnessIntensity;          /* Q12 0/1  */
    int32_t fogDistance;                  /* Q12 (field_E-adjusted) */
} ShEnvEntry;

/* g_WorldEnvWork light subset — bodyprog_80055028.c */
typedef struct {
    int32_t  intensity;      /* raw Q12 (can exceed 4096: spot 1.3) */
    int32_t  dqa;            /* Q12_TO_Q4(intensity)                */
    int32_t  dir[3];         /* beam direction, Q12 (glTF space)    */
    int32_t  pos[3];         /* light position, Q12 (glTF space)    */
    int16_t  field_28[3];    /* dir * intensity >> 12, s16-clamped  */
    int16_t  field_30[3];    /* light position Q8                   */
    /* func_80055648 axis-falloff table (position-query light; used
     * by characters/effects in the engine — ported verbatim and
     * exposed for audits; the MESH path uses field_28/30 instead)  */
    struct { int32_t vy, vx, vz; } field_38[3][2];
} ShLight;

/* sh_light_build_table fwd (used by sh_env_update_pose below) */
static void sh_light_build_table(ShLight *L, int intensity);

/* s_SysWork_2388 rendering subset — world/effects.c */
typedef struct {
    ShEnvEntry env84[2];     /* field_84: preset pair targets      */
    ShEnvEntry env1C[2];     /* field_1C: current slot states      */
    /* W219: the S32 progress transition (world/effects.c:340-362 +
     * :437-453) -- transitionFrom (the snapshot at arm time), the
     * progress var POINTER (the engine reads *(s32*)progressValue
     * every tick; the slot itself is an env-side static keyed by the
     * carrier id, mirroring the engine's file-scope map statics
     * D_800D5B00/D_800D1FBC/D_800F483C), the raw start/end window and
     * the type (0 = PrimitiveType_None, 1 = S32; the completion write
     * returns it to 0). */
    ShEnvEntry envFrom[2];   /* transitionFrom[2] (the arm snapshot) */
    const int32_t *progressValPtr;   /* progressValue (the S32 arm)  */
    int32_t progressStart, progressEnd;
    int progressType;        /* 0 None / 1 S32                      */
    ShEnvEntry cur;          /* field_154: the live blended env    */
    int        isFlashlightOn;
    int        isFlashlightUnavailable;
    int32_t    flashlightIntensity;          /* Q12 ramp 0..4096   */
    int        night;                         /* PoC: 0 day, 1 night pair, 2 nightmare pair */
    int        nightP0, nightP1;              /* PoC: the night pair (local idxs; default {6,3}) */
    int        nightM0, nightM1;              /* PoC: the nightmare pair (the other of {6,3}/{7,4}) */
    /* derived engine state (WorldEnv_* outputs) */
    int        isFogEnabled;
    uint8_t    worldTintColor[3];  /* tintQ12 >> 5                  */
    uint8_t    field_24[3];        /* v17: CVECTOR field_24 — the Q7
                                      ambient (tintQ12*wLI>>17, u8) used by
                                      the BILLBOARD color path (func_8005A478
                                      SetBackColor / func_8005A838)         */
    uint8_t    tintEff[3];         /* enum-0 pre-pass result        */
    int32_t    field_20;           /* worldLightIntensity Q12       */
    uint8_t    field_3;            /* max brightness (flags[1])     */
    uint8_t    field_0;            /* UnkGfxEnum (flags[2])         */
    int32_t    screenBrightness;   /* Q8 (config.brightness = 3)    */
    /* engine fog work (subset of g_WorldEnvWork.fog + our ramp)   */
    EngineFog  fog;
    ShLight    light;
    int32_t    field_10;          /* func_8003FEC0 result (fog-off dist) */
    float      datumM;            /* walkway datum (glTF y-up, like snow)  */
    /* simulation bookkeeping (30 Hz tick discipline, like snow)   */
    int        ticksDone;
    double     lastTickT;
    /* v8: func_8003EDA8 one-shot lightning trigger (flashEffect) — the env
     * side of the lightning strike (WorldEnv_Update lines 459-472)      */
    int        flashEffect;
    /* v8: Vc_LensFlareTypeGet() equivalent for the enum-2 directional light
     * (func_8003F4DC's lensFlare argument when flags[2] == UnkGfxEnum_2).
     * The engine reads the CURRENT ROAD's lens_flare field (vc_main.c
     * Vc_LensFlareTypeGet = vcWork.cur_near_road.road_p->lens_flare) —
     * road data is NOT part of the room-only GLB rip, so the type is an
     * explicit parameter (--lensflare N, default 0 = LensFlareType_Default:
     * direction (0,-90 deg) and lightWeight = 0 — the authentic no-road
     * interior look: ambient-only, NO directional light). Presets 1..4 are
     * the verbatim angle table from func_8003F4DC.                          */
    int        lensFlareType;
    /* audit dump */
    FILE      *envDump;
} ShEnv;

/* ---- GTE primitives (exact; DuckStation-verified) ------------------ */

/* GTE UNR division table (257 entries) — used by RTPS's screen divide */
static const uint8_t GTE_UNR_TABLE[257] = {
    0xFF, 0xFD, 0xFB, 0xF9, 0xF7, 0xF5, 0xF3, 0xF1, 0xEF, 0xEE, 0xEC, 0xEA, 0xE8, 0xE6, 0xE4, 0xE3,
    0xE1, 0xDF, 0xDD, 0xDC, 0xDA, 0xD8, 0xD6, 0xD5, 0xD3, 0xD1, 0xD0, 0xCE, 0xCD, 0xCB, 0xC9, 0xC8,
    0xC6, 0xC5, 0xC3, 0xC1, 0xC0, 0xBE, 0xBD, 0xBB, 0xBA, 0xB8, 0xB7, 0xB5, 0xB4, 0xB2, 0xB1, 0xB0,
    0xAE, 0xAD, 0xAB, 0xAA, 0xA9, 0xA7, 0xA6, 0xA4, 0xA3, 0xA2, 0xA0, 0x9F, 0x9E, 0x9C, 0x9B, 0x9A,
    0x99, 0x97, 0x96, 0x95, 0x94, 0x92, 0x91, 0x90, 0x8F, 0x8D, 0x8C, 0x8B, 0x8A, 0x89, 0x87, 0x86,
    0x85, 0x84, 0x83, 0x82, 0x81, 0x7F, 0x7E, 0x7D, 0x7C, 0x7B, 0x7A, 0x79, 0x78, 0x77, 0x75, 0x74,
    0x73, 0x72, 0x71, 0x70, 0x6F, 0x6E, 0x6D, 0x6C, 0x6B, 0x6A, 0x69, 0x68, 0x67, 0x66, 0x65, 0x64,
    0x63, 0x62, 0x61, 0x60, 0x5F, 0x5E, 0x5D, 0x5D, 0x5C, 0x5B, 0x5A, 0x59, 0x58, 0x57, 0x56, 0x55,
    0x54, 0x53, 0x53, 0x52, 0x51, 0x50, 0x4F, 0x4E, 0x4D, 0x4D, 0x4C, 0x4B, 0x4A, 0x49, 0x48, 0x48,
    0x47, 0x46, 0x45, 0x44, 0x43, 0x43, 0x42, 0x41, 0x40, 0x3F, 0x3F, 0x3E, 0x3D, 0x3C, 0x3C, 0x3B,
    0x3A, 0x39, 0x39, 0x38, 0x37, 0x36, 0x36, 0x35, 0x34, 0x33, 0x33, 0x32, 0x31, 0x31, 0x30, 0x2F,
    0x2E, 0x2E, 0x2D, 0x2C, 0x2C, 0x2B, 0x2A, 0x2A, 0x29, 0x28, 0x28, 0x27, 0x26, 0x26, 0x25, 0x24,
    0x24, 0x23, 0x22, 0x22, 0x21, 0x20, 0x20, 0x1F, 0x1E, 0x1E, 0x1D, 0x1D, 0x1C, 0x1B, 0x1B, 0x1A,
    0x19, 0x19, 0x18, 0x18, 0x17, 0x16, 0x16, 0x15, 0x15, 0x14, 0x14, 0x13, 0x12, 0x12, 0x11, 0x11,
    0x10, 0x0F, 0x0F, 0x0E, 0x0E, 0x0D, 0x0D, 0x0C, 0x0C, 0x0B, 0x0A, 0x0A, 0x09, 0x09, 0x08, 0x08,
    0x07, 0x07, 0x06, 0x06, 0x05, 0x05, 0x04, 0x04, 0x03, 0x03, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00,
    0x00
};

static inline int clz16(unsigned v) {
    /* CountLeadingZeros of a 16-bit value (GTE UNR normalization) */
    v &= 0xFFFF;
    if (!v) return 16;
    int n = 0;
    while (!(v & 0x8000u)) { v <<= 1; n++; }
    return n;
}

/* GTE UNRDivide(lhs, rhs) — unsigned reciprocal division, EXACT */
static uint32_t gte_unr_divide(uint32_t lhs, uint32_t rhs) {
    if (rhs * 2 <= lhs) return 0x1FFFF;             /* divide overflow */
    uint32_t shift = (rhs == 0) ? 16u : (uint32_t)clz16(rhs);
    lhs <<= shift;
    rhs <<= shift;
    uint32_t divisor = rhs | 0x8000u;
    int32_t  x = 0x101 + (int32_t)GTE_UNR_TABLE[((divisor & 0x7FFFu) + 0x40u) >> 7];
    int32_t  d = ((int32_t)divisor * -x + 0x80) >> 8;
    uint32_t recip = (uint32_t)(((int64_t)x * (0x20000 + d) + 0x80) >> 8);
    uint64_t prod = (uint64_t)lhs * (uint64_t)recip + 0x8000ull;
    uint32_t result = (uint32_t)(prod >> 16);
    return result > 0x1FFFFu ? 0x1FFFFu : result;
}

static inline int16_t clamp16(int v) {
    if (v < -0x8000) return (int16_t)-0x8000;
    if (v > 0x7FFF)  return (int16_t)0x7FFF;
    return (int16_t)v;
}

/* GTE DPCS(color, IR0=k, FC=(0,0,0)) — sf=1 (shift 12), lm=0.
 * in:  MAC = c<<16
 *      IR' = ((FC<<12) - MAC) >> 12, clamp16   [= -16c for FC=0]
 *      MAC = (IR'*k + MAC) >> 12
 * out: clamp(MAC>>4, 0, 255)
 * NOTE: IR0 is used RAW (signed) — the engine feeds 4096-wLI < 0 when
 * worldLightIntensity > 1.0 (negative IR0 EXTRAPOLATES: the x1.1 tint
 * brightening of the THR day preset).                                     */
static int gte_dpcs_fc0(int c, int k) {
    int64_t inMac = (int64_t)c << 16;
    int IR = clamp16((int)(((int64_t)0 - inMac) >> 12));   /* FC = 0 */
    int64_t mac = ((int64_t)IR * k + inMac) >> 12;
    /* V42 C-1 (the v12 D8 comment misquoted DuckStation): swanstation
     * saturate_color (swanstation src/core/gte.c:302-310 — the C port the tree ships; the old cite was upstream gte.cpp:145-160) takes the value SIGNED —
     *   if (value < 0 || value > 0xFF) return (value < 0) ? 0 : 0xFF;
     * (the uint32_t cast at the call site :404 is reinterpreted by the
     * int32_t parameter — two's complement, negative stays negative).
     * A NEGATIVE MAC>>4 therefore saturates to 0 on the hardware — NOT
     * 255. psx-spx: "saturated to +00h..+FFh". Unreachable for k <=
     * 4096 (IR0 <= 4096 keeps MAC >= 0), kept engine-exact anyway. */
    int v = (int)(mac >> 4);
    return v < 0 ? 0 : (v > 0xFF ? 0xFF : v);
}

/* GTE DPCL(RGB=tint, IR1=IR2=IR3=light<<5, IR0=fog<<4, FC=(0,0,0)) —
 * the Gfx_MeshDraw flashlight vertex color (sf=1, lm=0):
 *      in_MAC = (tint * lightIR) << 4
 *      IR'    = ((FC<<12) - in_MAC) >> 12, clamp16
 *      MAC    = (IR'*IR0 + in_MAC) >> 12
 *      out    = clamp(MAC>>4, 0, 255)                                       */
static int gte_dpcl_fc0(int tint, int lightIR, int fogIR0) {
    int64_t inMac = (int64_t)((int64_t)tint * lightIR) * 16;  /* <<4 on a possibly-negative value is UB (w62-B F1); *16 is bit-identical and defined */
    int IR = clamp16((int)(((int64_t)0 - inMac) >> 12));   /* FC = 0 */
    int64_t mac = ((int64_t)IR * fogIR0 + inMac) >> 12;
    /* V42 C-1: the SIGNED saturation (negative -> 0) — swanstation
     * saturate_color (swanstation src/core/gte.c:302-310, the C port) / psx-spx +00h..+FFh; the
     * old unsigned form returned 255 on the negative-MAC path.
     * REACHABLE (finder C): during the authentic night fade wLI
     * sweeps low while fog is still ON (flips off only at w=4096)
     * and the light's geoTerm has no lower clamp — 17,639/16.7M
     * (tint, light, fog) triples diverge; runtime DRU0100 9,724/
     * 16,074 DPCL calls/frame (all fog=255, delta <= 2/255 — sub-
     * visual on the shipped battery but engine-true). */
    int v = (int)(mac >> 4);
    return v < 0 ? 0 : (v > 0xFF ? 0xFF : v);
}

/* LoadAverageCol(c0, c1, aFrom, aTo) — libgte gte_LoadAverageCol:
 * gpf12: MAC = (c0*aFrom)>>12 ; gpl12: MAC = (c1*aTo + MAC<<12)>>12 ;
 * result stored as u8 (colors 0..255 with aFrom+aTo = 4096).               */
static int load_average_col(int c0, int c1, int aFrom, int aTo) {
    int mac1 = (int)(((int64_t)c0 * aFrom) >> 12);
    int64_t mac2 = ((int64_t)c1 * aTo + ((int64_t)mac1 << 12)) >> 12;
    return (int)(mac2 & 0xFF);
}

/* Math_WeightedAverageGet(a, b, w) — world/effects.c 0x8003F7E4:
 * Math_MulFixed(a, Q12(1.0f) - w, 12) + Math_MulFixed(b, w, 12) —
 * EACH product is shifted to Q12 on its own (the full-precision 64-bit
 * mult/mfhi/mflo reassembly of player_control.c:9378 = (a*b)>>12), then
 * the two s32 results are added. v45 audit C1-4: the old single-shift
 * form ((a*(4096-w) + b*w)>>12) shifted the SUM — off by 1 whenever the
 * two discarded fractional parts sum >= 1 (a=1,b=1,w=2048: engine 0+0=0,
 * old form 1). Consumers: fogDistance, worldLightIntensity, worldTintQ12,
 * spotLightIntensity, lightLevelMax, flashlightLensFlareIntensity,
 * brightnessIntensity — every blend tick of every mixed pair.        */
static int sh_weighted_avg(int a, int b, int w) {
    return (int)(((int64_t)a * (4096 - w)) >> 12)
         + (int)(((int64_t)b * w) >> 12);
}

/* func_8003FEC0 — Y_ARRAY interpolation when fog is disabled        */
static const int32_t SH_Y_ARRAY[5] = {
    (int32_t)(1.75f * 4096), (int32_t)(6.0f * 4096),
    (int32_t)(9.5f * 4096), (int32_t)(12.5f * 4096),
    (int32_t)(15.0f * 4096)
};

/* vwOresenHokan — bodyprog/view/vw_calc.c 0x8004A7C8 (verbatim).
 * v31.1: the output line is now the EXACT engine expression
 * `(y[k]*(w-amari) + y[k+1]*amari) / w` (one truncating division at the
 * end). The v30 form `y[k] + (y[k+1]-y[k])*amari/w` divided the DELTA
 * first — identical for the ascending positive Y_ARRAY (its only
 * consumer, func_8003FEC0 field_10, effects.c:880-901) but 1-off for
 * descending/negative tables (e.g. y=200,100, amari=1, w=3: engine 166,
 * v30 167). The dead `kukan_no < 0` guard is kept verbatim too.       */
static int sh_vw_oresen_hokan(const int32_t *yAry, int ySuu, int inX, int minX, int maxX) {
    int amari, kukanW, kukanNo, outY;
    if (inX >= maxX) return yAry[ySuu - 1];
    if (inX < minX)  return yAry[0];
    kukanW = (maxX - minX) / (ySuu - 1);
    amari = (inX - minX) % kukanW;
    kukanNo = (inX - minX) / kukanW;
    if (kukanNo >= (ySuu - 1)) return yAry[ySuu - 1];
    if (kukanNo < 0) return yAry[0];
    outY = (yAry[kukanNo] * (kukanW - amari) + yAry[kukanNo + 1] * amari) / kukanW;
    return outY;
}

/* ---- env slot setup ------------------------------------------------- */

/* WorldEnv_StateFromPreset — world/effects.c:364 0x8003F08C (verbatim) */
static void sh_env_entry_from_preset(ShEnvEntry *e, const ShEffectsInfo *p) {
    e->effectsInfo = *p;
    e->brightnessIntensity = (p->flags[0] & SHENV_FLAG_BRIGHTNESS) ? 4096 : 0;
    e->flashlightLensFlareIntensity = (p->flags[0] & SHENV_FLAG_LENSFLARE) ? 4096 : 0;
    switch (p->field_E) {
        case 0: case 1: case 3:
            e->fogDistance = p->fogDistance; break;
        case 2:
            e->fogDistance = 0; break;
        default:
            e->fogDistance = p->fogDistance; break;
    }
}

/* WorldEnv_PresetsSet — world/effects.c:301-305 (verbatim; the S32
 * smooth-transition driver family — WorldEnv_TransitionStart(...,
 * PrimitiveType_S32, &timer, ...) with the func_8003F6F0 progress blend
 * (effects.c:444/:615) — is the IN-MAP CUTSCENE/EVENT family (the case
 * bodies: map3_s02_2.c:372, map3_s05.c:443, map2_s00.c:1429,
 * map7_s03_3.c:7452/7557/7788, map0_s00_2.c:934/1531/1645, map4_s01_2.c:854),
 * NOT the load-screen path — the one load-screen entry,
 * WorldEnv_LoadScreenPresetsSet (effects.c:329-333, caller load_screen.c:82),
 * is an instant PrimitiveType_None swap just like WorldEnv_PresetsSet —
 * the night transition is the INSTANT map-init WorldEnv_PresetsSet, so slots
 * swap directly).       */
static void sh_env_set_pair(ShEnv *env, int presetIdx0, int presetIdx1) {
    env->isFlashlightUnavailable = (presetIdx0 == presetIdx1);
    sh_env_entry_from_preset(&env->env84[0], &SH_MAP_EFFECTS_INFOS[presetIdx0]);
    sh_env_entry_from_preset(&env->env84[1], &SH_MAP_EFFECTS_INFOS[presetIdx1]);
    env->envFrom[0] = env->env1C[0];   /* W219: TransitionStart's own */
    env->envFrom[1] = env->env1C[1];   /* from-snapshot (effects.c:357) */
    env->env1C[0] = env->env84[0];     /* field_1C = field_84 (PrimitiveType_None) */
    env->env1C[1] = env->env84[1];
    env->progressType = 0;             /* W219: PrimitiveType_None
                                        * (effects.c:303 -- an instant
                                        * PresetsSet kills any running
                                        * blend, verbatim) */
}

/* W172 (world-env audit): THE CUTSCENE INSTANT-PRESET REQUEST.
 *
 * world/effects.c:301-305 —
 *     void WorldEnv_PresetsSet(s32 idx0, s32 idx1) {
 *         WorldEnv_TransitionStart(idx0, idx1, PrimitiveType_None, NULL, 0, 0);
 *         WorldEnv_Update();
 *     }
 * i.e. an IMMEDIATE swap of the whole world-env state to WORLD_ENV_PRESETS
 * [idx0]/[idx1] (WorldEnv_StateFromPreset, effects.c:364-401: the fog
 * mode/distance/colour, world light intensity, tints, brightness and the
 * lens-flare/brightness enables all come from the preset).
 *
 * The PoC's DMS corpus rows are the cutscene case bodies (12 rows over 8
 * corpus drivers in the compiled fallback, 0 guarded, literal indices); the
 * ENGINE's callers are broader — 43 WorldEnv_PresetsSet sites across 16 map
 * files (cutscene case bodies AND map-init/event functions, some guarded,
 * e.g. map0_s01_events.c:977-980) plus the map-default table
 * (WorldEnv_MapPresetSet, effects.c:221-268); the port's UI/browser
 * already routes through sh_env_set_pair() above (the verbatim port), but
 * the DRIVER rows had no carrier at all, so a cutscene that switches the
 * env mid-scene kept the room's boot pair for its whole length.
 *
 * Carrier: the walk (src/sh1_dms.c) queues the request; the per-frame env
 * sync (sh_env_sync_live, src/sh1_billboard.c) drains it into the ShEnv it
 * is about to simulate — the same one-frame ordering the engine has (the
 * driver's case body runs, WorldEnv_Update then reads the new state in the
 * same tick). One pending request: the engine's write is a state change,
 * not a queue. */
static int s_cutEnvPair[2];
static int s_cutEnvPairArmed;

void sh1_env_cutscene_pair_request(int idx0, int idx1) {
    if (idx0 < 0 || idx0 >= SH_PRESET_COUNT ||
        idx1 < 0 || idx1 >= SH_PRESET_COUNT) {
        /* the engine indexes WORLD_ENV_PRESETS unchecked; a corpus row is
         * always in range (the max is 20 = the table's last index), so an
         * out-of-range row is a malformed embed — refuse it loudly. */
        LOG_WARN("[env] WorldEnv_PresetsSet(%d,%d): index outside the "
                 "%d-entry WORLD_ENV_PRESETS — REFUSED\n",
                 idx0, idx1, SH_PRESET_COUNT);
        return;
    }
    s_cutEnvPair[0] = idx0;
    s_cutEnvPair[1] = idx1;
    s_cutEnvPairArmed = 1;
}

/* drain (returns 1 and reports the pair when a request is pending) */
int sh1_env_cutscene_pair_take(int *idx0, int *idx1) {
    if (!s_cutEnvPairArmed) return 0;
    s_cutEnvPairArmed = 0;
    *idx0 = s_cutEnvPair[0];
    *idx1 = s_cutEnvPair[1];
    return 1;
}

/* apply the pair to a live env — the verbatim WorldEnv_PresetsSet body */
void sh1_env_cutscene_pair_apply(ShEnv *env, int idx0, int idx1) {
    sh_env_set_pair(env, idx0, idx1);
    LOG_INFO("[env] WorldEnv_PresetsSet(%d, %d) — the instant preset swap "
             "(world/effects.c:301-305: TransitionStart(PrimitiveType_None) "
             "+ Update); spot %d wLI %d fog %s %d (%d,%d,%d)\n",
             idx0, idx1,
             SH_MAP_EFFECTS_INFOS[idx0].spotLightIntensity,
             SH_MAP_EFFECTS_INFOS[idx0].worldLightIntensity,
             SH_MAP_EFFECTS_INFOS[idx0].field_E
                 ? (SH_MAP_EFFECTS_INFOS[idx0].field_E == 3 ? "DYN" : "ON ")
                 : "OFF",
             SH_MAP_EFFECTS_INFOS[idx0].fogDistance,
             SH_MAP_EFFECTS_INFOS[idx0].fogColor[0],
             SH_MAP_EFFECTS_INFOS[idx0].fogColor[1],
             SH_MAP_EFFECTS_INFOS[idx0].fogColor[2]);
}

/* ---- W219: the cutscene EASED env transition -----------------------------
 * WorldEnv_TransitionStart(idx0, idx1, PrimitiveType_S32, &var, start,
 * end) — world/effects.c:335-362 (TransitionStartFromPresets, verbatim):
 * the CURRENT slot pair is snapshotted as transitionFrom, transitionTo
 * (env84) is seeded from WORLD_ENV_PRESETS[idx0]/[idx1] and the
 * progress points at the SCRIPT VARIABLE the driver advances in later
 * case bodies (map4_s01_2.c:880/:894/:916, map7_s03_3.c:7463/:7468/
 * :7564-7567/:7574-7576/:7790-3793). WorldEnv_Update (:442-453) then
 * blends transition[0..1] from->to each tick at weight =
 * func_8003F6F0(*var, start, end) until weight >= Q12(1.0), when the
 * progress type returns to None (the completion write :449-452). The
 * request/take split mirrors the instant pair seam above (the walk
 * queues, the per-frame env sync drains — the engine's own order:
 * the driver's case body writes, WorldEnv_Update reads the same
 * tick). The carrier slots are the engine's file-scope map statics:
 * one per id, persisting across arms and across the endings' shared
 * D_800F483C — DWSTWY arms with NO seed and reads the carried value;
 * ENDBA's USA build SEEDS Q12(70) at the case-8 head (the #if
 * VERSION_EQUAL_OR_NEWER(USA) branch, map7_s03_3.c:7776 — the #else
 * JAP form carries; the PoC's target is the USA SLUS-007.07 law). */
#define SH1_ENV_CUTTRANS_VARS 4
static int32_t s_cutEnvTransVar[SH1_ENV_CUTTRANS_VARS];
static int s_cutEnvTransArmed;
static int s_cutEnvTransIdx[2], s_cutEnvTransVarId;
static int s_cutEnvTransStart, s_cutEnvTransEnd;

void sh1_env_cutscene_transition_arm(int idx0, int idx1, int varId,
                                     int startQ12, int endQ12,
                                     int seedQ12) {
    if (idx0 < 0 || idx0 >= SH_PRESET_COUNT ||
        idx1 < 0 || idx1 >= SH_PRESET_COUNT) {
        /* the engine indexes WORLD_ENV_PRESETS unchecked; a corpus row
         * is always in range (max 20), so this is a malformed embed —
         * refuse it loudly (the pair seam's own law). */
        LOG_WARN("[env] WorldEnv_TransitionStart(%d,%d): index outside "
                 "the %d-entry WORLD_ENV_PRESETS — REFUSED\n",
                 idx0, idx1, SH_PRESET_COUNT);
        return;
    }
    s_cutEnvTransIdx[0] = idx0;
    s_cutEnvTransIdx[1] = idx1;
    s_cutEnvTransVarId = varId;
    s_cutEnvTransStart = startQ12;
    s_cutEnvTransEnd = endQ12;
    s_cutEnvTransArmed = 1;
    /* the site's own `VAR = Q12(x)` write — engine order AFTER the
     * TransitionStart call (map4_s01_2.c:855, map7_s03_3.c:7454/:7559);
     * seedQ12 < 0 = no seed (carry, the DWSTWY/ENDBA law) */
    if (varId >= 0 && varId < SH1_ENV_CUTTRANS_VARS && seedQ12 >= 0)
        s_cutEnvTransVar[varId] = seedQ12;
}

/* drain (returns 1 and reports the arm when one is pending) */
int sh1_env_cutscene_transition_take(int *idx0, int *idx1, int *varId,
                                     int *startQ12, int *endQ12) {
    if (!s_cutEnvTransArmed) return 0;
    s_cutEnvTransArmed = 0;
    *idx0 = s_cutEnvTransIdx[0];
    *idx1 = s_cutEnvTransIdx[1];
    *varId = s_cutEnvTransVarId;
    *startQ12 = s_cutEnvTransStart;
    *endQ12 = s_cutEnvTransEnd;
    return 1;
}

/* the drain side — WorldEnv_TransitionStartFromPresets's own body
 * (effects.c:352-361, verbatim: transitionFrom = the CURRENT slots,
 * transitionTo = StateFromPreset(idx0/idx1), progress = the var) */
void sh1_env_cutscene_transition_apply(ShEnv *env, int idx0, int idx1,
                                       int varId, int startQ12,
                                       int endQ12) {
    env->envFrom[0] = env->env1C[0];
    env->envFrom[1] = env->env1C[1];
    sh_env_entry_from_preset(&env->env84[0], &SH_MAP_EFFECTS_INFOS[idx0]);
    sh_env_entry_from_preset(&env->env84[1], &SH_MAP_EFFECTS_INFOS[idx1]);
    env->progressValPtr = (varId >= 0 && varId < SH1_ENV_CUTTRANS_VARS)
        ? &s_cutEnvTransVar[varId] : NULL;
    env->progressType = 1;
    env->progressStart = startQ12;
    env->progressEnd = endQ12;
    LOG_INFO("[env] WorldEnv_TransitionStart(%d, %d, S32, &var, %d, %d) — "
             "the eased blend armed (world/effects.c:335-362); from spot "
             "%d wLI %d -> to spot %d wLI %d\n",
             idx0, idx1, startQ12, endQ12,
             env->envFrom[0].effectsInfo.spotLightIntensity,
             env->envFrom[0].effectsInfo.worldLightIntensity,
             env->env84[0].effectsInfo.spotLightIntensity,
             env->env84[0].effectsInfo.worldLightIntensity);
}

/* the carrier's per-tick advance — the driver case body's own
 * `VAR += Q12_MULT_FLOAT_PRECISE(g_DeltaTime, N)` write
 * (fixed_point.h:116-117: FP_MULTIPLY((s64)a, (s64)TO_FIXED(N,12), 12)
 * — for the corpus' integer rates the product is exact, identical to
 * Q12_MULT_PRECISE(a, Q12(N)) = (s32)(((s64)a*(s64)b)>>12), :95-96),
 * plus the `> Q12(x)` clamp write that follows it (ENDAA/ENDBA). */
void sh1_env_cutscene_transition_advance(int varId, int dtQ12,
                                         int rateQ12, int clampMaxQ12) {
    if (varId < 0 || varId >= SH1_ENV_CUTTRANS_VARS) return;
    s_cutEnvTransVar[varId] +=
        (int32_t)(((int64_t)dtQ12 * rateQ12) >> 12);
    if (clampMaxQ12 >= 0 && s_cutEnvTransVar[varId] > clampMaxQ12)
        s_cutEnvTransVar[varId] = clampMaxQ12;
}

/* ---- W187-CULL2: the LIVE-env flashlight-allowed query -------------------
 * The engine's own gate the enemy-NPC distance culls branch on
 * (npc_main.c:335-336):
 *     WorldEnv_IsFlashlightAllowed()
 *         == (g_SysWork.worldEnv.current.params.flags &
 *             WorldEnvFlag_FlashlightAllowed)      (world/effects.h:65-66)
 * — a bit of the CURRENT (live, blended) preset state, i.e. this port's
 * ShEnv.cur.effectsInfo.flags[0] & SHENV_FLAG_FLASHLIGHT (the
 * e_WorldEnvFlags bit-1 FlashlightAllowed flag, effects.h:20 — the verbatim
 * preset-table column MAP_EFFECTS_INFOS[].flags[0]
 * carries above — e.g. the endings room ER03FD's boot pair {9,9} (room_env_
 * table.json; WorldEnv_MapPresetSet, effects.c:221-268) has the bit SET in
 * both presets). NOTE this is NOT sh1_billboard.c's sh_env_flashlight_allowed
 * (that one is the INVENTORY toggle rule !isFlashlightUnavailable,
 * item_screens_2.c:1270 — a different law that never gates the cull).
 * The live instance is bound by sh_env_sync_live (the per-frame WorldEnv_
 * Update port) — every surface that simulates an env re-binds it, so the
 * last-synced env is the live one. -1 = never synced (the caller falls back
 * to the room GLB's boot pair below). */
static ShEnv *s_envLive = NULL;

void sh1_env_live_bind(ShEnv *env) {
    s_envLive = env;
}

/* ---- W219 (the W218-A3 flashlight spec): the cutscene flashlight
 * request — the same queue law as the pair request above. The walk's
 * Game_TurnFlashlightOn rows drop the state write here; the live env
 * sync (sh_env_sync_live, sh1_billboard.c) drains it BEFORE the
 * frame's reads — the engine's own order (the case body writes
 * isFlashlightOn, effects.c:270-274; WorldEnv_Update then seeds the
 * frame's light/fog). -1 = no request pending. ----------------------- */
static int s_cutFlashlightOn = -1;

void sh1_env_cutscene_flashlight_request(int on) {
    s_cutFlashlightOn = on;
}

/* drain (returns 1 and reports the state when a request is pending) */
int sh1_env_cutscene_flashlight_take(int *on) {
    if (s_cutFlashlightOn < 0) return 0;
    *on = s_cutFlashlightOn;
    s_cutFlashlightOn = -1;
    return 1;
}

/* the preset column read — a DECOMP MAP_EFFECTS_INFOS index (0..20);
 * -1 = out of range */
int sh1_env_preset_flashlight_allowed(int decompIdx) {
    if (decompIdx < 0 || decompIdx >= SH_PRESET_COUNT) return -1;
    return (SH_MAP_EFFECTS_INFOS[decompIdx].flags[0] &
            SHENV_FLAG_FLASHLIGHT) ? 1 : 0;
}

/* the live WorldEnv_IsFlashlightAllowed read; -1 = no env ever synced */
int sh1_env_live_flashlight_allowed(void) {
    if (!s_envLive) return -1;
    return (s_envLive->cur.effectsInfo.flags[0] &
            SHENV_FLAG_FLASHLIGHT) ? 1 : 0;
}

/* func_8003FD38 — fog-value adjustment inside the blend (verbatim) */
static void sh_blend_fog_values(ShEnvEntry *target, const ShEnvEntry *e0,
                                const ShEnvEntry *e1, int w0, int w1, int alphaTo) {
    if (e0->brightnessIntensity != e1->brightnessIntensity)
        target->brightnessIntensity = sh_weighted_avg(e0->brightnessIntensity,
                                                      e1->brightnessIntensity, w0);
    else
        target->brightnessIntensity = e1->brightnessIntensity;

    target->fogDistance = sh_weighted_avg(e0->fogDistance, e1->fogDistance, w0);
    target->effectsInfo.fogDistance = sh_weighted_avg(e0->effectsInfo.fogDistance,
                                                      e1->effectsInfo.fogDistance, w1);
    target->effectsInfo.worldLightIntensity =
        sh_weighted_avg(e0->effectsInfo.worldLightIntensity,
                        e1->effectsInfo.worldLightIntensity, w0);
    for (int c = 0; c < 3; c++)
        target->effectsInfo.fogColor[c] = (uint8_t)load_average_col(
            e0->effectsInfo.fogColor[c], e1->effectsInfo.fogColor[c],
            4096 - alphaTo, alphaTo);
}

/* func_8003FE04 — pointLightTint/worldTint overlap colors (verbatim;
 * the overlap OVERLAY itself is excluded — see worklog scope notes) */
static void sh_blend_overlap(ShEffectsInfo *target, const ShEffectsInfo *e0,
                             const ShEffectsInfo *e1, int alphaTo) {
    for (int c = 0; c < 3; c++) {
        target->pointLightTint[c] = (uint8_t)load_average_col(
            e0->pointLightTint[c], e1->pointLightTint[c], 4096 - alphaTo, alphaTo);
        target->worldTint8[c] = (uint8_t)load_average_col(
            e0->worldTint8[c], e1->worldTint8[c], 4096 - alphaTo, alphaTo);
    }
    int any = 0;
    for (int c = 0; c < 3; c++)
        if (target->pointLightTint[c] || target->worldTint8[c]) any = 1;
    target->enableTintLightOverlap = (uint8_t)any;
}

/* func_8003F838 — the env blend (verbatim; the spotLightIntensity
 * enum-1<->2 special ramps included for completeness — our pairs are
 * enum-0/enum-1 so the plain weighted average applies).                */
static void sh_env_blend(ShEnvEntry *target, const ShEnvEntry *es0,
                         const ShEnvEntry *es1, int weight) {
    int weight0 = clampi(weight * 2, 0, 4096);
    int weight1 = clampi((weight - 2048) * 2, 0, 4096);
    int weight2;

    /* flags[0] copy: env0 below the halfway point, env1 above (verbatim) */
    if (weight < 2048)
        target->effectsInfo.flags[0] = es0->effectsInfo.flags[0];
    else
        target->effectsInfo.flags[0] = es1->effectsInfo.flags[0];

    /* func_8003FCB0 — field_21/25 particle colors */
    for (int c = 0; c < 3; c++) {
        target->effectsInfo.field_21[c] = (uint8_t)load_average_col(
            es0->effectsInfo.field_21[c], es1->effectsInfo.field_21[c],
            4096 - weight, weight);
        target->effectsInfo.field_25[c] = (uint8_t)load_average_col(
            es0->effectsInfo.field_25[c], es1->effectsInfo.field_25[c],
            4096 - weight, weight);
    }

    if (es0->flashlightLensFlareIntensity == 0)
        target->flashlightLensFlareIntensity =
            sh_weighted_avg(0, es1->flashlightLensFlareIntensity, weight1);
    else
        target->flashlightLensFlareIntensity =
            sh_weighted_avg(es0->flashlightLensFlareIntensity,
                            es1->flashlightLensFlareIntensity, weight0);

    if (es0->effectsInfo.flags[0] & SHENV_FLAG_DARKENV) {
        if (es1->effectsInfo.flags[0] & SHENV_FLAG_DARKENV)
            target->effectsInfo.flags[1] = (uint8_t)sh_weighted_avg(
                es0->effectsInfo.flags[1], es1->effectsInfo.flags[1], weight);
        else
            target->effectsInfo.flags[1] = (uint8_t)sh_weighted_avg(
                es0->effectsInfo.flags[1], es1->effectsInfo.flags[1], weight1);
    } else {
        if (es1->effectsInfo.flags[0] & SHENV_FLAG_DARKENV)
            target->effectsInfo.flags[1] = (uint8_t)sh_weighted_avg(
                es0->effectsInfo.flags[1], es1->effectsInfo.flags[1], weight0);
        else
            target->effectsInfo.flags[1] = (uint8_t)sh_weighted_avg(
                es0->effectsInfo.flags[1], es1->effectsInfo.flags[1], weight);
    }

    /* field_E transitions (verbatim structure) */
    if (es0->effectsInfo.field_E == 0) {
        target->effectsInfo.field_E = es1->effectsInfo.field_E;
        if (es1->effectsInfo.field_E != 0)
            sh_blend_fog_values(target, es0, es1, weight, weight0, weight1);
        else
            sh_blend_fog_values(target, es0, es1, weight, weight, weight);
    } else if (es1->effectsInfo.field_E == 0) {
        if (weight1 >= 4096)
            target->effectsInfo.field_E = es1->effectsInfo.field_E;
        else
            target->effectsInfo.field_E = es0->effectsInfo.field_E;
        sh_blend_fog_values(target, es0, es1, weight, weight1, weight0);
    } else {
        target->effectsInfo.field_E = es1->effectsInfo.field_E;
        sh_blend_fog_values(target, es0, es1, weight, weight, weight);
    }

    target->effectsInfo.worldTintQ12[0] = sh_weighted_avg(
        es0->effectsInfo.worldTintQ12[0], es1->effectsInfo.worldTintQ12[0], weight);
    target->effectsInfo.worldTintQ12[1] = sh_weighted_avg(
        es0->effectsInfo.worldTintQ12[1], es1->effectsInfo.worldTintQ12[1], weight);
    target->effectsInfo.worldTintQ12[2] = sh_weighted_avg(
        es0->effectsInfo.worldTintQ12[2], es1->effectsInfo.worldTintQ12[2], weight);

    if (es0->effectsInfo.flags[2] == SHENUM_1 && es1->effectsInfo.flags[2] == SHENUM_2) {
        if (weight < (int)(5.0f / 6.0f * 4096)) {
            weight2 = clampi((int)(((int64_t)weight * 4915) >> 12), 0, 4096);
            target->effectsInfo.flags[2] = es0->effectsInfo.flags[2];
            target->effectsInfo.spotLightIntensity =
                sh_weighted_avg(es0->effectsInfo.spotLightIntensity, 0, weight2);
        } else {
            weight2 = clampi((weight - (int)(5.0f / 6.0f * 4096)) * 6, 0, 4096);
            target->effectsInfo.flags[2] = es1->effectsInfo.flags[2];
            target->effectsInfo.spotLightIntensity =
                sh_weighted_avg(0, es1->effectsInfo.spotLightIntensity, weight2);
        }
    } else if (es0->effectsInfo.flags[2] == SHENUM_2 && es1->effectsInfo.flags[2] == SHENUM_1) {
        if (weight < (int)(4096.0f / 6.0f)) {
            weight2 = clampi(weight * 6, 0, 4096);
            target->effectsInfo.flags[2] = es0->effectsInfo.flags[2];
            target->effectsInfo.spotLightIntensity =
                sh_weighted_avg(es0->effectsInfo.spotLightIntensity, 0, weight2);
        } else {
            /* v12 VERBATIM FIX (D1): the engine computes
             *   weight2 = Q12_MULT(weight - Q12(1.0f / 6.0f), Q12(1.2f))
             * with Q12(1.0f/6.0f) = (s32)(0.16666667f * 4096) = 682
             * (TO_FIXED truncates; v11 wrongly used 683 — off by one Q12
             * unit in the enum2->enum1 blend ramp). */
            weight2 = clampi((int)(((int64_t)(weight - 682) * 4915) >> 12), 0, 4096);
            target->effectsInfo.flags[2] = es1->effectsInfo.flags[2];
            target->effectsInfo.spotLightIntensity =
                sh_weighted_avg(0, es1->effectsInfo.spotLightIntensity, weight2);
        }
    } else {
        if (es0->effectsInfo.flags[2] != SHENUM_0 && es1->effectsInfo.flags[2] == SHENUM_0) {
            if (weight >= 4096)
                target->effectsInfo.flags[2] = es1->effectsInfo.flags[2];
            else
                target->effectsInfo.flags[2] = es0->effectsInfo.flags[2];
        } else {
            target->effectsInfo.flags[2] = es1->effectsInfo.flags[2];
        }
        target->effectsInfo.spotLightIntensity = sh_weighted_avg(
            es0->effectsInfo.spotLightIntensity, es1->effectsInfo.spotLightIntensity, weight);
    }

    if (es0->effectsInfo.enableTintLightOverlap == 0 && es1->effectsInfo.enableTintLightOverlap != 0)
        sh_blend_overlap(&target->effectsInfo, &es0->effectsInfo, &es1->effectsInfo, weight1);
    else
        sh_blend_overlap(&target->effectsInfo, &es0->effectsInfo, &es1->effectsInfo, weight);
}

/* Game_TurnFlashlightOn/Off/Toggle — world/effects.c (state only;
 * the savegame flag is out of scope)                                    */
static void sh_flashlight_set(ShEnv *env, int on) { env->isFlashlightOn = on; }
static void sh_flashlight_toggle(ShEnv *env) { env->isFlashlightOn ^= 1; }

/* Lzc — the leading-zero count func_8003F6F0 feeds its shift pick
 * (effects.c:637: leadingZeros = 32 - Lzc(max - min)). */
static int sh_lzc32(uint32_t v) {
    int n = 32;
    while (v) { v >>= 1; n--; }
    return n;
}

static int sh_clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* func_8003F6F0 — world/effects.c:615-651 (VERBATIM): the normalized
 * progress alpha. The engine's own fixed-point division guard: the bit
 * length of (max-min) (its "leadingZeros" = 32 - Lzc) picks a shift so
 * the numerator shift and the divisor shift both stay in range
 * (Q12_BITS 32, Q12_VAL_BITS 31, Q12_INT_BITS 19, Q12_SHIFT 12 — every
 * constant exact). NOTE the curve is the engine's CLAMPED LINEAR
 * normalization (val-min)/(max-min) in Q12 — NOT a raised cosine; the
 * easing shoulders live in the BLEND itself (func_8003F838's weight*2
 * and (weight-Q12(0.5))*2 clamped shoulders, already in sh_env_blend
 * above). For the five corpus rows (0, Q12(100.0f)) the pick is
 * shift=0: weight = (val << 12) / 409600. */
static int sh_progress_weight(int val, int mn, int mx) {
    int leadingZeros, shift;
    if (mn < mx) {
        val = sh_clampi(val, mn, mx);
    } else if (mx < mn) {
        val = sh_clampi(val, mx, mn);
    } else {
        return 4096;
    }
    leadingZeros = 32 - sh_lzc32((uint32_t)(mx - mn));
    shift = 0;
    if ((leadingZeros + 12) >= 31) {
        shift = leadingZeros - 19;
    }
    shift = sh_clampi(shift, 0, 12);
    return ((val - mn) << (12 - shift)) / ((mx - mn) >> shift);
}

/* WorldEnv_Update's progress branch — world/effects.c:437-453 (VERBA-
 * TIM): PrimitiveType_None -> the live slots copy the targets (the old
 * unconditional law, incl. the dynamic-fog propagation); the S32 arm
 * -> the eased blend from the arm-time snapshot toward the target
 * pair at weight = func_8003F6F0(*(s32*)progressValue, start, end),
 * until the weight reaches Q12(1.0) when the progress type returns to
 * None (the completion write :449-452). Called by sh_env_tick every
 * 30 Hz tick, BEFORE the flashlight pair blend (effects.c:455). */
void sh_env_progress_step(ShEnv *env) {
    if (env->progressType != 1) {
        env->env1C[0] = env->env84[0];
        env->env1C[1] = env->env84[1];
    } else {
        int w = sh_progress_weight(
            env->progressValPtr ? *env->progressValPtr : 0,
            env->progressStart, env->progressEnd);
        sh_env_blend(&env->env1C[0], &env->envFrom[0], &env->env84[0], w);
        sh_env_blend(&env->env1C[1], &env->envFrom[1], &env->env84[1], w);
        if (w >= 4096)
            env->progressType = 0;
    }
}

/* func_8003F4DC light-direction base (LensFlareType_Custom branch — the
 * flashlight case; rot0 = lightRotation = Q12_ANGLE(-15 deg, 0, 0)):
 *   vy = -sin(rot0.vx); t = cos(rot0.vx); vz = t*cos(rot0.vy); vx = t*sin(rot0.vy)
 * Engine y-down -> glTF mapping applied at the anchor (see header note).
 *
 * v8 CORRECTION (engine-exact): Math_Sin/Math_Cos (libkmath.s) are RAW
 * LOOKUPS into the 4096-entry g_SineTable — NO interpolation — and
 * Q12_ANGLE(-15.0f) = (s32)(-15/360*4096) = -170 (truncated) = -14.9414 deg.
 * The verbatim LUT entries are sin = -1056, cos = 3958 (the v4-v7 builds
 * carried -1061/3957 — a hand approximation that is the TRUE math at
 * neither angle: at exactly 15 deg the true-math Q12 pair is
 * sin(15)*4096 = 1060.12 -> 1060, cos(15)*4096 = 3956.43 -> 3956, and at
 * the engine's quantized angle -170/4096*360 = -14.9414 deg it is
 * -1056.08/3957.51; the LUT's raw entries are the rounded quantized-angle
 * values — the engine's angle quantization + raw LUT wins). Verified against
 * the table extracted from libkmath.s by tools/extract_sine_table.py.  */
#define SH_SIN_M15 (-1056)
#define SH_COS_M15   3958

/* Game_FlashlightAttribsSet light offset (engine local, y-down, Q12):
 * (-0.08, -0.28, 0.12) -> camera-local glTF (x, -y, -z) = (-0.08, +0.28, -0.12)
 *
 * ENGINE ANCHOR REFERENCE (superseded by user directive in v6 — see
 * sh_env_update_pose): Game_FlashlightAttribsSet (world/effects.c:211)
 * binds the light to Harry's TORSO bone with this offset; Gfx_Flashlight-
 * PositionUpdate (bodyprog_80055028.c:231) computes light.pos = torsoBone-
 * WorldMatrix * offset; player_control.c:6832 roots the skeleton at
 * player->position which is CLAMPED TO THE GROUND (g_Player_CollisionResult.
 * surface.floorHeight, :6832) — i.e. the engine light hangs ~1.2-1.5m above the street the
 * actor walks on, NOT on the (typically higher) cinematic camera.
 *
 * v6 USER DIRECTIVE (controlled non-verbatim exception): the flashlight
 * origin is EXACTLY the active camera position from camdat.json (the "eyes
 * of the camera"), updated every frame. The 0.31m engine hand offset is
 * NOT applied (sub-perceptual at street scale); the offset constant is
 * kept here for documentation/audits only.                                   */
#if defined(__GNUC__)
__attribute__((unused))
#endif
static const v3 SH_LIGHT_OFFSET_CAM = { -0.08f, 0.28f, -0.12f };  /* engine ref (unused in v6 anchor; kept for audits) */

/* v26 USER LIGHT (task 3): --userlight x,y,z sets a FREE-WORLD light (the
 * engine's NULL-bone-coord native mode, Gfx_FlashlightPositionUpdate
 * bodyprog_80055028.c:244-275); --userlight-ahead D puts it D meters
 * ahead of the camera (the trailing-camera geometry the engine's flare
 * needs: gate 2 requires vz > 112 Q8 = 0.4375m — v40: the NTSC
 * SCREEN_GEOM_DIST 224/2; the old 120/0.47m was the PAL branch).
 * -1 flags "engine anchor"
 * (the Harry offset default). Disableable with --userlight off (then the
 * engine anchor applies — the v49 2.5 m TRAIL anchor that flares by
 * default). Day suppression is preset-driven (Spot-only presets). */
static int g_userLightMode = 0;      /* 0 = engine anchor (default)     */
static float g_userLightAheadM = 0;  /* mode 2: meters ahead of camera  */
static float g_userLightWorld[3];    /* mode 1: free world pos (glTF m) */
/* T7 (v35): the USER PROGRAMMABLE LIGHT — the camdat models[].light block
 * { on, follow "camera"|"world", pos[3] m, rot[3] (pitch,yaw,roll degs),
 *   offset[3] camera-local m, ahead m } — the authored surface of task 3:
 *   - follow "world": a FREE-WORLD pose (pos + rot, world-fixed aim — the
 *     engine's NULL-bone-coord path, Gfx_FlashlightPositionUpdate :244-
 *     275); "it can essentially move in all the ways the camera can":
 *     full 6-DOF, independent of the track camera;
 *   - follow "camera" (default): Harry's anchor — the camera frame offset
 *     (offset, the verbatim Game_FlashlightAttribsSet (-0.08,-0.28,0.12))
 *     + ahead, the beam rot relative to the camera;
 *   - on/off: Game_TurnFlashlightOn/Off (the K_F runtime toggle stays the
 *     verbatim Game_FlashlightToggle with the item_screens_2.c:1267
 *     availability gate);
 *   - DAY-MODE SUPPRESSION (verbatim): nothing here forces a Spot — the
 *     per-vertex MESH light dispatches on lightMode != None (the day
 *     presets are None), the FX pass gates on lightMode == Spot + flare
 *     intensity, and the env blend does nothing for identical pairs
 *     (isFlashlightUnavailable, effects.c:343-350). A user light in a day
 *     scene stays INERT exactly like Harry's flashlight in daylight.
 * Precedence: --userlight/--userlightrot CLI > camdat light > Sh1x
 * userLight EXTRAs (the unbiased verbatim attribs) > the constants.     */
static int   g_userLightHasRot = 0;     /* 1 = an authored aim (CLI/camdat) */
static int   g_userLightRotGlbDefault = 0; /* W54: 1 = the rot is ONLY the GLB's
                                      * unbiased SH1X userLightRot (the verbatim
                                      * engine lightRotation copy) — NOT a
                                      * creative authoring; the water-framing
                                      * default beam may override it */
/* W113 (R7 fix A): the DMS L_IN aim is an AUTHORED rotation (the driver
 * writes lightRotation, effects.c:211-219) — the takeover clears the
 * GLB-default flag so the beam follows the authored aim instead of the
 * fixed SH_LIGHT_DIR_CAM_Q12 constant (the pitch-black NURSE2 class). */
void sh1_user_light_rot_glb_default_set(int v) { g_userLightRotGlbDefault = v; }

static float g_userLightRot[3] = { -15.0f, 0.0f, 0.0f };  /* pitch,yaw,roll */
static int   g_userLightHasOffset = 0;  /* 1 = an authored camera-local off */
/* v49-audit (A1-2/A4-1): the engine quantizes the Harry torso offset
 * to the Q8 grid BEFORE the bone transform — effects.c:216 stores
 * Q12(-0.08/-0.28/+0.12) = (-327,-1146,+491) and
 * bodyprog_80055028.c:265-267 re-quantizes Q12_TO_Q8 (>>4, floor) =
 * (-21,-72,+30) engine-local; the glTF (x,-y,-z) flip gives
 * (-21,+72,-30)/256. Was three drifting float literals (one source of
 * truth now; the JS twin carries the same values). */
#define SH_HARRY_OFF_GLTF_X (-21.0f / 256.0f)
#define SH_HARRY_OFF_GLTF_Y ( 72.0f / 256.0f)
#define SH_HARRY_OFF_GLTF_Z (-30.0f / 256.0f)
static float g_userLightOffset[3] = { SH_HARRY_OFF_GLTF_X, SH_HARRY_OFF_GLTF_Y,
                                      SH_HARRY_OFF_GLTF_Z };  /* glTF m, Q8 grid */
static int   g_userLightCLI = 0;        /* 1 = the CLI authored the light  */

/* W149 (the W148 census C8 residual, W89-f): the Custom(1) flare's BONE-
 * FOLLOWING POSITION carrier — g_SysWork.lightBoneCoord + g_SysWork.
 * lensFlareBoneCoord (game.h:389/:391, GsCOORDINATE2*). The engine's
 * flashlight attribs setter arms the pair at Harry's bones
 * (Game_FlashlightAttribsSet, effects.c:211-219: lightBoneCoord =
 * playerBoneCoords[HarryBone_Torso] :214 — the POSITION feed,
 * Gfx_FlashlightPositionUpdate's coord1 — lensFlareBoneCoord =
 * playerBoneCoords[HarryBone_Root] :215 — the DIRECTION feed, coord0),
 * the room loads call it (e.g. map6_s00.c:386-390: LensFlare_LensFlare-
 * Enable + Game_FlashlightAttribsSet + lightIntensity Q12(1.0f)), and the
 * scripted cutscene arms NULL both (the HIDDEN1-class driver arms,
 * map7_s02_2.c:1841-1842) so the DMS "LIGHT" free light drives the
 * position instead. The PoC's ONE-light anchor stood in with the camera
 * frame (the v49/V53 anchor — the documented "no bone follows a character
 * here"); this carrier points it at the LIVE player inst's composed bone
 * world (sh1_anm_player_bone_world, the ANM skin write's GsGetLws product
 * the engine's Vw_CoordHierarchyMatrixCompute consumes). Armed is the
 * engine default (every room load); the cutscene LIGH takeover NULLs it
 * and the restore re-arms (the Game_FlashlightAttribsSet-class restore,
 * sh1_playback_selfview.c). The DIRECTION half (coord0, ApplyMatrixSV of
 * the -15 deg lightRotation through lensFlareBoneCoord's matrix) KEEPS its
 * documented camera-frame stand-in — the census's "the direction half
 * stands"; only the position feed is ported here.                    */
static int g_lensFlareBoneArmed = 1;   /* 1 = Game_FlashlightAttribsSet  */

/* the bone-coord accessor — sh1_anm.c:2719 (the unity TU includes
 * sh1_env.c BEFORE sh1_anm.c, so the sh1_preview.c declaration pattern
 * carries the forward declaration; int32_t is live from sh1_platform.c) */
int sh1_anm_player_bone_world(int boneIdx, int32_t outR[9], int32_t outT[3]);

/* the cutscene-light wiring API — the engine's scripted NULL arms
 * (map7_s02_2.c:1841-1842) and the Game_FlashlightAttribsSet-class
 * restore (the cutscene end, e.g. map7_s01_2.c:461)          */
void sh1_lens_flare_bone_arm(int on) { g_lensFlareBoneArmed = on; }

/* v49 (THE FLASHLIGHT-CIRCLE-REFLECTION FIX): the ENGINE TRAILING ANCHOR.
 * The game's camera TRAILS the player 1.8-2.5 m (vc_main.c:2137-2151) and
 * Harry's flashlight rides the torso bone (Game_FlashlightAttribsSet,
 * effects.c:210-218 -> Gfx_FlashlightPositionUpdate). The PoC camera
 * stands in for the eye, so the engine-true default light = the PLAYER
 * ~2.5 m ahead of the camera — the v48-verified ahead:2.5 A/B geometry
 * (the ring lands ON the water band). The pre-v49 default (camera-
 * coincident + the 0.12 m local offset) failed Gate 2 (vz > 112 Q8 —
 * lens_flare.c:77-80's early return kills the water branch too) and
 * killed the WHOLE reflection family (measured: zero water prims); with
 * --userlight-ahead the camera-locked beam kept ang_z < 40 deg (sin<=0)
 * so the glint color clamped to BLACK — the engine's Harry aims from the
 * player, ~2 m ahead of the eye, so ang_z lands near 180 deg = MAX
 * brightness. The light beam rotation itself stays the verbatim -15 deg
 * fixed pitch (Game_FlashlightAttribsSet — the engine has NO player
 * pitch control of the beam).                                        */
#define SH_LIGHT_TRAIL_M 2.5f

/* v49: the LINE light runtime state (the camdat light mode "line").   */
static int    g_userLightLine = 0;
static float  g_userLightLineStart[3];
static float  g_userLightLineEnd[3];
static float  g_userLightLineSpeedMS = 0.0f;
static int    g_userLightLineLoop = 0;   /* 0 loop, 1 once, 2 pingPong */
static double g_userLightLineT = 0.0;   /* travel clock (30Hz tick dt) */

/* v49: the ONE light anchor — the engine's g_WorldEnvRenderWork.light
 * is ONE struct computed ONCE per tick (Gfx_FlashlightPositionUpdate)
 * feeding BOTH the per-vertex mesh lighting AND shLensFlareExec. The
 * pre-v49 PoC split it: the mesh light at camPos (the v6 directive),
 * the FX light at cam+offset+ahead — the flashlight's lit floor circle
 * and its water reflection anchored at DIFFERENT points. Shared now by
 * sh_env_update_pose (the mesh light) and fx_light_anchor (the FX
 * light): mode 1 = the free-world pose (or the LINE travel); modes 0/2
 * = the camera frame + the verbatim Harry offset + ahead — mode 0 the
 * engine 2.5 m TRAIL default, mode 2 the authored ahead.              */
/* V53 (the water-light fix): the frame's authored LOOK-AT TARGET — the
 * world point the current camera shot FRAMES. The engine's light rides
 * Harry's torso (Game_FlashlightAttribsSet effects.c:210-218: lightBone-
 * Coord = playerBoneCoords[HarryBone_Torso] + (-0.08,-0.28,0.12)) and
 * every engine camera is authored to FRAME Harry — so the track's
 * look-at IS the closest stand-in for "where Harry (and his flashlight)
 * is" in each shot. Mode 0 (no authored user light) now anchors the
 * light THERE: the water shimmer + the spot lighting become
 * WORLD-anchored at the framed subject (stable across camera cuts —
 * the engine's light never teleports with a camera cut) instead of
 * gliding 2.5 m ahead of the flying camera (the owner's report: "the
 * water effects seem to be following the player rather than the
 * light"). Modes 1 (authored world) / 2 (authored ahead) are unchanged;
 * the camera+ahead form remains the FALLBACK for poses with no
 * look-at (free debug cams, boot primes). Set by every env-sync /
 * fx-anchor site from the live CamPose's TrackEv.                       */
static float g_poseLookAt[3] = { 0, 0, 0 };
static int   g_poseLookAtValid = 0;
/* V53 companion: the scene's water plane height (the first ENABLED
 * water zone's illumination height, Q4->Q12->m — lens_flare.c:93
 * posY = Q4_TO_Q12(zone->illumination)); -1e9 = no water zone. Set at
 * scene load + per fx anchor (the static per-scene constant). The
 * mode-0 fixed-cam fallback parks the light where the view ray meets
 * the water plane (+1.0 m — the Harry-torso stand-in above the
 * surface): the shimmer then sits ON THE FRAMED WATER SPOT, sweeping
 * slowly with a panning fixed cam instead of gliding with the camera
 * body (the owner's "following the player" report).                     */
static float g_waterPlaneY = -1e9f;
static void sh_pose_lookat_set(const TrackEv *ev) {
    if (ev && ev->hasLookAt) {
        g_poseLookAt[0] = ev->lookAt.x; g_poseLookAt[1] = ev->lookAt.y;
        g_poseLookAt[2] = ev->lookAt.z;
        g_poseLookAtValid = 1;
    } else {
        g_poseLookAtValid = 0;
    }
}
static void sh_user_light_world_pos(v3 camPos, Quat camQ, float out[3]) {
    if (g_userLightMode == 1) {
        if (g_userLightLine) {
            /* the camtrack lightWorldPos twin (camtrack.html:11479-11497):
             * f = t/dur on start->end; loop / once / pingPong            */
            float ax = g_userLightLineStart[0], ay = g_userLightLineStart[1],
                  az = g_userLightLineStart[2];
            float dx = g_userLightLineEnd[0] - ax, dy = g_userLightLineEnd[1] - ay,
                  dz = g_userLightLineEnd[2] - az;
            float len = (float)sqrt((double)dx*dx + (double)dy*dy + (double)dz*dz);
            if (len > 1e-9f && g_userLightLineSpeedMS > 0.0f) {
                /* v49-audit (A2-6): the twin's denominator clamp —
                 * dur = len / Math.max(1e-6, speedMS) — a (0,1e-6] speed
                 * still travels (glacially) in the twin. */
                float dur = len / (g_userLightLineSpeedMS < 1e-6f ?
                                   1e-6f : g_userLightLineSpeedMS);
                double f = g_userLightLineT / (double)dur;
                if (g_userLightLineLoop == 1)      f = (f < 1.0) ? f : 1.0;
                else if (g_userLightLineLoop == 2) { double c = fmod(f, 2.0);
                                                      f = (c <= 1.0) ? c : 2.0 - c; }
                else                              f = fmod(f, 1.0);
                out[0] = ax + dx * (float)f;
                out[1] = ay + dy * (float)f;
                out[2] = az + dz * (float)f;
            } else {
                /* v49-audit (A2-5): the twin's static base is the
                 * authored pos (lightWorldPos's `return A` =
                 * vec3(l.pos)), not the line START. */
                out[0] = g_userLightWorld[0];
                out[1] = g_userLightWorld[1];
                out[2] = g_userLightWorld[2];
            }
        } else {
            out[0] = g_userLightWorld[0]; out[1] = g_userLightWorld[1];
            out[2] = g_userLightWorld[2];
        }
        return;
    }
    /* the verbatim Game_FlashlightAttribsSet local, engine->glTF (x,-y,-z) */
    float ox = SH_HARRY_OFF_GLTF_X, oy = SH_HARRY_OFF_GLTF_Y,
          oz = SH_HARRY_OFF_GLTF_Z;
    if (g_userLightHasOffset) {
        ox = g_userLightOffset[0]; oy = g_userLightOffset[1];
        oz = g_userLightOffset[2];
    }
    /* W149: the Custom(1) bone-following POSITION half — Gfx_Flashlight
     * PositionUpdate's coord1 branch (bodyprog_80055028.c:261-275),
     * VERBATIM in the engine's fixed point:
     *   Vw_CoordHierarchyMatrixCompute(coord1, &mat);   <- the GsGetLws
     *   product = sh1_anm_player_bone_world's composed bone world (R Q12
     *   row-major, t Q8 m, engine y-down frame)
     *   tempSvec.vx = Q12_TO_Q8(posX); ...   (the >>4 lattice)
     *   ApplyMatrix(&mat, &tempSvec, &vec);  (the row-dot MAC law)
     *   lightPos->vx = Q8_TO_Q12(vec.vx + mat.t[0]); ...   (the <<4 store)
     * coord1 = g_SysWork.lightBoneCoord = playerBoneCoords[HarryBone_
     * Torso] (bone 1, harry.h:82 — Game_FlashlightAttribsSet effects.c:
     * 214). Mode 0 only — the authored surfaces (mode 1 world / mode 2
     * camera+ahead) keep their own paths; the armed carrier + a live
     * player inst takes precedence over the V53 look-at stand-in (the
     * engine's light literally rides Harry's torso bone). The flip to
     * glTF (x,-y,-z) happens only at the store, the same adaptation the
     * whole env light uses.                                          */
    if (g_lensFlareBoneArmed && g_userLightMode == 0) {
        int32_t bR[9], bT[3];
        if (sh1_anm_player_bone_world(1 /* HarryBone_Torso, harry.h:82 */,
                                      bR, bT)) {
            /* Q12_TO_Q8(lightPosition) (bodyprog_80055028.c:265-267):
             * Game_FlashlightAttribsSet's Q12(-0.08f,-0.28f,0.12f) =
             * (-327,-1146,491) >> 4 = (-21,-72,30) engine-local; the
             * glTF-resolved offset (already the Q8 lattice, sh1_main.c:
             * 6594-6604) flipped back to the engine frame BEFORE the
             * quantization — the authored camdat/CLI surfaces are mode 2/
             * mode 1 and never reach here, so every reachable offset is
             * the engine lattice (the >>4 arithmetic shift = floor).   */
            int32_t off[3] = { ((int32_t)( ox * 4096.0f)) >> 4,
                               ((int32_t)(-oy * 4096.0f)) >> 4,
                               ((int32_t)(-oz * 4096.0f)) >> 4 };
            /* ApplyMatrix(&mat, &tempSvec, &vec) — the Q12 rotation rows
             * on the Q8 offset: vec[i] = (R[i][0..2] . off) >> 12 (the
             * row-dot MAC law, gte_rtir / sh1_anm.c's skin write)       */
            int32_t vec[3];
            for (int i = 0; i < 3; i++)
                vec[i] = (int32_t)(((int64_t)bR[i * 3 + 0] * off[0] +
                                    (int64_t)bR[i * 3 + 1] * off[1] +
                                    (int64_t)bR[i * 3 + 2] * off[2]) >> 12);
            /* lightPos = Q8_TO_Q12(vec + mat.t) (bodyprog_80055028.c:
             * 272-274) — then the engine->glTF flip (x,-y,-z) at the store */
            float px =  (float)((vec[0] + bT[0]) << 4) * (1.0f / 4096.0f);
            float py = -(float)((vec[1] + bT[1]) << 4) * (1.0f / 4096.0f);
            float pz = -(float)((vec[2] + bT[2]) << 4) * (1.0f / 4096.0f);
            out[0] = px; out[1] = py; out[2] = pz;
            /* FOGPOC_FLAREBONE: the W149 gate's trace — the bone branch's
             * inputs (t, off, R — engine Q8/Q12) + the resolved glTF pos;
             * the gate recomputes the law from the inputs and asserts the
             * store (the flaredbg precedent, sh1_fx_pass.c:47)         */
            if (getenv("FOGPOC_FLAREBONE") && getenv("FOGPOC_FLAREBONE")[0]) {
                static int s_fbLine = 0;
                fprintf(stderr, "[flarebone] %d bone=1 t=(%d,%d,%d) "
                        "off=(%d,%d,%d) R=(%d,%d,%d,%d,%d,%d,%d,%d,%d) "
                        "pos=(%.6f,%.6f,%.6f)\n",
                        s_fbLine++,
                        (int)bT[0], (int)bT[1], (int)bT[2],
                        (int)off[0], (int)off[1], (int)off[2],
                        (int)bR[0], (int)bR[1], (int)bR[2],
                        (int)bR[3], (int)bR[4], (int)bR[5],
                        (int)bR[6], (int)bR[7], (int)bR[8],
                        px, py, pz);
            }
            return;
        }
        /* armed but no player inst / no skin write yet — the documented
         * fallback chain below (the engine's pointer is set at room load
         * and never NULLs on its own; a PoC scene with no staged chara
         * has no bones to follow — the v49/V53 stand-in covers it)      */
    }
    /* V53: mode 0 anchors at the frame's LOOK-AT TARGET when one exists
     * (the framed subject = the Harry-torso emulation — see the
     * g_poseLookAt block above); the camera+ahead form is the fallback
     * (no look-at: free debug cams / boot primes). Mode 2 (the authored
     * ahead) keeps the camera-relative form — the explicit authoring. */
    if (g_userLightMode == 0 && g_poseLookAtValid) {
        /* W59: a WATER-SURFACE look-at is NOT a plausible Harry stand —
         * Harry walks the walkway, never the water. Framing the water
         * keeps the light on the SHORE anchor (the camera-Harry form
         * below); only a look-at above the water band (+0.5 m) anchors
         * at the framed subject (the V53 Harry-stands-there emulation). */
        if (!(g_waterPlaneY > -1e8f && g_poseLookAt[1] < g_waterPlaneY + 0.5f)) {
            out[0] = g_poseLookAt[0]; out[1] = g_poseLookAt[1];
            out[2] = g_poseLookAt[2];
            return;
        }
    }
    /* W59: the V53 water-plane PARKING is RETIRED — the light hovering
     * over the framed water spot is not a Harry that exists in the game:
     * the authentic water shot keeps the light on the SHORE anchor (the
     * camera-Harry form below), the walls near the walkway lit (the
     * light<8 cliff), and the pool forms where the beam (aimed down
     * across the water toward the viewer — the W59 beam fix) meets the
     * surface, exactly the classic fixed-camera geometry. */
    /* mode 0 fallback: the engine TRAIL default; mode 2: the authored ahead */
    float extraAhead = (g_userLightMode == 2) ? g_userLightAheadM
                                              : SH_LIGHT_TRAIL_M;
    /* the engine applies the offset in the BONE (camera) frame with NO
     * light-rotation pitch (M5); ahead extends along camera-forward     */
    v3 X, Y, Z;
    quat_axes(camQ, &X, &Y, &Z);
    float wx = X.x * ox + Y.x * oy + Z.x * oz + camPos.x;
    float wy = X.y * ox + Y.y * oy + Z.y * oz + camPos.y;
    float wz = X.z * ox + Y.z * oy + Z.z * oz + camPos.z;
    if (extraAhead > 0.0f) {          /* -Z is camera-forward (glTF)       */
        wx -= Z.x * extraAhead; wy -= Z.y * extraAhead; wz -= Z.z * extraAhead;
    }
    out[0] = wx; out[1] = wy; out[2] = wz;
}


/* engine beam dir (y-down local): (0, -sin(-15deg), cos(-15deg)*cos(0)) =
 * (0, +1056, 3958) -> camera-local glTF (x, -y, -z) = (0, -1056, -3958)
 * (the verbatim LUT values — kSineTable[3926]/[4950])
 * (forward and 15 deg DOWN — v4 had the y sign double-negated so the beam
 * pointed UP; fixed against func_8003F4DC: vy = -sin(rot0.vx), rot0.vx =
 * Q12_ANGLE(-15 deg) -> +1056 engine = DOWN in engine y-down space)        */
static const int SH_LIGHT_DIR_CAM_Q12[3] = { 0, SH_SIN_M15, -SH_COS_M15 };

/* fwd decl: fx_q12_angle lives in the v26 FX helpers below (file order) */
static int fx_q12_angle(float deg);
/* fwd decl: r2_ratan2 lives in the R2 self-view block below (file order) —
 * the sh1x fallOnce tick calls it (V44 C-7 case 18: the engine's BIOS
 * ratan2(Q12_ANGLE(360), gx) is approximated by the port's documented
 * helper; see the case-18 comment) */
static int32_t r2_ratan2(int32_t y, int32_t x);

/* T7 (v35): the AUTHORED light-aim direction — func_8003F4DC's Custom
 * branch generalized from the fixed -15deg lightRotation to the USER's
 * rot (the camdat light.rot / the Sh1x userLightRot / the --userlightrot
 * CLI). The ANGLE DISTINCTION the user asked for: the beam no longer
 * hardcodes the camera-forward tilt — the authored pitch/yaw feed the
 * VERBATIM rot math:
 *   vy = -Math_Sin(rot.vx); t = Math_Cos(rot.vx);
 *   vz = Q12_MULT(t, Math_Cos(rot.vy)); vx = Q12_MULT(t, Math_Sin(rot.vy));
 * with Q12_ANGLE(deg) = (s32)(deg/360*4096) TRUNCATED and Math_Sin/Cos =
 * the RAW g_SineTable lookups (the v8 engine-exact correction), then the
 * engine y-down -> glTF axis map (x, -y, -z). rot.vz (roll) has NO term in
 * func_8003F4DC — the engine's lightRotation consumes pitch+yaw only (the
 * camdat schema carries roll for completeness; it stays unconsumed, as in
 * the engine). The default (-15, 0) reproduces SH_LIGHT_DIR_CAM_Q12
 * bit-exactly: fx_q12_angle(-15) = -170, sin(-170) = -1056, cos = 3958.  */
static void sh_light_dir_from_rot(float pitchDeg, float yawDeg, int out[3]) {
    int rx = fx_q12_angle(pitchDeg);          /* Q12_ANGLE, trunc-toward-0  */
    int ry = fx_q12_angle(yawDeg);
    int evy = -sh_math_sin(rx);                /* the engine's vy (y-down)   */
    int t   = sh_math_cos(rx);
    int evz = (int)(((int64_t)t * (int64_t)sh_math_cos(ry)) >> 12);
    int evx = (int)(((int64_t)t * (int64_t)sh_math_sin(ry)) >> 12);
    out[0] = evx;                              /* engine -> glTF: (x,-y,-z) */
    out[1] = -evy;
    out[2] = -evz;
}

/* func_80055648 — build the axis-falloff light table (verbatim; used by
 * func_80055D78 position queries — characters/effects in the engine).
 * NOTE: the table consumes the ENGINE-frame (y-down) direction components;
 * the caller flips Y AND Z of the glTF-space dir before calling
 * (sh1_billboard.c: sh_light_build_table's caller — engine = (x,-y,-z)*glTF). */
static void sh_light_build_table(ShLight *L, int intensity) {
    /* D_800AE1B4 template: {vx=0, vy=204, vz=-311} */
    static const int tmpl[3] = { 0, 204, -311 };
    for (int i = 0; i < 3; i++) {
        int dir = L->dir[i];
        int t1 = (int)(((int64_t)(dir + 5324) << 12) / 9420);  /* Q12(dir + Q12(1.3)) / Q12(2.3) — the int64 forms of 5324/9420 */
        int v1 = (int)(((int64_t)(5324 - dir) << 12) / 9420);
        /* W230: SIGNED division — the engine's `temp_v0 = Q12(1024.0f) /
         * temp_t1` (bodyprog_80055028.c:318-319) is s32/s32 (MIPS div), so
         * the t1/v1 <= 0 domain divides signed too; the old uint32_t cast
         * would wrap it. Unreachable for beam dirs (|dir| <= 4096 keeps
         * t1/v1 in (0, 4096)), kept verbatim anyway. */
        int t0 = (int)(4194304 / t1);
        int lo = (int)(4194304 / v1);
        for (int j = 0; j < 2; j++) {
            int t = j ? lo : t0;
            L->field_38[i][j].vy = (int)(((int64_t)tmpl[1] * intensity) >> 12);
            L->field_38[i][j].vx = (int)(((int64_t)tmpl[0] * (j ? v1 : t1)) >> 12);
            L->field_38[i][j].vz = (int)(((int64_t)(((int64_t)tmpl[2] * t) >> 10)
                                          * intensity) >> 12);
        }
    }
}

/* func_80055D78 — position-query light value (VERBATIM; GAME-frame Q12
 * positions — see the v39 FRAME FIX inside; the MESH path below is what
 * the room rendering uses). */
static int sh_light_query_pos(const ShEnv *env, int posX, int posY, int posZ) {
    const ShLight *L = &env->light;
    int pos[3];
    /* v39 FRAME FIX: the query is the VERBATIM game-frame func_80055D78
     * (game y-down, game +z) but the engine stores L->pos in the ENGINE
     * frame (camPos y-up, -z — sh_env_update_pose). The light position
     * converts HERE (negate y/z) so every caller passes GAME-frame
     * positions exactly like the decomp (the droplets' wfX/wfY/wfZ, the
     * surface rows, the map5_s00 ripple probe). The axis-falloff table
     * itself is game-frame (sh_light_build_table is called with the
     * y/z-flipped direction — the MINOR-1 note at its call site). */
    pos[0] = (posX >> 4) - (L->pos[0] >> 4);
    pos[1] = (posY >> 4) - ((-L->pos[1]) >> 4);
    pos[2] = (posZ >> 4) - ((-L->pos[2]) >> 4);
    int var_a3 = 0xFF;
    if (env->field_0 != SHENUM_0) {
        for (int i = 0; i < 3; i++) {
            int tempX = pos[i];
            int side = 0;
            if (tempX < 0) { tempX = -tempX; side = 1; }
            int temp_v1 = L->field_38[i][side].vy +
                (int)(((int64_t)L->field_38[i][side].vz *
                       (tempX - L->field_38[i][side].vx)) >> 12);
            if (temp_v1 < var_a3) var_a3 = temp_v1;
        }
    } else {
        var_a3 = 0;
    }
    var_a3 += env->field_20 >> 5;
    if (var_a3 < 0) var_a3 = 0;
    if (var_a3 > env->field_3) var_a3 = env->field_3;
    return var_a3;
}

/* ---- per-vertex MESH flashlight light — func_80057658 (verbatim math)
 * Engine setup per model: gte_lddqa(light.field_0); gte_lddqb_0();
 * gte_ldtr_0(); SetGeomOffset(-1024,-1024); SetGeomScreen(16).
 * Per vertex: rot matrix rows [R0=field_28 beam*intensity; R1=normal<<5;
 * R2=delta Q8], rtps(v0=R2):
 *   MAC1 = (R0 . d) >> 12 ; IR1 = clamp16     -> Sx = UNR*IR1 + OFX
 *   MAC2 = (R1 . d) >> 12 ; IR2 = clamp16     -> Sy = UNR*IR2 + OFY
 *   z    =  R2 . d (raw)  ; SZ3 = clamp(z>>12, 0, 0xFFFF)
 *   UNR  = UNRDivide(H=16, SZ3)
 *   sxC  = clamp((Sx >> 16), -1024, 1023) + 1024   (s16 DVECTOR store)
 *   syC  = clamp((Sy >> 16), -1024, 1023) + 1024
 *   dp   = clamp((UNR*DQA + 0) >> 12, 0, 0x1000)   (stdp = IR0 — see the
 *         v8 CORRECTION note at the code: DuckStation TruncateAndSetIR<0>
 *         saturates IR0 to [0, 0x1000], not 0x7FFF)
 * value = ((sxC*syC) + syC*(dp>>4)) >> 5;  -= 16; clamp >= 0;
 *         += field_20 >> 5 (worldLightIntensity ambient);
 *         += min((sxC>>1) + (dp>>2), 48);
 *         clamp to field_3 (max brightness).                                 */
typedef struct {
    int16_t r0[3];   /* field_28: beam * intensity (s16 Q12)  */
    int16_t lp[3];   /* field_30: light position (Q8, glTF)   */
    int16_t dqa;     /* DQA = Q12_TO_Q4(intensity)            */
    int     wliAmb;  /* field_20 >> 5 (enum-1 ambient term)   */
    int     maxB;    /* field_3                               */
    int     wliRaw;  /* v8 enum-2: field_20 RAW (func_80057A3C
                      * adds the un-shifted worldLightIntensity) */
} ShMeshLight;

/* v8 VERBATIM — the engine's gte_ll (func_80057A3C's N.L), which the SH1
 * code encodes as 0x4A4A6412 = MVMVA{sf=1, m=LLM(1), v=V0, tx=NONE(3),
 * lm=1} (gte_macros.inc "ll": mvmva 1,1,0,3,1). cv=3 is NOT FC — swanstation
 * swanstation src/core/gte.c:471-500 command_mvmva (the C port; old cite gte.cpp:571-585) routes translation selector 3 to the default plain
 * MulMatVec with a ZERO translation (only cv=2 takes MulMatVecBuggy), so
 * the row-0 result is the FULL 3-term dot with no translation:
 *   IR1 = clamp((l0*vx + l1*vy + l2*vz) >> 12, 0, 0x7FFF)
 * (s16*s16 products fit 32 bits — the 44-bit sign-extend and the MAC int32
 * truncation are provably no-ops here).                                  */
static int sh_gte_ll_buggy(int l0, int l1, int l2, int vx, int vy, int vz) {
    /* gte_ll = 0x4A4A6412 = MVMVA{sf=1, m=LLM(1), v=V0, tx=NONE(3), lm=1}
     * — plain MulMatVec with zero translation: FULL 3-term dot. */
    int64_t v = (int64_t)l0 * (int64_t)vx + (int64_t)l1 * (int64_t)vy +
                (int64_t)l2 * (int64_t)vz;
    int mac = (int)(v >> 12);
    if (mac < 0) mac = 0;            /* lm = 1 */
    if (mac > 0x7FFF) mac = 0x7FFF;
    return mac;
}

static int sh_mesh_light_vertex(const ShMeshLight *ml,
                                int nx5, int ny5, int nz5,      /* normal << 5 */
                                int dx, int dy, int dz) {        /* delta Q8    */
    /* dot products (s64 like the GTE MACs, >> 12 with s32 truncation) */
    int ir1 = clamp16((int)(((int64_t)ml->r0[0] * dx + (int64_t)ml->r0[1] * dy +
                             (int64_t)ml->r0[2] * dz) >> 12));
    int ir2 = clamp16((int)(((int64_t)nx5 * dx + (int64_t)ny5 * dy +
                             (int64_t)nz5 * dz) >> 12));
    int64_t z = (int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz;
    int sz3 = (int)(z >> 12);
    if (sz3 < 0) sz3 = 0;
    if (sz3 > 0xFFFF) sz3 = 0xFFFF;

    uint32_t unr = gte_unr_divide(16, (uint32_t)sz3);

    int64_t sx64 = (int64_t)(int32_t)unr * ir1 - ((int64_t)1024 << 16);  /* OFX */
    int64_t sy64 = (int64_t)(int32_t)unr * ir2 - ((int64_t)1024 << 16);  /* OFY */
    int sxC = (int)(sx64 >> 16);
    int syC = (int)(sy64 >> 16);
    if (sxC < -1024) sxC = -1024; else if (sxC > 1023) sxC = 1023;
    if (syC < -1024) syC = -1024; else if (syC > 1023) syC = 1023;
    sxC = (int16_t)(sxC + 1024);       /* s16 DVECTOR += 1024 wrap-safe */
    syC = (int16_t)(syC + 1024);

    int dp = (int)(((int64_t)(int32_t)unr * ml->dqa) >> 12);
    /* v8 CORRECTION (DuckStation + swanstation src/core/gte.c:250-260 set_ir (the C port; old cite gte.cpp:41-42) — lm=true floors at 0):
     * IR0 — the depth-cue interpolator (stdp) — saturates to [0, 0x1000],
     * NOT [0, 0x7FFF] as v4-v7 had. No visible change for any real preset
     * (max dp = 0x1FFFF * DQA(40) >> 12 = 1280 < 4096), but byte-exact. */
    if (dp < 0) dp = 0; else if (dp > 0x1000) dp = 0x1000;

    int var_a1 = (sxC * syC + syC * (dp >> 4)) >> 5;
    var_a1 -= 16;
    if (var_a1 < 0) var_a1 = 0;
    int var_v1 = (sxC >> 1) + (dp >> 2);
    if (var_v1 > 48) var_v1 = 48;
    var_a1 += ml->wliAmb;
    var_a1 += var_v1;
    if (ml->maxB < var_a1) var_a1 = ml->maxB;
    /* W230: the engine stores var_a1 straight to u8 here
     * (`*(var_t0 - 1) = var_a1;` bodyprog_80056D8C.c:428/:458) with NO
     * negative clamp — the old `if (var_a1 < 0) var_a1 = 0;` was a PoC-only
     * guard. Provable dead: var_a1 >= 0 after the -16 clamp, wliAmb =
     * worldLightIntensity>>5 >= 0 (preset/blend values 0..4710),
     * sxC ∈ [0,2047] and dp ∈ [0,0x1000] keep var_v1 >= 0, and maxB is a
     * u8 — so the value is always in [0, maxB] here. */
    return var_a1;
}

/* ==================================================================== */
/* W233 (family 1) — func_8005E414 (env_effects.c:233-281): the          */
/* DR_AREA / DR_OFFSET draw-area + draw-offset prim pair. DEAD CODE:     */
/* the whole decomp carries ZERO callers (only the definition at         */
/* env_effects.c:233 and the header declaration include/bodyprog/gfx/    */
/* env_effects.h:263 — no jump table, no function pointer, no call       */
/* site; the function is a leftover of the double-buffer swap the        */
/* retail boot never routes through). The PoC has NO GsOUT_PACKET_P      */
/* packet pool and NO DR_AREA/DR_OFFSET GPU consumption (the single      */
/* software framebuffer renders straight to the CPU-side buffer —        */
/* the engine's GPU prim stream is replaced wholesale), so the port      */
/* carries the tables + the transcribed law as a record with NO          */
/* DISPATCH: nothing calls sh1_env_draw_offset_prims and nothing ever    */
/* should (wiring it in would be an invented behavior the engine         */
/* itself never exercises).                                             */
/* ==================================================================== */

/* D_800AE5A8[3] RECT (env_effects.c:22-26) — the three draw areas, NTSC:
 * SCREEN_FRAMEBUFFER_Y_INTERLACED = 32, FRAMEBUFFER_HEIGHT_PROGRESSIVE =
 * 224, SCREEN_WIDTH = 320 (include/bodyprog/screen/data.h:10-24). */
static const int k_envDrawArea[3][4] = {
    {   0,  32, 320, 224 },
    {   0, 256, 320, 224 },
    { 320, 256, 320, 224 },
};
/* D_800AE5C0[3][2] u16 (env_effects.c:28-38) — the draw offsets at the
 * centre of each area, NTSC (the PAL build carries
 * {{160,129},{160,383},{480,383}}; the port is the NTSC corpus rip). */
static const int k_envDrawOffset[3][2] = {
    { 160, 144 },
    { 160, 368 },
    { 480, 368 },
};
#define SH_ENV_ORDERING_TABLE_SIZE 2048   /* include/bodyprog/screen/data.h:56 */

/* the transcribed law: the FOUR prims func_8005E414 builds, in the
 * engine's own order. kind 0 = DR_AREA (rect x/y/w/h), kind 1 =
 * DR_OFFSET (rect x/y). otSlot is the addPrim OT index
 * (g_OrderingTable0[activeBufIdx].org[otSlot]); the leading
 * ClearImage(&D_800AE5A8[2], 0, 0, 0) is an IMMEDIATE VRAM clear of the
 * (320,256) 320x224 halfplane — not a prim, and the PoC's software
 * framebuffer has no VRAM twin, so it is recorded here, not emitted. */
typedef struct {
    int kind;
    int rect[4];
    int otSlot;
    int bufIdx;
} ShEnvDrawOffsetPrim;

void sh1_env_draw_offset_prims(int orgIdx, int activeBufIdx,
                               ShEnvDrawOffsetPrim out[4], int *nOut) {
    int n = 0;
    /* DR_AREA #1: the [2] area, added at the OT's LAST slot (:239-245). */
    out[n].kind = 0;
    out[n].rect[0] = k_envDrawArea[2][0];
    out[n].rect[1] = k_envDrawArea[2][1];
    out[n].rect[2] = k_envDrawArea[2][2];
    out[n].rect[3] = k_envDrawArea[2][3];
    out[n].otSlot = SH_ENV_ORDERING_TABLE_SIZE - 1;
    out[n].bufIdx = activeBufIdx;
    n++;
    /* DR_AREA #2: [0], or [1] when the active buffer is 0, at orgIdx
     * (:247-255). */
    {
        int r = (activeBufIdx == 0) ? 1 : 0;
        out[n].kind = 0;
        out[n].rect[0] = k_envDrawArea[r][0];
        out[n].rect[1] = k_envDrawArea[r][1];
        out[n].rect[2] = k_envDrawArea[r][2];
        out[n].rect[3] = k_envDrawArea[r][3];
        out[n].otSlot = orgIdx;
        out[n].bufIdx = activeBufIdx;
        n++;
    }
    /* DR_OFFSET #1: the [2] offset at the last slot (:257-263). */
    out[n].kind = 1;
    out[n].rect[0] = k_envDrawOffset[2][0];
    out[n].rect[1] = k_envDrawOffset[2][1];
    out[n].otSlot = SH_ENV_ORDERING_TABLE_SIZE - 1;
    out[n].bufIdx = activeBufIdx;
    n++;
    /* DR_OFFSET #2: [0], or [1] at buffer 0, at orgIdx (:265-273). */
    {
        int r = (activeBufIdx == 0) ? 1 : 0;
        out[n].kind = 1;
        out[n].rect[0] = k_envDrawOffset[r][0];
        out[n].rect[1] = k_envDrawOffset[r][1];
        out[n].otSlot = orgIdx;
        out[n].bufIdx = activeBufIdx;
        n++;
    }
    /* GsOUT_PACKET_P = (PACKET*)offset (:275-281) — the packet pool's
     * own advance past the 4 prims; the PoC has no pool (the record
     * above IS the packet stream). */
    *nOut = n;
}

