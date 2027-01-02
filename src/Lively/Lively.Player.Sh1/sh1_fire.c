/* ==================================================================== */
/* FIRE — the map particle family of src/maps/common/particles/fire.c    */
/* (MAP1_S05 / MAP3_S05 / MAP4_S01), ported 1:1 from the decomp.          */
/*                                                                      */
/* Engine truth (silent-hill-decomp, read in full):                      */
/*   config      s_MapOverlayHdr_5C sharedData_800D8568_1_s05 (map.h:296-*/
/*               318, 40 B) — initialized by the map scripts:            */
/*                 MAP1_S05 Map_WorldObjectsInit (map1_s05.c:289-304)     */
/*                 MAP3_S05 cutscene step 10 (map3_s05.c:520-536)         */
/*                 MAP4_S01 cutscene step 0 (map4_s01_2.c:828-843)        */
/*               then sharedFunc_800CAAD0_1_s05 primes the buffer.        */
/*   spawn      sharedFunc_800CABF8_1_s05(idx, arg1) (fire.c:78-155)     */
/*               = header.func_60                                       */
/*   flame      sharedFunc_800CB040_1_s05(poly, idx) (fire.c:156-318)    */
/*               = header.func_64, states 8 (flame) / 10 (puff)          */
/*   ember/smoke sharedFunc_800CB884_1_s05(poly, idx) (fire.c:320-436)   */
/*               = header.func_68, states 9 (ember) / 11 (smoke)         */
/*   per frame  func_8005E89C (env_effects.c:382-600): the D_800C4414 & 1 */
/*               branch fills the scratch (field_C4 gravity, C6 spin,    */
/*               C8/CA/CC the rise-in ramp, CE the age step, D0/D4 the    */
/*               emitter origin, D8 the flame size numerator, field_2C = */
/*               gte_ReadGeomScreen — the LIVE per-frame projection, not  */
/*               a constant: the same tick's border update (game_sys_     */
/*               states.c:142) and vcMoveAndSetCamera -> vcExecCamera ->  */
/*               SetGeomScreen (game_sys_states.c:151 -> vc_main.c:314)   */
/*               wrote the GTE register from vcWork.geom_screen_dist      */
/*               BEFORE func_8005E89C (:184) reads it — 224 (SCREEN_GEOM_ */
/*               DIST, screen/data.h:49) in a plain room, but the no-flag */
/*               letterbox zoom 224 + 153*shade = 377 at full shade       */
/*               (cutscene_border.c:181) during the bordered map1/map3    */
/*               fire cutscenes, and the DMS-driven projectionDistance    */
/*               (the per-step vcChangeProjectionValue feed, map4_s01_2   */
/*               .c:659/:781/:1281/:1093) during the flag-set AQRM        */
/*               cutscene) and runs                                       */
/*               the field_1 mode state machine, then dispatches every   */
/*               particle: 8/10 -> func_64, 9/11 -> func_68 (env_eff-     */
/*               ects.c:560-600). It runs from GameState_InGame_Update   */
/*               BEFORE WorldGfx_Draw (game_sys_states.c:184/:186 —       */
/*               func_8005E89C() :184, WorldGfx_Draw(1) :186) at the      */
/*               30 Hz logic rate (g_DeltaTime = TIMESTEP_30_FPS = 136), */
/*               so the fire prims join the OT before the mesh quads.    */
/*   buffer     g_Particle_Buffer[MAP_PARTICLE_COUNT_MAX]: 500 (map1_s05.h:9),
 *              450 (map3_s05.h:25, map4_s01.h:33).
 *   RNG        the GLOBAL kernel RNG (main/rng.c LCG; Rand16 = Rand32>>17;
 *              Rng_GenerateUInt/Int = Rand16 % range + low, rng.h:62-91).
 *              The boot seed is not in the decomp sources -> the PoC's
 *              fixed seed 1 stand-in (same discipline as the snow;
 *              --fire-seed overrides).
 *   sheet      FIRE.TIM -> VRAM (832,120) 4bpp, CLUT rows (224,8)/(224,9)
 *              (env_effects.c:209-212 + data.c:114 + fs_queue.c:643-678).
 *              The packed UV/tpage stores decode to:
 *                flame field_B<2  u 0..63   v 128..191 tpage 0x6D ABR-3
 *                flame field_B==2 u 64..127 v 128..191 tpage 0x6D ABR-3
 *                flame field_B>=3 u 64..127 v 192..255 tpage 0x6D ABR-3
 *                (W76-a5 audit: the u1 packed store's tpage word is 0x006D
 *                in EVERY branch — fire.c sharedFunc_800CB040 u1 store
 *                0x6DC000/0x6D8000, bytes 2-3 = 6D 00 both; tpage 0x6E
 *                appears nowhere in the family. Tier-2 shares flameB's
 *                u column, one band lower on the same page 13 sheet)
 *                puff  (state 10) u 0..7  v 120..127 clut 0x24E tpage
 *                                     0x4D ABR-2 (B-F), color 120,128,128
 *                ember (state 9)  u 0..63 v 192..255 clut 0x24E tpage
 *                                     0x4D ABR-2, color 64-(age>>6) gray
 *                smoke (state 11) u 0..7  v 120..127 clut 0x20E tpage
 *                                     0x0D ABR-0 (B/2+F/2), color
 *                                     255, max(0,192-(age>>6)), 128
 *              i.e. NOT additive (the task brief's assumption) — the
 *              verbatim tpages above are ported as the blend modes.
 *              FIRE.TIM is the VERBATIM disc sheet since W87
 *              (sh1_assets/TIM/FIRE.TIM, regenerated into fire_tim_data.h
 *              by tools/extract_fire_tim.py; the pre-W87 header was the
 *              documented procedural FALLBACK); SH1X.fireTex EXTRAs
 *              override it at load (the waterTex contract — the emitted
 *              block is byte-faithful to the header, so the override is
 *              a no-op for the authentic TIM).
 *   boot       the PoC has no cutscene scripting, so all three rooms boot
 *              the engine's OWN sustained mode field_1 == 0 (the MAP1_S05
 *              revisit path: Savegame_EventFlagGet(EventFlag_130) ->
 *              field_1 = 0, map1_s05.c:307-310): the emitter start
 *              spawns field_C flames with random ages (a developed fire
 *              at frame 0) and the per-frame mode-0 loop re-spawns every
 *              dormant (12) slot. The verbatim mode state machine
 *              (0 sustain / 1 ramp up / 2 kill all / 3 ramp down +
 *              spawn) is ported whole, so a later cutscene port can
 *              drive the field_1 = 3 -> 1 sequence the game uses.
 *   cutscene   W179 (AQRM fire audit): the engine's MAP4_S01 boiler room
 *              has NO fire outside the cutscene's own lit — the room
 *              NEVER sets D_800C4414 bit 0 (the family's ACTIVE flag);
 *              the ONLY sharedFunc_800CAAD0_1_s05() call in the map is
 *              the AQRM driver's case 0 (map4_s01_2.c:847, the emitter
 *              start sets the bit at fire.c:75). The walk's fireStart/
 *              fireKill rows (sh1_dms.c, the extractor's W179 row kinds)
 *              drive it: a cutscene-armed session of the room holds the
 *              boot fire OFF (sh1_fire_cutscene_hold — every slot stays
 *              FREE, the engine's all-zero buffer); case 0 applies the
 *              verbatim kFireCfgMap4S01 with the engine's OWN mode 3 +
 *              the emitter start (sh1_fire_cutscene_start); case 9 and
 *              the driver's default clause clear all 450 slots
 *              (sh1_fire_kill, map4_s01_2.c:936-939/:1062-1065 — the
 *              Sfx 1540 pair and the WorldEnv_PresetsSet(7,4) ride their
 *              own sfxCalls/worldEnvPair rows). The plain no-cutscene
 *              room render keeps the sustained stand-in above (the
 *              documented approximation).
 *   NOTE (decomp behaviour, ported as-is): every spawn has a 1-in-4
 *              chance (flags & (1<<4)) to go dormant — the bit is set by
 *              MAP3_S05 (map3_s05.c:521, flags = 0x18) and MAP4_S01
 *              (map4_s01_2.c:829, (1<<4)|(1<<0)) but NOT MAP1_S05
 *              (map1_s05.c:289, flags = (1<<3)|(1<<0) = 0x09 — no bit 4:
 *              the map1 spawns never take the dormant chance and never
 *              draw the +Rand(0,1023) age term, fire.c:120-127); only
 *              modes 0/3 re-activate dormant slots, so a mode-1 fire
 *              decays over time.
 *
 * PoC architecture: the decomp's func_64/func_68 fuse the per-particle
 * advance (gravity, orbit, age, death/respawn) with the GTE projection
 * and the prim emission. The TICK (here, 30 Hz like the snow) advances
 * the state and records each live particle's draw-frame world position
 * and prim (sprite region, color — both computed BEFORE the age step,
 * as in the decomp); the RENDER (sh1_water.c pass 2 + fire_blit_quad in
 * sh1_render.c) projects, sizes, culls and blits, joining the same OT
 * bucket space as the mesh quads and the weather flakes.
 */
/* ==================================================================== */

#define FIRE_COUNT_MAX      500   /* MAP_PARTICLE_COUNT_MAX (map1_s05.h:9)  */
#define FIRE_TS30           136   /* TIMESTEP_30_FPS = g_DeltaTime Q12(1/30) */
#define FIRE_TS30_STALL     273   /* the V_BLANKS_MAX stall dt (snow parity) */
#define FIRE_GEOM_SCREEN    224   /* SCREEN_GEOM_DIST (screen/data.h:49 — NTSC
                                 * g_GameWork.gsScreenHeight; :47 is the PAL
                                 * SCREEN_HEIGHT=240 branch; the 224 value =
                                 * FRAMEBUFFER_HEIGHT_PROGRESSIVE, :17, via
                                 * draw.c:35) — the FALLBACK for the live
                                 * field_2C (env_effects.c:410's gte_ReadGeomScreen
                                 * of the SAME tick's SetGeomScreen, vc_main.c:314):
                                 * 224 only in a plain room; 224+153*shade up to
                                 * 377 in the no-flag bordered cutscenes
                                 * (cutscene_border.c:181), the DMS projection-
                                 * Distance during the flag-set ones. The carrier
                                 * is 0 only when the camera runtime never
                                 * booted (the engine's vcStartCameraSystem
                                 * invariant, vc_main.c:99 — the PoC's unbooted
                                 * static), hence the <=0 fallback below.      */
#define FIRE_OT_SIZE        2048  /* ORDERING_TABLE_SIZE                      */
#define FIRE_SEED_DEFAULT   1u    /* fixed RNG seed (see header)              */

/* the decomp's fixed-point macros, verbatim (fixed_point.h / arithmetic.h) */
#define FIRE_FP_FROM(x, shift)   ((x) >> (shift))          /* FP_FROM        */
#define FIRE_DIV_FAST2(a)        ((a) >> 1)               /* DIV_FAST(a, 2) */
#define FIRE_Q12_ANGLE(deg)      ((int32_t)((deg) / 360.0f * 4096.0f))  /* Q12_ANGLE */
#define FIRE_MAX(a, b)           ((a) > (b) ? (a) : (b))

/* the s_Particle fields fire.c touches (map.h:181-257 — through the    */
/* field_10 union at :230-256) */
typedef struct {
    int32_t  vx, vz;        /* field_0.vx_0 / field_4.vz_4 (q19_12)       */
    int16_t  vy;            /* vy_8 (q3_12, s16 store)                    */
    uint8_t  state;         /* field_A: 0 free, 8 flame, 9 ember, 10 puff,
                             * 11 smoke, 12 dormant                       */
    uint8_t  flags;         /* field_B: bit0 spin dir, >=2 sprite col,
                             * >=3 sprite row                             */
    int16_t  age;           /* field_C.s_0.field_0 (q3_12)                */
    int16_t  age2;          /* field_C.s_0.field_2 (q3_12) rise-in timer  */
    uint8_t  spin0, spin1;  /* field_10.s_2.field_0 / .field_1 (| 0x80)   */
    int16_t  angle;         /* field_10.s_0.field_2 (q3_12 orbit angle)   */
    /* ---- the PoC split of the fused advance+draw (see the header) ---- */
    int32_t  wx, wz;        /* draw-frame world Q12 (orbit + origin applied) */
    uint8_t  drawSkip;      /* engine `return 0` (respawned this frame)    */
    uint8_t  kind;          /* 0 flame 64x64, 1 puff 8x8, 2 ember 64x64, 3 smoke 8x8 */
    uint8_t  tier;          /* flame sprite: 0 A (field_B<2), 1 B (==2), 2 C (>=3) */
    uint8_t  primR, primG, primB;  /* the prim color (u8 bytes of the packed store) */
    int32_t  sizeNum;       /* func_68 size numerator (field_144): ember 36+(age>>6), smoke 2 */
    uint8_t  smallSize;     /* func_64 with state != 8 at the projection: the
                             * (field_2C*4)/SZ size path (the flags&2 death
                             * transition draws the flame prim at that size) */
} FirePart;

/* s_MapOverlayHdr_5C (map.h:296-318) */
typedef struct {
    uint8_t  flags, field_1, field_2, field_3, field_4, field_5, field_6, field_7;
    uint16_t field_8;
    int16_t  field_A;
    uint16_t field_C;
    int16_t  field_E;
    int16_t  field_10;      /* q3_12 mode ramp                           */
    int16_t  field_12, field_14, field_16, field_18, field_1A;
    uint16_t field_1C;
    int16_t  field_1E;
    int32_t  field_20, field_24;   /* emitter origin Q12 (x, z)           */
} FireCfg;

typedef struct {
    FireCfg  cfg;
    int      count;              /* particleBufferSize (per overlay)       */
    FirePart p[FIRE_COUNT_MAX];
    /* the func_8005E89C scratch, per frame (field_2C = the s32 the engine
     * reads at the func head, env_effects.h:64/:410 — carried through the
     * tick so the collect's size paths consume THIS tick's value exactly
     * like func_64/func_68 consume ptr->field_0.field_2C) */
    int32_t  s2C;
    int32_t  sC4, sC6, sC8, sCA, sCC, sCE, sD0, sD4, sD8;
    uint32_t rngSeed;            /* g_RngSeed                              */
    int      enabled;            /* user toggle (default on for Fire rooms) */
    int      overlay;            /* 0 MAP1_S05, 1 MAP3_S05, 2 MAP4_S01      */
    int      ticksDone;          /* 30 Hz ticks simulated so far           */
    double   lastTickT;          /* track time at the last tick            */
    int      activeCount;        /* diagnostic: live (8..11) particles     */
} Fire;

/* the three verbatim configs (field_1 is the boot mode; field_10/16/18/1A
 * are written by the emitter start). TO_FIXED truncation (fixed_point.h:30)
 * for the Q12 literals: Q12(19.7f)=80691, Q12(-19.1f)=-78233, Q12(21.6f)=
 * 88473, Q12(-20.0f)=-81920, Q12(-0.2f)=-819, Q12(0.05f)=204, Q12(0.6f)=
 * 2457. field_18/1A for MAP3_S05 are set before the start (cutscene step
 * 10, both Q12(0.6)) and KEPT by it: map3's flags = 0x18 has bit 0
 * CLEAR, so the emitter start takes the ELSE arm (fire.c:37-40) —
 * field_1C = DIV_FAST(field_18 + field_1A, 2) = 2457, the pair itself
 * untouched. The (flags & 1) overwrite (field_1A = field_1C*2,
 * field_18 = field_1A, fire.c:31-36) belongs to MAP1_S05 (0x09) and
 * MAP4_S01 (0x11), the rooms that DO set bit 0. */
static const FireCfg kFireCfgMap1S05 = {
    (1 << 3) | (1 << 0), 2, 8, 0x40, 0x80, 0xC4, 0x3C, 0,
    0x200, 0x400, 0x12C, -0x1000, 0,
    -0x2CCC, -0x800, 0, 0, 0, 0xA00, 0, 80691, -78233,
};
static const FireCfg kFireCfgMap3S05 = {
    0x18, 3, 8, 0x20, 0x40, 0x20, 0x2D, 0,
    0x100, 4096, 0x12C, -4096, 0,
    -819, 204, 0, 2457, 2457, 0, 0, 88473, -81920,
};
static const FireCfg kFireCfgMap4S01 = {
    (1 << 4) | (1 << 0), 3, 8, 0x40, 0x80, 0xFF, 0x14, 0,
    0x80, 0x1000, 0xFA, -0x800, 0,
    -0x2333, -0x1333, 0, 0, 0, 0x400, 0, 0xB04B0, 0x132CE,
};

/* func_8005C7B0's quarter-sine LUT D_800AE520 (bodyprog_math_8005BF38.c:
 * 31-41): the emitter rise-in envelope, indexed angle >> 5. */
static const int16_t kFireRampLUT[34] = {
    0x3F6, 0x3E1, 0x3CD, 0x3B8, 0x3A4, 0x38F, 0x37B, 0x366,
    0x351, 0x33B, 0x326, 0x310, 0x2FA, 0x2E4, 0x2CD, 0x2B6,
    0x29E, 0x286, 0x26E, 0x254, 0x23A, 0x21F, 0x203, 0x1E6,
    0x1C7, 0x1A6, 0x183, 0x15D, 0x133, 0x102, 0x0C5, 0x057,
    0, 0,
};

/* ---- fixed point (fixed_point.h) ------------------------------------
 * Q12_MULT (FP_MULTIPLY) is the 32-bit `mult`/`mflo`/`sra` chain: the LOW
 * 32 bits of the product are shifted arithmetically; Q12_MULT_PRECISE
 * keeps the 64-bit product. Both reproduced exactly. */
static int32_t fire_q12mult(int32_t a, int32_t b) {
    int32_t lo = (int32_t)(uint32_t)(((uint64_t)(uint32_t)a * (uint64_t)(uint32_t)b) & 0xFFFFFFFFu);
    return lo >> 12;
}
static int32_t fire_q12mult_precise(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * (int64_t)b) >> 12);
}

/* ---- RNG: main/rng.c 1:1 (the snow's stream discipline) -------------- */
static uint32_t fire_rng(Fire *F) {
    F->rngSeed = F->rngSeed * 1664525u + 1013904223u;
    return F->rngSeed;
}
static int fire_rand16(Fire *F) {              /* Rng_Rand16 = Rand32>>17 */
    return (int)(fire_rng(F) >> 17);
}
/* Rng_GenerateUInt/Int(rand, low, high) (rng.h:62-73): Rand16 is always
 * non-negative so both macros coincide; an empty/inverted range (a zero
 * field_1C) would divide by zero on the MIPS too — guarded to `low`. */
static int fire_gen(Fire *F, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)fire_rand16(F) % (uint32_t)n) + lo;
}

/* the s16 store of a q3_12 field (the engine's C assignment) */
static inline int16_t fire_s16(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu); }

/* ---- sharedFunc_800CABF8_1_s05(idx, arg1) — the spawn, 1:1 ----------- */
static void fire_spawn(Fire *F, int idx, int arg1) {
    FirePart *p = &F->p[idx];
    const FireCfg *c = &F->cfg;

    if (c->field_1 == 1 &&
        fire_gen(F, 0, 4095) < c->field_10 &&
        fire_gen(F, 0, 7) == 0) {                 // 1 in 8 chance.
        p->state = 12;
        return;
    }
    if ((c->flags & (1 << 4)) &&
        fire_gen(F, 0, 3) == 0) {                 // 1 in 4 chance.
        p->state = 12;
        return;
    }

    int32_t rand      = fire_gen(F, 0, (int16_t)c->field_1C - 1);
    int32_t randAngle = fire_gen(F, 0, 4095);

    if ((c->flags & (1 << 2)) &&
        fire_gen(F, 0, 63) == 0) {                // 1 in 64 chance.
        p->state = 10;
    } else {
        p->state = 8;
    }

    if (arg1) p->age2 = fire_s16(fire_gen(F, 0, 15));
    else      p->age2 = fire_s16(fire_gen(F, 0, 4095));

    /* MIN(((field_3 << 4) * rand) / (s16)field_1C + (u16)age2 + field_10
     *     [+ Rand(0,1023) when flags & (1<<4)], 4095) — C division (trunc
     * toward zero) exactly as the decomp expresses it. */
    int32_t base = (((int32_t)c->field_3 << 4) * rand) / (int16_t)c->field_1C
                   + (uint16_t)p->age2 + c->field_10;
    if (c->flags & (1 << 4)) base += fire_gen(F, 0, 1023);
    p->age = fire_s16(base < 4095 ? base : 4095);

    /* W76-a5 D2: the decomp draws spin0 FIRST (field_10.s_2.field_0 =
     * Rng_Rand16()|0x80 at fire.c:136, then field_1 = spin1 at :137) —
     * the old order assigned the first draw to spin1 (orbit radius) and
     * the second to spin0 (orbit speed), exchanging the engine's stream
     * vs the same seed. */
    p->spin0 = (uint8_t)((uint8_t)fire_rand16(F) | 0x80);   // field_10.s_2.field_0 (fire.c:136)
    p->spin1 = (uint8_t)((uint8_t)fire_rand16(F) | 0x80);   // field_10.s_2.field_1 (fire.c:137)
    p->angle = fire_s16(fire_gen(F, 0, 4095));

    if (c->flags & (1 << 0)) {
        p->vx = FIRE_FP_FROM(rand * sh_cos_q12(randAngle), 12);
        p->vz = FIRE_FP_FROM(rand * sh_sin_q12(randAngle), 12);
    } else {
        p->vx = fire_gen(F, -c->field_18, c->field_18 - 1);
        p->vz = fire_gen(F, -c->field_1A, c->field_1A - 1);
    }

    p->vy    = fire_s16(c->field_14 +
                        FIRE_FP_FROM((uint16_t)p->age2 * c->field_16, 12));
    /* W117: sequence the two draws explicitly — the engine's
     * Rng_GenerateUInt(0,1) + (Rng_GenerateInt(0,2) * 2) evaluates
     * left-to-right on MIPS GCC (fire.c:153); the shared C expression
     * leaves the order unspecified, so a right-to-left compiler would
     * swap the stream. Keep the engine's left-to-right order on every
     * compiler. */
    { int fb0 = fire_gen(F, 0, 1);
      int fb1 = fire_gen(F, 0, 2);
      p->flags = (uint8_t)(fb0 + fb1 * 2); }
}

/* ---- sharedFunc_800CAAD0_1_s05 — the emitter start, 1:1 -------------- */
static void fire_emitter_start(Fire *F) {
    FireCfg *c = &F->cfg;

    if (c->flags & (1 << 0)) {
        c->field_1A = fire_s16((uint32_t)c->field_1C * 2);
        c->field_18 = c->field_1A;
    } else {
        c->field_1C = (uint16_t)fire_s16(FIRE_DIV_FAST2((int32_t)c->field_18 + c->field_1A));
    }

    c->field_16 = fire_s16(c->field_12 - c->field_14);

    if (c->field_1) c->field_10 = 4096;      // Q12(1.0f)
    else            c->field_10 = 0;         // Q12(0.0f)

    int counterC = c->field_C;

    for (int i = F->count - 1; i >= 0; i--) {
        if (F->p[i].state == 0) {
            if (c->field_1 == 0) fire_spawn(F, i, 0);
            else                 F->p[i].state = 12;

            counterC--;
            if (counterC == 0) break;
        }
    }
}

/* ---- W233: the live projection source — gte_ReadGeomScreen's carrier ----
 * The engine reads the GTE register the SAME tick's camera chain wrote
 * (env_effects.c:410 gte_ReadGeomScreen(&ptr->field_2C), read at the
 * func head, AFTER game_sys_states.c:142's border update (:151's
 * vcMoveAndSetCamera -> vc_main.c:314 SetGeomScreen) — the value the
 * DMS feed + the no-flag border zoom left in vcWork.geom_screen_dist).
 * The PoC's carrier is sh1_vcam.c's vc_work.geom_screen_dist, exported
 * as sh1_vcam_cutscene_projection (the W134-A6/D1 getter — "the live
 * vcWork.geom_screen_dist the tick wrote"); sh1_vcam.c is included
 * AFTER this file in the unity TU, so the declaration rides here per the
 * sh1_playback_selfview.c:36-38 forward-declaration discipline. The
 * component harnesses that include this file without sh1_vcam.c stub
 * the symbol inert (return 0 = the never-booted camera runtime — the
 * fire's FIRE_GEOM_SCREEN fallback below, the engine's own
 * vcStartCameraSystem invariant, vc_main.c:99). */
int32_t sh1_vcam_cutscene_projection(void);

/* ---- func_8005E89C: the D_800C4414 & 1 branch (the fire scratch + the
 * field_1 mode state machine), 1:1 (env_effects.c:416-474) --------------- */
static void fire_frame_begin(Fire *F, int32_t dt) {
    FireCfg *c = &F->cfg;

    /* env_effects.c:410: field_2C = gte_ReadGeomScreen — the LIVE value,
     * never the constant (the <=0 unbooted-carrier fallback is the
     * FIRE_GEOM_SCREEN law above; the sD8 consumer is :426) */
    F->s2C = sh1_vcam_cutscene_projection();
    if (F->s2C <= 0) F->s2C = FIRE_GEOM_SCREEN;
    F->sC4 = fire_q12mult_precise(dt, c->field_E);
    F->sC8 = (int32_t)c->field_4 * 16;
    F->sCA = (int32_t)c->field_5 * 16;
    F->sCC = (FIRE_Q12_ANGLE(22.5f) - c->field_5) * 16;   /* (Q12_ANGLE(22.5) - field_5) * 16 */
    F->sCE = c->field_16 != 0 ? (dt * c->field_E) / c->field_16 : 0;
    F->sC6 = (int32_t)(uint16_t)c->field_A >> 2;
    F->sD0 = c->field_20;
    F->sD4 = c->field_24;
    F->sD8 = (int32_t)c->field_6 * (2 * F->s2C);   /* env_effects.c:426: field_6 * (2 * field_2C) */

    switch (c->field_1) {
        case 0:
            for (int i = 0; i < F->count; i++) {
                if (F->p[i].state == 12) fire_spawn(F, i, 0);
            }
            break;
        case 1:
            c->field_10 = fire_s16(c->field_10 + ((dt * c->field_2) >> 5));
            if (c->field_10 > 4096) c->field_10 = 4096;    // MIN(.., Q12(1.0f))
            break;
        case 2:
            for (int i = 0; i < F->count; i++) {
                uint8_t s = F->p[i].state;
                if (s == 8 || s == 9 || s == 10 || s == 11) F->p[i].state = 12;
            }
            break;
        case 3:
            c->field_10 = fire_s16(c->field_10 - ((dt * c->field_2) >> 5));
            if (c->field_10 < 0) c->field_10 = 0;          // CLAMP_LOW(.., Q12(0.0f))
            for (int i = 0; i < F->count; i++) {
                if (F->p[i].state == 12 &&
                    fire_gen(F, 0, 4095) > c->field_10 &&
                    fire_gen(F, 0, 15) != 0) {
                    fire_spawn(F, i, 1);
                }
            }
            break;
        default:
            break;
    }
}

/* the state-8 flame prim color: the decomp's PACKED s32 stores
 * (`*(s32*)&r0 = ...`), byte-extracted — the borrows of the unclamped
 * -(age >> 7) term into the g0/r0 bytes are engine behaviour. */
static void fire_flame_color(FirePart *p) {
    uint32_t age = (uint16_t)p->age;
    uint32_t w;
    if (age < 0xE00) {
        int32_t v1 = 0xB4 + ((0xC4 - (int32_t)(age >> 5)) << 8) - (int32_t)(age >> 7);
        w = (uint32_t)(v1 + (FIRE_MAX(0, 0xC4 - (int32_t)(age >> 4)) << 16) + 0x2E000000);
    } else {
        int32_t a0 = FIRE_MAX(0, 0x418 - (int32_t)(age >> 2));
        w = (uint32_t)(a0 + (FIRE_MAX(0, 0x3D4 - (int32_t)(age >> 2)) << 8) + 0x2E000000);
    }
    p->primR = (uint8_t)(w & 0xFF);
    p->primG = (uint8_t)((w >> 8) & 0xFF);
    p->primB = (uint8_t)((w >> 16) & 0xFF);
}

/* ---- sharedFunc_800CB040_1_s05 (func_64), the ADVANCE half — 1:1 -----
 * states 8 (flame) / 10 (puff). The projection/size/OT half lives in the
 * renderer (sh1_water.c fire_collect) on the recorded wx/wz/vy. */
static void fire_flame_advance(Fire *F, int idx, int32_t dt) {
    FirePart *p = &F->p[idx];

    /* 1. the prim: sprite tier + clut/tpage + color (pre-increment age) */
    if (p->state == 8) {
        p->kind = 0;
        p->tier = (p->flags >= 3) ? 2 : (p->flags >= 2) ? 1 : 0;
        fire_flame_color(p);
        p->sizeNum = 0;
    } else {
        /* state 10: u 0..7 v 120..127, clut 590 (0x24E row 1), tpage 77
         * (0x4D ABR-2), color (120,128,128) */
        p->kind = 1;
        p->tier = 0;
        p->primR = 120; p->primG = 128; p->primB = 128;
        p->sizeNum = 0;
    }

    /* 2. gravity (s16 store) */
    p->vy = fire_s16((int32_t)p->vy + F->sC4);

    /* 3. the orbit offset */
    int32_t var_s1 = (F->cfg.field_8 * p->spin1) >> 8;
    int32_t x = p->vx + fire_q12mult(sh_sin_q12(p->angle), var_s1);
    int32_t z = p->vz + fire_q12mult(sh_cos_q12(p->angle), var_s1);

    /* 4. the emitter rise-in envelope (age2 < field_4*16) */
    if (p->age2 < (int16_t)F->sC8) {
        int32_t angle = FIRE_Q12_ANGLE(90.0f);
        if (F->cfg.field_4 != 0)
            angle -= ((uint32_t)(uint16_t)p->age2 << 6) / F->cfg.field_4;
        int32_t i = angle >> 5;
        if (i < 0) i = 0;
        if (i > 33) i = 33;
        var_s1 = fire_q12mult((int16_t)F->sCA, sh_sin_q12(kFireRampLUT[i])) + (int16_t)F->sCC;
        x = fire_q12mult(x, var_s1);
        z = fire_q12mult(z, var_s1);
    }

    /* 5. the emitter origin */
    x += F->sD0;
    z += F->sD4;
    p->wx = x;
    p->wz = z;

    /* 6. the orbit angle */
    if (p->flags & (1 << 0))
        p->angle = fire_s16((int32_t)p->angle + fire_q12mult_precise(dt, ((uint32_t)F->cfg.field_A * p->spin0) >> 8));
    else
        p->angle = fire_s16((int32_t)p->angle - fire_q12mult_precise(dt, ((uint32_t)F->cfg.field_A * p->spin0) >> 8));

    /* 7. the ages (s16 stores) */
    p->age  = fire_s16((int32_t)p->age + F->sCE);
    p->age2 = fire_s16((int32_t)p->age2 + F->sCE);

    /* 8. death */
    if ((uint16_t)p->age >= 4096) {
        if ((F->cfg.flags & (1 << 1)) && p->state == 8) {
            /* the flame -> ember/smoke transition: the state changes but
             * the prim was emitted at step 1 (the FLAME sprite + color);
             * the decomp continues into the projection, where the size
             * path is the `state != 8` one (smallSize). Unreachable in
             * the three shipped configs (none sets flags bit 1). */
            p->age = fire_s16(F->cfg.field_10 + fire_gen(F, 0, 0xFFF));
            if ((F->cfg.flags & (1 << 3)) && fire_gen(F, 0, 15) == 0) {  // 1 in 16
                p->state = 11;
            } else {
                p->state = 9;
            }
            p->smallSize = 1;
        } else {
            /* both sub-branches `return 0` (not drawn this frame) */
            if ((F->cfg.flags & (1 << 3)) && fire_gen(F, 0, 15) == 0) {  // 1 in 16
                int32_t randVal = fire_gen(F, 2048, 4095);   // Q12(0.5f)..Q12_CLAMPED(1.0f)
                p->age  = fire_s16(randVal + (F->cfg.field_10 >> 1));
                p->state = 11;             /* the next frame's func_68 draws the smoke */
            } else {
                fire_spawn(F, idx, 1);
            }
            p->drawSkip = 1;                /* engine: return 0 */
        }
    }
}

/* ---- sharedFunc_800CB884_1_s05 (func_68), the ADVANCE half — 1:1 -----
 * states 9 (ember) / 11 (smoke) */
static void fire_ember_advance(Fire *F, int idx, int32_t dt) {
    FirePart *p = &F->p[idx];

    /* 1. the prim */
    if (p->state == 9) {
        /* u 0..63 v 192..255, clut 0x24E, tpage 0x4D (ABR-2),
         * size numerator (age >> 6) + 36, color MAX(0x40 - (age >> 6), 0) */
        p->kind = 2; p->tier = 0;
        p->sizeNum = ((int32_t)p->age >> 6) + 36;
        int32_t g = 0x40 - ((int32_t)p->age >> 6);
        if (g < 0) g = 0;
        p->primR = p->primG = p->primB = (uint8_t)g;
    } else {
        /* state 11: u 0..7 v 120..127, clut 0x20E, tpage 0x0D (ABR-0),
         * size numerator 2, color (255, CLAMP_LOW(192 - (age >> 6), 0), 128) */
        p->kind = 3; p->tier = 0;
        p->sizeNum = 2;
        int32_t g = 192 - ((int32_t)p->age >> 6);
        if (g < 0) g = 0;
        p->primR = 255; p->primG = (uint8_t)g; p->primB = 128;
    }

    /* 2. gravity */
    p->vy = fire_s16((int32_t)p->vy + F->sC4);

    /* 3. position (origin + orbit) */
    int32_t var_s1 = (F->cfg.field_8 * p->spin1) >> 8;
    p->wx = F->cfg.field_20 + p->vx + fire_q12mult(sh_sin_q12(p->angle), var_s1);
    p->wz = F->cfg.field_24 + p->vz + fire_q12mult(sh_cos_q12(p->angle), var_s1);

    /* 4. the orbit angle (the C6 = field_A >> 2 speed) */
    if (p->flags & 1)
        p->angle = fire_s16((int32_t)p->angle + fire_q12mult_precise(dt, (F->sC6 * p->spin0) >> 8));
    else
        p->angle = fire_s16((int32_t)p->angle - fire_q12mult_precise(dt, (F->sC6 * p->spin0) >> 8));

    /* 5. the age (s16 store) */
    p->age = fire_s16((int32_t)p->age + F->sCE);

    /* 6. death -> a fresh flame (engine: return 0) */
    if (p->age > 4096) {
        fire_spawn(F, idx, 1);
        p->drawSkip = 1;
    }
}

/* one 30 Hz engine frame: the scratch/mode pass, then the per-particle
 * dispatch (func_8005E89C's draw loop order, buffer index 0..count-1) */
static void fire_tick(Fire *F, int32_t dt) {
    fire_frame_begin(F, dt);
    int live = 0;
    for (int i = 0; i < F->count; i++) {
        FirePart *p = &F->p[i];
        p->drawSkip = 0;
        p->smallSize = 0;
        switch (p->state) {
            case 8:
            case 10: fire_flame_advance(F, i, dt); break;
            case 9:
            case 11: fire_ember_advance(F, i, dt); break;
            default: break;              /* 0 free / 12 dormant: nothing */
        }
        if (p->state >= 8 && p->state <= 11) live++;
    }
    F->activeCount = live;
}

/* ---- boot / reset / sync (the snow's 30 Hz grid discipline) ---------- */
static unsigned g_fireSeed = FIRE_SEED_DEFAULT;
static int      g_fireBootMode = 0;     /* cfg.field_1 at the emitter start */

/* W179 (AQRM fire audit): THE CUTSCENE FIRE LAW's module state.
 * g_fireCsHold: a cutscene is armed in the cutscene-lit fire room (the
 *   overlay-2 MAP4_S01 binding) — fire_reset parks every slot FREE (the
 *   engine's all-zero buffer under a clear D_800C4414 bit 0; the room
 *   itself never lights the family, map4_s01_2.c has exactly ONE
 *   sharedFunc_800CAAD0_1_s05 call — the driver's case 0 at :847).
 * g_fireCsPendingMode/-1: the walk's fireStart row (the driver's own
 *   config write + the emitter start, one-shot at its step entry).
 * g_fireCsPendingKill: the walk's fireKill row (the all-slot clear).
 * The requests are consumed at the head of the fire sync — AFTER the
 * backward-jump reset, BEFORE the tick loop — the engine's own order
 * (the driver case body runs, then the same tick's func_8005E89C
 * advances the family, game_sys_states.c:110-130/:184-185). */
static int g_fireCsHold = 0;           /* the armed-session hold */
static int g_fireCsPendingCfg = -1;    /* the pending fireStart cfg */
static int g_fireCsPendingMode = -1;   /* the pending fireStart mode */
static int g_fireCsPendingKill = 0;    /* the pending fireKill */

void sh1_fire_cutscene_hold(void) {
    g_fireCsHold = 1;
}

void sh1_fire_cutscene_start(int cfgOverlay, int mode) {
    g_fireCsPendingCfg = cfgOverlay;
    g_fireCsPendingMode = mode;
}

void sh1_fire_kill(void) {
    g_fireCsPendingKill = 1;
}

static void fire_reset(Fire *F) {
    memset(F->p, 0, sizeof(F->p));
    F->cfg = F->overlay == 1 ? kFireCfgMap3S05 :
             F->overlay == 2 ? kFireCfgMap4S01 : kFireCfgMap1S05;
    F->cfg.field_1 = (uint8_t)g_fireBootMode;
    F->rngSeed   = g_fireSeed;
    F->ticksDone = 0;
    F->lastTickT = 0;
    /* W179: the armed cutscene-lit room boots with NO fire (the engine's
     * clear D_800C4414 bit 0 + the all-zero buffer — the emitter start
     * is the driver's own case-0 lit). Every slot stays FREE: the mode
     * state machine's respawn loops (env_effects.c:430-438/:460-473)
     * only ever touch DORMANT (12) slots, so an all-free buffer is
     * inert under every mode — the standing emitter start is the ONLY
     * thing skipped. */
    if (!(g_fireCsHold && F->overlay == 2))
        fire_emitter_start(F);
}

/* W179: the walk's pending cutscene rows, consumed at the sync head —
 * the engine's own driver-then-family order. The start applies the
 * driver's OWN verbatim config (map4_s01_2.c:828-843 == kFireCfgMap4S01)
 * with the engine's field_1 mode, then the emitter start
 * (sharedFunc_800CAAD0_1_s05, fire.c:26-76: field_10 = Q12(1.0) for a
 * non-zero mode, every free slot -> dormant 12 up to field_C = 250,
 * and D_800C4414 |= 1 << 0 — the module's own enabled gate stands in).
 * The kill is the case-9/default all-slot clear (every field_A -> 0:
 * free slots never respawn under any mode, exactly the engine's
 * post-kill inert family). */
static void fire_cutscene_consume(Fire *F) {
    if (g_fireCsPendingMode >= 0) {
        /* the row's OWN cfg binding must match the booted family (the
         * engine's driver writes ITS OWN room's sharedData table — a
         * fire family bound to another room's config is never this
         * driver's lit; the honest no-op otherwise) */
        if (g_fireCsPendingCfg == F->overlay) {
            F->cfg = F->overlay == 1 ? kFireCfgMap3S05 :
                     F->overlay == 2 ? kFireCfgMap4S01 : kFireCfgMap1S05;
            F->cfg.field_1 = (uint8_t)g_fireCsPendingMode;
            fire_emitter_start(F);
        }
        g_fireCsPendingCfg = -1;
        g_fireCsPendingMode = -1;
    }
    if (g_fireCsPendingKill) {
        for (int i = 0; i < F->count; i++) F->p[i].state = 0;
        g_fireCsPendingKill = 0;
    }
}

static void fire_init(Fire *F, int overlay) {
    memset(F, 0, sizeof(*F));
    F->overlay = overlay;
    F->count   = overlay == 0 ? 500 : 450;
    F->enabled = 1;
    fire_reset(F);
}

static void fire_sync_live(Fire *F, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < F->ticksDone || t < F->lastTickT - 1e-9) {
        fire_reset(F);                   /* backward jump: re-simulate */
    }
    fire_cutscene_consume(F);            /* W179: the walk's pending rows */
    while (F->ticksDone < target) {
        fire_tick(F, FIRE_TS30);
        F->ticksDone++;
    }
    F->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 */
static void fire_sync_live_stall(Fire *F, double t) {
    fire_cutscene_consume(F);            /* W179: the walk's pending rows */
    fire_tick(F, FIRE_TS30_STALL);
    F->ticksDone += 2;
    F->lastTickT  = t;
}
