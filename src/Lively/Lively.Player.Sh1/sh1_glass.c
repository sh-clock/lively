/* ==================================================================== */
/* GLASS — the map particle family of src/maps/common/particles/glass.c    */
/* (MAP0_S01 + MAP7_S01), ported 1:1 from the decomp (read in full).       */
/*                                                                      */
/* Engine truth (silent-hill-decomp):                                    */
/*   spawn      sharedFunc_800CCB8C_0_s01(arg0..arg7) (glass.c:32-158) = */
/*              the glass BREAK EVENT, called by the cutscene code:      */
/*                MAP0_S01 MapEvent_AirScreamerIntroCutscene steps      */
/*                  (map0_s01_events.c:688 / :701, the Air Screamer      */
/*                  crashing through the cafe window — EventFlag_47):    */
/*                  break 1 (&D_800CCA1C, &D_800CCA28, Q12(2.5f),        */
/*                           Q12(0.05f), Q12(0.6f), Q12(0.4f), Q12(0.1f), 0) */
/*                  break 2 (&D_800CCA40, &D_800CCA4C, Q12(3.0f),        */
/*                           Q12(0.08f), Q12(0.4f), Q12(0.4f), Q12(0.058f), 0) */
/*                MAP7_S01 map7_s01_2.c:962 (&D_800CC594, &D_800CC5A0,   */
/*                  Q12(2.4f), Q12(0.022f), Q12(0.18f), Q12(0.2f),        */
/*                  Q12(0.05f), 0) — the Nowhere window                  */
/*              arg0 = the pane centre (Q12, the decomp Y-DOWN world),    */
/*              arg1 = a point on the pane normal (field_0 = arg0 - arg1  */
/*              -> the pane's facing), arg2 = the launch force, arg3 =   */
/*              the shard size scale, arg4/arg5 = the pane half extents  */
/*              (u / v; arg5 == 0 -> a DISC of radius arg4), arg6 = the  */
/*              grid step, arg7 = the sharedData_800DFB10_0_s01 slot.     */
/*              The pane is walked on a jittered grid (var_s7 = u,       */
/*              var_s5 = v), each cell spawns ONE shard through          */
/*              Particle_FreeSlotGet(ParticleType_Glass0 + arg7) (field_A */
/*              = 23); the full buffer stops the walk (NO_VALUE ->       */
/*              return).                                                  */
/*   advance    sharedFunc_800CD1F8_0_s01(poly, idx) (glass.c:160-367) = */
/*              the map header's func_8C (header.c:77), dispatched for   */
/*              field_A 23..26 (env_effects.c:619-624). TWO states keyed  */
/*              on field_B bit 7:                                        */
/*                HOLD   (field_B & 0x80, the spawn state): the timer    */
/*                       field_10.s_0.field_2 -= g_DeltaTime (CLAMP_LOW 0) */
/*                       with the shard FROZEN at its spawn pose; at 0   */
/*                       field_B += 0x80 (u8 wrap -> bit 7 clears, the   */
/*                       size class k = field_B>>4 survives) and the    */
/*                       two spin rates + signs are rolled from the     */
/*                       launch velocity.                                */
/*                FLY    (bit 7 clear): a constant deceleration of the   */
/*                       horizontal velocity along the radial from the  */
/*                       pane centre (ratan2 of the POSITION x/z),      */
/*                       magnitude ((k*k + 7) * Q12(1.5) / 28), gravity  */
/*                       scaled by the size class (g_GravitySpeed *    */
/*                       (k + 9) >> 4 — BIG shards fall FASTER), the two */
/*                       spin angles, and the floor test                 */
/*                       Collision_SurfaceGet(x, z): FloorType_Default  */
/*                       && y > 0, or floorHeight < y -> field_A = 0.    */
/*              All the s_Particle stores are s16 (map.h:181-257: x/z    */
/*              field_0.s_0.field_0 / field_4.s_0.field_0, y vy_8, the   */
/*              velocities field_C.s_0.field_0 (vx) / .field_2 (vy) /    */
/*              field_10.s_0.field_0 (vz), the angles field_0.s_0.field_2 */
/*              / field_4.s_0.field_2, the timer/spin word               */
/*              field_10.s_0.field_2).                                   */
/*   draw       the SAME function, fused after the advance: a POLY_FT4  */
/*              (code 0x2E = poly + texture + blend), 16x16 texels of    */
/*              the GLASS sheet at cell ((field_B & 3) * 16,             */
/*              ((field_B >> 2) & 3) * 16), clut 0x000E = VRAM (224, 0), */
/*              tpage 0x002D = texture page 13 (VRAM x 832), ABR-1 =     */
/*              B + F, 4bpp — the W87-c correction (glass.c:273-280 —    */
/*              stores decoded; the v0 bits ride the 0x3000 term of the  */
/*              u0 store, NOT the clut). The quad is a 2s x 2s square   */
/*              in the pane's local XY plane, rotated by the shard's    */
/*              (rotX, rotY) (Math_RotMatrixZxyNegGte) about the shard  */
/*              position + the sharedData origin, s = ((s16)arg3 *      */
/*              (k*k + 4)) >> 4 (the size class k = field_B >> 4 of the */
/*              spawn-distance roll: the far rim shards are the big     */
/*              ones). The 4 corners go through the GTE (rtpt x3 + rtps, */
/*              the Q12->Q8 snap of pos + corner), the depth = the mean */
/*              of the 4 SZ, the culls SZ <= 0 / SZ>>3 >= OT_SIZE /     */
/*              |corner-3 sxy| > 200 / 160, the OT bucket                */
/*              (SZ - 0x1800) >> 3 clamped low to 0 (the glass is sorted */
/*              6144 Q8 = 24 m NEARER than its depth — on top of the    */
/*              pane frame / near geometry), the color = the dpcl of    */
/*              worldTintColor by the fog ramp at the mean depth with   */
/*              the 128<<5 light scale (func_80055A90's SECOND output,  */
/*              bodyprog_80055028.c:463-506).                            */
/*   per frame  func_8005E89C (env_effects.c:559-654) dispatches every   */
/*              live slot by field_A AFTER the D_800C4414 family passes  */
/*              (the glass sets no D_800C4414 bit — it is purely event-  */
/*              driven), at the 30 Hz logic rate (g_DeltaTime = 136,     */
/*              g_GravitySpeed = Q12_MULT(vCount, 10419) = 1337 at     */
/*              interval 2 (the verbatim producer game_main.c:294,     */
/*              Q12_MULT = FP_MULTIPLY = ((a)*(b)) >> 12 — the >> 12   */
/*              is INSIDE the macro, fixed_point.h:85-86/:177-178;     */
/*              vCount = 526 at interval 2 (2 x H_BLANKS_PER_TICK 263, */
/*              game_main.c:131), H_BLANKS_GRAVITY_SCALE = Q12(9.8f *  */
/*              H_BLANKS_TO_SEC_CONVERSION_FACTOR) = 10419             */
/*              (game_main.c:135) — (526 * 10419) >> 12 = 1337; the     */
/*              V_BLANKS_MAX stall frame 273 / 2675, vCount =           */
/*              H_BLANKS_PER_FRAME_MIN 1052 (game_main.c:287) ->        */
/*              (1052 * 10419) >> 12 = 2675).                           */
/*   buffer     g_Particle_Buffer[MAP_PARTICLE_COUNT_MAX]: 300 (map0_s01.h:30), */
/*              250 (map7_s01.h:34); Particle_FreeSlotGet starts at     */
/*              g_Particle_ActiveCount and wraps (env_effects.c:346-380). */
/*   RNG        the GLOBAL kernel RNG (main/rng.c LCG) — the same fixed  */
/*              seed stand-in as the fire/snow (--glass-seed).           */
/*   sheet      GLASS.TIM -> VRAM (832, 0) 4bpp page 13, CLUT (224, 0)    */
/*              (D_800A908C data.c:113 + Map_EffectTexturesLoad          */
/*              env_effects.c:117-135/197-198: the MAP0_S01 row loads    */
/*              while EventFlag_47 is UNSET). The compiled-in sheet is   */
/*              the documented FALLBACK (glass_tim_data.h,              */
/*              tools/extract_glass_tim.py); a SH1X.glassTex EXTRAs      */
/*              block overrides it at load (the fireTex contract).      */
/*   event      the break is CUTSCENE-GATED (the PoC has no cutscene    */
/*              scripting): the engine NEVER breaks the pane at a fresh  */
/*              boot — the break fires when the player triggers the      */
/*              room's own map event, at THAT event's internal clock    */
/*              (W117, the event-tick law below). The PoC models the     */
/*              POST-event room (the family enabled = the overlay's own  */
/*              compilation, glass.c #included by map0_s01_2.c:14 /      */
/*              map7_s01_2.c:23): the module fires the overlay's        */
/*              break(s) at the EVENT's own tick by default (the        */
/*              --glass-break override pins an explicit debug tick; the  */
/*              two MAP0_S01 breaks 53 ticks apart (the cutscene timer  */
/*              115 -> 146 at 18/s, map0_s01_events.c:693).            */
/*                                                                      */
/* THE W215 COEXISTENCE LAW (the double-fire resolution): the ENGINE   */
/*              fires the break from the DRIVER CASE ONLY —            */
/*              sharedFunc_800CCB8C_0_s01 has exactly THREE call sites  */
/*              in the whole decomp (map0_s01_events.c:688/:701, both   */
/*              inside MapEvent_AirScreamerIntroCutscene = the         */
/*              CAFE2.DMS driver; map7_s01_2.c:962, the NON-driver     */
/*              Nowhere clock map event func_800D8FF8) — NO room-level */
/*              path exists. While ANY cutscene is armed in a glass    */
/*              room, the WALK owns the break: the room-stand-in      */
/*              fixed-tick heuristic (the W117 event clock above —    */
/*              the pre-W215 "no cutscene scripting" documented       */
/*              approximation) STANDS DOWN (breakTick -1) — the       */
/*              module-global hold (sh1_glass_cutscene_hold) is       */
/*              armed at BOTH cutscene arms (the boot's glass_init    */
/*              block + live_cutscene_arm's re-arm, sh1_main.c — the  */
/*              fire family's W179 boot-hold discipline: ANY armed    */
/*              cutscene in the room, rows or no rows) and AGAIN at   */
/*              the walk's first tick (sh1_dms.c's sem_glass_hold_    */
/*              arm — the dump path's only arm: --audio-dump has no  */
/*              App boot, so the headless instance below binds and   */
/*              stands down from the walk alone); once armed it      */
/*              NEVER clears in-process (the re-arm clear drops      */
/*              only the stale pending row + the dump binding —       */
/*              the engine's EventFlag_46/47 law: the windows stay    */
/*              broken for the save). The rows then fire  */
/*              the module's verbatim break table at the driver's     */
/*              own steps (CAFE2: 15/17, one per window — never       */
/*              twice); a glass-less driver of the same room          */
/*              (CAFE.DMS in the cafe) fires NOTHING — the engine's   */
/*              own law. The stand-in stays ONLY for the no-walk      */
/*              preview modes (the plain room render, the            */
/*              --glass-break debug tick) — the fire family's        */
/*              coexistence form verbatim (the walk owns the          */
/*              cutscene path, the room model owns the plain          */
/*              render; in a MAP7_S01 room the clock-event stand-in   */
/*              likewise survives ONLY in no-cutscene sessions —      */
/*              the price of the law, disclosed in the W215 record).  */
/*                                                                      */
/* THE WALK'S CONTINUE LAW (source-proven — glass.c:97's for loop has    */
/* NO increment clause (the increment is the body tail at :149-151),    */
/* so BOTH skip paths RETRY the same cell; W185: the W151-era disasm   */
/* artifact was never checked in — the law is re-derived LIVE by      */
/* tools/tests/w151_glass_walk_law_test.py, 12/12): BOTH skip paths    */
/* RETRY the same cell — the disc cull's continue (glass.c:103) and     */
/* the rim roll's continue (glass.c:108) branch straight to the loop   */
/* condition (0x800CCDA8 / 0x800CCE04 -> 0x800CD154, the beqz after    */
/* slt $v0, $fp, $s5 in the delay slot) and NOT through the increment  */
/* (0x800CD12C-0x800CD14C, glass.c:149-151), which is the spawn path's  */
/* fall-through ONLY. The rim roll consumes Rng_Rand16 (jal            */
/* 0x800120E4) BEFORE its remainder test, so a skipped cell re-rolls   */
/* with fresh RNG — the roll NEVER culls; every walk cell spawns (it   */
/* only burns extra draws). The RNG-free DISC continue would re-test   */
/* the same cell forever — but no shipped break uses disc mode (all    */
/* three calls pass arg5 != 0 -> field_4C = 0, glass.c:64-74), so it    */
/* never fires on the shipped corpus; the PoC ports the continue       */
/* verbatim (a hypothetical disc pane would hang exactly like the       */
/* binary).                                                            */
/*                                                                      */
/* PoC architecture (the fire family's split): the TICK (30 Hz) runs the */
/* break events, the per-slot advance and the corner build (the fused    */
/* draw's local half — the rotation, the size, the +origin corners); the */
/* RENDER (sh1_water.c pass 2) projects the corners through the PoC's   */
/* GTE (gte_rtps_world), applies the culls / the OT bucket / the fog     */
/* color, and the fire blit (sh1_render.c fire_blit_quad, sheet 1)      */
/* rasterizes the quad from the GLASS sheet with the ABR-1 blend.        */
/* r2_ratan2 is the double-atan2 Q12-grid APPROXIMATION of the linked    */
/* PsyQ ratan2 (its own definition comment, sh1_playback_selfview.c:     */
/* 1155ff, admits the sub-unit difference) — consumed at the spawn    */
/* pane angles, the spin sign tests (:476-477) and the decel heading     */
/* (:514): a boundary-population +-1 flip class, not a 1:1 primitive.    */
/* The engine draws the particles from the PLAYER's integer-metre       */
/* position (func_8005E89C posX/Y/Z + Vw_WorldScreenMatrixAtPositionGet); */
/* the PoC projects from the real camera like every other particle      */
/* family (the fire's documented deviation). Collision_SurfaceGet needs */
/* IPD collision mesh the PoC does not load — the Default-floor rule    */
/* (y > 0 kills) is the stand-in.                                        */
/* ==================================================================== */

#define GLASS_COUNT_MAP0_S01   300   /* MAP_PARTICLE_COUNT_MAX (map0_s01.h:30) */
#define GLASS_COUNT_MAP7_S01   250   /* MAP_PARTICLE_COUNT_MAX (map7_s01.h:34) */
#define GLASS_TS30             136   /* TIMESTEP_30_FPS = g_DeltaTime          */
#define GLASS_TS30_STALL       273   /* vCount 1052 -> (1052*1063)>>12 — the stall dt (fire parity) */
#define GLASS_GRAVITY30        1337  /* g_GravitySpeed = (526 * 10419) >> 12   */
#define GLASS_GRAVITY_STALL    2675  /* vCount 1052 -> (1052 * 10419) >> 12    */
#define GLASS_OT_SIZE          2048  /* ORDERING_TABLE_SIZE                     */
#define GLASS_TYPE             23    /* ParticleType_Glass0 + arg7 (0)          */
#define GLASS_BREAK2_DTICKS    52    /* the cafe's 2nd break: cutscene timer 115 -> 146
                                       * at Q12(18)/s = 2448/tick = 52 step-16 updates —
                                       * case 15 has NO break (events :688-:697): it FALLS
                                       * THROUGH into case 16, so update #1 runs on the
                                       * case-15 fire tick itself, #52 on fire+51, and the
                                       * step-17 frame (:701) is fire+52 (the old 53
                                       * assumed the ramp started the tick AFTER the fire) */
/* W117 — the break EVENT clocks (the game's own event timing, verbatim
 * arithmetic over the decomp's own constants; the deterministic waits
 * only — the fade / TIM-load / player-message frames inside the same
 * events are I/O-paced and have no static tick):
 *   MAP7_S01  func_800D8FF8 (map7_s01_2.c:891-992) — the Nowhere window:
 *             the break at STEP 6 (:962) arrives after step 4's five SFX
 *             beats (:933-955 — D_800E1680 == 5 at :939, the stepData
 *             reset at Q12(1.4f) :951) and step 5's Event_WaitTimer
 *             (Q12(2.5f)) (:958). W185: on the engine's own Q12 frame
 *             grid (g_DeltaTime = 136) a beat cycle is 44 frames (the
 *             beat frame sets stepData = 1 via the bare ++, then
 *             43 accumulate frames to exceed Q12(1.4) = 5734:
 *             1 + 43*136 = 5849 > 5734) — the five beats land at
 *             frames 0/44/88/132/176; the Q12(2.5) = 10240 wait takes
 *             76 frames (76*136 = 10336 > 10240) and the case-6 frame
 *             is the 253rd: 4 * 44 + 76 + 1 = 253 ticks (the old 243
 *             was the flat seconds-grid 4*1.4 + 2.5 = 8.1 s x 30).
 *   MAP0_S01  MapEvent_AirScreamerIntroCutscene (map0_s01_events.c:577-745)
 *             — the cafe: the break at STEP 15 (:688) arrives after
 *             case 0's head start g_Cutscene_Timer = Q12(26.0f) (:599 —
 *             W185: the old derivation started the chain at 0 and
 *             overstated the wait by the full 26/15 s) and the ramp
 *             chain 26 -> 37 -> 52 (case 4 :619 and case 9 :643, both
 *             +Q12(15)/s), the case-10 jump to 53 + Event_WaitTimer
 *             (Q12(1.5f)) (:651-655), 53 -> 75 (case 12 :663,
 *             +Q12(15)/s), the case-13 jump to 76 (:675) and 76 -> 115
 *             (case 14 :680, +Q12(18)/s). W208 (grid re-derivation, the
 *             same law as MAP7's 253): every phase counts on the
 *             engine's own Q12 frame grid (g_DeltaTime = 136; the ramps
 *             advance Q12_MULT_PRECISE(136, Q12(v)) = 2040 / 2448 Q12
 *             units per tick, the MIN cap lands the >= target on the
 *             ceil tick; Event_WaitTimer (:631/:651) accumulates
 *             g_DeltaTimeRaw into sysStateStepData[1] — which every
 *             SysWork_StateStepIncrement RESETS, game.h:448-468 — and
 *             completes when acc > delay): case 4 ceil(45056/2040) = 23,
 *             case 6's Event_WaitTimer(Q12(0.5f)) (:631 — a DETERMIN-
 *             ISTIC wait the old flat-seconds form omitted entirely)
 *             2048//136+1 = 16, case 9 ceil(61440/2040) = 31, case 10's
 *             Event_WaitTimer(Q12(1.5f)) 6144//136+1 = 46, case 12
 *             ceil(90112/2040) = 45, case 14 ceil(159744/2448) = 66 —
 *             23+16+31+46+45+66 = 227: the case-15 frame IS tick 227
 *             (the sum itself — the phases are contiguous from the
 *             chain's tick 0 and each phase's completion tick carries
 *             the increment; the old 206 was the flat seconds-grid
 *             11/15+15/15+22/15+39/18+1.5 s x 30, 21 ticks early);
 *             break 2 (step 17 :701) at timer 146 = 52 ticks later
 *             (the case-15 -> case-16 FALL-THROUGH: update #1 runs on
 *             the fire tick, :693-:697). The
 *             two player-paced message steps (5 :627 / 7 :635) sit
 *             INSIDE the chain (cases 5-8, after the 26->37 ramp,
 *             before the 37->52 ramp) and are excluded (event-internal
 *             I/O). */
#define GLASS_BREAK_EVENT_TICK_MAP7_S01 253
#define GLASS_BREAK_EVENT_TICK_MAP0_S01 227
#define GLASS_SEED_DEFAULT     1u

/* the decomp's fixed-point macros, verbatim (fixed_point.h / arithmetic.h) */
#define GLASS_Q12F(f)          ((int32_t)((float)(f) * 4096.0f))   /* TO_FIXED trunc */
#define GLASS_Q12_MULT(a, b)   ((int32_t)(uint32_t)(((uint64_t)(uint32_t)(a) * (uint64_t)(uint32_t)(b)) & 0xFFFFFFFFu) >> 12)
#define GLASS_Q12_MULT_PRECISE(a, b) ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> 12))
#define GLASS_MIN(a, b)        (((a) < (b)) ? (a) : (b))
#define GLASS_MAX(a, b)        (((a) > (b)) ? (a) : (b))
#define GLASS_CLAMP_LOW(x, lo) (((x) < (lo)) ? (lo) : (x))
#define GLASS_CLAMP_HIGH(x, hi) (((x) > (hi)) ? (hi) : (x))
#define GLASS_ABS(x)           (((x) < 0) ? -(x) : (x))
#define GLASS_SQUARE(x)        ((x) * (x))
#define GLASS_Q12_TO_Q8(x)     ((x) >> 4)
#define GLASS_Q12_TO_Q6(x)     ((x) >> 6)     /* Q12_TO_Q6 (fixed_point.h)      */
#define GLASS_Q6_TO_Q12(x)     ((x) << 6)

/* the s_Particle fields glass.c touches (map.h:181-257), the PoC split */
typedef struct {
    int16_t  x, z;         /* field_0.s_0.field_0 / field_4.s_0.field_0 — Q12, RELATIVE
                            * to the sharedData origin (added at draw)              */
    int16_t  y;            /* vy_8 — Q12 absolute, the decomp Y-DOWN world          */
    uint8_t  type;         /* field_A: 0 free / 23 glass                              */
    uint8_t  flags;        /* field_B: bit7 HOLD state | bits 4-6 size class k |
                            * bits 0-3 sprite nibble r (bits 0-1 col, 2-3 row)        */
    int16_t  vx, vy, vz;   /* field_C.s_0.field_0 / .field_2 / field_10.s_0.field_0 */
    int16_t  rotX, rotY;   /* field_0.s_0.field_2 / field_4.s_0.field_2 (q3_12)     */
    uint16_t timerSpin;    /* field_10.s_0.field_2: the HOLD timer, then the packed
                            * spin word [signB|rateB][signA|rateA] (glass.c:193-210) */
    /* ---- the PoC split of the fused advance+draw (see the header) ---- */
    uint8_t  draw;         /* emit the quad this frame (set for every dispatched slot) */
    int32_t  sizeSq;       /* ptr->field_1C0 = SQUARE(k)                              */
    int32_t  cx[4], cy[4], cz[4];   /* the corners: pos + R*(±s,±s,0) + origin, Q12 */
} GlassPart;

/* sharedFunc_800CCB8C_0_s01's argument block (the cutscene call sites) */
typedef struct {
    int32_t ox, oy, oz;    /* arg0 — the pane centre (Q12, decomp frame)  */
    int32_t nx, ny, nz;    /* arg1 — the pane normal point                */
    int32_t force;         /* arg2                                        */
    int32_t size;          /* arg3 -> sharedData.vz (the shard size scale) */
    int32_t halfW;         /* arg4 (u half extent / the disc radius)      */
    int32_t halfH;         /* arg5 (v half extent; 0 -> disc)             */
    int32_t step;          /* arg6 (the grid step)                        */
} GlassBreakCfg;

/* the verbatim break calls (TO_FIXED truncation of the float literals) */
static const GlassBreakCfg kGlassBreakMap0S01[2] = {
    /* map0_s01_events.c:570-571 + :688 — D_800CCA1C / D_800CCA28 */
    { GLASS_Q12F(0.8f), GLASS_Q12F(-1.4f), GLASS_Q12F(267.7f),
      GLASS_Q12F(0.3f), GLASS_Q12F(-1.4f), GLASS_Q12F(267.7f),
      GLASS_Q12F(2.5f), GLASS_Q12F(0.05f), GLASS_Q12F(0.6f), GLASS_Q12F(0.4f), GLASS_Q12F(0.1f) },
    /* map0_s01_events.c:573-574 + :701 — D_800CCA40 / D_800CCA4C */
    { GLASS_Q12F(0.8f), GLASS_Q12F(-1.4f), GLASS_Q12F(273.9f),
      GLASS_Q12F(0.3f), GLASS_Q12F(-1.4f), GLASS_Q12F(273.9f),
      GLASS_Q12F(3.0f), GLASS_Q12F(0.08f), GLASS_Q12F(0.4f), GLASS_Q12F(0.4f), GLASS_Q12F(0.058f) },
};
static const GlassBreakCfg kGlassBreakMap7S01[1] = {
    /* map7_s01_2.c:893-894 + :962 — D_800CC594 / D_800CC5A0 */
    { GLASS_Q12F(-16.6661f), GLASS_Q12F(-1.234f), GLASS_Q12F(-61.49756f),
      GLASS_Q12F(-16.6661f), GLASS_Q12F(-1.234f), GLASS_Q12F(-61.69751f),
      GLASS_Q12F(2.4f), GLASS_Q12F(0.022f), GLASS_Q12F(0.18f), GLASS_Q12F(0.2f), GLASS_Q12F(0.05f) },
};

typedef struct {
    GlassPart p[GLASS_COUNT_MAP0_S01];
    int       count;          /* particleBufferSize (per overlay)             */
    int       activeCount;    /* g_Particle_ActiveCount                       */
    int32_t   emX, emZ, emSize;   /* sharedData_800DFB10_0_s01[0]: (arg0.x, arg0.z, arg3) */
    uint32_t  rngSeed;        /* g_RngSeed                                    */
    int       enabled;        /* user toggle                                 */
    int       overlay;        /* 0 MAP0_S01, 1 MAP7_S01                      */
    int       nBreaks;        /* the overlay's break-event count (2 / 1)     */
    GlassBreakCfg cfg[2];     /* the (possibly debug-shifted) break calls    */
    int       breakTick;      /* debug trigger tick of break 1 (-1 = never)  */
    int       breaksDone;     /* 0 / 1 / 2                                   */
    int       ticksDone;      /* 30 Hz ticks simulated so far                */
    double    lastTickT;
    int       liveCount;      /* diagnostic: live shards                     */
    int32_t   dt, gravity;    /* this tick's g_DeltaTime / g_GravitySpeed   */
} Glass;

/* ---- RNG: main/rng.c 1:1 (the fire's stream discipline) --------------- */
static uint32_t glass_rng(Glass *G) {
    G->rngSeed = G->rngSeed * 1664525u + 1013904223u;
    return G->rngSeed;
}
static int glass_rand16(Glass *G) {            /* Rng_Rand16 = Rand32 >> 17 */
    return (int)(glass_rng(G) >> 17);
}
/* Rng_GenerateUInt/Int(rand, low, high) (rng.h:62-73): Rand16 % range + low;
 * an empty/inverted range would divide by zero on the MIPS too — guarded. */
static int glass_gen(Glass *G, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)glass_rand16(G) % (uint32_t)n) + lo;
}
/* Rng_AddGeneratedUInt(base, low, high) = base + Rand16 % (high-low+1) + low */
static int32_t glass_add_gen(Glass *G, int32_t base, int lo, int hi) {
    return base + glass_gen(G, lo, hi);
}

/* the s16 store of a Q12 field (the engine's C assignment) */
static inline int16_t glass_s16(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu); }

/* ---- the libgte primitives the decomp links (sh1_vcam.c B semantics) ---
 * ratan2 / SquareRoot0 are defined later in this TU (r2_ratan2,
 * sh1_playback_selfview.c; the rain's forward declaration discipline) and
 * Math_RotMatrixZxyNeg is the register-exact sh1x_rot_matrix_zxy_neg
 * (sh1_render.c; its Gte variant shares the libkmath rotation). */
static int32_t r2_ratan2(int32_t y, int32_t x);
static void sh1x_rot_matrix_zxy_neg(const int rotQ12[3], int m9[9]);

static uint32_t glass_sqrt0(uint32_t a) {      /* SquareRoot0: floor(sqrt(a)) */
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}
/* Math_Vector2MagCalcSafeQ6 / Math_Vector3MagCalcSafe (math.h:184 / :215) */
static int32_t glass_mag2_q6(int32_t x, int32_t z) {
    int32_t qx = GLASS_Q12_TO_Q6(x), qz = GLASS_Q12_TO_Q6(z);
    return GLASS_Q6_TO_Q12((int32_t)glass_sqrt0((uint32_t)(GLASS_SQUARE(qx) + GLASS_SQUARE(qz))));
}
static int32_t glass_mag3(int32_t x, int32_t y, int32_t z) {
    int32_t qx = GLASS_Q12_TO_Q6(x), qy = GLASS_Q12_TO_Q6(y), qz = GLASS_Q12_TO_Q6(z);
    return GLASS_Q6_TO_Q12((int32_t)glass_sqrt0((uint32_t)(GLASS_SQUARE(qx) + GLASS_SQUARE(qy) + GLASS_SQUARE(qz))));
}
/* the GTE rt (gte_ldv0 / gte_rt / gte_stlvnl): MAC = (M * v) >> 12 + T, the
 * 3x3 row-major M of sh1x_rot_matrix_zxy_neg, the long (unsaturated) store */
static void glass_rt(const int m9[9], int32_t x, int32_t y, int32_t z,
                     int32_t tx, int32_t ty, int32_t tz, int32_t out[3]) {
    out[0] = (int32_t)(((int64_t)m9[0] * x + (int64_t)m9[1] * y + (int64_t)m9[2] * z) >> 12) + tx;
    out[1] = (int32_t)(((int64_t)m9[3] * x + (int64_t)m9[4] * y + (int64_t)m9[5] * z) >> 12) + ty;
    out[2] = (int32_t)(((int64_t)m9[6] * x + (int64_t)m9[7] * y + (int64_t)m9[8] * z) >> 12) + tz;
}

/* ---- Particle_FreeSlotGet (env_effects.c:346-380) — 1:1 --------------- */
static int glass_free_slot(Glass *G) {
    int partIdx = G->activeCount;
    int i;
    for (i = 0; i < G->count; i++, partIdx++) {
        if (partIdx >= G->count) partIdx = 0;     /* wrap to the first slot  */
        if (G->p[partIdx].type == 0) break;       /* free slot found         */
    }
    if (i == G->count) return -1;                 /* NO_VALUE: buffer full   */
    G->p[partIdx].type = GLASS_TYPE;
    G->activeCount = partIdx + 1;
    return partIdx;
}

/* ---- sharedFunc_800CCB8C_0_s01 — the break event, 1:1 (glass.c:32-158) */
static void glass_break(Glass *G, const GlassBreakCfg *c) {
    int32_t rotM[9];
    int32_t rv[3];

    /* sharedData_800DFB10_0_s01[arg7] = { arg0.vx, arg0.vz, arg3 } (:60-62) */
    G->emX = c->ox;
    G->emZ = c->oz;
    G->emSize = c->size;

    int32_t var_s1 = c->halfH;
    int disc;
    if (var_s1 != 0) {
        disc = 0;
    } else {
        disc = 1;
        var_s1 = c->halfW;
    }

    /* field_0 = arg0 - arg1 (the pane normal), the facing angles (:76-85) */
    int32_t dx = c->ox - c->nx;
    int32_t dy = c->oy - c->ny;
    int32_t dz = c->oz - c->nz;
    int16_t ang48 = glass_s16(r2_ratan2(dy, dz));    /* field_48 (rotX) */
    int16_t ang4A = glass_s16(r2_ratan2(dx, dz));    /* field_4A (rotY) */
    {
        int rot[3] = { ang48, ang4A, 0 };
        sh1x_rot_matrix_zxy_neg(rot, rotM);          /* RotMatrixZxyNegGte + TransMatrix(Zero) */
    }
    int32_t field44 = glass_mag2_q6(var_s1, c->halfW) + 1;   /* :91 */
    int32_t sp24 = c->step * 3;

    for (int32_t var_s7 = -c->halfW; c->halfW >= var_s7; ) {
        for (int32_t var_s5 = -var_s1; var_s1 >= var_s5; ) {
            int32_t sp20 = GLASS_SQUARE(var_s7 >> 6);
            if (disc && GLASS_SQUARE(c->halfW >> 6) < sp20 + GLASS_SQUARE(var_s5 >> 6)) {
                continue;              /* the disc cull (:101-104) — RNG-free, no advance */
            }
            {
                /* the rim roll (:106-109): the modulus is 0x20 - X,
                 * X = ((isqrt((var_s7>>6)^2+(var_s5>>6)^2) << 6) * 24) /
                 * field44 — 32 at the centre, 8 at the rim (map0) and 7
                 * (map7). The roll passes at (mod-1)/mod per pass; a
                 * failed pass re-rolls the SAME cell with fresh RNG (the
                 * binary's continue 0x800CCE04 -> 0x800CD154 re-tests with
                 * no increment) — the roll NEVER culls, it only delays +
                 * burns a draw. The modulus stays positive on every
                 * shipped pane: X_max = 24 (map0, field44 2881/2241 -> min
                 * mod 8) and 25 (map7's FIRST cell (-737, -819) on field44
                 * 1025 -> min mod 7); guarded against the MIPS
                 * divide-by-zero otherwise. */
                int32_t mod = 0x20 - (int32_t)(((int64_t)(glass_sqrt0((uint32_t)(sp20 + GLASS_SQUARE(var_s5 >> 6))) << 6) * 24) / field44);
                if (mod <= 0) mod = 1;
                /* a failed roll re-rolls the SAME cell with fresh RNG
                 * (the retry: 0x800CCE04 -> 0x800CD154, no increment) —
                 * the roll never culls, it only delays + burns a draw   */
                if ((glass_rand16(G) % mod) == 0) continue;
            }
            {
                int partIdx = glass_free_slot(G);
                if (partIdx < 0) return;              /* NO_VALUE -> stop the walk */
                GlassPart *p = &G->p[partIdx];

                /* the jittered pane-plane offset, rotated into the world (:117-128) */
                int32_t jx = (var_s7 + (glass_rand16(G) % (c->step >> 1))) - (c->step >> 2);
                int32_t jy = (var_s5 + (glass_rand16(G) % (c->step >> 1))) - (c->step >> 2);
                glass_rt(rotM, jx, jy, 0, 0, 0, 0, rv);
                p->x = glass_s16(rv[0]);
                p->y = glass_s16(rv[1] + c->oy);
                p->z = glass_s16(rv[2]);

                int32_t mag = glass_mag3(rv[0], rv[1], rv[2]);
                /* the HOLD timer = min(dist / (force >> 10), Q12(1.0)) (:132)
                 * — force >> 10 is 10 / 12 / 9 for the shipped configs
                 * (map0 b1 Q12(2.5f)=10240, b2 Q12(3.0f)=12288, map7
                 * Q12(2.4f)=9830; guarded) */
                int32_t forceDiv = c->force >> 10;
                if (forceDiv <= 0) forceDiv = 1;
                p->timerSpin = (uint16_t)glass_s16(GLASS_MIN(mag / forceDiv, 4096));

                /* field_B = (Rand16 % min(dist*6/diag + 3, 8)) * 16 - 0x80 + Rand(0, 15)
                 * (:134): the size class k in bits 4-6, the sprite nibble in 0-3,
                 * bit 7 = the HOLD state                                                          */
                int32_t k = glass_rand16(G) % GLASS_MIN(((mag * 6) / field44) + 3, 8);
                p->flags = (uint8_t)((int32_t)(k * 16) - 0x80 + glass_gen(G, 0, 15));

                /* the launch velocity: (force * Rand(64, 191) >> 7) * (offset +
                 * normal) / |offset + normal| — ONE RNG draw PER COMPONENT
                 * (:136-144, three separate Rng_GenerateUInt calls)            */
                int32_t nx2 = rv[0] + dx, ny2 = rv[1] + dy, nz2 = rv[2] + dz;
                int32_t mag2 = glass_mag3(nx2, ny2, nz2);
                if (mag2 == 0) mag2 = 1;             /* div-by-zero guard (UB on the MIPS) */
                p->vx = glass_s16(((c->force * glass_gen(G, 64, 191)) >> 7) * nx2 / mag2);
                p->vy = glass_s16(((c->force * glass_gen(G, 64, 191)) >> 7) * ny2 / mag2);
                p->vz = glass_s16(((c->force * glass_gen(G, 64, 191)) >> 7) * nz2 / mag2);

                /* the spawn orientation = the pane facing +- [0, 511] (:146-147) */
                p->rotX = glass_s16(glass_add_gen(G, ang48, -255, 256));
                p->rotY = glass_s16(glass_add_gen(G, ang4A, -255, 256));
            }
            /* the walk step (:149-151) — the increment is the spawn path's
             * fall-through ONLY: both continues (0x800CCDA8 disc / 0x800CCE04
             * rim) branch to the condition (0x800CD154) and bypass it — the
             * skip paths retry the same cell (the header's continue law)   */
            var_s5 = var_s5 + ((GLASS_ABS((var_s5 * c->step) / var_s1) + sp24) >> 2);
        }
        var_s7 = var_s7 + ((GLASS_ABS((var_s7 * c->step) / c->halfW) + sp24) >> 2);
    }
}

/* ---- sharedFunc_800CD1F8_0_s01, the ADVANCE half — 1:1 (glass.c:181-271) */
static void glass_advance(Glass *G, int idx, int32_t dt) {
    GlassPart *p = &G->p[idx];
    int32_t sizeSq;

    if (p->flags & 0x80) {
        /* HOLD: the frozen spawn pose, the timer runs down (:181-212) */
        p->timerSpin = (uint16_t)GLASS_CLAMP_LOW((int32_t)p->timerSpin - dt, 0);
        sizeSq = GLASS_SQUARE((int32_t)(p->flags - 0x80) >> 4);
        if (p->timerSpin == 0) {
            p->flags = (uint8_t)(p->flags + 0x80);     /* bit 7 clears, k survives */
            /* the spin word: bit 7 / bit 15 = the sign of the velocity heading
             * vs the spawn angle, bits 0-6 / 8-14 = the rates (:193-210)       */
            int32_t spin = ((int32_t)(r2_ratan2(p->vy, p->vz) - p->rotX) > 0) << 7;
            spin |= ((int32_t)(r2_ratan2(p->vx, p->vz) - p->rotY) > 0) ? 0x8000 : 0;
            p->timerSpin = (uint16_t)spin;
            /* W87-c FIX: the engine's FIRST rate mag is
             * Math_Vector2MagCalcSafeQ6(field_C.s_0.field_2, field_10.s_0.field_0)
             * = mag(vy, vz) — the YZ-plane speed (glass.c:198-199), feeding
             * the LOW byte (the rotX spin rate). The W82 port wrote
             * mag(vz, vx) — the XZ-plane speed — feeding the rotX rate the
             * same magnitude the rotY rate gets one line below. */
            int32_t m = glass_mag2_q6(p->vy, p->vz);
            int32_t t1 = m >> 2, t3 = m >> 3;
            /* glass.c:203 — the engine evaluates Rng_Rand16() INSIDE the add
             * expression, BEFORE the `% temp_s1`: the draw is consumed even
             * when temp_s1 == m>>2 == 0 (mag(vy,vz) == 0), where the MIPS
             * divide-by-zero makes the add UNPREDICTABLE — treated as 0, but
             * the DRAW still happens (the rr==0 guard precedent, PR #666:
             * keep the engine's RNG stream, one draw on the guard path). */
            uint32_t r = (uint32_t)glass_rand16(G);
            if (t1 > 0) {
                uint32_t add = (uint32_t)GLASS_CLAMP_HIGH(m + (int32_t)(r % t1) - t3, 0x7FFF) / 256u;
                p->timerSpin = (uint16_t)(p->timerSpin + add);
            }
            m = glass_mag2_q6(p->vx, p->vz);
            t1 = m >> 2;
            t3 = m >> 3;
            /* glass.c:210 — the second rate's draw, same law as :203
             * (mag(vx,vz) == 0 -> UB add treated as 0, draw consumed) */
            r = (uint32_t)glass_rand16(G);
            if (t1 > 0) {
                uint32_t add = (uint32_t)GLASS_CLAMP_HIGH(m + (int32_t)(r % t1) - t3, 0x7FFF) / 256u;
                p->timerSpin = (uint16_t)(p->timerSpin + (add << 8));
            }
        }
    } else {
        /* FLY (:213-271). The drag heading is ratan2(field_0.s_0.field_0,
         * field_4.s_0.field_0) (:215) = the shard's POSITION x/z (relative
         * to the break origin), NOT its velocity — the constant-magnitude
         * deceleration points along the radial from the pane centre        */
        int32_t heading = r2_ratan2(p->x, p->z);
        sizeSq = GLASS_SQUARE((int32_t)p->flags >> 4);
        int32_t mag = ((sizeSq + 7) * 4096 * 3 / 2) / 28;   /* (k*k + 7) * Q12(1.5f) / 28 */
        int32_t dec = GLASS_Q12_MULT_PRECISE(dt, GLASS_Q12_MULT(mag, sh_sin_q12(heading)));
        if (p->vx > 0)      p->vx = glass_s16(GLASS_CLAMP_LOW((int32_t)p->vx - dec, 0));
        else if (p->vx < 0) p->vx = glass_s16(GLASS_MIN((int32_t)p->vx - dec, 0));
        dec = GLASS_Q12_MULT_PRECISE(dt, GLASS_Q12_MULT(mag, sh_cos_q12(heading)));
        if (p->vz > 0)      p->vz = glass_s16(GLASS_CLAMP_LOW((int32_t)p->vz - dec, 0));
        else if (p->vz < 0) p->vz = glass_s16(GLASS_MIN((int32_t)p->vz - dec, 0));

        int32_t grav = (G->gravity * ((int32_t)(p->flags >> 4) + 9)) >> 4;
        p->vy = glass_s16(GLASS_CLAMP_HIGH((int32_t)p->vy + grav, 0x7FFF));
        p->x = glass_s16((int32_t)p->x + GLASS_Q12_MULT_PRECISE(dt, p->vx));
        p->y = glass_s16((int32_t)p->y + GLASS_Q12_MULT_PRECISE(dt, p->vy));
        p->z = glass_s16((int32_t)p->z + GLASS_Q12_MULT_PRECISE(dt, p->vz));

        if (p->timerSpin & (1 << 7))
            p->rotX = glass_s16((int32_t)p->rotX + GLASS_Q12_MULT_PRECISE(dt, (p->timerSpin & 0x7F) << 7));
        else
            p->rotX = glass_s16((int32_t)p->rotX - GLASS_Q12_MULT_PRECISE(dt, (p->timerSpin & 0x7F) << 7));
        if (p->timerSpin & (1 << 15))
            p->rotY = glass_s16((int32_t)p->rotY + GLASS_Q12_MULT_PRECISE(dt, ((p->timerSpin >> 1) & 0x3F80)));
        else
            p->rotY = glass_s16((int32_t)p->rotY - GLASS_Q12_MULT_PRECISE(dt, ((p->timerSpin >> 1) & 0x3F80)));

        /* Collision_SurfaceGet(x, z) (:263-270): the PoC carries no IPD
         * collision mesh -> the Default-floor rule (floorType Default && y > 0
         * kills; the engine queries the RELATIVE x/z, its own quirk). The
         * non-default floorHeight < y rule needs the collision runtime. */
        if (p->y > 0) {
            p->type = 0;
        }
    }
    p->sizeSq = sizeSq;
}

/* ---- the fused draw's LOCAL half (glass.c:273-326): the corners -----
 * The UV cell comes from the flags (the collect reads them); the quad is
 * the 2s x 2s square (±s, ±s, 0) rotated by (rotX, rotY) and translated by
 * the sharedData origin, then + the shard position (the Q12->Q8 snap and
 * the projection are the renderer's). Runs on the POST-advance state
 * (the engine builds the prim after the advance, before the culls). */
static void glass_draw_prep(Glass *G, int idx) {
    GlassPart *p = &G->p[idx];
    int rotM[9];
    int rot[3] = { p->rotX, p->rotY, 0 };
    sh1x_rot_matrix_zxy_neg(rot, rotM);
    int32_t s = ((int32_t)(int16_t)G->emSize * (p->sizeSq + 4)) >> 4;
    for (int i = 0; i < 4; i++) {
        int32_t lx = (i & 1) ? s : -s;
        int32_t ly = (i >= 2) ? -s : s;
        int32_t rv[3];
        glass_rt(rotM, lx, ly, 0, G->emX, 0, G->emZ, rv);
        p->cx[i] = (int32_t)p->x + rv[0];
        p->cy[i] = (int32_t)p->y + rv[1];
        p->cz[i] = (int32_t)p->z + rv[2];
    }
}

/* one 30 Hz engine frame: the event trigger (the cutscene's call), then the
 * per-slot dispatch (func_8005E89C's loop order, buffer index 0..count-1) */
static void glass_tick(Glass *G, int32_t dt, int32_t gravity) {
    G->dt = dt;
    G->gravity = gravity;
    if (G->breakTick >= 0) {
        if (G->breaksDone < G->nBreaks) {
            int fireAt = G->breakTick + (G->breaksDone == 1 ? GLASS_BREAK2_DTICKS : 0);
            if (G->ticksDone >= fireAt) {
                glass_break(G, &G->cfg[G->breaksDone]);
                G->breaksDone++;
                /* W215: the verbose beacon of the stand-in path — the
                 * NO-WALK preview fire (the W117 event clock). Its
                 * ABSENCE under an armed walk is the double-fire
                 * suppression made measurable (the gate parses it). */
                LOG_DBG("[glass] the room-stand-in break #%d fired at "
                        "tick %d (the W117 event clock; no walk armed)\n",
                        G->breaksDone, G->ticksDone);
            }
        }
    }
    int live = 0;
    for (int i = 0; i < G->count; i++) {
        GlassPart *p = &G->p[i];
        p->draw = 0;
        if (p->type == 0) continue;
        glass_advance(G, i, dt);
        /* the engine draws the slot it dispatched even when the advance
         * killed it this frame (field_A = 0 after the dispatch)            */
        glass_draw_prep(G, i);
        p->draw = 1;
        if (p->type != 0) live++;
    }
    G->liveCount = live;
}

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ----------- */
static unsigned g_glassSeed = GLASS_SEED_DEFAULT;
static double  g_glassBreakT = 0.0;        /* --glass-break (seconds)          */
static int     g_glassAtSet = 0;           /* --glass-at (debug origin shift)  */
static float   g_glassAt[3];               /* glTF metres                       */

/* W215 (glassvis): THE CUTSCENE GLASS LAW's module state — the walk's
 * hands (the fire family's W179 discipline, verbatim):
 *   g_glassCsHold/g_glassCsHoldOverlay: the armed DMS walk carries
 *     glassBreak rows for this overlay — the room-stand-in fixed-tick
 *     heuristic STANDS DOWN (the engine fires from the driver case
 *     ONLY; the coexistence law in the header). Armed at the walk's
 *     first tick (sh1_dms.c's sem_glass_hold_arm), BEFORE any glass
 *     tick of any path (the walk precedes the family sync in every
 *     per-tick order — playback_step then glass_sync_live).
 *   g_glassCsPendingBreak/g_glassCsPendingOverlay: the walk's row
 *     (one slot — CAFE2's two breaks are 52 ticks apart, each consumed
 *     at the very next sync head). Consumed at the head of every glass
 *     sync — AFTER the backward-jump reset, BEFORE the tick loop —
 *     the engine's own order (the driver case body runs, then the same
 *     tick's func_8005E89C advances the family). The overlay binding is
 *     the fire's cross-family no-op law: a row for another room's
 *     overlay never fires this instance's pane. */
static int g_glassCsHold = 0;            /* the armed walk owns the breaks    */
static int g_glassCsHoldOverlay = -1;    /* its overlay (0/1; -1 = none)     */
static int g_glassCsPendingBreak = -1;   /* the pending walk row's break idx  */
static int g_glassCsPendingOverlay = -1; /* the pending row's overlay        */
/* W215: the DUMP path's headless instance — the --audio-dump walk has no
 * renderer (no App boot at all: the dump returns before any family
 * init), so the module owns a private instance bound to the armed
 * hold's overlay; the walk's rows consume + the 30 Hz family advance
 * tick there (the W178 C.2 law: the dump path ticked NO glass at all
 * before W215). g_glassDumpBound: the bound overlay (-1 = none). */
static Glass g_glassDump;
static int   g_glassDumpBound = -1;

void sh1_glass_cutscene_hold(int overlay) {
    g_glassCsHold = 1;
    g_glassCsHoldOverlay = overlay;
}

void sh1_glass_cutscene_break(int overlay, int breakIdx) {
    g_glassCsPendingOverlay = overlay;
    g_glassCsPendingBreak = breakIdx;
}

/* W215 (glassvis): THE RE-ARM CLEAR — the walk's boundary. The
 * PENDING row + the dump binding are session-walk state: a row fired
 * at the very last tick of a previous walk (never consumed — the
 * family disabled, the cross-family no-op) must NOT leak into the next
 * walk's first sync (one phantom break), and the headless dump instance
 * re-binds at the next armed walk. The HOLD itself NEVER clears
 * in-process (the E2E-measured CAFE law — the W215 gate's D3 leg): the
 * engine fires sharedFunc_800CCB8C_0_s01 from the CAFE2 driver's cases
 * ONLY, and CAFE's own driver (MapEvent_CafeCutscene,
 * map0_s01_events.c:140, loads FILE_ANIM_CAFE_DMS :174) never calls
 * it — a stand-in firing DURING a walk (any walk: the window is only
 * broken by the Air Screamer cutscene) is the engine violation. The
 * hold's own lifetime law is the engine's permanent flag: the boot
 * glass_init block arms it at ANY armed cutscene in a glass room
 * (sh1_main.c — the fire family's W179 discipline), live_cutscene_arm
 * re-asserts it at every runtime arm, and it survives every attach
 * (the engine's EventFlag_46/47 stay set: the windows stay broken for
 * the save — a disarm + scrub re-fire is the W117 preview's own class,
 * not the engine's). The no-cutscene plain render never arms it (the
 * fresh process boots the static clear) — the stand-in's documented
 * home. */
void sh1_glass_cutscene_reset(void) {
    g_glassCsPendingBreak = -1;
    g_glassCsPendingOverlay = -1;
    g_glassDumpBound = -1;
}

static int glass_event_tick(const Glass *G) {
    /* W117: the overlay's own break-event clock — MAP7_S01 the Nowhere
     * window (func_800D8FF8 step 6, 253 ticks), MAP0_S01 the cafe
     * (MapEvent_AirScreamerIntroCutscene step 15, 227 ticks); the
     * derivation is the banner's verbatim arithmetic (W185: both
     * re-derived — the cafe's Q12(26.0f) head start, the Nowhere
     * window's 44-frame beat cycles on the dt=136 grid). */
    return G->overlay == 1 ? GLASS_BREAK_EVENT_TICK_MAP7_S01
                           : GLASS_BREAK_EVENT_TICK_MAP0_S01;
}

static void glass_reset(Glass *G) {
    memset(G->p, 0, sizeof(G->p));
    G->activeCount = 0;
    G->emX = G->emZ = G->emSize = 0;
    G->rngSeed     = g_glassSeed;
    G->ticksDone   = 0;
    G->lastTickT   = 0;
    G->breaksDone  = 0;
    /* W117 (the event-tick law): the DEFAULT (g_glassBreakT == 0.0, the
     * CLI's documented default) fires the break(s) at the room's own
     * EVENT clock (glass_event_tick — the game's own timing of the break
     * inside its map event), NOT at tick 0; a positive --glass-break T
     * pins the explicit debug tick as before (the W82 test-render
     * switch). 0 therefore means "the event's own tick". */
    G->breakTick   = g_glassBreakT > 0.0
                         ? (int)floor(g_glassBreakT * 30.0 + 1e-9)
                         : glass_event_tick(G);
    if (G->breakTick < 0) G->breakTick = 0;
    /* W215 (the coexistence law): the armed walk's glassBreak rows own
     * the break — the stand-in heuristic stands down (the header's
     * double-fire resolution; AFTER the clamp above, which would else
     * undo a -1) */
    if (g_glassCsHold && g_glassCsHoldOverlay == G->overlay)
        G->breakTick = -1;
    G->liveCount   = 0;
    G->dt = 0;
    G->gravity = 0;
    /* the verbatim break calls; the debug origin shift moves the pane (and
     * its normal point) so a room without the cafe chunk can stage it     */
    G->nBreaks = G->overlay == 1 ? 1 : 2;
    const GlassBreakCfg *src = G->overlay == 1 ? kGlassBreakMap7S01 : kGlassBreakMap0S01;
    for (int b = 0; b < G->nBreaks; b++) G->cfg[b] = src[b];
    if (g_glassAtSet) {
        /* glTF (X, Y, Z) -> the decomp frame (x, -y, -z); the shift is the
         * debug origin minus the verbatim break-1 origin                      */
        int32_t tx = (int32_t)(g_glassAt[0] * 4096.0f) - src[0].ox;
        int32_t ty = (int32_t)(-g_glassAt[1] * 4096.0f) - src[0].oy;
        int32_t tz = (int32_t)(-g_glassAt[2] * 4096.0f) - src[0].oz;
        for (int b = 0; b < G->nBreaks; b++) {
            G->cfg[b].ox += tx; G->cfg[b].oy += ty; G->cfg[b].oz += tz;
            G->cfg[b].nx += tx; G->cfg[b].ny += ty; G->cfg[b].nz += tz;
        }
    }
}

static void glass_init(Glass *G, int overlay) {
    memset(G, 0, sizeof(*G));
    G->overlay = overlay;
    G->count   = overlay == 1 ? GLASS_COUNT_MAP7_S01 : GLASS_COUNT_MAP0_S01;
    G->enabled = 1;
    glass_reset(G);
}

/* W215 (glassvis): the walk's pending rows, consumed at the sync head —
 * the engine's own driver-then-family order (the fire's
 * fire_cutscene_consume discipline verbatim). The hold stands the
 * stand-in heuristic down on ANY already-armed instance too (the boot
 * inits the family BEFORE the walk arms the hold — sh1_main.c's
 * glass_init precedes the first walk tick — so the first sync head is
 * the earliest the stand-down can land; it is still long before tick
 * 227/253, the stand-in's own event clock, and the walk precedes the
 * sync in every per-tick order). */
static void glass_cutscene_consume(Glass *G) {
    if (g_glassCsHold && g_glassCsHoldOverlay == G->overlay &&
        G->breakTick >= 0) {
        G->breakTick = -1;     /* the coexistence law: the walk owns it */
    }
    if (g_glassCsPendingBreak >= 0) {
        /* the row's OWN overlay binding must match the booted family
         * (the fire's cross-family no-op law: a glass row for another
         * room's overlay is never this driver's pane) */
        if (g_glassCsPendingOverlay == G->overlay &&
            g_glassCsPendingBreak < G->nBreaks) {
            glass_break(G, &G->cfg[g_glassCsPendingBreak]);
            G->breaksDone++;
            LOG_DBG("[glass] the walk's glassBreak row fired — break %d of "
                    "overlay %d (the driver's own case body; the module's "
                    "verbatim table)\n", g_glassCsPendingBreak,
                    g_glassCsPendingOverlay);
        }
        g_glassCsPendingBreak = -1;   /* consumed either way */
    }
}

static void glass_sync_live(Glass *G, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < G->ticksDone || t < G->lastTickT - 1e-9) {
        glass_reset(G);                   /* backward jump: re-simulate (the event re-fires) */
    }
    glass_cutscene_consume(G);           /* W215: the walk's pending rows */
    while (G->ticksDone < target) {
        glass_tick(G, GLASS_TS30, GLASS_GRAVITY30);
        G->ticksDone++;
    }
    G->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 */
static void glass_sync_live_stall(Glass *G, double t) {
    glass_cutscene_consume(G);           /* W215: the walk's pending rows */
    glass_tick(G, GLASS_TS30_STALL, GLASS_GRAVITY_STALL);
    G->ticksDone += 2;
    G->lastTickT  = t;
}

/* W215 (glassvis): THE DUMP PATH'S GLASS TICK — one family tick per
 * walk tick (the W178 C.2 gap: the dump path never ticked the family —
 * no fire/smoke/blood twin exists; this is the family's FIRST dump
 * tick, built on the dump path's own per-iteration convention — the
 * W181 border/fade law "ONE tick each, the engine's own per-iteration
 * cadence, at this tick's dt"). Binds to the armed hold's overlay (the
 * rows' own overlay — the binding the rows themselves assert; nothing
 * ticks when no walk rows are armed), consumes the walk's pending
 * break rows at the head (the engine's driver-then-family order), then
 * advances the module one 30 Hz family tick — the 273 rung (the
 * 4-vblank V_BLANKS_MAX frame) takes the family's own stall form
 * VERBATIM (glass_sync_live_stall: ONE update with dt 273 / gravity
 * 2675, ticksDone += 2); every other rung the 30 Hz form (dt 136 /
 * gravity 1337, +1) — the same binary coalescing the live path's t*30
 * grid makes (the 68/204 rungs' fractional vblank counts are not
 * modeled: a headless, renderless approximation whose only observable
 * is the break-event fires themselves). */
void sh1_glass_cutscene_dump_tick(int stall) {
    if (g_glassCsHoldOverlay >= 0 &&
        g_glassDumpBound != g_glassCsHoldOverlay) {
        glass_init(&g_glassDump, g_glassCsHoldOverlay);
        g_glassDumpBound = g_glassCsHoldOverlay;
    }
    if (g_glassDumpBound < 0) return;   /* no armed glass rows — nothing */
    glass_cutscene_consume(&g_glassDump);
    if (stall) {
        glass_tick(&g_glassDump, GLASS_TS30_STALL, GLASS_GRAVITY_STALL);
        g_glassDump.ticksDone += 2;   /* glass_sync_live_stall's law */
    } else {
        glass_tick(&g_glassDump, GLASS_TS30, GLASS_GRAVITY30);
        g_glassDump.ticksDone++;
    }
}
