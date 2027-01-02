/* ==================================================================== */
/* SMOKE — the map particle family of src/maps/common/particles/smoke.c   */
/* (MAP1_S01 + MAP6_S04), ported 1:1 from the decomp (read in full).       */
/*                                                                      */
/* Engine truth (silent-hill-decomp):                                    */
/*   binding    map1_s01.c:19 / map6_s04_2.c:27 #include the family      */
/*              source into both overlays (the MAP1_S01 / MAP6_S04        */
/*              defines pick the buffer size: map1_s01.h:18 /             */
/*              map6_s04.h:32 MAP_PARTICLE_COUNT_MAX 300). The map        */
/*              headers bind field_7C = &sharedData_800DEE50_1_s01 (the   */
/*              s_MapOverlayHdr_7C config, map.h:321-339), func_80 =       */
/*              sharedFunc_800CBA38_1_s01 (type 13) and func_84 =         */
/*              sharedFunc_800CBB30_1_s01 (type 14) — map1_s01/header.c:  */
/*              75-77, map6_s04/header.c:76-78. Their field_16 = 2 /       */
/*              field_17 = 0 are the WorldEnv preset index and the weather */
/*              recipe (field_16: effects.c:234-267 case 2 :247-256;       */
/*              field_17: load_screen.c:36 → particle.c:3733               */
/*              Particle_EnvironmentSet), NOT effect-texture flags;        */
/*              Map_EffectTexturesLoad has NO row for either map           */
/*              (env_effects.c:123-169) — nothing is reloaded at map load. */
/*   config     sharedData_800DEE50_1_s01, written by the cutscenes:      */
/*                MAP1_S01 (the chemical poured on the hand statue — the  */
/*                  fumes), map1_s01.c:238-252: field_0 = 0 (a DISC spawn  */
/*                  of radius field_A), field_4 = 0x96 (150 particles),   */
/*                  field_A = 0x2E1, field_6 = Q12(-1.5f) (the column    */
/*                  top), field_8 = Q12(-1.0f) (the bottom), field_C =   */
/*                  Q12(-0.4f) (the rise speed), field_E = 0x51 (the      */
/*                  dissipate rate), field_1 = 0x20 (the base size),      */
/*                  field_2 = 0, the origin field_14/18 = Q12(-59.2f) /   */
/*                  Q12(99.5f), field_1C = Q12(3.0f) (the pre-delay),     */
/*                  field_12 = 0 (the OT depth bias); then               */
/*                  sharedFunc_800CB7F4_1_s01() starts the emitter. The  */
/*                  cutscene kills every 13/14 slot 6 s later (:265-272). */
/*                MAP6_S04 (the parasite-cutscene smoke), map6_s04_2.c:   */
/*                  3996-4046: the emitter FOLLOWS an NPC bone (field_14 = */
/*                  bone.vx * 16, field_18 = bone.vz * 16, field_8 = the  */
/*                  bone's y * 16, field_6 = field_8 - Q12(0.2f), refreshed */
/*                  per call); stage 0 (arg0 == 0): field_0 = 1 (a SQUARE  */
/*                  spawn), field_2 = 0, field_4 = 0x1C (28), field_A =   */
/*                  0x266, field_1 = 0x1C, field_C = -0x199, field_E =     */
/*                  0x51, field_1C = 0x8000, field_12 = -0x80, then the    */
/*                  start; stage 1 (arg0 == 1) shrinks the puffs (field_A  */
/*                  = 0x11E, field_1 = 0x10, field_12 = 0); stage 3 (arg0  */
/*                  == 3) clears D_800C4414 bit 1 and kills every 13/14. */
/*   start      sharedFunc_800CB7F4_1_s01 (smoke.c:19-44): the first     */
/*              field_4 free slots become type 13 with the seeded age    */
/*              ((TO_FIXED(field_6 - field_8, 12) / field_C) * count) /  */
/*              field_4 (count = the REMAINING count, so the column is   */
/*              already developed at frame 0), field_10 = 0 and           */
/*              D_800C4414 |= 1 << 1.                                     */
/*   per frame  func_8005E89C (env_effects.c:476-489): while D_800C4414  */
/*              bit 1 is set, field_1C counts down to 0 (MAX(.., 0)) and */
/*              THEN field_10 += Q12_MULT_PRECISE(dt, field_E), clamped  */
/*              to Q12(0.25f) — the "dissipate angle"; then the slot loop */
/*              dispatches 13 -> func_80 and 14 -> func_84 (:611-617),   */
/*              at the 30 Hz logic rate (g_DeltaTime = 136; the stall    */
/*              frame 273).                                               */
/*   rise (13)  sharedFunc_800CBA38_1_s01 (smoke.c:75-86): age += dt *  */
/*              (Rand(0, Q12_ANGLE(144)) + Q12_ANGLE(288)) (an invisible  */
/*              warm-up); past Q12_DIV(field_6 - field_8, field_C) the    */
/*              particle (re)spawns — which makes it type 14 when         */
/*              field_2 == 0 (sharedFunc_800CB8A0_1_s01 :52-55).          */
/*   spawn      sharedFunc_800CB8A0_1_s01 (smoke.c:46-73): the DISC form  */
/*              (field_0 == 0): rngX = Rand16 % field_A, angleZ =          */
/*              Rand(0, 4095), vx = rngX * Cos(angleZ) >> 12, vz = rngX *  */
/*              Sin(angleZ) >> 12; the SQUARE form: Rand16 % (field_A*2) - */
/*              field_A per axis; vy = field_8 (the column bottom), the   */
/*              sprite field_B = Rand16 % 3, the age = 0. THREE RNG draws */
/*              per spawn, in that order.                                 */
/*   draw (14)  sharedFunc_800CBB30_1_s01 (smoke.c:88-217) — the fused   */
/*              advance + draw:                                           */
/*                the color first (:111-126): bright = 0x40 - (age >> 6) */
/*                (the PRE-advance age), a = Q12_MULT_PRECISE(bright,     */
/*                (0x400 - MIN(field_10 * 2, 0x400)) * 4) or 0 — the puff */
/*                dims with age and with the dissipate angle; RGB (a,a,a), */
/*                NO light query (the smoke is not flashlight-lit);       */
/*                the advance (:128-153): vy += dt * field_C (an s16      */
/*                store — the rise), the radial drift: temp_s1 = Q12_MULT */
/*                _PRECISE(sqrt((vx>>6)^2 + (vz>>6)^2) << 10, field_A),   */
/*                the roll (Rand16 % temp_s1) - (temp_s1 >> 2) (ONE RNG  */
/*                draw per particle per frame), the step Q12_MULT_PRECISE */
/*                (dt, roll) >> 1 along ratan2(vx, vz), age += MAX(step, */
/*                0), THEN age += CLAMP_LOW(TO_FIXED(Q12_MULT_PRECISE(dt, */
/*                field_C), 12) / (Q12_MULT(Cos(field_10), field_6) -    */
/*                field_8), 0) — the column-traverse rate;              */
/*                the death (:155-167): age > Q12(1.0f) || field_10 ==   */
/*                Q12(0.25f) -> field_1C == 0 && Cos(field_10) < Rand(0,  */
/*                Q12_ANGLE(360) - 1) kills the slot (the only other RNG */
/*                draw) else the respawn; no draw that frame;            */
/*                the projection of (vx + field_14, vy, vz + field_18)   */
/*                (Q12 -> Q8, minus the player's integer-metre position)  */
/*                with the culls SZ <= 0 / SZ>>3 >= ORDERING_TABLE_SIZE / */
/*                |sx| > 200 / |sy| > 160 (:169-187);                    */
/*                the size field_1 * SCREEN_GEOM_DIST / SZ, grown in over */
/*                the first 0x200 of age (:189-195); the 2a x 2a square  */
/*                (a 1x1 at a == 0 — :197-210); the OT bucket            */
/*                (SZ - field_12) >> 3 (:212-213).                        */
/*                the prim (:111-114): u 224..255, v 160 + 32*field_B ..  */
/*                +31 (the THREE 32x32 puffs), clut 0x0113 (VRAM (304,    */
/*                4)), tpage 0x002B (texture page 11 = VRAM x 704, ABR-1  */
/*                = B + F, 4bpp — the W87-c correction).                 */
/*   RNG        the GLOBAL kernel RNG (main/rng.c LCG) — the same fixed  */
/*              seed stand-in as the fire/glass/snow (--smoke-seed). The  */
/*              slot loop order (buffer index) fixes the stream.          */
/*   sheet      BLD.TIM — the engine's COMMON effect sheet, loaded ONCE  */
/*              at the Konami logo boot into D_800A9084 (b_konami.c:43 -> */
/*              Map_EffectTexturesLoad(NO_VALUE), env_effects.c:125-128): */
/*              VRAM (704, 0) tpage 11 4bpp 256x256, the 16-row CLUT     */
/*              block at (304..319, 0..15) (data.c:112 + fs_queue.c:648-  */
/*              672 — OpenTIM/ReadTIM + the tPage/CLUT relocation). The smoke reads texels (224..255, 160..255) of that */
/*              page (VRAM x 928..959) with CLUT row 4. There is NO       */
/*              smoke-specific TIM in the file table (the brief's        */
/*              "SMOKE.TIM" does not exist — the CDN TIM dir mirrors the  */
/*              table). The compiled-in sheet is the VERBATIM BLD.TIM    */
/*              region (smoke_tim_data.h, tools/extract_smoke_tim.py); a  */
/*              SH1X.smokeTex EXTRAs block overrides it at load (the      */
/*              fireTex contract).                                        */
/*   event      the emitter is CUTSCENE-driven (the PoC has no cutscene   */
/*              scripting): an enabled family runs the verbatim start at  */
/*              boot (the developed column of frame 0) and keeps the     */
/*              engine's own life cycle (the 3 s / 8 s pre-delay, the    */
/*              dissipate ramp, the per-particle kill roll) — EXCEPT    */
/*              the engine's +6 s cutscene kill (map1_s01.c:256, 265-272: */
/*              the cutscene clears every 13/14 slot 6 s after the      */
/*              start), which no unscripted PoC run ever fires: the     */
/*              column instead runs to the ramp's natural self-destruct  */
/*              (91 + 512 = 603 ticks = 20.1 s at 30 Hz).    */
/*              The MAP6_S04 */
/*              emitter tracks an NPC bone the PoC does not animate: the  */
/*              origin is the --smoke-at stand-in (default: the MAP1_S01  */
/*              verbatim origin — no constant exists for MAP6_S04).      */
/*   divide     the family's TWO MIPS divide-by-zero sites — undefined   */
/*              on the hardware (no trap), both guarded here with the    */
/*              documented consequence:                                  */
/*              (a) the drift roll `Rand16 % temp_s1` (smoke.c:136):    */
/*              temp_s1 == 0 iff (vx>>6)==0 && (vz>>6)==0 — the           */
/*              arithmetic shift makes that the NON-NEGATIVE band        */
/*              vx in [0,63] && vz in [0,63], NOT the single axis point  */
/*              vx = vz = 0: enumerating the spawn grid with the real    */
/*              LUT, 77,218 of 3,018,752 MAP1_S01 DISC spawns land in    */
/*              the band (2.558% — NOT 1-in-field_A = 0.136%) and         */
/*              (64/1228)^2 = 0.27% of MAP6_S04 SQUARE spawns; once in  */
/*              the band a particle's drift step is identically 0 every  */
/*              frame, so it never leaves (it dies by the age ramp and  */
/*              respawns). The guard fires INSTEAD of the engine's       */
/*              unpredictable divide — and ALSO skips the engine's     */
/*              Rng_Rand16() draw (the ternary short-circuits), which    */
/*              the hardware would consume before dividing; matching    */
/*              the stream there is impossible (the divide result is    */
/*              UNPREDICTABLE), so the zero-roll + skipped-draw stand-  */
/*              in is the documented choice.                             */
/*              (b) the column-traverse rate (smoke.c:150-153): the      */
/*              denominator Q12_MULT(Math_Cos(field_10), field_6) -     */
/*              field_8 can hit EXACTLY 0. MAP1_S01 (field_6 =          */
/*              Q12(-1.5) = -6144, field_8 = Q12(-1.0) = -4096):         */
/*              denom == 0 needs an integer cos in (2730, 2730.667] —   */
/*              none exists (verified over all 4096 LUT entries) —      */
/*              UNREACHABLE. The PoC's MAP6_S04 --smoke-at stand-in      */
/*              (field_8 = -4096, field_6 = field_8 - Q12(0.2) = -4915): */
/*              Math_Cos(382) = 3413 -> (3413*-4915)>>12 = -4096        */
/*              exactly -> denom == 0 at field_10 = 382 (on the 136-tick */
/*              +2 grid, i.e. once per dissipate ramp, ~191 ticks after  */
/*              the 241-tick 0x8000 pre-delay). The engine divides       */
/*              unconditionally (UNPREDICTABLE); guarded to rate 0     */
/*              here — one defined no-op tick per ramp in the stand-in   */
/*              mode only.                                               */
/*                                                                      */
/* PoC architecture (the fire family's split): the TICK (30 Hz) runs the */
/* dissipate timer, the per-slot advance (every RNG draw in the engine's  */
/* slot order) and records each drawable's draw-frame inputs (the         */
/* brightness age is the PRE-advance age the engine reads at the top of  */
/* the fused draw; the size age and the position are post-advance); the  */
/* RENDER (sh1_water.c pass 2) projects, sizes, culls and emits the quad */
/* into the fire blit (sh1_render.c fire_blit_quad, sheet 3 = the BLD     */
/* region, ABR-1). The engine projects from the PLAYER's integer-metre    */
/* position (func_8005E89C posX/Y/Z + Vw_WorldScreenMatrixAtPositionGet); */
/* the PoC projects from the real camera like every other particle       */
/* family (the fire's documented deviation).                              */
/* ==================================================================== */

#define SMOKE_COUNT_MAX       300  /* MAP_PARTICLE_COUNT_MAX (map1_s01.h:18, map6_s04.h:32) */
#define SMOKE_TS30            136  /* TIMESTEP_30_FPS = g_DeltaTime          */
#define SMOKE_TS30_STALL     273  /* the V_BLANKS_MAX stall dt (fire parity) */
/* W189-C: the H-law is LIVE — field_2C is a per-frame gte_ReadGeomScreen
 * live read (env_effects.c:410, inside the per-frame driver
 * func_8005E89C) — NOT a constant. During the chemical-pour cutscene (the
 * family's only MAP1_S01 display) the type-2 fade shows the letterbox
 * WITHOUT SysFlag_CutsceneActive, so cutscene_border.c:179-182
 * re-projects to SCREEN_GEOM_DIST + Q12_MULT(377 - SCREEN_GEOM_DIST,
 * shade) → SetGeomScreen(376) (vc_main.c:314) from before the emitter
 * starts until the +6 s kill — the shipped scene's puffs run at
 * 376/224 ≈ 1.68x this constant. MAP6_S04 is ALSO not 224 in the
 * shipped scene: the parasite cutscene sets SysFlag_CutsceneActive
 * first (no letterbox override) but map6_s04_2.c:2706 re-projects
 * EVERY frame from the DMS camera (Dms_CameraTargetsGet) while
 * g_Cutscene_Timer > 0 — the smoke window is entirely inside it
 * (stage 6: timer = Q12(59.0f) + func_800E7944(0)) — and AMUSE1.DMS's
 * projDist runs 250-358 (none 224). This 224 constant is the
 * normal-gameplay law (both scenes' cutscene-driven H values are
 * outside the PoC's documented presentation — banner :118-131). */
#define SMOKE_GEOM_SCREEN    224  /* field_2C = SCREEN_GEOM_DIST (screen/data.h:49 — NTSC
                                 * g_GameWork.gsScreenHeight; :47 is the PAL
                                 * SCREEN_HEIGHT=240 branch; the 224 value =
                                 * FRAMEBUFFER_HEIGHT_PROGRESSIVE, :17, via
                                 * draw.c:35)                              */
#define SMOKE_OT_SIZE       2048  /* ORDERING_TABLE_SIZE                     */
#define SMOKE_TYPE_RISE       13  /* field_A: the invisible rise             */
#define SMOKE_TYPE_PUFF       14  /* field_A: the drawn puff                 */
#define SMOKE_SEED_DEFAULT    1u  /* fixed RNG seed (see header)             */

/* the decomp's fixed-point macros, verbatim (fixed_point.h / arithmetic.h) */
#define SMOKE_Q12F(f)          ((int32_t)((float)(f) * 4096.0f))  /* TO_FIXED trunc */
#define SMOKE_Q12_MULT(a, b)   ((int32_t)(uint32_t)(((uint64_t)(uint32_t)(a) * (uint64_t)(uint32_t)(b)) & 0xFFFFFFFFu) >> 12)
#define SMOKE_Q12_MULT_PRECISE(a, b) ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> 12))
/* W87-V1: the << 12 on a possibly-NEGATIVE Q12 numerator is UB in C99
 * (48ee7c9 fixed the decomp's seeded-age site — smoke.c:33, which now
 * uses TO_FIXED itself; the SAME negative difference
 * (field_6 - field_8 = -2048 on the current-corpus SC0102) reaches this
 * macro's single other call site — smoke_rise's respawn gate, the
 * SMOKE_Q12_DIV compare below. MIPS
 * sll wraps two's-complement-defined; the * 4096 form is bit-identical
 * for every in-range value, defined for the negative case.) */
#define SMOKE_Q12_DIV(a, b)    ((((a) * 4096)) / (b))            /* FP_DIVIDE */
#define SMOKE_Q12_TO_Q8(x)     ((x) >> 4)
#define SMOKE_SQUARE(x)        ((x) * (x))
#define SMOKE_MIN(a, b)        (((a) < (b)) ? (a) : (b))
#define SMOKE_MAX(a, b)        (((a) > (b)) ? (a) : (b))
#define SMOKE_CLAMP_LOW(x, lo) (((x) < (lo)) ? (lo) : (x))
#define SMOKE_Q12_ANGLE_144    1638 /* (q3_12)Q12(0.4f)  */
#define SMOKE_Q12_ANGLE_288    3276 /* (q3_12)Q12(0.8f)  */
#define SMOKE_Q12_ANGLE_360    4096 /* (q3_12)Q12(1.0f)  */

/* s_MapOverlayHdr_7C (map.h:321-339) — the smoke config */
typedef struct {
    uint8_t  field_0;      /* the spawn shape: 0 disc, 1 square           */
    uint8_t  field_1;      /* the base size (the 2a square's a numerator) */
    uint8_t  field_2;      /* 0 -> a risen particle respawns as type 14   */
    int16_t  field_4;      /* the particle count                          */
    int16_t  field_6;      /* the column top y (Q12, Y-DOWN)              */
    int16_t  field_8;      /* the column bottom y (Q12)                   */
    int16_t  field_A;      /* the spawn radius (Q12)                      */
    int16_t  field_C;      /* the rise speed (Q12 per dt)                 */
    int16_t  field_E;      /* the dissipate rate                          */
    int16_t  field_10;     /* the dissipate angle (q3_12, -> Q12(0.25f))  */
    int16_t  field_12;     /* the OT depth bias                           */
    int32_t  field_14;     /* the emitter origin x (Q12)                  */
    int32_t  field_18;     /* the emitter origin z (Q12)                  */
    int32_t  field_1C;     /* the pre-delay timer (Q12 s)                 */
} SmokeCfg;

/* the s_Particle fields smoke.c touches (map.h:181-257), the PoC split */
typedef struct {
    int32_t  vx, vz;        /* field_0.vx_0 / field_4.vz_4 (q19_12, s32)     */
    int16_t  vy;            /* vy_8 (q3_12, s16 store)                      */
    uint8_t  type;          /* field_A: 0 free, 13 rise, 14 puff            */
    uint8_t  sprite;        /* field_B: the puff sprite 0..2                */
    int32_t  age;           /* field_C.field_0 (s32)                        */
    /* ---- the PoC split of the fused advance+draw (see the header) ---- */
    uint8_t  draw;          /* emit the quad this frame                     */
    int32_t  preAge;        /* the PRE-advance age (the brightness input)   */
} SmokePart;

typedef struct {
    SmokePart p[SMOKE_COUNT_MAX];
    SmokeCfg  cfg;
    int       count;         /* particleBufferSize (300)                    */
    int       flags2;        /* D_800C4414 bit 1 (the family's run gate)    */
    uint32_t  rngSeed;       /* g_RngSeed                                   */
    int       enabled;       /* user toggle                                */
    int       overlay;       /* 0 MAP1_S01, 1 MAP6_S04                     */
    int       stage;         /* MAP6_S04's cutscene stage (0 / 1 / 3)       */
    int       ticksDone;     /* 30 Hz ticks simulated so far                */
    double    lastTickT;
    int       liveCount;     /* diagnostic: live (13 / 14) particles        */
    int       puffCount;     /* diagnostic: drawn (14) particles            */
} Smoke;

/* ---- RNG: main/rng.c 1:1 (the fire's stream discipline) --------------- */
static uint32_t smoke_rng(Smoke *S) {
    S->rngSeed = S->rngSeed * 1664525u + 1013904223u;
    return S->rngSeed;
}
static int smoke_rand16(Smoke *S) {             /* Rng_Rand16 = Rand32 >> 17 */
    return (int)(smoke_rng(S) >> 17);
}
/* Rng_GenerateUInt/Int(rand, low, high) (rng.h:62-73); guarded like the fire */
static int smoke_gen(Smoke *S, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)smoke_rand16(S) % (uint32_t)n) + lo;
}

/* the s16 store of a Q12 field (the engine's C assignment) */
static inline int16_t smoke_s16(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu); }

/* the libgte primitives the decomp links (the glass twins; ratan2 is
 * defined later in this TU — r2_ratan2, sh1_playback_selfview.c) */
static int32_t r2_ratan2(int32_t y, int32_t x);

static uint32_t smoke_sqrt0(uint32_t a) {      /* SquareRoot0: floor(sqrt(a)) */
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}

/* ---- sharedFunc_800CB8A0_1_s01(idx) — the (re)spawn, 1:1 (smoke.c:46-73) */
static void smoke_respawn(Smoke *S, int idx) {
    SmokePart *p = &S->p[idx];
    const SmokeCfg *c = &S->cfg;

    if (c->field_2 == 0) {
        p->type = SMOKE_TYPE_PUFF;
    }

    if (c->field_0 == 0) {
        int16_t rngX    = (int16_t)(smoke_rand16(S) % c->field_A);
        int32_t angleZ  = smoke_gen(S, 0, 4095);
        p->vx = ((int32_t)rngX * sh_cos_q12(angleZ)) >> 12;
        p->vz = ((int32_t)rngX * sh_sin_q12(angleZ)) >> 12;
    } else {
        p->vx = (smoke_rand16(S) % (c->field_A * 2)) - c->field_A;
        p->vz = (smoke_rand16(S) % (c->field_A * 2)) - c->field_A;
    }

    p->vy     = c->field_8;
    p->sprite = (uint8_t)(smoke_rand16(S) % 3);
    p->age    = 0;
    p->draw   = 0;
}

/* ---- sharedFunc_800CB7F4_1_s01 — the emitter start, 1:1 (smoke.c:19-44) */
static void smoke_start(Smoke *S) {
    int32_t count = S->cfg.field_4;
    for (int i = 0; i < SMOKE_COUNT_MAX; i++) {
        SmokePart *p = &S->p[i];
        if (p->type != 0) continue;

        p->type = SMOKE_TYPE_RISE;
        /* ((TO_FIXED(field_6 - field_8, 12) / field_C) * count) / field_4 —
         * the seeded age, count = the REMAINING count. (W87-D: the << 12
         * on the possibly-NEGATIVE Q12 difference is UB in C99 — replaced
         * by * 4096, bit-identical for every in-range value incl. the
         * two's-complement wrap the engine's own sll performs.) */
        p->age  = (((int32_t)(S->cfg.field_6 - S->cfg.field_8) * 4096) / (int32_t)S->cfg.field_C)
                  * count / (int32_t)S->cfg.field_4;
        p->draw = 0;

        count--;
        if (count == 0) {
            break;
        }
    }

    S->cfg.field_10 = 0;
    S->flags2 = 1;                               /* D_800C4414 |= 1 << 1 */
}

/* ---- func_8005E89C's D_800C4414 & (1 << 1) branch (env_effects.c:476-489) */
static void smoke_frame_begin(Smoke *S, int32_t dt) {
    if (!S->flags2) return;
    if (S->cfg.field_1C > 0) {
        S->cfg.field_1C -= dt;
        S->cfg.field_1C  = SMOKE_MAX(S->cfg.field_1C, 0);
    } else {
        S->cfg.field_10 = smoke_s16(SMOKE_MIN(SMOKE_Q12_MULT_PRECISE(dt, S->cfg.field_E) + S->cfg.field_10,
                                               SMOKE_Q12F(0.25f)));
    }
}

/* ---- sharedFunc_800CBA38_1_s01 — type 13, the rise (smoke.c:75-86) ---- */
static void smoke_rise(Smoke *S, int idx, int32_t dt) {
    SmokePart *p = &S->p[idx];
    p->age += SMOKE_Q12_MULT_PRECISE(dt, (smoke_rand16(S) % SMOKE_Q12_ANGLE_144) + SMOKE_Q12_ANGLE_288);

    if (SMOKE_Q12_DIV((int32_t)S->cfg.field_6 - S->cfg.field_8, S->cfg.field_C) < p->age) {
        smoke_respawn(S, idx);                   /* -> type 14 (field_2 == 0) */
        return;
    }
}

/* ---- sharedFunc_800CBB30_1_s01, type 14 — the ADVANCE half, 1:1 -------
 * (smoke.c:116-167). The projection/size/OT half (:169-214) runs in the
 * renderer on the recorded post-advance state. */
static void smoke_puff_advance(Smoke *S, int idx, int32_t dt) {
    SmokePart *p = &S->p[idx];
    const SmokeCfg *c = &S->cfg;

    /* the brightness input (:116): the PRE-advance age */
    p->preAge = p->age;

    /* the rise (:131) — an s16 store */
    p->vy = smoke_s16((int32_t)p->vy + SMOKE_Q12_MULT_PRECISE(dt, c->field_C));

    /* the radial drift (:128-143) */
    int32_t tv2 = p->vx >> 6;
    int32_t tv3 = p->vz >> 6;
    int32_t tv4 = (int32_t)smoke_sqrt0((uint32_t)(SMOKE_SQUARE(tv2) + SMOKE_SQUARE(tv3))) << 10;
    int32_t ts1 = SMOKE_Q12_MULT_PRECISE(tv4, c->field_A);
    /* (Rng_Rand16() % ts1) - (ts1 >> 2): the ONE per-frame draw; ts1 == 0
     * (the (vx>>6)==0 && (vz>>6)==0 band — the header's `divide` (a)) is
     * the MIPS divide-by-zero — guarded, which ALSO skips this RNG draw
     * (the engine consumes Rng_Rand16() unconditionally before its
     * unpredictable divide; the header documents the impossible
     * stream-match there) */
    int32_t tv1_3 = ts1 > 0 ? (int32_t)((uint32_t)smoke_rand16(S) % (uint32_t)ts1) - (ts1 >> 2) : 0;
    ts1 = SMOKE_Q12_MULT_PRECISE(dt, tv1_3) >> 1;
    int32_t heading = r2_ratan2(p->vx, p->vz);
    p->vx += SMOKE_Q12_MULT(ts1, sh_cos_q12(heading));
    p->vz += SMOKE_Q12_MULT(ts1, sh_sin_q12(heading));
    p->age += SMOKE_MAX(ts1, 0);

    /* the column-traverse rate (:150-153) — the numerator can be negative
     * (a back-dissipate dt·field_C on the current-corpus SC0102); MIPS sll
     * wraps defined-ly, the * 4096 form is bit-identical and defined (the
     * 48ee7c9 / W87-V1 macro discipline). The denom != 0 guard has NO
     * engine counterpart — the decomp divides unconditionally; denom == 0
     * is unreachable on the MAP1_S01 config but IS hit once per dissipate
     * ramp by this PoC's MAP6_S04 --smoke-at stand-in (field_10 == 382:
     * Math_Cos(382)=3413, (3413*-4915)>>12 == -4096 == field_8 — the
     * header's `divide` (b)); the engine's own result there is
     * UNPREDICTABLE (MIPS div-by-zero, no trap); guarded to rate 0. */
    int32_t denom = SMOKE_Q12_MULT(sh_cos_q12(c->field_10), c->field_6) - (int32_t)c->field_8;
    int32_t rate  = denom != 0 ? (SMOKE_Q12_MULT_PRECISE(dt, c->field_C) * 4096) / denom : 0;
    p->age += SMOKE_CLAMP_LOW(rate, 0);

    /* the death / respawn (:155-167) — no draw either way */
    if (p->age > SMOKE_Q12F(1.0f) || c->field_10 == SMOKE_Q12F(0.25f)) {
        if (c->field_1C == 0 &&
            sh_cos_q12(c->field_10) < smoke_gen(S, 0, SMOKE_Q12_ANGLE_360 - 1)) {
            p->type = 0;
        } else {
            smoke_respawn(S, idx);
        }
        return;
    }
    p->draw = 1;
}

/* one 30 Hz engine frame: the dissipate timer, then the per-slot dispatch
 * (func_8005E89C's loop order, buffer index 0..count-1) */
static void smoke_tick(Smoke *S, int32_t dt) {
    smoke_frame_begin(S, dt);
    int live = 0, puffs = 0;
    for (int i = 0; i < S->count; i++) {
        SmokePart *p = &S->p[i];
        p->draw = 0;
        switch (p->type) {
            case SMOKE_TYPE_RISE: smoke_rise(S, i, dt); break;
            case SMOKE_TYPE_PUFF: smoke_puff_advance(S, i, dt); break;
            default: break;                  /* 0 free: nothing */
        }
        if (p->type != 0) live++;
        if (p->type == SMOKE_TYPE_PUFF) puffs++;
    }
    S->liveCount = live;
    S->puffCount = puffs;
}

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ----------- */
static unsigned g_smokeSeed = SMOKE_SEED_DEFAULT;
static int     g_smokeAtSet = 0;        /* --smoke-at X,Y,Z (glTF metres, debug) */
static float   g_smokeAt[3];
/* W197 (vfxwire): THE CUTSCENE SMOKE LAW's module state (the fire's own
 * W179 carrier discipline). g_smokeCsHold: a cutscene is armed in the
 * smoke-lit cutscene room (the overlay-1 MAP6_S04 binding) — smoke_reset
 * parks the family FREE (the engine's all-zero buffer under a clear
 * D_800C4414 bit 1; the room itself never lights the family — the ONE
 * map6_s04 sharedFunc_800CB7F4_1_s01 call is func_800E7944's stage-0
 * block, map6_s04_2.c:4044). g_smokeCsPending*: the walk's smokeStage
 * row (func_800E7944's own stage + the re-anchored emitter origin, the
 * walk's DMS-track stand-in for the engine's bone probe). The requests
 * are consumed at the head of the smoke sync — AFTER the backward-jump
 * reset, BEFORE the tick loop — the engine's own order (the driver case
 * body runs, then the same tick's func_8005E89C advances the family,
 * game_sys_states.c:110-130/:184-185).
 *
 * W234 (amuse1-smoke): THE SAME-TICK STAGE QUEUE. The engine fires
 * SEVERAL func_800E7944 calls in ONE driver tick — the fall-through
 * cases: case 6 (stage 0, the 28-slot START) ends in
 * SysWork_StateStepIncrement and falls INTO case 7 (stage 2, the
 * re-anchor) in the same switch dispatch (map6_s04_2.c:2507-2522:
 * `func_800E7944(0); ... SysWork_StateStepIncrement(0); case 7: ...
 * func_800E7944(2); break;` — one tick, stage 0 THEN stage 2); case 8
 * (stage 1) likewise falls into case 9 (stage 2), :2524-2535; case 10
 * (stage 3) falls into case 11 (no row), :2537-2543. The port's walk
 * fires those rows in the same sh1_dms_sem_walk call (the falls law),
 * so a ONE-SLOT pending carrier lets the later per-tick stage-2 request
 * OVERWRITE the one-shot stage-0 START before the family's sync ever
 * consumes it — the AMUSE1 smoke census bug: every stage row traced,
 * live=0 puffs=0 quads=0 everywhere (the emitter never starts; the
 * stage-2 re-anchor lands on an all-FREE buffer and no-ops). The
 * carrier is now a FIFO QUEUE drained whole at the sync head in fire
 * order — the engine's own same-tick sequence 0->2 / 1->2 preserved
 * exactly. The queue bound = the walk's own smokeStage row cap
 * (SH1_DMS_SEM_SMOKESTAGES = 8, sh1_dms.c:1454-1456 — every row fires
 * at most once per walk call: the one-shots once ever at entry, the
 * per-tick rows once per call for the CURRENT step); a push past the
 * bound is the loud reject (stderr + drop — never a silent loss). */
static int g_smokeCsHold = 0;              /* the armed-session hold */
#define SMOKE_CS_QUEUE 9                    /* 8 usable + the ring's empty-slot spare */
static int g_smokeCsQHead = 0, g_smokeCsQTail = 0;   /* the FIFO ring */
static int g_smokeCsQStage[SMOKE_CS_QUEUE];
static int32_t g_smokeCsQX[SMOKE_CS_QUEUE];
static int32_t g_smokeCsQY[SMOKE_CS_QUEUE];
static int32_t g_smokeCsQZ[SMOKE_CS_QUEUE];
#define SMOKE_CS_QEMPTY (g_smokeCsQHead == g_smokeCsQTail)

/* the verbatim MAP1_S01 config (map1_s01.c:238-250) */
static const SmokeCfg kSmokeCfgMap1S01 = {
    0, 0x20, 0, 0x96, (int16_t)SMOKE_Q12F(-1.5f), (int16_t)SMOKE_Q12F(-1.0f), 0x2E1,
    (int16_t)SMOKE_Q12F(-0.4f), 0x51, 0, 0, SMOKE_Q12F(-59.2f), SMOKE_Q12F(99.5f), SMOKE_Q12F(3.0f),
};
/* the verbatim MAP6_S04 stage-0 config (map6_s04_2.c:4034-4042); the bone-
 * driven field_6/8/14/18 are the --smoke-at stand-in (see the header) */
static const SmokeCfg kSmokeCfgMap6S04 = {
    1, 0x1C, 0, 0x1C, 0, 0, 0x266, -0x199, 0x51, 0, -0x80, 0, 0, 0x8000,
};

static void smoke_reset(Smoke *S) {
    memset(S->p, 0, sizeof(S->p));
    S->cfg      = S->overlay == 1 ? kSmokeCfgMap6S04 : kSmokeCfgMap1S01;
    S->flags2   = 0;
    S->rngSeed  = g_smokeSeed;
    S->ticksDone = 0;
    S->lastTickT = 0;
    S->stage    = 0;
    S->liveCount = 0;
    S->puffCount = 0;
    /* the emitter origin (Q12, decomp frame x, y-DOWN, z). MAP1_S01: the
     * verbatim (-59.2, -1.0, 99.5). MAP6_S04: the NPC bone the PoC does not
     * animate — field_14/18 = the --smoke-at point, field_8 = its y, field_6
     * = field_8 - Q12(0.2f) (map6_s04_2.c:4015-4028), defaulting to the
     * MAP1_S01 origin. --smoke-at overrides either (glTF -> decomp frame). */
    if (S->overlay == 1) {
        S->cfg.field_14 = kSmokeCfgMap1S01.field_14;
        S->cfg.field_18 = kSmokeCfgMap1S01.field_18;
        S->cfg.field_8  = (int16_t)kSmokeCfgMap1S01.field_8;
        S->cfg.field_6  = (int16_t)(S->cfg.field_8 - SMOKE_Q12F(0.2f));
    }
    if (g_smokeAtSet) {
        S->cfg.field_14 = (int32_t)(g_smokeAt[0] * 4096.0f);
        S->cfg.field_18 = (int32_t)(-g_smokeAt[2] * 4096.0f);
        S->cfg.field_8  = (int16_t)(int32_t)(-g_smokeAt[1] * 4096.0f);
        if (S->overlay == 1) S->cfg.field_6 = (int16_t)(S->cfg.field_8 - SMOKE_Q12F(0.2f));
        else                 S->cfg.field_6 = (int16_t)(S->cfg.field_8 + kSmokeCfgMap1S01.field_6 - kSmokeCfgMap1S01.field_8);
    }
    /* the cutscene's emitter start (map1_s01.c:252 / map6_s04_2.c:4044):
     * the developed column exists from frame 0 */
    /* W197 (vfxwire): the armed cutscene's smoke HOLD — the engine's
     * MAP6_S04 room has NO smoke outside the AMUSE1 driver's own lit
     * (the room never sets D_800C4414 bit 1 — the family's ACTIVE flag
     * is set ONLY by sharedFunc_800CB7F4_1_s01, smoke.c:43, whose ONE
     * map6_s04 call site is func_800E7944's own stage-0 block,
     * map6_s04_2.c:4044). While ANY cutscene is armed in this room
     * (AMUSE1/AMUSE2/AMUSE2B/LOOKAR/PARK share the overlay — only
     * AMUSE1 lights it), the boot emitter start is held OFF: every
     * slot stays FREE (the engine's all-zero buffer under a clear
     * bit 1) until the walk's smokeStage row fires the driver's own
     * stage. The plain no-cutscene room render keeps the standing
     * boot column (the documented approximation, the fire family's
     * own W179 law). */
    if (!(g_smokeCsHold && S->overlay == 1))
        smoke_start(S);
}

static void smoke_init(Smoke *S, int overlay) {
    memset(S, 0, sizeof(*S));
    S->overlay = overlay;
    S->count   = SMOKE_COUNT_MAX;
    S->enabled = 1;
    smoke_reset(S);
}

/* MAP6_S04's later cutscene stages (map6_s04_2.c:4047-4065): stage 1 shrinks
 * the puffs and drops the depth bias; stage 3 stops the family and kills
 * every slot. (The PoC boots stage 0 only — the cutscene is not scripted.) */
__attribute__((unused))
static void smoke_stage(Smoke *S, int stage) {
    if (stage == 1) {
        S->cfg.field_A  = 0x11E;
        S->cfg.field_1  = 0x10;
        S->cfg.field_12 = 0;
        S->stage = 1;
    } else if (stage == 3) {
        S->flags2 = 0;                            /* D_800C4414 &= ~(1 << 1) */
        for (int i = 0; i < SMOKE_COUNT_MAX; i++) {
            if (S->p[i].type == SMOKE_TYPE_RISE || S->p[i].type == SMOKE_TYPE_PUFF) {
                S->p[i].type = 0;
            }
        }
        S->stage = 3;
    }
}

/* ---- W197 (vfxwire): THE CUTSCENE SMOKE STAGES (func_800E7944,
 * map6_s04_2.c:3981-4066 — the AMUSE1 parasite-smoke family's driver
 * fn, ported stage-for-stage). The walk fires these through the pending
 * request below (the fire family's own carrier discipline); the consume
 * runs at the smoke sync head.
 *
 * The engine's law, verbatim (:3996-4065):
 *   arg0 != 3 (stages 0/1/2): the RE-ANCHOR first — the follow bone's
 *     world matrix transforms the bone-local SVECTOR offset (0, 0xFFD7,
 *     -21) Q8 [D_800EBB7C == 0, the MSB/Cybil back] or (0, 0xFFF2, 20)
 *     Q8 [!= 0, the ICU/parasite, npcBoneCoordBuffer[0x1F]] to world
 *     Q8, * 16 -> Q12; field_14/18 = the bone x/z; temp_a3 = (the OLD
 *     field_8 - the new bone y) >> 1 and every live 14-slot's vy_8 -=
 *     temp_a3 (the live puffs track HALF the emitter's y motion per
 *     call — the follow smoothing, :4017-4025); field_8 = the bone y,
 *     field_6 = field_8 - Q12(0.2) (:4027-4028). The PoC stand-in: the
 *     walk feeds the DMS track sample of the row's chara + the offset
 *     in world space (no bone pipeline at the walk layer — the blood
 *     family's own documented deviation, sh1_dms.c's sem_blood_pos).
 *   stage 0: the verbatim s_MapOverlayHdr_7C block (:4034-4042 — the
 *     kSmokeCfgMap6S04 table itself; the re-anchored field_14/18/8/6
 *     survive — the engine's block does not touch them) + the 28-slot
 *     seeded start (sharedFunc_800CB7F4_1_s01 :4044 -> smoke_start) +
 *     D_800EBB7C = 0.
 *   stage 1: field_A = 0x11E, field_1 = 0x10, field_12 = 0 (the
 *     shrink) + D_800EBB7C = 1 (the follow switch to the parasite).
 *   stage 2: the re-anchor alone (the case-7/9 timer-advance bodies
 *     re-run it every tick the step holds).
 *   stage 3: D_800C4414 &= ~(1 << 1) (flags2 = 0) + every 13/14 slot
 *     freed (:4056-4064).
 * ------------------------------------------------------------------ */
void sh1_smoke_cutscene_hold(void) {
    g_smokeCsHold = 1;
}

void sh1_smoke_cutscene_stage(int overlay, int stage,
                              int32_t x, int32_t y, int32_t z) {
    (void)overlay;
    /* W234: the SAME-TICK QUEUE push — every fire of one engine frame
     * survives to the consume (the one-slot form let the per-tick
     * stage-2 of the fall-through case OVERWRITE the stage-0 START). */
    if (stage < 0) return;
    const int n = (g_smokeCsQTail - g_smokeCsQHead + SMOKE_CS_QUEUE) %
                  SMOKE_CS_QUEUE;
    if (n == SMOKE_CS_QUEUE - 1) {
        /* the loud reject: > 8 live rows in ONE walk call is impossible
         * under the loader's own row cap (SH1_DMS_SEM_SMOKESTAGES) — say
         * it and drop, never a silent loss */
        fprintf(stderr, "[smoke] cutscene stage queue overflow (stage %d "
                "dropped — more than %d stage rows fired in one walk "
                "call)\n", stage, SMOKE_CS_QUEUE - 1);
        return;
    }
    g_smokeCsQStage[g_smokeCsQTail] = stage;
    g_smokeCsQX[g_smokeCsQTail] = x;
    g_smokeCsQY[g_smokeCsQTail] = y;
    g_smokeCsQZ[g_smokeCsQTail] = z;
    g_smokeCsQTail = (g_smokeCsQTail + 1) % SMOKE_CS_QUEUE;
}

/* one queue entry's engine body — func_800E7944(arg0), verbatim
 * (map6_s04_2.c:3992-4064, the W197 stage-for-stage port) */
static void smoke_cutscene_stage_apply(Smoke *S, int stage,
                                       int32_t x, int32_t y, int32_t z) {
    /* the row's OWN family binding must match the booted overlay (the
     * engine's driver writes ITS OWN room's sharedData table — a smoke
     * family bound to another room's config is never this driver's
     * stage; the honest no-op otherwise, the fire's own law) */
    if (S->overlay != 1) return;
    if (stage != 3) {
        /* the RE-ANCHOR (:3996-4028) — field_14/18 = the origin x/z,
         * the live-puff half-follow, field_8/6 = the origin y */
        S->cfg.field_14 = x;
        S->cfg.field_18 = z;
        {
            const int32_t half = ((int32_t)S->cfg.field_8 - y) >> 1;
            for (int i = 0; i < S->count; i++) {
                if (S->p[i].type == SMOKE_TYPE_PUFF)
                    S->p[i].vy = smoke_s16((int32_t)S->p[i].vy - half);
            }
        }
        S->cfg.field_8 = smoke_s16(y);
        S->cfg.field_6 = smoke_s16(y - SMOKE_Q12F(0.2f));
    }
    if (stage == 0) {
        /* the verbatim stage-0 config (the engine's own block does
         * not rewrite the re-anchored field_14/18/8/6) + the start */
        SmokeCfg c = kSmokeCfgMap6S04;
        c.field_14 = S->cfg.field_14;
        c.field_18 = S->cfg.field_18;
        c.field_8  = S->cfg.field_8;
        c.field_6  = S->cfg.field_6;
        S->cfg  = c;
        S->stage = 0;
        smoke_start(S);
    } else if (stage == 1) {
        S->cfg.field_A  = 0x11E;
        S->cfg.field_1  = 0x10;
        S->cfg.field_12 = 0;
        S->stage = 1;
    } else if (stage == 3) {
        S->flags2 = 0;                    /* D_800C4414 &= ~(1 << 1) */
        for (int i = 0; i < S->count; i++) {
            if (S->p[i].type == SMOKE_TYPE_RISE ||
                S->p[i].type == SMOKE_TYPE_PUFF) {
                S->p[i].type = 0;
            }
        }
        S->stage = 3;
    }
}

static void smoke_cutscene_consume(Smoke *S) {
    /* W234: drain the whole queue in FIRE order — the engine's own
     * same-tick sequence (stage 0 then the fall-through case's stage 2,
     * map6_s04_2.c:2507-2522, one driver tick). */
    while (!SMOKE_CS_QEMPTY) {
        smoke_cutscene_stage_apply(S, g_smokeCsQStage[g_smokeCsQHead],
                                   g_smokeCsQX[g_smokeCsQHead],
                                   g_smokeCsQY[g_smokeCsQHead],
                                   g_smokeCsQZ[g_smokeCsQHead]);
        g_smokeCsQHead = (g_smokeCsQHead + 1) % SMOKE_CS_QUEUE;
    }
}

static void smoke_sync_live(Smoke *S, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < S->ticksDone || t < S->lastTickT - 1e-9) {
        smoke_reset(S);                 /* backward jump: re-simulate (the start re-fires) */
    }
    smoke_cutscene_consume(S);         /* W197: the walk's pending stage rows */
    while (S->ticksDone < target) {
        smoke_tick(S, SMOKE_TS30);
        S->ticksDone++;
    }
    S->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 */
static void smoke_sync_live_stall(Smoke *S, double t) {
    smoke_cutscene_consume(S);         /* W197: the walk's pending stage rows */
    smoke_tick(S, SMOKE_TS30_STALL);
    S->ticksDone += 2;
    S->lastTickT  = t;
}
