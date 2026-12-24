/* ==================================================================== */
/* UFO — the map particle family of src/maps/common/particles/ufo.c        */
/* (the ENBAN saucer sprite of the five Channeling-Stone cutscenes),      */
/* ported 1:1 from the decomp (read in full).                             */
/*                                                                        */
/* Engine truth (silent-hill-decomp, every value verbatim file:line):      */
/*   family     ufo.c:10-11 — "UFO effect included in M1S03, M4S05,       */
/*              M5S01, M6S01 and M6S02, drawn during the Channeling      */
/*              Stone cutscenes. Draws the `ENBAN.TIM` sprite (loaded by  */
/*              the map event code)." ParticleType_Ufo = 35               */
/*              (env_effects.h:57). The draw is the map overlay header's  */
/*              func_B4 slot (map1_s03/header.c:92, map4_s05/header.c:79, */
/*              map5_s01/header.c:83, map6_s01/header.c:80,              */
/*              map6_s02/header.c:80 — all sharedFunc_800CE688_1_s03),   */
/*              dispatched from func_8005E89C's slot loop for field_A 35  */
/*              (env_effects.c:650-651 `case 35: g_MapOverlayHdr.        */
/*              func_B4(&poly, i);`).                                    */
/*   spawn     Particle_UfoSpawn(pos, arg1, arg2, arg3) (ufo.c:13-29):    */
/*              the slot = Particle_FreeSlotGet(35) — NO_VALUE -> return  */
/*              (env_effects.c:346-380: the wrap search from             */
/*              g_Particle_ActiveCount over particleBufferSize, full ->   */
/*              NO_VALUE; registers field_A = 35 and bumps the active     */
/*              count). The field writes (the s_Particle stores,          */
/*              map.h:181-257):                                          */
/*                field_0.vx_0 = Q12_TO_Q8(pos->vx)                       */
/*                vy_8        = Q12_TO_Q8(pos->vy)                        */
/*                field_4.vz_4 = Q12_TO_Q8(pos->vz)                       */
/*                field_C.s_0.field_0 = arg1 / 2                          */
/*                field_C.s_0.field_2 = Q12_TO_Q8(arg2)                    */
/*                field_B = arg3                                          */
/*              The CALLERS (the five cutscene drivers, one               */
/*              Particle_UfoSpawn per saucer PER GAME FRAME while the      */
/*              state machine holds its spawn states):                    */
/*                MAP1_S03 map1_s03.c:1523, 1528, 1534, 1539 — steps      */
/*                  6/7/8/9 (&D_800E200C, Q12(0.5f), Q12(0.05f), 0)       */
/*                MAP4_S05 map4_s05.c:411, 416, 426 — steps 6/7/9        */
/*                  (&D_800D7D88, Q12(0.6f), Q12(0.15f), 0); step 8 the   */
/*                  close-up (&D_800D7D88, Q12(1.0f), Q12(0.2f), 1)      */
/*                  :421 — arg3 & 1 = the full-screen beam variant        */
/*                MAP5_S01 map5_s01.c:880, 885, 1015 — steps 6/7/9        */
/*                  (&D_800F0180, Q12(0.5f), Q12(0.05f), 0); step 8 the   */
/*                  close-up (Q12(1.0f), Q12(0.1f), 1) :890               */
/*                MAP6_S01 map6_s01_2.c:775-779, 784-788, 821-825 — the   */
/*                  5-saucer loop i<ARRAY_SIZE(D_800D4174)=5             */
/*                  (&D_800D4174[i], Q12(0.5f), Q12(0.05f), 0); step 8    */
/*                  the close-up (i == 0) :793-797 — ONLY saucer 0 beams  */
/*                MAP6_S02 map6_s02_2.c:471-474, 487-490 — the 15-saucer  */
/*                  loop i<15 (&D_800D3B78[i], Q12(0.5f), Q12(0.05f), 0); */
/*                  step 9 the far variant (Q12(0.5f), Q12(0.15f), 0)     */
/*                  :495-498; the tail steps 11/12/13 :578-592 (skipped   */
/*                  per saucer while !Get(469) && D_800D3C8C >=           */
/*                  D_800D3C2C[i], :580)                                  */
/*              The emitter positions: MAP4_S05's is CODE (the cutscene   */
/*              step-3 init D_800D7D88 = (Q12(155.0f), Q12(-16.0f),       */
/*              Q12(28.0f)), map4_s05.c:394-396); MAP6_S01's 5-saucer     */
/*              ring inits from the binary radius table D_800D4114[i]    */
/*              around the code constants (-Q12(23.0f), -Q12(1.0f),        */
/*              Q12(18.0f)) (map6_s01_2.c:735-739); MAP1_S03 (D_800E200C) */
/*              / MAP5_S01 (D_800F0180) / MAP6_S02 (D_800D3B78[15]) are  */
/*              binary overlay .data — the initial values are NOT in the  */
/*              decomp repo (the same class as map7_s02 STONE2_H).        */
/*   draw      sharedFunc_800CE688_1_s03(poly, idx) (ufo.c:31-156):       */
/*              1. field_A = 0 FIRST (ufo.c:65) — the particle is        */
/*                 ONE-SHOT: it dies the very frame it is drawn (the      */
/*                 next frame's slot loop sees field_A == 0 and skips     */
/*                 it).                                                   */
/*              2. if (field_B & 1) — the full-screen BEAM overlay        */
/*                 (ufo.c:66-97): TWO SPRTs + TWO DR_TPAGEs into           */
/*                 g_OrderingTable2[g_ActiveBufferIdx].org[15] (the      */
/*                 overlay OT's TOP bucket — painted over the whole       */
/*                 world OT0): sprite 0 X=-160 W=256, sprite 1 X=96        */
/*                 W=64 (the full 320 px), Y=-112, H=                      */
/*                 FRAMEBUFFER_HEIGHT_PROGRESSIVE (224, data.h:17),       */
/*                 u0=0, v0 = (g_ActiveBufferIdx == 0) ? 32 : 0,          */
/*                 code PRIM_RECT|RECT_BLEND|RECT_TEXTURE, color          */
/*                 (128,128,128) = UNITY modulate, and the tpages         */
/*                 getTPage(2, 0, ((bufIdx << 4) + (i << 2)) << 6,        */
/*                 ((bufIdx << 4) >> 4 & 1) << 8) — 15bpp, ABR-0. THE     */
/*                 SAMPLE REGION IS THE ACTIVE DRAW BUFFER'S OWN ROWS,    */
/*                 ROW-ALIGNED: draw.c:40 GsDefDispBuff2(0, 32, 0, 256)   */
/*                 puts the two draw buffers at VRAM y 32..255 / 256..479, */
/*                 the sprite's tpage y-base ((bufIdx << 4 >> 4 & 1) <<   */
/*                 8, ufo.c:82) selects bufIdx's own half (0 / 256) and   */
/*                 v0 = 32 / 0 (ufo.c:76) is exactly that half's first    */
/*                 row (32 for the y=32 buffer, 0 for the y=256 one) —   */
/*                 the 224-tall H then samples EXACTLY the buffer being   */
/*                 drawn at the same screen pixel (the SPRTs ride         */
/*                 OT2.org[15], walked AFTER the whole world OT0:         */
/*                 game_main.c:300-301 GsDrawOt(OT0) then GsDrawOt(OT2)), */
/*                 so the ABR-0 50% self-blend is the IDENTITY — the     */
/*                 pass's RGB-visible output is NIL. Its real machinery   */
/*                 is the two DR_STP packets (SetDrawStp 1 at OT0's      */
/*                 org[ORDERING_TABLE_SIZE - 1] and SetDrawStp 0 at OT2's  */
/*                 org[0], ufo.c:89-95) — the GP0 0xE6 VRAM write-mask     */
/*                 bracketing the world draw (hardware bit15 masking —   */
/*                 the stale-pixel persistence the close-up frames ride  */
/*                 on); the PoC's RGB raster has no bit15/write-mask      */
/*                 equivalent, so the beam latch is carried (the         */
/*                 collect's field_B & 1 state) but paints NOTHING —    */
/*                 identical RGB output to the engine's own pass.        */
/*              3. then FOUR world POLY_FT4s (ufo.c:99-153): for i 0..3,  */
/*                 the offset SVECTOR = particle Q8 - the PLAYER Q8 (the  */
/*                 scratch field_0, func_8005E89C:399-404), each axis of  */
/*                 i != 0 += Rng_SymmetricOffset(Rng_Rand16(),            */
/*                 (u16)field_C.s_0.field_2) = (rand % range) - (range >> */
/*                 1) (ufo.c:34-35, 109-111) and polyV =                  */
/*                 (Rng_GenerateUInt(0, 1) == 0) << 6 (ufo.c:112 — 0/64,  */
/*                 the sheet's stacked frame row); the GTE ldv0/rtps/     */
/*                 stsxy/stsz (ufo.c:119-122) projects the offset through  */
/*                 the worldToScreenMat at the PLAYER position             */
/*                 (Vw_WorldScreenMatrixAtPositionGet + SetRot/Trans,       */
/*                 env_effects.c:406-409 — the translation carries        */
/*                 (player - camera), so the projection is the particle's */
/*                 true view position); the cull z <= 0 || (z >> 3) >=     */
/*                 0x800 || |sxy.x| > 200 || |sxy.y| > 160 RETURNS from    */
/*                 the whole draw (ufo.c:124-129 — the remaining quads    */
/*                 die); halfSize = ((u16)field_C.s_0.field_0 *          */
/*                 field_2C) / z >> 4 (ufo.c:132 — field_2C =             */
/*                 gte_ReadGeomScreen, the LIVE projection distance       */
/*                 H); the quad = the (sx, sy) ± halfSize square          */
/*                 (ufo.c:136-139); setRGB0Fast(0x40, 0x40, 0x40) = HALF  */
/*                 modulate + setSemiTrans (ufo.c:141-143); the UVs       */
/*                 (ufo.c:145-148) u 128..255 / v polyV..polyV+63 through */
/*                 clut getClut(768, 128) (the ENBAN CLUT row at VRAM      */
/*                 (768,128)) and the tpage word 44 = 0b0101100 (through  */
/*                 dumpTPage's own field split, libgpu.h:266-270): bits  */
/*                 0-3 = 12 (page x 768), bit 4 = 0 (page y 0), bits 5-6  */
/*                 = ABR-1 = B + F ADDITIVE, bits 7-8 = 4bpp — page-local */
/*                 u 128..255 = the ENBAN sheet's u 0..127 (the 128-texel */
/*                 sheet sits at VRAM (896, 0): the D_* descriptor {tPage */
/*                 {0,12}, u=128, v=0, clutX=768, clutY=128} inferred     */
/*                 from the draw's own UVs — fs_queue.c:657 x = u +      */
/*                 ((tPage[1] & 0xF) << 6) = 128 + 768 = 896, :660 y =   */
/*                 v + ((tPage[1] << 4) & 0x100) = 0); the OT bucket z    */
/*                 >> 3 (ufo.c:150 —    */
/*                 the mesh bucket space).                                 */
/*   sheet     ENBAN.TIM (the disc file TIM/ENBAN.TIM, FILE_TIM_          */
/*             ENBAN_TIM): 4bpp, 128x128 texels, ONE 16-entry CLUT row —  */
/*             a grayscale ramp (entry 0 = 0x0000 the hole; entries 1..15  */
/*             carry the STP bit 15) — TWO 128x64 sprite frames stacked   */
/*             (the polyV 0/64 selector). The compiled-in sheet is        */
/*             VERBATIM (ufo_tim_data.h, tools/extract_ufo_tim.py —       */
/*             sh1_assets/TIM/ENBAN.TIM); a GLB SH1X.ufoTex EXTRAs block  */
/*             (the W149 ripper, _room_ufo_tex) OVERRIDES it at load —    */
/*             the fireTex contract.                                       */
/*   per frame func_8005E89C (env_effects.c:382-600) sets the scratch     */
/*             (field_0 = the player Q8, worldToScreenMat, field_2C =      */
/*             gte_ReadGeomScreen) and dispatches every live slot at the  */
/*             30 Hz logic rate.                                           */
/*   buffer    g_Particle_Buffer[MAP_PARTICLE_COUNT_MAX]: 300             */
/*             (map1_s03.h:23), 250 (map4_s05.h:17), 200 (map5_s01.h:12,  */
/*             map6_s01.h:22, map6_s02.h:19).                              */
/*   RNG       the GLOBAL kernel RNG (main/rng.c LCG, seed 1664525 /      */
/*             1013904223; Rng_Rand16 = Rand32 >> 17, rng.c:5-18) — the    */
/*             same fixed-seed module stream stand-in as the fire/snow    */
/*             (--ufo-seed). The draw consumes 4 draws per jittered quad   */
/*             (x, y, z offsets + the polyV gen), 12 per particle.         */
/*                                                                        */
/* PoC architecture (the fire/glass split): the TICK (30 Hz, the          */
/* engine's per-frame spawn cadence) is the engine's own frame pair —    */
/* the map event's spawn, then the virtual draw's field_A = 0 free (the   */
/* particle dies at its draw; the NEXT tick's spawn re-takes the slot —   */
/* the head-free in ufo_tick models the draw's kill for the ticks that   */
/* carry no render, so the steady state is ONE live particle per        */
/* saucer exactly like the engine); the RENDER (sh1_water.c's family    */
/* collect) is the fused draw's projection half — the field_A=0 kill,   */
/* the 4-quad emission (the culls, the size law, the ENBAN UVs, the OT  */
/* bucket) — and the fire blit (sh1_render.c fire_blit_quad, sheet 6 =  */
/* the ENBAN sheet, ABR-1) rasterizes each quad. The BEAM latches but   */
/* paints NOTHING (the identity analysis above — the RGB output         */
/* matches the engine's own pass).              */
/*                                                                        */
/* THE EVENT (the glass family's contract): the spawn is CUTSCENE-GATED  */
/* — the engine NEVER spawns at a fresh boot (the Channeling-Stone        */
/* cutscene holds the state machine in its spawn states, steps 6..9, one */
/* call per saucer per game frame). The PoC models the POST-event room   */
/* (the family enabled = the overlay's own compilation, ufo.c #included  */
/* by the five map overlays): the module fires the overlay's per-frame  */
/* spawn cadence at the emitter position — verbatim where the decomp      */
/* carries it in code (MAP4_S05 (155,-16,28); MAP6_S01's ring CENTER     */
/* (-23,-1,18), the binary radius table degenerating the 5 emitters to  */
/* the center), the documented (0,0,0) stand-in for the three            */
/* binary-only .data origins (MAP1_S03/MAP5_S01/MAP6_S02) — --ufo-at     */
/* overrides. The close-up variant (the beam) is --ufo-beam (the step-8   */
/* call's arg3&1). The cutscene drift laws (map1_s03.c:1542-1545 etc.)   */
/* stay in the emission catalog — they are the MAP EVENT code, not the   */
/* family.                                                                */
/* ==================================================================== */

#define UFO_COUNT_MAX       300   /* MAP_PARTICLE_COUNT_MAX (map1_s03.h:23) */
#define UFO_TS30            136   /* TIMESTEP_30_FPS = g_DeltaTime Q12(1/30) */
#define UFO_OT_SIZE         2048  /* ORDERING_TABLE_SIZE (data.h:56)         */
#define UFO_TYPE            35    /* ParticleType_Ufo (env_effects.h:57)      */
#define UFO_GEOM_SCREEN     224   /* SCREEN_GEOM_DIST (the world-path H)     */
#define UFO_SEED_DEFAULT   1u    /* the fixed module RNG seed                */

/* the decomp's fixed-point macros, verbatim (fixed_point.h) */
#define UFO_Q12_TO_Q8(x)        ((x) >> 4)   /* Q12_TO_Q8                     */
#define UFO_ABS(x)              (((x) < 0) ? -(x) : (x))

/* the s_Particle fields ufo.c touches (map.h:181-229) — the PoC split */
typedef struct {
    int32_t  x, z;         /* field_0.vx_0 / field_4.vz_4 (s32, Q8) —    */
                           /* map.h:185/:199 (a 155 m emitter is 39680     */
                           /* Q8, past the s16 domain)                     */
    int16_t  y;            /* vy_8 (q3_12 s16, map.h:206 — wraps ±128 m) */
    uint8_t  type;         /* field_A: 0 free / 35 live (ParticleType_Ufo) */
    uint8_t  flags;        /* field_B: bit 0 = the full-screen beam       */
    int16_t  sizeQ12;      /* field_C.s_0.field_0 = arg1 / 2              */
    int16_t  jitterQ8;     /* field_C.s_0.field_2 = Q12_TO_Q8(arg2)       */
} UfoPart;

/* the per-overlay emitter config (the verbatim cutscene spawn calls) */
typedef struct {
    int32_t  vx, vy, vz;    /* the emitter position, engine Q12 (y-down)    */
    uint16_t sizeQ12;       /* arg1 (the engine's Q12 literal)             */
    uint16_t jitterQ12;     /* arg2 (the engine's Q12 literal)             */
    uint32_t flags;         /* arg3 (the step-8 close-up sets bit 0)       */
    int      binOnly;       /* 1 = the .data origin is binary-only: the    */
                            /* documented (0,0,0) stand-in (--ufo-at)     */
} UfoEmitter;

typedef struct {
    UfoPart  p[UFO_COUNT_MAX];
    int      count;              /* particleBufferSize (per overlay)        */
    int      activeCount;        /* g_Particle_ActiveCount                  */
    uint32_t rngSeed;            /* the module RNG stream (the --glass      */
                                 /* discipline; the engine shares the      */
                                 /* global kernel stream)                  */
    int      enabled;            /* user toggle                             */
    int      overlay;            /* 0 MAP1_S03, 1 MAP4_S05, 2 MAP5_S01,     */
                                 /* 3 MAP6_S01, 4 MAP6_S02                 */
    int      beam;               /* --ufo-beam: the close-up arg3&1 variant */
    int      beamThisFrame;      /* the collect's field_B & 1 latch (ufo.c:66) */
    int      nEmitters;          /* the overlay's saucer count              */
    UfoEmitter em[15];           /* the live (possibly --ufo-at-staged)     */
                                 /* emitter set                             */
    int      atSet;              /* --ufo-at overrode the origin            */
    int      ticksDone;          /* 30 Hz ticks simulated so far           */
    double   lastTickT;          /* track time at the last tick             */
    int      liveCount;          /* diagnostic: live (35) particles         */
} Ufo;

/* ---- RNG: main/rng.c 1:1 (the fire's stream discipline) --------------- */
static uint32_t ufo_rng(Ufo *U) {
    U->rngSeed = U->rngSeed * 1664525u + 1013904223u;
    return U->rngSeed;
}
static int ufo_rand16(Ufo *U) {              /* Rng_Rand16 = Rand32>>17 */
    return (int)(ufo_rng(U) >> 17);
}
/* Rng_GenerateUInt(rand, low, high) (rng.h:62-91): Rand16 % range + low */
static int ufo_gen(Ufo *U, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)ufo_rand16(U) % (uint32_t)n) + lo;
}

/* the (Rng % range) - (range >> 1) symmetric offset, ufo.c:34-35 */
static int ufo_symmetric_offset(Ufo *U, int range) {
    return (int)((uint32_t)ufo_rand16(U) % (uint32_t)range) - (range >> 1);
}

/* the s16 store of a q3_12 field (the engine's C assignment) */
static inline int16_t ufo_s16(int32_t v) {
    return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu);
}

/* ---- Particle_FreeSlotGet(35) (env_effects.c:346-380), 1:1 ------------- */
static int ufo_free_slot_get(Ufo *U, int partType) {
    int partIdx = U->activeCount;
    int i;
    for (i = 0; i < U->count; i++, partIdx++) {
        if (partIdx >= U->count) {
            partIdx = 0;              /* wrap to first slot */
        }
        if (U->p[partIdx].type == 0) {
            break;                     /* free slot found */
        }
    }
    if (i == U->count) {
        return -1;                     /* NO_VALUE: buffer full */
    }
    U->p[partIdx].type = (uint8_t)partType;
    U->activeCount = partIdx + 1;
    return partIdx;
}

/* ---- Particle_UfoSpawn(pos, arg1, arg2, arg3) (ufo.c:13-29), 1:1 ------- */
static void ufo_spawn(Ufo *U, int32_t posQ12X, int32_t posQ12Y, int32_t posQ12Z,
                      uint16_t arg1, uint16_t arg2, uint32_t arg3) {
    int partIdx = ufo_free_slot_get(U, UFO_TYPE);
    if (partIdx == -1) {               /* NO_VALUE: full -> return          */
        return;
    }
    UfoPart *p = &U->p[partIdx];
    p->x        = UFO_Q12_TO_Q8(posQ12X);            /* field_0.vx_0 (s32) */
    p->y        = ufo_s16(UFO_Q12_TO_Q8(posQ12Y));   /* vy_8 (the s16 store) */
    p->z        = UFO_Q12_TO_Q8(posQ12Z);            /* field_4.vz_4 (s32) */
    p->sizeQ12  = ufo_s16((int32_t)arg1 / 2);        /* field_C.s_0.fld0 */
    p->jitterQ8 = ufo_s16(UFO_Q12_TO_Q8((int32_t)arg2)); /* .field_2    */
    p->flags    = (uint8_t)arg3;                     /* field_B          */
}

/* ---- the emitter tables (the verbatim cutscene calls; TO_FIXED         */
/* truncation of the float literals: Q12(0.5f)=2048, Q12(0.05f)=204,       */
/* Q12(0.6f)=2457, Q12(0.15f)=614, Q12(1.0f)=4096, Q12(0.2f)=819,        */
/* Q12(0.1f)=409, Q12(155.0f)=634880, Q12(-16.0f)=-65536,                 */
/* Q12(28.0f)=114688, Q12(-23.0f)=-94208, Q12(-1.0f)=-4096,               */
/* Q12(18.0f)=73728) ------------------------------------------------------ */
/* MAP1_S03: steps 6/7/8/9 (Q12(0.5), Q12(0.05), 0); the emitter           */
/* D_800E200C is BINARY-ONLY .data (map1_s03.h:38 extern; no init in the  */
/* repo) — the documented (0,0,0) stand-in, --ufo-at overrides.            */
static const UfoEmitter kUfoEmitMap1S03[1] = {
    { 0, 0, 0, 2048, 204, 0, 1 },
};
/* MAP4_S05: steps 6/7/9 (Q12(0.6), Q12(0.15), 0); step 8 the close-up     */
/* (Q12(1.0), Q12(0.2), 1) — the origin VERBATIM from code (the cutscene   */
/* step-3 init, map4_s05.c:394-396).                                      */
static const UfoEmitter kUfoEmitMap4S05[1] = {
    { 634880, -65536, 114688, 2457, 614, 0, 0 },
};
static const UfoEmitter kUfoEmitMap4S05Beam[1] = {
    { 634880, -65536, 114688, 4096, 819, 1, 0 },
};
/* MAP5_S01: steps 6/7/9 (Q12(0.5), Q12(0.05), 0); step 8 the close-up     */
/* (Q12(1.0), Q12(0.1), 1); D_800F0180 BINARY-ONLY (stand-in).             */
static const UfoEmitter kUfoEmitMap5S01[1] = {
    { 0, 0, 0, 2048, 204, 0, 1 },
};
static const UfoEmitter kUfoEmitMap5S01Beam[1] = {
    { 0, 0, 0, 4096, 409, 1, 1 },
};
/* MAP6_S01: the 5-saucer loop (Q12(0.5), Q12(0.05), 0; the close-up       */
/* beams ONLY saucer 0) — the ring init map6_s01_2.c:735-739 is            */
/* FP_FROM(D_800D4114[i].vx * Sin(i/5)) - Q12(23.0), ... - Q12(1.0),       */
/* vz = Q12(18.0): the radius table is BINARY-ONLY, so the 5 emitters      */
/* degenerate to the code's ring CENTER (-23, -1, 18) — documented.        */
static const UfoEmitter kUfoEmitMap6S01[5] = {
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
};
static const UfoEmitter kUfoEmitMap6S01Beam[5] = {
    { -94208, -4096, 73728, 2048, 204, 1, 0 },   /* i == 0 beams :795 */
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
    { -94208, -4096, 73728, 2048, 204, 0, 0 },
};
/* MAP6_S02: the 15-saucer loop steps 6/8 (Q12(0.5), Q12(0.05), 0), step  */
/* 9 the far variant (Q12(0.5), Q12(0.15), 0); the 15 positions are        */
/* BINARY-ONLY (the array is overlay .data; no init loop in the repo).     */
static const UfoEmitter kUfoEmitMap6S02[15] = {
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
    { 0, 0, 0, 2048, 204, 0, 1 },
};

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ------------- */
static unsigned g_ufoSeed = UFO_SEED_DEFAULT;
static int      g_ufoAtSet = 0;
static float    g_ufoAt[3] = { 0.0f, 0.0f, 0.0f };

static void ufo_reset(Ufo *U) {
    memset(U->p, 0, sizeof(U->p));
    U->activeCount = 0;
    U->rngSeed = g_ufoSeed;
    U->ticksDone = 0;
    U->lastTickT = 0;
    U->liveCount = 0;
    U->beamThisFrame = 0;
    /* the emitter set: the overlay's verbatim table (the close-up beam   */
    /* variant swaps the arg3&1 row), --ufo-at pins the debug origin      */
    const UfoEmitter *tab;
    switch (U->overlay) {
        case 1:  tab = U->beam ? kUfoEmitMap4S05Beam : kUfoEmitMap4S05;
                 U->count = 250; U->nEmitters = 1; break;   /* map4_s05.h:17 */
        case 2:  tab = U->beam ? kUfoEmitMap5S01Beam : kUfoEmitMap5S01;
                 U->count = 200; U->nEmitters = 1; break;   /* map5_s01.h:12 */
        case 3:  tab = U->beam ? kUfoEmitMap6S01Beam : kUfoEmitMap6S01;
                 U->count = 200; U->nEmitters = 5; break;   /* map6_s01.h:22 */
        case 4:  tab = kUfoEmitMap6S02;
                 U->count = 200; U->nEmitters = 15; break;  /* map6_s02.h:19 */
        default: tab = kUfoEmitMap1S03;
                 U->count = 300; U->nEmitters = 1; break;   /* map1_s03.h:23 */
    }
    for (int e = 0; e < U->nEmitters; e++)
        U->em[e] = tab[e];
    if (g_ufoAtSet) {
        /* --ufo-at X,Y,Z (glTF metres) — the engine Q12 emitter origin    */
        for (int e = 0; e < U->nEmitters; e++) {
            U->em[e].vx = (int32_t)(g_ufoAt[0] * 4096.0f);
            U->em[e].vy = (int32_t)(-g_ufoAt[1] * 4096.0f);
            U->em[e].vz = (int32_t)(-g_ufoAt[2] * 4096.0f);
            U->em[e].binOnly = 0;
        }
        U->atSet = 1;
    } else {
        U->atSet = 0;
    }
}

static void ufo_init(Ufo *U, int overlay) {
    memset(U, 0, sizeof(*U));
    U->overlay = overlay;
    U->enabled = 1;
    ufo_reset(U);
}

/* one 30 Hz engine frame = the engine's own frame pair (game_sys_states */
/* runs the map event's Particle_UfoSpawn, then func_8005E89C's draw):    */
/*   1. the draw's kill FIRST — field_A = 0 (ufo.c:65): every live slot  */
/*      from the PREVIOUS frame dies (its draw happened at that frame;   */
/*      without this head-free the PoC's multi-tick sync catch-up        */
/*      accumulates one un-drawn generation per tick — the engine never */
/*      holds more than one live ufo particle per saucer);               */
/*   2. the spawn — ONE Particle_UfoSpawn per emitter (the cutscene      */
/*      state machine's per-frame cadence, ufo.c:13-29; no dt term).     */
static void ufo_tick(Ufo *U, int32_t dt) {
    (void)dt;    /* the spawn carries no dt term (ufo.c:13-29)            */
    for (int i = 0; i < U->count; i++)
        if (U->p[i].type == UFO_TYPE) U->p[i].type = 0;  /* ufo.c:65 */
    for (int e = 0; e < U->nEmitters; e++) {
        const UfoEmitter *em = &U->em[e];
        ufo_spawn(U, em->vx, em->vy, em->vz, em->sizeQ12, em->jitterQ12,
                  em->flags);
    }
    int live = 0;
    for (int i = 0; i < U->count; i++)
        if (U->p[i].type == UFO_TYPE) live++;
    U->liveCount = live;
}

static void ufo_sync_live(Ufo *U, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < U->ticksDone || t < U->lastTickT - 1e-9) {
        ufo_reset(U);                   /* backward jump: re-simulate        */
    }
    while (U->ticksDone < target) {
        ufo_tick(U, UFO_TS30);
        U->ticksDone++;
    }
    U->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 */
static void ufo_sync_live_stall(Ufo *U, double t) {
    ufo_tick(U, 273);
    U->ticksDone += 2;
    U->lastTickT  = t;
}
