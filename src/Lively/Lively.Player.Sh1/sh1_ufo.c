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
/*                  :495-498; the tail steps 10/12/13 :578-592 (skipped   */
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
/*                 scratch field_0, func_8005E89C:399-404 — a LOSSY Q8:    */
/*                 Q8(FP_FROM(player,12)), the player position truncated */
/*                 to whole metres then re-scaled, NOT the exact player    */
/*                 Q8) — ALL THREE components TRUNCATED to s16 (Math_      */
/*                 SetSVectorFastSum, ufo.c:101-104 + math.h:256-258 +     */
/*                 libgte.h:148-151: the (u16) casts + the packed         */
/*                 *(s32*)&vx store — vx = x & 0xFFFF, vy = y & 0xFFFF —  */
/*                 and the vz store (vec)->vz = (z) into the s16 SVECTOR  */
/*                 field (only the z ARGUMENT, field_4.vz_4 - field_0.vz  */
/*                 both s32, is computed at full s32 before the           */
/*                 truncating store) — a wrap at ±128 m (Q8 32768) on     */
/*                 EVERY axis), each axis of                             */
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
/*             input/ENBAN.TIM); a GLB SH1X.ufoTex EXTRAs block           */
/*             (the W149 ripper, _room_ufo_tex) OVERRIDES it at load —    */
/*             the fireTex contract.                                       */
/*   per frame func_8005E89C (env_effects.c:382-676) sets the scratch     */
/*             (field_0 = the whole-metre player Q8 — Q8(FP_FROM(player,  */
/*             12)), the lossy scratch above; worldToScreenMat,            */
/*             field_2C = gte_ReadGeomScreen) and dispatches every live   */
/*             slot at the 30 Hz logic rate.                               */
/*   buffer    g_Particle_Buffer[MAP_PARTICLE_COUNT_MAX]: 300             */
/*             (map1_s03.h:23), 250 (map4_s05.h:17), 200 (map5_s01.h:12,  */
/*             map6_s01.h:22, map6_s02.h:19).                              */
/*   RNG       the GLOBAL kernel RNG (main/rng.c LCG — the constants     */
/*             are the multiplier 1664525 / increment 1013904223,        */
/*             NOT a seed; Rng_Rand16 = Rand32 >> 17, rng.c:5-18) — the  */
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
/* spawn cadence at the emitter position — MAP4_S05's (155,-16,28) is     */
/* code-verbatim (map4_s05.c:394-396), MAP6_S01's ring is COMPUTED from   */
/* the recovered radius table D_800D4114 through the verbatim sine LUT   */
/* (the engine's own case-0 law, map6_s01_2.c:735-740 — a tight           */
/* 0.44-0.68 m pentagon around the code-verbatim CENTER (-23,-1,18),      */
/* NOT degenerate to the center), and the three .data origins (MAP1_S03/ */
/* MAP5_S01/MAP6_S02) are the W199 disc-BIN recoveries (MAP1_S03.BIN     */
/* @0x18A94, MAP5_S01.BIN@0x26C08, MAP6_S02.BIN@0xA600 — the values sit   */
/* outside the decomp sources) — --ufo-at                                  */
/* overrides. The close-up variant (the beam) is --ufo-beam (the step-8   */
/* call's arg3&1). The cutscene drift laws (map1_s03.c:1542-1545 etc.)   */
/* stay in the emission catalog — they are the MAP EVENT code, not the   */
/* family.                                                                */
/* ==================================================================== */

#include "sh_sine_table.h"   /* W199: Math_Sin/Cos — the verbatim
 * g_SineTable LUT (the MAP6_S01 ring init law, map6_s01_2.c:735-740) */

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
    int      binOnly;       /* 1 = the .data origin recovered from the     */
                            /* disc BIN (W199; still outside the decomp    */
                            /* sources) — --ufo-at overrides               */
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
/* MAP1_S03: steps 6/7/8/9 (Q12(0.5), Q12(0.05), 0); the emitter
 * D_800E200C is .data NOT in the decomp repo (map1_s03.h:42 extern) —
 * W199 recovered it from the disc overlay MAP1_S03.BIN @ VA 0x800E200C
 * (base 0x800C9578 → file 0x18A94): (-57344, -47104, 98304) =
 * Q12(-14.0, -11.5, 24.0) m — the value sits right beside the case-8
 * bone-cam eye (-13.91, -11.5, 22.11), map1_s03.c:1532 (the saucer the
 * close-up aims at). binOnly marks the .data origin (still outside the
 * decomp sources); --ufo-at overrides. */
static const UfoEmitter kUfoEmitMap1S03[1] = {
    { -57344, -47104, 98304, 2048, 204, 0, 1 },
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
/* MAP5_S01: steps 6/7/9 (Q12(0.5), Q12(0.05), 0); step 8 the close-up
 * (Q12(1.0), Q12(0.1), 1). W199: D_800F0180 recovered from MAP5_S01.BIN
 * @ 0x26C08: (-812032, -58368, -38912) = Q12(-198.25, -14.25, -9.5) m
 * (the step-9 flight path re-points vy/vz at 2.5 s/4.6 s,
 * map5_s01.c:939-940/:975-977; vx never moves after the init). */
static const UfoEmitter kUfoEmitMap5S01[1] = {
    { -812032, -58368, -38912, 2048, 204, 0, 1 },
};
static const UfoEmitter kUfoEmitMap5S01Beam[1] = {
    { -812032, -58368, -38912, 4096, 409, 1, 1 },
};
/* MAP6_S01: the 5-saucer loop (Q12(0.5), Q12(0.05), 0; the close-up
 * beams ONLY saucer 0, map6_s01_2.c:795). W199: the case-0 ring init
 * (:735-740) computes the emitters from the .data radius table
 * D_800D4114[5] (map6_s01.h:35 — NOT in the decomp sources; recovered
 * from MAP6_S01.BIN @ 0xAB9C, the DVECTOR s16 pairs in
 * kUfoRingTabMap6S01 below):
 *   D_800D4174[i].vx = FP_FROM(D_800D4114[i].vx * Math_Sin((i<<12)/5), 12) - Q12(23.0f)
 *   D_800D4174[i].vy = FP_FROM(D_800D4114[i].vx * Math_Cos((i<<12)/5), 12) - Q12(1.0f)
 *   D_800D4174[i].vz = Q12(18.0f)
 * FP_TO(i,12) = i<<12 and /5 is INTEGER division — the angles
 * {0, 819, 1638, 2457, 3276} q12-turns = {0, 71.98, 143.96, 215.95,
 * 287.93} deg (819/4096 of a full turn = 71.982421875 deg, not 72.0 —
 * exact 72 deg would need 819.2) (the truncated pentagon); the radii |vx| are 0.44-0.68 m
 * (a TIGHT ring around (-23, -1, 18); the step-9 expansion
 * map6_s01_2.c:801-819 then scales the .vy speeds outward — the walk's
 * motion law). ufo_reset runs the engine's own law through the
 * verbatim LUT (sh_math_sin/cos) and sh1_ufo_cutscene_arm OVERWRITES
 * the emitters for the armed overlay — the static kUfoEmitMap6S01 rows
 * below are the CENTER stand-in {-94208,-4096,73728} (the pre-W199
 * form); their POSITION fields are dead in EVERY overlay-3 path —
 * ufo_reset's computed ring overwrites vx/vy/vz for the armed overlay
 * AND the --no-cutscene room model alike, only the size/jitter/flags
 * survive the copy (the w149 F3 census still checks the static rows —
 * the ring-center constants + size/jitter/flags — against the decomp source). */
static const int16_t kUfoRingTabMap6S01[5][2] = {   /* D_800D4114 */
    { -2457, -4915 }, { -2293, -4259 }, { -2785, -3850 },
    { -1802, -6635 }, { -2129, -4628 },
};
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
/* MAP6_S02: the 15-saucer loop steps 6/8 (Q12(0.5), Q12(0.05), 0), step
 * 9 the far variant (Q12(0.5), Q12(0.15), 0). W199: the 15 positions
 * recovered from MAP6_S02.BIN @ 0xA600 (15 VECTOR3 s32 Q12; y uniform
 * -19.0 m — the formation hugs the case-9 bone-cam eye (5.39, -19.0,
 * -16.34), map6_s02_2.c:494). */
static const UfoEmitter kUfoEmitMap6S02[15] = {
    { 17203,  -77824, -66355, 2048, 204, 0, 1 },
    { 15564,  -77824, -57344, 2048, 204, 0, 1 },
    { 16793,  -77824, -74137, 2048, 204, 0, 1 },
    { 12288,  -77824, -65126, 2048, 204, 0, 1 },
    { 11468,  -77824, -57753, 2048, 204, 0, 1 },
    { 11878,  -77824, -74137, 2048, 204, 0, 1 },
    {  8601,  -77824, -65945, 2048, 204, 0, 1 },
    {  9011,  -77824, -58572, 2048, 204, 0, 1 },
    {  7782,  -77824, -71270, 2048, 204, 0, 1 },
    {  4096,  -77824, -64716, 2048, 204, 0, 1 },
    {  4505,  -77824, -59392, 2048, 204, 0, 1 },
    {  4096,  -77824, -71680, 2048, 204, 0, 1 },
    {   409,  -77824, -65536, 2048, 204, 0, 1 },
    {  1228,  -77824, -59392, 2048, 204, 0, 1 },
    {     0,  -77824, -69632, 2048, 204, 0, 1 },
};
/* W199: the D_800D3C2C[15] twin (u16 Q12 seconds, MAP6_S02.BIN @
 * 0xA6B4) — the per-saucer spawn-stop times of the post-switch skip
 * gate `EventFlag_469 || D_800D3C8C < D_800D3C2C[i]` (map6_s02_2.c:580):
 * every entry is 7.0-7.9 s, all BELOW the 8.0 s step-advance gate
 * (:510) — under flags-false the formation stops spawning one by one
 * (7.0 → 7.9 s) just before the step-10 hold ends. */
static const uint16_t kUfoSkipMap6S02[15] = {
    28672, 29081, 29491, 29900, 29081, 30310, 30720, 29900,
    30310, 31129, 31539, 31129, 31948, 32358, 31539,
};

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ------------- */
static unsigned g_ufoSeed = UFO_SEED_DEFAULT;
static int      g_ufoAtSet = 0;
static float    g_ufoAt[3] = { 0.0f, 0.0f, 0.0f };

/* ---- W199: THE ARMED-CUTSCENE LAW (the g_fireCsHold precedent) --------
 * The engine NEVER spawns the UFO family outside the five cutscene
 * drivers' spawn steps (the fresh-boot room has no saucers; the
 * POST-event room has none either — the family is drawn only during
 * the Channeling-Stone cutscenes, ufo.c:10-11). The W149 room model
 * kept a sustained per-frame cadence as the documented approximation
 * for the no-cutscene room viewer; under an ARMED cutscene walk that
 * approximation is a law violation, so the hold stands it down and
 * the walk's ufoSpawn rows own the spawn. The request/emitter state
 * rides module globals (the blood-follow discipline: consumed by
 * whichever instance ticks — during a walk that is the App's walk
 * copy Us). */
static int      g_ufoCsHold = 0;     /* the armed-cutscene hold */
static int      g_ufoCsReq = 0;     /* this tick's spawn request */
static int      g_ufoCsReqSize = 0;      /* arg1 (Q12) */
static int      g_ufoCsReqJitter = 0;    /* arg2 (Q12) */
static int      g_ufoCsReqFlagsMode = 0; /* 0 none / 1 all / 2 first-only */
static uint32_t g_ufoCsReqMask = 0;     /* the per-saucer spawn mask */
static int32_t  g_ufoCsEm[15][3];    /* the live emitter positions (Q12) */
static int      g_ufoCsN = 0;        /* the overlay's saucer count */
static int      g_ufoCsOverlay = -1; /* 0 MAP1_S03 .. 4 MAP6_S02 */

void sh1_ufo_cutscene_hold(void) {
    g_ufoCsHold = 1;
}

/* the arm: the hold + the walk's own emitter state, seeded exactly as
 * the engine holds it at cutscene entry — the .data initial values
 * (recovered from the disc BINs, the tables above) for MAP1_S03 /
 * MAP5_S01 / MAP6_S02, UFO2's case-3 code init (155, -16, 28) for
 * MAP4_S05, and the case-0 ring computation for MAP6_S01 (the same
 * law ufo_reset runs). */
void sh1_ufo_cutscene_arm(int overlayIdx) {
    g_ufoCsHold = 1;
    g_ufoCsOverlay = overlayIdx;
    g_ufoCsReq = 0;
    switch (overlayIdx) {
        case 1:  g_ufoCsN = 1;
                 g_ufoCsEm[0][0] = 634880;   /* map4_s05.c:394-396 */
                 g_ufoCsEm[0][1] = -65536;
                 g_ufoCsEm[0][2] = 114688; break;
        case 2:  g_ufoCsN = 1;
                 g_ufoCsEm[0][0] = kUfoEmitMap5S01[0].vx;
                 g_ufoCsEm[0][1] = kUfoEmitMap5S01[0].vy;
                 g_ufoCsEm[0][2] = kUfoEmitMap5S01[0].vz; break;
        case 3:  g_ufoCsN = 5;
                 for (int i = 0; i < 5; i++) {   /* map6_s01_2.c:735-740 */
                     const int32_t ang = (i << 12) / 5;
                     const int32_t rad = kUfoRingTabMap6S01[i][0];
                     g_ufoCsEm[i][0] =
                         ((rad * sh_math_sin(ang)) >> 12) - 94208;
                     g_ufoCsEm[i][1] =
                         ((rad * sh_math_cos(ang)) >> 12) - 4096;
                     g_ufoCsEm[i][2] = 73728;
                 } break;
        case 4:  g_ufoCsN = 15;
                 for (int i = 0; i < 15; i++) {  /* .data, BIN @ 0xA600 */
                     g_ufoCsEm[i][0] = kUfoEmitMap6S02[i].vx;
                     g_ufoCsEm[i][1] = kUfoEmitMap6S02[i].vy;
                     g_ufoCsEm[i][2] = kUfoEmitMap6S02[i].vz;
                 } break;
        default: g_ufoCsN = 1;                  /* .data, BIN @ 0x18A94 */
                 g_ufoCsEm[0][0] = kUfoEmitMap1S03[0].vx;
                 g_ufoCsEm[0][1] = kUfoEmitMap1S03[0].vy;
                 g_ufoCsEm[0][2] = kUfoEmitMap1S03[0].vz; break;
    }
}

/* the walk's per-tick spawn request — the step's own Particle_UfoSpawn
 * loop (one call per saucer per game frame, the arg3 form per row).
 * The mask is per-saucer: the in-switch rows pass ~0u (every saucer
 * spawns); the UFO5 tail's skip gate passes the per-saucer survivors
 * (EventFlag_469 || D_800D3C8C < D_800D3C2C[i], map6_s02_2.c:580 — the
 * staggered stop at 7.0-7.9 s of the step-10 hold). */
void sh1_ufo_cutscene_spawn(int sizeQ12, int jitterQ12, int flagsMode,
                            uint32_t mask) {
    g_ufoCsReq = 1;
    g_ufoCsReqSize = sizeQ12;
    g_ufoCsReqJitter = jitterQ12;
    g_ufoCsReqFlagsMode = flagsMode;
    g_ufoCsReqMask = mask;
}

/* the walk-side motion laws' emitter read/write (the drivers' own
 * drift/bob/flight/ring/expansion/ascent writes — the map event code,
 * carried by the walk's per-driver law functions). */
void sh1_ufo_cutscene_emitter_get(int idx, int32_t *x, int32_t *y,
                                  int32_t *z) {
    if (idx < 0 || idx >= g_ufoCsN || idx >= 15) {
        *x = *y = *z = 0;      /* the safe default (always-writes) */
        return;
    }
    *x = g_ufoCsEm[idx][0];
    *y = g_ufoCsEm[idx][1];
    *z = g_ufoCsEm[idx][2];
}
void sh1_ufo_cutscene_emitter_set(int idx, int32_t x, int32_t y,
                                  int32_t z) {
    if (idx < 0 || idx >= g_ufoCsN || idx >= 15) return;
    g_ufoCsEm[idx][0] = x;
    g_ufoCsEm[idx][1] = y;
    g_ufoCsEm[idx][2] = z;
}

/* the post-switch skip table (D_800D3C2C[i], u16 Q12 seconds) — the
 * UFO5 tail gate `EventFlag_469 || D_800D3C8C < D_800D3C2C[i]`. */
int sh1_ufo_cutscene_skip(int idx) {
    if (g_ufoCsOverlay != 4 || idx < 0 || idx >= 15) return -1;
    return kUfoSkipMap6S02[idx];
}
int sh1_ufo_cutscene_count(void) {
    return g_ufoCsN;
}

/* the ring table's radial-speed field (D_800D4114[i].vy — the step-9
 * expansion's speed scalar, map6_s01_2.c:814; the radius field .vx
 * armed the ring at case 0) */
int32_t sh1_ufo_cutscene_ring_vy(int idx) {
    if (g_ufoCsOverlay != 3 || idx < 0 || idx >= 5) return 0;
    return kUfoRingTabMap6S01[idx][1];
}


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
    /* W199: MAP6_S01's ring — the engine's OWN case-0 init (map6_s01_2.c
     * :735-740) computes the five emitters from the recovered D_800D4114
     * radius table through the verbatim sine LUT; the static rows above
     * are only the seed, the computation is the law (FP_FROM(vx * Sin,
     * 12) = (vx * sin) >> 12, the angle (i << 12) / 5 in INTEGER
     * division — the truncated pentagon). */
    if (U->overlay == 3) {
        for (int i = 0; i < 5; i++) {
            const int32_t ang = (i << 12) / 5;   /* FP_TO(i,12)/5, int div */
            const int32_t rad = kUfoRingTabMap6S01[i][0];
            U->em[i].vx = ((rad * sh_math_sin(ang)) >> 12) - 94208;
            U->em[i].vy = ((rad * sh_math_cos(ang)) >> 12) - 4096;
            U->em[i].vz = 73728;                     /* Q12(18.0f) */
            U->em[i].binOnly = 0;   /* the ring is code-computed */
        }
    }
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
    /* W223: NO hold clear here. The statics boot at 0 (a fresh room
     * with NO cutscene keeps the W149 room model, the documented
     * deviation), but the boot ARM runs BEFORE the family inits:
     * sh1_main.c's --cutscene block arms at cutscene_arm_loaded :5879
     * (-> sh1_dms_driver_attach -> sh1_ufo_cutscene_arm, sh1_dms.c:6462)
     * and the room-level hold gate fires at :7437-7438, while ufo_init
     * runs at :7646 — a clear HERE wiped the boot arm, and the
     * armed-boot sessions with no later re-arm (the live window's
     * first pass, --r2shot, the benchmark; only the --shot loop's
     * per-shot cutscene_rewind re-arms, sh1_main.c:8106) fell back
     * onto the room-model stand-in cadence, the W199 law violation
     * the hold exists to prevent. The fire/glass law: fire_init
     * (sh1_fire.c:643) and glass_init (sh1_glass.c:800) never clear
     * their holds (glass's own W215 law: the hold NEVER clears
     * in-process), and ufo_init runs ONCE per process (the K_R
     * restart and the sync's backward jump reload through ufo_reset,
     * which never touches the hold globals). */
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
    if (g_ufoCsHold) {
        /* W199: the armed-cutscene law — the room-level cadence (the
         * POST-event approximation, the module's own header) stands
         * DOWN; the walk's per-tick request owns the spawn. The
         * head-free above still runs: the engine's particles are
         * ONE-SHOT (the draw's field_A = 0, ufo.c:65), so a tick with
         * no request models the steady state where the last generation
         * died at its draw and nothing re-spawns. */
        if (g_ufoCsReq) {
            for (int i = 0; i < g_ufoCsN; i++) {
                if (!(g_ufoCsReqMask >> i & 1u)) continue;
                const uint8_t fl =
                    g_ufoCsReqFlagsMode == 1 ? 1 :
                    (g_ufoCsReqFlagsMode == 2 && i == 0) ? 1 : 0;
                ufo_spawn(U, g_ufoCsEm[i][0], g_ufoCsEm[i][1],
                          g_ufoCsEm[i][2], g_ufoCsReqSize,
                          g_ufoCsReqJitter, fl);
            }
            g_ufoCsReq = 0;
        }
    } else {
        for (int e = 0; e < U->nEmitters; e++) {
            const UfoEmitter *em = &U->em[e];
            ufo_spawn(U, em->vx, em->vy, em->vz, em->sizeQ12,
                      em->jitterQ12, em->flags);
        }
    }
    int live = 0;
    for (int i = 0; i < U->count; i++)
        if (U->p[i].type == UFO_TYPE) live++;
    U->liveCount = live;
}

static void ufo_sync_live(Ufo *U, double t) {
    if (g_ufoCsHold) {
        /* W199: under the armed-cutscene hold ONE CALL = ONE ENGINE GAME
         * FRAME — the walk's own cadence (the per-step vblank rung),
         * NOT the 30 Hz wall grid: a 1-vb walk tick must still spawn
         * (the wall grid would run 0 ticks and drop the frame), and a
         * 3-vb rung must NOT triple-spawn. The request set by this
         * frame's walk tick (sem_ufo_tick fired it earlier in the same
         * frame-loop iteration, playback_step BEFORE the fx sync) is
         * consumed here. */
        ufo_tick(U, 0);
        U->ticksDone++;
        U->lastTickT = t;
        return;
    }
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
