/* ==================================================================== */
/* DROOL — the map particle family of                                    */
/* src/maps/common/particles/drool.c (MAP1_S05 + MAP1_S06), ported 1:1   */
/* from the decomp (read in full).                                       */
/*                                                                      */
/* Engine truth (silent-hill-decomp):                                    */
/*   binding    map1_s05.c:63 / map1_s06.c:17 #include the family source */
/*              into both overlays (the compile gate — the drool is      */
/*              built only there). The map headers bind the family's     */
/*              four overlay slots: func_6C = Particle_DroolSpawn,       */
/*              func_70 = sharedFunc_800CCDD4_1_s05 (the Drool2          */
/*              falling/splat dispatch), func_74 = sharedFunc_800CCE2C_  */
/*              _1_s05 (the strand pair spawn), func_78 =                */
/*              sharedFunc_800CCF30_1_s05 (the strand draw) —            */
/*              map1_s05/header.c:59-62 / map1_s06/header.c:64-67. The   */
/*              particle buffers differ: map1_s05.h:9 MAP_PARTICLE_      */
/*              COUNT_MAX 500, map1_s06.h:15 = 200. The headers' field_16 */
/*              = 3 / 1 and field_17 = 0 / 2 are the WorldEnv preset      */
/*              index / the weather recipe (effects.c:220-267), NOT      */
/*              effect-texture flags; Map_EffectTexturesLoad HAS a       */
/*              MAP1_S05 row (Fire | Ef, env_effects.c:142-144) — the    */
/*              drool's own EF.TIM load — and NO MAP1_S06 row            */
/*              (env_effects.c:123-169).                                  */
/*   types      e_ParticleType (env_effects.h:19-58): Drool0 = 5,        */
/*              Drool1 = 6, Drool2 = 7. func_8005E89C's slot loop        */
/*              (env_effects.c:559-654) dispatches case 7 -> func_70     */
/*              and case 5 -> func_78; case 6 (the strand's passive      */
/*              partner endpoint) has NO case — it is only ever freed    */
/*              by the strand draw itself. The drool reads nothing from   */
/*              the overlay header's field_5C / field_7C (field_7C NULL  */
/*              in BOTH overlays — header.c:63/:68; field_5C NULL only   */
/*              in S06, header.c:60 — S05's is &sharedData_800D8568_     */
/*              1_s05, header.c:55, unread by the drool) and sets NO     */
/*              D_800C4414 bit — the family is purely event-driven       */
/*              (like the acid).                                         */
/*   spawn      Particle_DroolSpawn(posX/Y/Z, speed, heading) (drool.c:  */
/*              14-33) = FreeSlotGet(Drool2); the Q23.8 mouth position   */
/*              plus the jitter — Rng_AddGeneratedUInt(posX, -32, 31),   */
/*              (posY, 0, 63), (posZ, -32, 31) — each * 16 into Q19.12  */
/*              (vy an s16 store), field_B = 0 (the falling state), the  */
/*              fall accel field_C.s_0.field_0 = Q12_ANGLE(0.0f), the     */
/*              speed field_C.s_0.field_2, the heading field_10.s_1.     */
/*              field_0 = Q12_FRACT(headingAngle) (the & 0xFFF is at    */
/*              the call site, split_head.c:1775), the splat radius      */
/*              field_10.s_1.field_2 = Rng_GenerateUInt(16, 47), the    */
/*              splat orientation field_10.s_1.field_3 = Rng_           */
/*              GenerateUInt(0, 15). FIVE RNG draws per spawn, in that   */
/*              order.                                                   */
/*   fall (7/B0) sharedFunc_800CCDD4_1_s05 -> sharedFunc_800CBF74_1_s05  */
/*              (drool.c:56-80 + :85-129) — the fused advance + draw:    */
/*                the advance (:56-65): vy += Q12_MULT_PRECISE(dt,       */
/*              accel) (an s16 store), vx += Q12_MULT_PRECISE(dt,        */
/*              Q12_MULT(speed, Math_Sin(heading))), vz the Cos twin;   */
/*              accel += DIV_FAST(g_GravitySpeed, 2) — a PER-TICK        */
/*              gravity, NOT dt-scaled; speed = CLAMP_LOW(speed -        */
/*              Q12_MULT_PRECISE(dt, Q12_ANGLE(180.0f)), 0);             */
/*                the landing (:67-80): Collision_SurfaceGet(x, z) →     */
/*              floorHeight < vy || vy > Q12(0) → vy = MIN(floorHeight,  */
/*              0) (an s16 store), field_B = 1 (-> the splat), accel =   */
/*              0 (== the splat's age starts at 0 — the same s16         */
/*              storage), Sfx_WithFlagsPlay(Sfx_Unk1476, pos, Q8(0.5f), */
/*              SfxFlag_None);                                           */
/*                the draw (:85-129): the player-distance Manhattan      */
/*              cull (> Q12(20.0f)), the projection (Q12 → Q8, minus    */
/*              the player's integer position — func_8005E89C's         */
/*              posX/Y/Z, env_effects.c:399-406), the culls (SZ - 16)    */
/*              <= 0 / (SZ - 16) >> 3 >= ORDERING_TABLE_SIZE / |sx| >   */
/*              200 / |sy| > 160, the half-sizes SCREEN_GEOM_DIST * 4 / */
/*              SZ and (((vwGetViewAngle pitch + 90 deg) >> 9) + 7) *   */
/*              SCREEN_GEOM_DIST / SZ, the 32x32 droplet cell (0, 0)     */
/*              quad, the brightness MIN(func_80055D78 * 0x31 >> 5,     */
/*              0xC4), the OT bucket (SZ - 8) >> 3. The drawn frame is  */
/*              the POST-advance state (the engine advances :56-65       */
/*              BEFORE it draws :85-129).                                */
/*   splat (7/B1) sharedFunc_800CC618_1_s05 (drool.c:171-358) — the     */
/*              landed droplet's fused advance + draw:                   */
/*                the brightness (:171) = MAX(0xFF - (age * 16) /        */
/*              Q12(0.3f), 0) — the PRE-advance age; the age += dt      */
/*              (:173, an s16 store — the vyVel storage); the death      */
/*              age > 0x4CC0 (:174 — a demagic'd 19616, Q12(4.79 s));    */
/*                the draw (:179-358): the same player-distance cull,    */
/*              the world radius CLAMP_HIGH(radius, (age * radius) /     */
/*              2456 + 8) — the post-advance age — the splat grows from */
/*              8 to its spawn radius in ~0.4 s; the 4-corner projection */
/*              (the radius offset in world Q8), the culls, the sprite = */
/*              the 2x8 grid of 32x32 frames: u = (!(orient & 8)) << 5  */
/*              + the corner flips (the orient bits 0..2 mirror u and v, */
/*              bit 3 picks the column), v = MIN(age / 2456, 7) << 5 +   */
/*              the flips — the sprite walks DOWN the rows as the splat  */
/*              dries; the same clut 0x0053 / tpage 0x006B, the           */
/*              brightness = CLAMP_HIGH(0xFF - ..., light * it >> 7),    */
/*              the OT bucket (SZ - 16) >> 3 (drool.c:354 — the SPLAT     */
/*              bucket; only the droplet's is (SZ - 8) >> 3, :126).       */
/*   strand     sharedFunc_800CCE2C_1_s05(arg0, arg1, A, B) (drool.c:    */
/*              372-402) = FreeSlotGet(Drool0) then FreeSlotGet(Drool1) */
/*              — a failed second get FREES the first and returns; the   */
/*              Drool0 slot stores the pair link (field_C.s_0.field_0 =  */
/*              the Drool1 index), field_C.s_1.field_2 = arg1 (the      */
/*              alpha), field_B = arg0 (the width class), and the two    */
/*              endpoints VERBATIM (the caller's Q23.8 bone positions    */
/*              stored RAW into the s32 x/z and s16 y fields — no * 16). */
/*              NO RNG draws.                                           */
/*              sharedFunc_800CCF30_1_s05 (drool.c:404-519) — the ONE-    */
/*              SHOT draw: the FIRST thing it does is free BOTH slots    */
/*              (field_A = 0 for idx and the partner, :431-432), then    */
/*              the quad is emitted once. The engine's emitter re-spawns */
/*              the pairs EVERY tick the mouth is open (see below), so a  */
/*              live strand is a per-frame re-draw. The draw half: the   */
/*              two endpoint projections, the merged SZ = (3 * near +   */
/*              far) >> 2 (:459-470), the culls |sx| > 320 / |sy| > 240  */
/*              (:444 — the strand's own, looser bounds), the half-width */
/*              = CLAMP_LOW(Q12_MULT_PRECISE(Q12(1.0f) - the endpoints' */
/*              Q8-scale distance, 24) * SCREEN_GEOM_DIST / SZ, 1) —     */
/*              (W141-C2b: |AB| is Math_Vector2MagCalcSafeQ6's scale-    */
/*              preserving Q8 of the raw endpoint deltas (>>6/sqrt/<<6,  */
/*              math.h:184-185) — the engine's Q12(1.0f) − Q8-|AB| units */
/*              mix, replicated VERBATIM; a maintainer "fixing" the      */
/*              scale here would break parity) — the                     */
/*              strand THINS as it stretches, the 128x12 strip (v = 0x40 */
/*              + 12 * field_B, clut 0x010E, tpage 0x006D), the         */
/*              brightness = MIN(alpha, alpha * light >> 6), the light   */
/*              queried at the Q19.12 midpoint ((x0 + x1) * 16 >> 1,     */
/*              (y0 + y1) * 8, (z0 + z1) * 16 >> 1, :498-500), the OT   */
/*              bucket SZ >> 3.                                          */
/*   emitter    sharedFunc_800D4070_1_s05 (split_head.c:1705-1811) — the */
/*              Split Head's own per-frame drool driver (SplitHead_      */
/*              Update calls it at :48; Game_NpcUpdate runs the chara    */
/*              BEFORE func_8005E89C the same frame, so a spawned        */
/*              strand is drawn on its spawn tick):                      */
/*                the drip gate (:1717-1777): dt != 0; animIdx != 12/13; */
/*              !ANIM_TIME_RANGE(20, 35) && (anim time in (14, 20) ||   */
/*              (animIdx 1/9 && !Rng_GenerateUInt(0, 3)) || !Rng_        */
/*              GenerateUInt(0, 31)) — the per-tick draw count depends on */
/*              the anim state (C short-circuit); on a hit: the bone      */
/*              offset index Rng_GenerateInt(0, 37) (anim 3-true) else  */
/*              Rng_GenerateInt(0, 21), the bone position (g_SplitHead_  */
/*              BoneOffsets — UNMATCHED overlay .data at 0x800D5AB0 /    */
/*              0x800D5BE0, split_head.h:150-151 — the exact table values */
/*              are not in the source), and the speed / heading: anim    */
/*              time 15..19 → Q12(2.0f) at the rotation ± 90 deg; else    */
/*              moveSpeed / 2 at the rotation, or its negation + 180 deg  */
/*              when moveSpeed <= 0 — a STATIONARY Split Head drips       */
/*              straight down (speed 0, heading = rotation + 180 deg).   */
/*                the strand window (:1780-1810): the mouth anims        */
/*              (SplitHeadAnim_8 / 13 / 1-true / BiteAttack-true / 14)   */
/*              spawn 6 pairs per tick over sharedData_800D5BE0_1_s05    */
/*              [6][3] (bone index, bone index, WIDTH CLASS); while       */
/*              anims 8/13 run the alpha field_EA decays: MAX(0,          */
/*              field_EA - g_DeltaTime / TIMESTEP_60_FPS) = 2 per 30 Hz  */
/*              tick, 196 at the fight's start (split_head.c:73). The 4-  */
/*              strip EF sheet bounds the width class to 0..3.            */
/*   per frame  func_8005E89C (env_effects.c:559-654) dispatches every     */
/*              live slot by field_A at the 30 Hz logic rate (g_DeltaTime */
/*              = 136; the V_BLANKS_MAX stall frame 273).                */
/*   buffer     g_Particle_Buffer[500 (S05) / 200 (S06)]; Particle_      */
/*              FreeSlotGet starts at g_Particle_ActiveCount and wraps    */
/*              (env_effects.c:346-380) — the three roles SHARE the       */
/*              buffer.                                                  */
/*   gravity    g_GravitySpeed = Q12_MULT(vCount, H_BLANKS_GRAVITY_SCALE  */
/*              10419) (game_main.c:294/:135) with the SAME vCount that  */
/*              makes g_DeltaTime = Q12_MULT(vCount, H_BLANKS_Q12_TO_SEC_ */
/*              SCALE 1063) (game_main.c:292/:134): the 30 Hz frame's    */
/*              vCount = 526 (2 × H_BLANKS_PER_TICK 263) → dt 136 —      */
/*              the PoC's own TS30 exactly — gravity 1337; the           */
/*              V_BLANKS_MAX stall's vCount = 1052 (4 × 263, H_BLANKS_   */
/*              PER_FRAME_MIN) → dt 273 = TS30_STALL, gravity 2675. The   */
/*              drool applies DIV_FAST(gravity, 2) = gravity >> 1 per tick */
/*              (NOT dt-scaled) — the effective 4.9 m/s² viscous fall.    */
/*   RNG        the GLOBAL kernel RNG (main/rng.c LCG) — the same fixed  */
/*              seed stand-in as the fire/glass/snow/acid/smoke           */
/*              (--drool-seed). The stand-in gate's one draw per tick +   */
/*              the spawn's five draws fix the stream; the strand pair    */
/*              spawn draws nothing.                                     */
/*   sheet      the droplet / splat = BLD.TIM — the COMMON boot sheet     */
/*              (b_konami.c:43 -> Map_EffectTexturesLoad(NO_VALUE),       */
/*              env_effects.c:125-128; D_800A9084 screen/data.c:112 =     */
/*              { tPage 11, (0, 0), clut (304, 0) } -> Fs_QueuePostLoad-  */
/*              Tim fs_queue.c:643-678): the 2x8 splat grid at u 0..63,  */
/*              v 0..255 with CLUT row (304, 1) (clut 0x0053, tpage       */
/*              0x006B = page 11 = VRAM x 704, ABR-3 = B + F/4, 4bpp),   */
/*              the droplet = the (0, 0) cell (drool.c:117-120/:348-351).*/
/*              The strand = EF.TIM — the family's OWN TIM (FILE_TIM_    */
/*              EF_TIM 1832, file_enum.USA.inc:1834), loaded ONLY on     */
/*              MAP1_S05 by the EffectTextureFlag_Ef row (env_effects.c:  */
/*              142-144 + :214-218: D_800A908C.v = 64, clutY = 4) into  */
/*              VRAM (832, 64) tpage 13 with CLUT (224, 4) — 4 strips of */
/*              128x12 (drool.c:493-496). MAP1_S06 never loads it — the  */
/*              S06 strand samples whatever stale VRAM page 13 holds.    */
/*              The compiled-in sheets are the VERBATIM regions           */
/*              (drool_tim_data.h, tools/extract_drool_tim.py on         */
/*              input/EF.TIM + input/BLD.TIM). W102 A1 (F3): there is NO  */
/*              SH1X.droolTex EXTRAs contract — ipd2gltf.py emits none    */
/*              and sh1x_load parses none (the compiled-in VERBATIM       */
/*              sheets ARE the engine content; the fireTex/glassTex/      */
/*              acidTex/smokeTex/waterTex override blocks were not        */
/*              extended to this family).                                */
/*   event      the drip + the strand window are SPLIT-HEAD-AI-driven    */
/*              (the PoC has no chara AI): the debug force-enable drips   */
/*              from the --drool-at origin with the engine's own generic */
/*              idle gate (!Rng_GenerateUInt(0, 31) — ONE draw per tick, */
/*              the non-1/9 anim state's short-circuit branch) and the  */
/*              verbatim stationary speed / heading (speed 0, heading    */
/*              180 deg); the strand pair re-spawns every tick of the     */
/*              [strand-open, strand-close) window with the field_EA      */
/*              alpha model (196 - 2 per open tick). The bone-offset      */
/*              tables (g_SplitHead_BoneOffsets, sharedData_800D5BE0_1_  */
/*              s05[6][3]) are unmatched .data — the strand's exact 6    */
/*              mouth pairs / width classes are not in the source; the    */
/*              stand-in strand spans the origin -> the same point +     */
/*              0.35 m along the heading + 0.1 m down (the width class    */
/*              is --drool-strand-width, default 0).                     */
/*   floor      Collision_SurfaceGet needs the IPD collision mesh the    */
/*              PoC does not load; the stand-in is the floor PLANE y = 0 */
/*              of the decomp's Y-DOWN world (the acid/glass Default-    */
/*              floor rule): floorHeight = 0, so the landing test         */
/*              (floorHeight < vy || vy > 0) reduces to vy > 0, and the  */
/*              landing store MIN(floorHeight, 0) = 0.                    */
/*                                                                      */
/* PoC architecture (the fire family's split): the TICK (30 Hz) runs the  */
/* stand-in emitter, the per-slot advance and records each drawable's    */
/* draw-frame inputs (the droplet / splat record the POST-advance state  */
/* — the engine advances before drawing; the splat's brightness is the   */
/* PRE-advance age; the strand records both endpoints, then frees the    */
/* pair — the engine's own one-shot draw); the RENDER (sh1_water.c   */
/* pass 2 — the integrator's) projects, sizes, culls, light-queries      */
/* (func_80055D78 = sh_light_query_pos, the exact port) and emits the     */
/* quads into the fire blit (sh1_render.c fire_blit_quad, sheet 4 = the  */
/* BLD region for the droplet / splat and sheet 5 = the EF sheet for the */
/* strand, both ABR-3 = B + F/4; sheet 3 is the smoke family's BLD).    */
/* The engine projects from the PLAYER's integer                        */
/* position (func_8005E89C posX/Y/Z env_effects.c:399-406); the PoC      */
/* projects from the real camera like every other particle family (the   */
/* fire's documented deviation).                                         */
/*                                                                      */
/* Standalone note: the smoke/acid family fragments carry no #includes  */
/* (the unity TU provides everything ahead of them); this file compiles  */
/* standalone too (the deliverable's check), so the four includes below  */
/* are explicit — in the unity build they are no-ops (already included   */
/* by earlier components, and sh_sine_table.h's guard keeps the LUT      */
/* single: Math_Sin/Math_Cos = its own sh_math_sin/sh_math_cos).         */
/* ==================================================================== */

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "sh_sine_table.h"   /* Math_Sin/Math_Cos: the verbatim g_SineTable LUT */

#define DROOL_COUNT_MAX_S05   500  /* MAP_PARTICLE_COUNT_MAX (map1_s05.h:9)  */
#define DROOL_COUNT_MAX_S06   200  /* MAP_PARTICLE_COUNT_MAX (map1_s06.h:15) */
#define DROOL_TS30            136  /* TIMESTEP_30_FPS = g_DeltaTime          */
#define DROOL_TS30_STALL      273  /* the V_BLANKS_MAX stall dt (fire parity) */
#define DROOL_GEOM_SCREEN     224  /* field_2C = SCREEN_GEOM_DIST (data.h:49,
                                      the smoke family's own PoC value)      */
#define DROOL_OT_SIZE        2048  /* ORDERING_TABLE_SIZE (data.h:56)         */
#define DROOL_GRAVITY        1337  /* g_GravitySpeed @ vCount 526 (the 30 Hz
                                      frame; game_main.c:292-294 + :130-135)*/
#define DROOL_GRAVITY_STALL  2675  /* g_GravitySpeed @ vCount 1052 (the stall;
                                      (1052*10419)>>12 = 2675 — the V54 fix;
                                      the glass twin GLASS_GRAVITY_STALL is
                                      already 2675, sh1_glass.c:138)        */
#define DROOL_TYPE_0           5   /* ParticleType_Drool0 (env_effects.h:27) */
#define DROOL_TYPE_1           6   /* ParticleType_Drool1 (env_effects.h:28) */
#define DROOL_TYPE_2           7   /* ParticleType_Drool2 (env_effects.h:29) */
#define DROOL_SEED_DEFAULT     1u  /* fixed RNG seed (see header)            */
#define DROOL_SPLAT_DEATH  0x4CC0  /* the splat death age (drool.c:174)      */
#define DROOL_SPLAT_RATE     2456  /* the growth / row-advance rate (drool.c:186/:235) */
#define DROOL_SPLAT_FADE     1228  /* Q12(0.3f) — the brightness divisor (drool.c:171) */
#define DROOL_CULL_DIST    81920  /* Q12(20.0f) the player-distance cull (:86/:179) */
#define DROOL_STRAND_ALPHA   196   /* field_EA at the fight's start (split_head.c:73) */
/* W120: the alpha decay is g_DeltaTime / TIMESTEP_60_FPS per open tick
 * (split_head.c:1786) — TIMESTEP_60_FPS = Q12(1/60) = 68 (data.h:64):
 * 2 on a normal 136-tick, 4 on a 273-tick stall; computed at the use. */

/* the decomp's fixed-point macros, verbatim (fixed_point.h / arithmetic.h) */
#define DROOL_Q12F(f)          ((int32_t)((float)(f) * 4096.0f))  /* TO_FIXED trunc */
#define DROOL_Q12_MULT(a, b)   ((int32_t)(uint32_t)(((uint64_t)(uint32_t)(a) * (uint64_t)(uint32_t)(b)) & 0xFFFFFFFFu) >> 12)
#define DROOL_Q12_MULT_PRECISE(a, b) ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> 12))
#define DROOL_Q12_TO_Q8(x)     ((x) >> 4)   /* the Q12 -> Q23.8 conversion the
                                              emitter's call sites use (droolPos,
                                              split_head.c:1743-1745)        */
#define DROOL_Q12_FRACT(x)     ((x) & 0xFFF) /* the heading wrap at the call   */
#define DROOL_MIN(a, b)        (((a) < (b)) ? (a) : (b))
#define DROOL_MAX(a, b)        (((a) > (b)) ? (a) : (b))
#define DROOL_ABS(x)           (((x) < 0) ? -(x) : (x))   /* W102 A1-F2: the
                                             * player-distance Manhattan cull's
                                             * ABS (drool.c:85-86/:179-180) */
#define DROOL_CLAMP_LOW(x, lo) (((x) < (lo)) ? (lo) : (x))
#define DROOL_CLAMP_HIGH(x, hi) (((x) > (hi)) ? (hi) : (x))
#define DROOL_Q12_ANGLE_180    2048 /* Q12_ANGLE(180.0f) = (q3_12)Q12(0.5f)  */
#define DROOL_DIV_FAST_2(x)    ((x) >> 1) /* DIV_FAST(x, 2) (arithmetic.h:168-178) */

/* the s_Particle fields drool.c touches (map.h:181-257), the PoC split —
 * the three roles alias the same engine storage (field_C / field_10); the
 * Drool2 slot TRANSITIONS in-tick (the falling accel field_C.s_0.field_0
 * is zeroed at the landing and becomes the splat's age — one field here,
 * vyVel), and the spawn's radius / orientation bytes (field_10.s_1.field_2
 * / .field_3) persist from the droplet spawn into the splat draw. The
 * strand's endpoints are the caller's Q23.8 values stored RAW (drool.c:
 * 395-401) — no * 16 — so the strand record below carries them verbatim.
 * W229: the engine READS the splat age and the strand partner through
 * field_C.s_2.field_0 — a q4_12 = UNSIGNED short (map.h:226, types.h:31)
 * — at drool.c:171/:174/:186/:235 (the age) and :429 (the partner), while
 * every WRITE goes through the SIGNED q3_12 s_0.field_0 (types.h:20); the
 * PoC's int16_t fields read the signed form. Value-identical on every
 * reachable state: the age dies the tick it exceeds 0x4CC0 = 19616 (max
 * reachable 19616 + 273 < 32768) and the partner is a buffer index < 500.
 * (The strand DRAW's 16-bit endpoint alias reads — drool.c:435/:450 — are
 * the sh1_water.c strand block's own W229 note.) */
typedef struct {
    int32_t  vx, vz;        /* field_0.vx_0 / field_4.vz_4 — Q19.12 (Drool2),
                               the RAW Q23.8 endpoints (the strand)        */
    int16_t  vy;            /* vy_8 (q3_12, s16 store)                    */
    uint8_t  type;          /* field_A: 0 free, 5 Drool0, 6 Drool1, 7 Drool2 */
    uint8_t  state;         /* field_B: Drool2 0 falling / 1 splat;
                               Drool0 the strand width class (arg0)       */
    /* the Drool2 role — field_C.s_0 / field_10.s_1 (map.h:209-256) */
    int16_t  vyVel;        /* field_C.s_0.field_0: the fall accel; the
                               landing zeroes it = the SPLAT's age (:73)  */
    int16_t  speed;        /* field_C.s_0.field_2 (q3_12)                */
    int16_t  heading;      /* field_10.s_1.field_0 (q3_12)               */
    uint8_t  radius;       /* field_10.s_1.field_2: Rng(16, 47) — the splat's
                               full radius (persists from the spawn)     */
    uint8_t  orient;       /* field_10.s_1.field_3: Rng(0, 15) — the splat's
                               UV corner flips + the column bit           */
    /* the Drool0 role — field_C.s_1 (bytes 12..14) */
    int16_t  partner;      /* field_C.s_0.field_0 = partIdx1 (drool.c:393) */
    uint8_t  alpha;        /* field_C.s_1.field_2 = arg1 (196 -> 0)       */
    /* ---- the PoC split of the fused advance+draw (see the header) ---- */
    uint8_t  draw;         /* emit the quad this frame                    */
    uint8_t  drawState;    /* W120 (the dispatch-at-entry law): the drawer
                              the TICK dispatched (env_effects.c:595-609
                              reads field_A/field_B ONCE — the landing
                              (drool.c:67-80) and the death (:173-177)
                              flip them MID-function and the SAME call
                              still draws: 0 the droplet, 1 the splat,
                              2 the one-shot strand; the renderer
                              dispatches on THIS, not the post-advance
                              type/state)                              */
    int16_t  bright;       /* the splat's field_160 (drool.c:171): MAX(0xFF
                              - (the PRE-advance age * 16) / Q12(0.3f), 0) —
                              the PRE-light brightness; the droplet leaves 0 */
    int32_t  dx, dz;       /* the draw-frame position (the Drool2 record,
                              post-advance; the strand's endpoint A)     */
    int16_t  dy;
    int32_t  bx, bz;       /* the strand's endpoint B (the Drool0 record,
                              Q23.8 verbatim — the partner slot's state)  */
    int16_t  by;
} DroolPart;

typedef struct {
    DroolPart p[DROOL_COUNT_MAX_S05];
    int       count;         /* particleBufferSize (500 / 200 per overlay) */
    int       activeCount;   /* g_Particle_ActiveCount                    */
    uint32_t  rngSeed;       /* g_RngSeed                                 */
    int       enabled;       /* user toggle                               */
    int       overlay;       /* 0 MAP1_S05 (the classroom), 1 MAP1_S06 (the basement) */
    /* the stand-in emitter (the Split Head's sharedFunc_800D4070_1_s05) */
    int32_t   originX, originY, originZ;  /* the mouth origin, Q12 decomp frame */
    int       strandOpenTick;   /* the mouth-open window start (ticks)     */
    int       strandCloseTick;  /* its end (exclusive)                     */
    int       strandAlpha;      /* the field_EA model (196 - 2 per open tick) */
    int       ticksDone;     /* 30 Hz ticks simulated so far              */
    double    lastTickT;
    int       liveCount;     /* diagnostic: live (5/6/7) particles        */
    int       dropCount;     /* diagnostic: falling droplets (7/B0)       */
    int       splatCount;    /* diagnostic: splats (7/B1)                 */
    int       strandCount;   /* diagnostic: strand pairs spawned          */
    int       dripCount;     /* diagnostic: droplets spawned              */
    int       landCount;     /* diagnostic: landings (the Sfx_Unk1476 events) */
} Drool;

/* ---- RNG: main/rng.c 1:1 (the fire's stream discipline) --------------- */
static uint32_t drool_rng(Drool *D) {
    D->rngSeed = D->rngSeed * 1664525u + 1013904223u;
    return D->rngSeed;
}
static int drool_rand16(Drool *D) {           /* Rng_Rand16 = Rand32 >> 17 */
    return (int)(drool_rng(D) >> 17);
}
/* Rng_GenerateUInt/Int(rand, low, high) (rng.h:62-73); guarded like the acid */
static int drool_gen(Drool *D, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)drool_rand16(D) % (uint32_t)n) + lo;
}
/* Rng_AddGeneratedUInt(base, low, high) = base + Rand16 % range + low */
static int32_t drool_add_gen(Drool *D, int32_t base, int lo, int hi) {
    return base + drool_gen(D, lo, hi);
}

/* the s16 store of a Q12 field (the engine's C assignment) */
static inline int16_t drool_s16(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu); }

/* ---- Particle_FreeSlotGet (env_effects.c:346-380) — 1:1 --------------- */
static int drool_free_slot(Drool *D, int partType) {
    int partIdx = D->activeCount;
    int i;
    for (i = 0; i < D->count; i++, partIdx++) {
        if (partIdx >= D->count) partIdx = 0;   /* wrap to the first slot */
        if (D->p[partIdx].type == 0) break;      /* free slot found        */
    }
    if (i == D->count) return -1;               /* NO_VALUE: buffer full  */
    D->p[partIdx].type = (uint8_t)partType;
    D->activeCount = partIdx + 1;
    return partIdx;
}

/* ---- Particle_DroolSpawn(posX/Y/Z, speed, heading) — 1:1 (drool.c:14-33) */
static void drool_spawn_drop(Drool *D, int32_t posX, int32_t posY, int32_t posZ,
                             int32_t speed, int32_t headingAngle) {
    int idx = drool_free_slot(D, DROOL_TYPE_2);
    if (idx < 0) return;                        /* NO_VALUE -> return     */

    DroolPart *p = &D->p[idx];
    /* the Q23.8 position + the jitter, * 16 into Q19.12 (vy an s16 store) */
    p->vx      = drool_add_gen(D, posX, -32, 31) * 16;
    p->vy      = drool_s16(drool_add_gen(D, posY, 0, 63) * 16);
    p->vz      = drool_add_gen(D, posZ, -32, 31) * 16;
    p->state   = 0;                             /* field_B = 0 (falling)  */
    p->vyVel   = 0;                             /* Q12_ANGLE(0.0f)        */
    p->speed   = drool_s16(speed);
    p->heading = drool_s16(headingAngle);       /* the caller's Q12_FRACT */
    p->radius  = (uint8_t)drool_gen(D, 16, 47); /* the splat radius       */
    p->orient  = (uint8_t)drool_gen(D, 0, 15);  /* the splat orientation  */
    p->draw    = 0;
    p->bright  = 0;
}

/* ---- sharedFunc_800CCE2C_1_s05(arg0, arg1, A, B) — 1:1 (drool.c:372-402) */
static void drool_spawn_strand(Drool *D, int arg0, int arg1,
                               int32_t posX0, int32_t posY0, int32_t posZ0,
                               int32_t posX1, int32_t posY1, int32_t posZ1) {
    int idx0 = drool_free_slot(D, DROOL_TYPE_0);
    if (idx0 < 0) {
        return;
    }

    int idx1 = drool_free_slot(D, DROOL_TYPE_1);
    if (idx1 < 0) {
        D->p[idx0].type = 0;                     /* the failed pair frees itself */
        return;
    }

    DroolPart *p = &D->p[idx0];
    p->state   = (uint8_t)arg0;                   /* field_B = the width class */
    p->partner = (int16_t)idx1;                   /* field_C.s_0.field_0      */
    p->alpha   = (uint8_t)arg1;                   /* field_C.s_1.field_2      */
    p->vx      = posX0;                           /* the Q23.8 endpoints, RAW */
    p->vy      = drool_s16(posY0);
    p->vz      = posZ0;

    DroolPart *q = &D->p[idx1];
    q->vx = posX1;
    q->vy = drool_s16(posY1);
    q->vz = posZ1;
    q->draw = 0;
}

/* ---- sharedFunc_800CBF74_1_s05, the falling droplet's ADVANCE half — 1:1
 * (drool.c:56-80). The projection / size / cull half (:85-129) runs in the
 * renderer on the recorded post-advance state below. */
static void drool_drop_advance(Drool *D, int idx, int32_t dt, int32_t gravity) {
    DroolPart *p = &D->p[idx];

    /* W120: the drawer the tick dispatched at entry — a landing below
     * flips state MID-advance and the engine's SAME call still draws
     * the DROPLET quad at the landed position (drool.c:67-80 falls
     * through to the draw half :85-129); the renderer must take the
     * droplet branch this frame, the splat only from the NEXT tick. */
    p->drawState = 0;

    int32_t temp_v0 = DROOL_Q12_MULT(p->speed, sh_math_sin(p->heading));

    p->vy  = drool_s16((int32_t)p->vy + DROOL_Q12_MULT_PRECISE(dt, p->vyVel));
    p->vx += DROOL_Q12_MULT_PRECISE(dt, temp_v0);

    int32_t temp_v0_2 = DROOL_Q12_MULT(p->speed, sh_math_cos(p->heading));

    p->vz   += DROOL_Q12_MULT_PRECISE(dt, temp_v0_2);
    p->vyVel = drool_s16((int32_t)p->vyVel + DROOL_DIV_FAST_2(gravity));   /* per-tick, not dt */
    p->speed = drool_s16(DROOL_CLAMP_LOW((int32_t)p->speed -
                                         DROOL_Q12_MULT_PRECISE(dt, DROOL_Q12_ANGLE_180), 0));

    /* the landing test (:69): floorHeight < vy || vy > Q12(0) — the
     * stand-in floor plane y = 0 (see the header) reduces both to vy > 0 */
    if ((int32_t)p->vy > 0) {
        p->vy    = drool_s16(0);                 /* MIN(floorHeight, Q12(0)) = 0 */
        p->state = 1;                            /* field_B = 1: the splat      */
        p->vyVel = 0;                            /* the splat's age starts at 0 */
        D->landCount++;                          /* the Sfx_Unk1476 landing — no PoC audio */
    }

    /* the draw record: the POST-advance state (the engine advances first) */
    p->dx = p->vx;
    p->dy = p->vy;
    p->dz = p->vz;
    p->draw = 1;
}

/* ---- sharedFunc_800CC618_1_s05, the splat's ADVANCE half — 1:1 ---------
 * (drool.c:171-177). The draw half (:179-358) runs in the renderer on the
 * recorded field_160 brightness + the post-advance age (the row / size). */
static void drool_splat_advance(Drool *D, int idx, int32_t dt) {
    DroolPart *p = &D->p[idx];

    /* W120: the drawer the tick dispatched at entry (the splat) */
    p->drawState = 1;

    /* the brightness (:171): field_160 = MAX(0xFF - (age * 16) / Q12(0.3f), 0)
     * — computed from the PRE-advance age (vyVel == the age here); the light
     * query is the renderer's half (:230-231) */
    p->bright = drool_s16(DROOL_MAX(0xFF - (((int32_t)p->vyVel * 16) / DROOL_SPLAT_FADE), 0));

    /* the age += dt (:173, an s16 store — the same vyVel storage) */
    p->vyVel = drool_s16((int32_t)p->vyVel + dt);

    /* the death (:174-177): age > 0x4CC0 — the engine frees the slot AND
     * STILL DRAWS the same call's quad (no return: the draw half :179-358
     * runs on the pre-advance brightness + the post-advance age/row —
     * the PR #447 acid law's drool twin, W120). */
    if ((int32_t)p->vyVel > DROOL_SPLAT_DEATH) {
        p->type = 0;
    }

    /* the draw record: the splat never moves — the post-advance state
     * (the DEATH FRAME INCLUDED: draw=1 + drawState=1 survive the free;
     * the renderer dispatches on drawState, not the freed type) */
    p->dx = p->vx;
    p->dy = p->vy;
    p->dz = p->vz;
    p->draw = 1;
}

/* ---- sharedFunc_800CCF30_1_s05's head — the ONE-SHOT strand, 1:1 -------
 * (drool.c:429-432): the pair is freed FIRST, then the quad is emitted
 * once. The projection / merged-SZ / width half (:434-519) runs in the
 * renderer on the recorded endpoints, width class and alpha below. */
static void drool_strand_draw(Drool *D, int idx) {
    DroolPart *p = &D->p[idx];
    DroolPart *q = &D->p[p->partner];

    /* the engine frees BOTH slots before emitting the quad (:431-432) */
    p->type = 0;
    q->type = 0;

    /* the draw record: the pair's endpoints (the caller's Q23.8 values,
     * verbatim), the width class (field_B) and the alpha (field_C.s_1.field_2) */
    p->dx = p->vx;
    p->dy = p->vy;
    p->dz = p->vz;
    p->bx = q->vx;
    p->by = q->vy;
    p->bz = q->vz;
    p->drawState = 2;   /* W120: the drawer identity (the one-shot strand) */
    p->draw = 1;
}

/* ---- the stand-in emitter's debug wiring (the acid's --acid-* discipline;
 * the integrator assigns these from the CLI BEFORE drool_init — the
 * --glass seed rule, v41-ENGFX bug 2) --------------------------------- */
static unsigned g_droolSeed = DROOL_SEED_DEFAULT;
static int      g_droolAtSet = 0;         /* --drool-at X,Y,Z (glTF metres, debug) */
static float    g_droolAt[3];
static int32_t  g_droolSpeed = 0;         /* --drool-speed (Q12; 0 = the stationary verbatim) */
static int32_t  g_droolHeading = DROOL_Q12_ANGLE_180;  /* --drool-heading (Q12 angle) */
static double   g_droolStrandT = 0.0;    /* --drool-strand: the window opens (s) */
static double   g_droolStrandCloseT = 3.0;  /* --drool-strand-close (s) */
static int      g_droolStrandWidth = 0;  /* --drool-strand-width (0..3) */

/* ---- the stand-in emitter (sharedFunc_800D4070_1_s05, split_head.c: ----
 * 1705-1811 — the PoC's Split-Head-AI stand-in, see the header). Game_    *
 * NpcUpdate runs the emitter BEFORE func_8005E89C the same frame, so a    *
 * spawned strand is drawn on its spawn tick — the same order here.        */
static void drool_emit(Drool *D, int32_t dt) {
    /* W120 (the alpha decay law, split_head.c:1786): field_EA decays by
     * g_DeltaTime / TIMESTEP_60_FPS per open tick — TIMESTEP_60_FPS =
     * Q12(1/60) = 68 (data.h:64), so 2 on a normal 136-tick and 4 on a
     * 273-tick stall frame; the old constant 2 under-decayed the stall
     * class (drool_sync_live_stall ticks dt=273 through this emitter). */
    int decay = dt / 68;
    /* the drip: the generic anim state's third-clause gate — ONE RNG draw
     * per tick (!Rng_GenerateUInt(0, 31)), the verbatim stationary speed /
     * heading (speed 0, heading = rotation + 180 deg) at the mouth origin */
    if (drool_gen(D, 0, 31) == 0) {
        drool_spawn_drop(D, DROOL_Q12_TO_Q8(D->originX), DROOL_Q12_TO_Q8(D->originY),
                         DROOL_Q12_TO_Q8(D->originZ), g_droolSpeed,
                         DROOL_Q12_FRACT(g_droolHeading));
        D->dripCount++;
    }

    /* the strand window: re-spawn the pair EVERY open tick (the engine's
     * 6 pairs per tick — the bone tables are unmatched .data); the alpha
     * decays dt/68 per open tick (the field_EA model, split_head.c:1786 —
     * W120: the dt-scaled law, 2 normal / 4 stall) */
    if (D->ticksDone >= D->strandOpenTick && D->ticksDone < D->strandCloseTick) {
        D->strandAlpha = DROOL_MAX(D->strandAlpha - decay, 0);
        /* the stand-in strand: the mouth origin -> the same point + 0.35 m
         * along the heading + 0.1 m down (Y-DOWN). W102 A1-F1: the
         * endpoints are Q8 — the caller passes Q12_TO_Q8(bonePos) at
         * split_head.c:1743-1745 (`droolPos[0].vx = Q12_TO_Q8(bonePos.vx)`)
         * and sharedFunc_800CCE2C_1_s05 stores them RAW (drool.c:395-401);
         * the old form passed the origin Q12 unconverted, so endpoint A sat
         * 16x its true magnitude and the 0.35 m offset (Q8) drowned in it. */
        int32_t ax = DROOL_Q12_TO_Q8(D->originX);
        int32_t ay = DROOL_Q12_TO_Q8(D->originY);
        int32_t az = DROOL_Q12_TO_Q8(D->originZ);
        int32_t bx = ax + DROOL_Q12_TO_Q8(DROOL_Q12_MULT(DROOL_Q12F(0.35f), sh_math_sin(g_droolHeading)));
        int32_t by = ay + DROOL_Q12_TO_Q8(DROOL_Q12F(0.10f));
        int32_t bz = az + DROOL_Q12_TO_Q8(DROOL_Q12_MULT(DROOL_Q12F(0.35f), sh_math_cos(g_droolHeading)));
        drool_spawn_strand(D, g_droolStrandWidth, D->strandAlpha, ax, ay, az, bx, by, bz);
        D->strandCount++;
    }
}

/* one 30 Hz engine frame: the emitter (the chara update's own order), then
 * the per-slot dispatch (func_8005E89C's loop order, buffer index 0..count-1:
 * case 7 -> func_70, case 5 -> func_78, case 6 -> nothing) */
static void drool_tick(Drool *D, int32_t dt, int32_t gravity) {
    drool_emit(D, dt);
    int live = 0, drops = 0, splats = 0;
    for (int i = 0; i < D->count; i++) {
        DroolPart *p = &D->p[i];
        p->draw = 0;
        switch (p->type) {
            case DROOL_TYPE_2:                        /* func_70 (env_effects.c:603-605) */
                if (p->state == 0) drool_drop_advance(D, i, dt, gravity);
                else                drool_splat_advance(D, i, dt);
                break;
            case DROOL_TYPE_0:                         /* func_78 (env_effects.c:607-609) */
                drool_strand_draw(D, i);
                break;
            default:
                break;                                 /* 0 free / 6 the passive partner */
        }
        if (p->type != 0) live++;
        if (p->type == DROOL_TYPE_2) {
            if (p->state == 0) drops++; else splats++;
        }
    }
    D->liveCount = live;
    D->dropCount = drops;
    D->splatCount = splats;
}

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ----------- */
static void drool_reset(Drool *D) {
    memset(D->p, 0, sizeof(D->p));
    D->activeCount   = 0;
    D->rngSeed       = g_droolSeed;
    D->ticksDone     = 0;
    D->lastTickT     = 0;
    D->strandAlpha   = DROOL_STRAND_ALPHA;   /* field_EA = 196 (split_head.c:73) */
    D->liveCount     = 0;
    D->dropCount     = 0;
    D->splatCount    = 0;
    D->strandCount   = 0;
    D->dripCount     = 0;
    D->landCount     = 0;
    D->strandOpenTick  = (int)floor(g_droolStrandT * 30.0 + 1e-9);
    if (D->strandOpenTick < 0) D->strandOpenTick = 0;
    D->strandCloseTick = (int)floor(g_droolStrandCloseT * 30.0 + 1e-9);
    /* the emitter origin (Q12, decomp frame x, y-DOWN, z): the --drool-at
     * stand-in (glTF -> the decomp frame (x, -y, -z) * Q12) or the default
     * mouth point (0, 1.5, 0) m above the floor */
    float fx = g_droolAtSet ? g_droolAt[0] : 0.0f;
    float fy = g_droolAtSet ? g_droolAt[1] : 1.5f;
    float fz = g_droolAtSet ? g_droolAt[2] : 0.0f;
    D->originX = (int32_t)(fx * 4096.0f);
    D->originY = (int32_t)(-fy * 4096.0f);
    D->originZ = (int32_t)(-fz * 4096.0f);
}

__attribute__((unused))
static void drool_init(Drool *D, int overlay) {
    memset(D, 0, sizeof(*D));
    D->overlay = overlay;
    D->count   = overlay == 1 ? DROOL_COUNT_MAX_S06 : DROOL_COUNT_MAX_S05;
    D->enabled = 1;
    drool_reset(D);
}

__attribute__((unused))
static void drool_sync_live(Drool *D, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < D->ticksDone || t < D->lastTickT - 1e-9) {
        drool_reset(D);                /* backward jump: re-simulate (the emitter re-fires) */
    }
    while (D->ticksDone < target) {
        drool_tick(D, DROOL_TS30, DROOL_GRAVITY);
        D->ticksDone++;
    }
    D->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 (and the
 * stall frame's own g_GravitySpeed — see the header's gravity note) */
__attribute__((unused))
static void drool_sync_live_stall(Drool *D, double t) {
    drool_tick(D, DROOL_TS30_STALL, DROOL_GRAVITY_STALL);
    D->ticksDone += 2;
    D->lastTickT  = t;
}
