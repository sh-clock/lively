/* ==================================================================== */
/* ACID — the map particle family of src/maps/common/particles/acid.c    */
/* (MAP4_S03 + MAP4_S05), ported 1:1 from the decomp (read in full).       */
/*                                                                      */
/* Engine truth (silent-hill-decomp):                                    */
/*   binding    map4_s03.h:15 / map4_s05.h:17 MAP_PARTICLE_COUNT_MAX 250; */
/*              the map headers' func_AC = sharedFunc_800CB1B0_4_s03     */
/*              (header.c:80 / :77) and func_B0 = sharedFunc_800CC004_4_s03 */
/*              (header.c:81 / :78) — dispatched by func_8005E89C for    */
/*              field_A 33 (ParticleType_Acid) / 34 (ParticleType_AcidSpray) */
/*              (env_effects.c:642-648). map4_s03.c:18 / map4_s05.c:18   */
/*              #include the family source into both overlays.           */
/*   config     D_800C4418 (s_800C4418, env_effects.h:235-244), written  */
/*              by the maps' Map_WorldObjectsInit:                       */
/*                MAP4_S03 map4_s03.c:1649-1663: field_0 = Q12(5.0f) on  */
/*                  Hard else Q12(3.5f); field_2 = Q12(0.2f); field_4 =  */
/*                  Q12(0.1f); field_6 = Q12(0.45f); field_8 = Q12(6.0f); */
/*                  field_A = Q12(0.55f); field_C = 18                   */
/*                MAP4_S05 map4_s05.c:496-510: the same with field_0 =   */
/*                  Q12(5.5f) on Hard else Q12(3.75f)                    */
/*              (the normal-difficulty values are the configs below; the */
/*              Hard speeds are recorded in the header comment).         */
/*   spawn      Particle_AcidSpawn(from, to) (acid.c:11-29) = the        */
/*              monster's spit: the Twinfeeler throws from its head bone */
/*              at the player (Twinfeeler_Control_6, twinfeeler.c:2289-  */
/*              2296: from = the head bone's world position, to = the    */
/*              player position with y - Q12(1.0f)); the Floatstinger    */
/*              throws 1 + (flag_0 ? 2) globs (floatstinger.c:457/:485). */
/*              The spawn stores the launch point, the ratan2 heading    */
/*              (y: to - from x; x: to - from z) and pitch (y: dy; x: the */
/*              horizontal distance, Math_Vector2MagCalcSafeQ6), the     */
/*              lifetime timer field_10.s_0.field_0 = field_8 (Q12(6.0f), */
/*              an s16 store), field_B = 0 and the alpha field_10.s_0.   */
/*              field_2 = Q12(1.0f).                                       */
/*   stream     sharedFunc_800CB1B0_4_s03 (acid.c:31-231) — the fused    */
/*              advance + draw of a glob stream:                         */
/*                dead when the timer or the alpha reaches 0 (:63-68);   */
/*                the glob count = ((field_C - 1) * CLAMP_HIGH(Q12_MULT_ */
/*                PRECISE(field_0, field_8 - timer), field_A) / field_A) */
/*                + 1 (:77-81) — 1 glob at the throw; the count climbs    */
/*                and saturates at 18 once Q12_MULT_PRECISE(field_0,     */
/*                elapsed) >= field_A (644 Q12 ≈ 4.74 ticks ≈ 0.16 s into  */
/*                the 6 s life at the 3.5 m/s config — NOT at the end);   */
/*                glob i sits field_158 = (i * field_A) /                */
/*                field_C along the (heading, pitch) ray BEHIND the head  */
/*                (:83-90 — the stream trails back toward the thrower);  */
/*                the per-glob projection + the culls SZ <= 0 / SZ>>3 >= */
/*                ORDERING_TABLE_SIZE / |sxy| > 200 / 160 (:97-110);     */
/*                the size ((field_2 * (field_C - temp_a3) + field_4 *   */
/*                temp_a3) / field_C * SCREEN_GEOM_DIST) / SZ >> 4 with  */
/*                temp_a3 = (i + field_C) - globs (:112-115) — the globs */
/*                shrink toward the tail; TWO stacked POLY_FT4 passes per */
/*                glob at org[(SZ - 0x20) >> 3] (:117-159):              */
/*                  pass 1  RGB (c>>2)^3, clut 0x000E (VRAM (224,0)),    */
/*                          tpage 0x002D (page 13 = VRAM x 832, ABR-1 =   */
/*                          B + F, 4bpp — the W87-c correction)           */
/*                  pass 2  the same packet, RGB (c,c,c), clut 78         */
/*                          (0x004E = VRAM (224,1)), tpage 77 (0x004D:    */
/*                          page 13, ABR-2 = B - F)                       */
/*                the sprite cell = the 2x2 grid of 64x64 texels, col =  */
/*                i & 1, row = i & 2 (:142-145); the color c = (128 -    */
/*                (temp_a3 << 7) / (field_C + 1)) * func_80055D78(pos) >> */
/*                8, faded by timer / (field_8 >> 1) in the last half of */
/*                the life and by the alpha (:124-132); c == 0 kills the */
/*                particle (:134-137 — the acid is INVISIBLE in the dark: */
/*                the engine light query gates it); the advance (:164-   */
/*                203): the speed field_0 (>> 2 once landed), the        */
/*                position += the ray step (vy is an s16 store), the     */
/*                timer -= dt (CLAMP_LOW 0), the landed state (field_B   */
/*                != 0) fades the alpha by dt << 2 per tick; the landing */
/*                test (:204-228) = Ray_GeomAndCharaTraceGet along the   */
/*                stream OR Collision_SurfaceGet(x, z).floorHeight < y  */
/*                -> field_B++ and a 12-particle spray (the player-hit    */
/*                branch sprays twice with arg1 = 1 and sets the attack). */
/*   spray      sharedFunc_800CBE54_4_s03(pos, arg1) (acid.c:233-261):  */
/*              12 AcidSpray particles at pos + Rand(Q12(-0.25),         */
/*              Q12(0.25) - 1) per component, field_B = arg1, the age    */
/*              field_C.s_0.field_0 = Rand(0, Q12(0.35f) - 1), the size  */
/*              scale field_C.s_0.field_2 = Q12_MULT_PRECISE(field_6,   */
/*              Rand(Q12(0.5f), 4095)), the brightness seed               */
/*              field_10.s_2.field_0 = Rand(64, 127).                     */
/*   spray draw sharedFunc_800CC004_4_s03 (acid.c:263-370): the age += dt */
/*              (an s16 store) then dead at age > Q12(1.4f); the splat   */
/*              is static (no position advance), projected + culled like */
/*              the stream; size = (SCREEN_GEOM_DIST * Q12_MULT_PRECISE( */
/*              scale, Q12(age >> 1) / 5734 + 0x800) / SZ) >> 4; the      */
/*              brightness seed - seed * (age - Q12(0.4f)) / Q12(1.0f)   */
/*              past Q12(0.4f) else seed * age / Q12(0.4f), * the light  */
/*              >> 8; the two passes (RGB (b>>1)^3 / (b,b,b), clut rows  */
/*              0 / 1, tpages 0x2D / 0x4D) at org[(SZ - (field_B ? 0x80  */
/*              : 0x10)) >> 3]; the sprite cell = the INVERTED seed bits  */
/*              (col = !(seed & 1), row = !(seed & 2), :334-344).         */
/*   per frame  func_8005E89C (env_effects.c:559-654) dispatches every   */
/*              live slot by field_A AFTER the D_800C4414 family passes   */
/*              (the acid sets no D_800C4414 bit — it is purely event    */
/*              driven), at the 30 Hz logic rate (g_DeltaTime = 136; the  */
/*              V_BLANKS_MAX stall frame 273). Game_NpcUpdate (:183) —   */
/*              the thrower's control — runs the same frame BEFORE       */
/*              func_8005E89C (:184), so a thrown stream advances and    */
/*              draws on its throw tick.                                 */
/*   buffer     g_Particle_Buffer[250]; Particle_FreeSlotGet starts at   */
/*              g_Particle_ActiveCount and wraps (env_effects.c:346-380) */
/*              — the stream and the spray SHARE the buffer.             */
/*   RNG        the GLOBAL kernel RNG (main/rng.c LCG) — the same fixed  */
/*              seed stand-in as the fire/glass/snow (--acid-seed). The  */
/*              stream advance draws nothing; the spray spawn draws 6    */
/*              per particle (x, y, z, age, scale, seed — in that order).*/
/*   sheet      BLOOD.TIM -> VRAM (832, 0) tpage 13 4bpp, CLUT rows      */
/*              (224, 0) / (224, 1) (D_800A908C data.c:113 +              */
/*              Fs_QueuePostLoadTim fs_queue.c:651-661). There is NO     */
/*              acid-specific TIM in the file table (the brief's         */
/*              "ACID.TIM" does not exist — the CDN TIM dir mirrors the  */
/*              table): MAP4_S05 loads BLOOD.TIM through                 */
/*              Map_EffectTexturesLoad's EffectTextureFlag_Blood row     */
/*              (env_effects.c:160-162 / :220-222); MAP4_S03 has NO      */
/*              env_effects row — its npcSpawnEvent func_800DA718 loads  */
/*              it (map4_s03.c:1849) when EventFlag_323 is set and       */
/*              EventFlag_325 is not (the Twinfeeler fight), with        */
/*              TEST_WARMTEST.TIM into D_800A9094 (:1850) — the monster's */
/*              own sheet, which the acid never reads. So the family is  */
/*              NOT gated by an effectTexFlag (unlike Fire / Glass): the */
/*              PoC binds it on the SH1X.env.overlay (MAP4_S03 /         */
/*              MAP4_S05 — the compiled-in func_AC/func_B0 pair).        */
/*              The compiled-in sheet is the VERBATIM BLOOD.TIM          */
/*              (acid_tim_data.h, tools/extract_acid_tim.py); a          */
/*              SH1X.acidTex EXTRAs block overrides it at load (the       */
/*              fireTex contract).                                       */
/*   event      the throw is MONSTER-AI-driven (the PoC has no chara     */
/*              AI): the debug force-enable fires a staged throw at the  */
/*              --acid-throw tick from --acid-at (the launch point)      */
/*              toward --acid-to (the target; default 3 m along -z and   */
/*              1 m down from the launch point), repeated every         */
/*              --acid-every seconds (0 = once).                         */
/*   floor      Collision_SurfaceGet needs the IPD collision mesh the    */
/*              PoC does not load (and the Default floor's floorHeight   */
/*              is Q12(8.0f) — collision.c:137/:161 — which never lands  */
/*              anything); the stand-in is the floor PLANE y = 0 of the */
/*              decomp's Y-DOWN world (the glass family's Default-floor  */
/*              rule): a glob STRICTLY PAST y = 0 (vy > 0) has reached  */
/*              the floor — the engine's `surface.floorHeight < vy_8`   */
/*              (acid.c:204) with floorHeight 0 is vy > 0 (the drool    */
/*              twin's own form, drool.c:69). The                        */
/*              geometry/character ray trace (Ray_GeomAndCharaTraceGet) */
/*              has no runtime here -> never hits (the player-hit        */
/*              branch is unreachable).                                  */
/*                                                                      */
/* PoC architecture (the fire family's split): the TICK (30 Hz) runs the */
/* throw event, the per-slot advance and records each drawable's         */
/* draw-frame inputs (the stream globs are drawn from the PRE-advance    */
/* position/timer/alpha — the engine draws before advancing in the same  */
/* call); the RENDER (sh1_water.c pass 2) projects, sizes, culls,        */
/* light-queries (func_80055D78 = sh_light_query_pos, the exact port)   */
/* and emits the two stacked quads per glob into the fire blit           */
/* (sh1_render.c fire_blit_quad, sheet 2 = the BLOOD sheet, ABR-1 then   */
/* ABR-2). The engine projects from the PLAYER's integer-metre position  */
/* (func_8005E89C posX/Y/Z + Vw_WorldScreenMatrixAtPositionGet); the PoC */
/* projects from the real camera like every other particle family (the   */
/* fire's documented deviation). The c == 0 death needs the light query  */
/* the engine evaluates INSIDE the draw: the collect sets `killNext` on  */
/* the slot and the next tick retires it before its advance — the same   */
/* frames are drawn as the engine's (the kill happens after the globs of */
/* the dying frame are emitted; a dead slot is never advanced again).    */
/* ==================================================================== */

#define ACID_COUNT_MAX       250   /* MAP_PARTICLE_COUNT_MAX (map4_s03.h:15, map4_s05.h:17) */
#define ACID_TS30            136   /* TIMESTEP_30_FPS = g_DeltaTime          */
#define ACID_TS30_STALL      273   /* the V_BLANKS_MAX stall dt (fire parity) */
#define ACID_GEOM_SCREEN     224   /* field_2C = SCREEN_GEOM_DIST (NTSC: data.h:49 + draw.c:35 = 224) */
#define ACID_OT_SIZE         2048  /* ORDERING_TABLE_SIZE                     */
#define ACID_TYPE            33    /* ParticleType_Acid                       */
#define ACID_SPRAY_TYPE      34    /* ParticleType_AcidSpray                  */
#define ACID_SPRAY_COUNT     12    /* sharedFunc_800CBE54_4_s03's COUNT       */
#define ACID_SEED_DEFAULT    1u    /* fixed RNG seed (see header)             */

/* the decomp's fixed-point macros, verbatim (fixed_point.h / arithmetic.h) */
#define ACID_Q12F(f)          ((int32_t)((float)(f) * 4096.0f))   /* TO_FIXED trunc */
#define ACID_Q12_MULT(a, b)   ((int32_t)(uint32_t)(((uint64_t)(uint32_t)(a) * (uint64_t)(uint32_t)(b)) & 0xFFFFFFFFu) >> 12)
#define ACID_Q12_MULT_PRECISE(a, b) ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> 12))
#define ACID_Q12_TO_Q8(x)     ((x) >> 4)
#define ACID_Q12_TO_Q6(x)     ((x) >> 6)
#define ACID_Q6_TO_Q12(x)     ((x) << 6)
#define ACID_SQUARE(x)        ((x) * (x))
#define ACID_CLAMP_LOW(x, lo) (((x) < (lo)) ? (lo) : (x))
#define ACID_CLAMP_HIGH(x, hi) (((x) > (hi)) ? (hi) : (x))
#define ACID_MIN(a, b)        (((a) < (b)) ? (a) : (b))
#define ACID_ABS(x)           (((x) < 0) ? -(x) : (x))
#define ACID_Q12_ANGLE_180    2048  /* Q12_ANGLE(180.0f) = (q3_12)Q12(0.5f)  */

/* s_800C4418 D_800C4418 (env_effects.h:235-244) — the acid config */
typedef struct {
    int16_t  field_0;      /* the stream speed (Q12 m/s)                       */
    int16_t  field_2;      /* the head size weight (:113)                      */
    int16_t  field_4;      /* the tail size weight (:113)                      */
    int16_t  field_6;      /* the spray size scale (:256)                      */
    uint16_t field_8;      /* the lifetime (Q12 6.0 s)                         */
    uint16_t field_A;      /* the glob spacing / clamp (Q12 0.55)              */
    uint8_t  field_C;      /* the max glob count (18)                          */
} AcidCfg;

/* the s_Particle fields acid.c touches (map.h:181-257), the PoC split —
 * the stream and the spray roles alias the same engine storage (field_C /
 * field_10); a slot is rewritten whole at every spawn so the per-role
 * copies below never read a stale cross-role value. */
typedef struct {
    int32_t  vx, vz;        /* field_0.vx_0 / field_4.vz_4 (q19_12, s32 stores) */
    int16_t  vy;            /* vy_8 (q3_12, s16 store)                          */
    uint8_t  type;          /* field_A: 0 free, 33 stream, 34 spray            */
    uint8_t  landed;        /* field_B: 0 flying, >0 landed (the spray's arg1) */
    /* the stream role */
    int16_t  heading;       /* field_C.s_0.field_0 (q3_12 ratan2)              */
    int16_t  pitch;         /* field_C.s_0.field_2 (q3_12 ratan2)              */
    int32_t  timer;         /* field_10.s_0.field_0 (s16 store of field_8)     */
    int16_t  alpha;         /* field_10.s_0.field_2 (q3_12)                    */
    /* the spray role (same storage: field_C.s_0.field_0 / .field_2 / field_10.s_2.field_0) */
    int16_t  age;           /* the spray age (s16 store)                       */
    int16_t  scale;         /* the spray size scale                            */
    uint8_t  seed;          /* the spray brightness seed 64..127               */
    /* ---- the PoC split of the fused advance+draw (see the header) ---- */
    uint8_t  draw;          /* emit this frame (the engine dispatched + returned true) */
    uint8_t  globs;         /* field_154: the glob count 1..18 (pre-advance)   */
    uint8_t  killNext;      /* the collect's c == 0 verdict (acid.c:134-137)   */
    int32_t  dx, dz;        /* the draw-frame (pre-advance) position, Q12      */
    int16_t  dy;
    int32_t  dTimer;        /* the draw-frame (pre-advance) timer              */
    int16_t  dAlpha;        /* the draw-frame (pre-advance) alpha              */
} AcidPart;

typedef struct {
    AcidPart  p[ACID_COUNT_MAX];
    AcidCfg   cfg;
    int       count;          /* particleBufferSize (250)                     */
    int       activeCount;    /* g_Particle_ActiveCount                       */
    uint32_t  rngSeed;        /* g_RngSeed                                    */
    int       enabled;        /* user toggle                                 */
    int       overlay;        /* 0 MAP4_S03 (Twinfeeler), 1 MAP4_S05 (Floatstinger) */
    /* the debug throw staging (the monster AI stand-in) */
    int32_t   fromX, fromY, fromZ;   /* Particle_AcidSpawn's `from` (Q12, decomp frame) */
    int32_t   toX, toY, toZ;         /* its `to`                                     */
    int       throwTick;      /* the first throw's tick (-1 = never)          */
    int       everyTicks;     /* the re-throw interval in ticks (0 = once)    */
    int       throwsDone;     /* staged throws so far                         */
    int       ticksDone;      /* 30 Hz ticks simulated so far                 */
    double    lastTickT;
    int       liveCount;      /* diagnostic: live (33 / 34) particles         */
} Acid;

/* ---- RNG: main/rng.c 1:1 (the fire's stream discipline) --------------- */
static uint32_t acid_rng(Acid *A) {
    A->rngSeed = A->rngSeed * 1664525u + 1013904223u;
    return A->rngSeed;
}
static int acid_rand16(Acid *A) {              /* Rng_Rand16 = Rand32 >> 17 */
    return (int)(acid_rng(A) >> 17);
}
/* Rng_GenerateUInt/Int(rand, low, high) (rng.h:62-73): Rand16 % range + low;
 * an empty/inverted range would divide by zero on the MIPS too — guarded. */
static int acid_gen(Acid *A, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)acid_rand16(A) % (uint32_t)n) + lo;
}
/* Rng_AddGeneratedUInt(base, low, high) = base + Rand16 % (high-low+1) + low */
static int32_t acid_add_gen(Acid *A, int32_t base, int lo, int hi) {
    return base + acid_gen(A, lo, hi);
}

/* the s16 store of a Q12 field (the engine's C assignment) */
static inline int16_t acid_s16(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu); }

/* ---- the libgte/libkmath primitives the decomp links (the glass twins) ---
 * ratan2 is defined later in this TU (r2_ratan2, sh1_playback_selfview.c;
 * the rain's forward-declaration discipline); SquareRoot0 = floor(sqrt). */
static int32_t r2_ratan2(int32_t y, int32_t x);

static uint32_t acid_sqrt0(uint32_t a) {
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}
/* Math_Vector2MagCalcSafeQ6 (math.h:184) */
static int32_t acid_mag2_q6(int32_t x, int32_t z) {
    int32_t qx = ACID_Q12_TO_Q6(x), qz = ACID_Q12_TO_Q6(z);
    return ACID_Q6_TO_Q12((int32_t)acid_sqrt0((uint32_t)(ACID_SQUARE(qx) + ACID_SQUARE(qz))));
}

/* ---- Particle_FreeSlotGet (env_effects.c:346-380) — 1:1 --------------- */
static int acid_free_slot(Acid *A, int partType) {
    int partIdx = A->activeCount;
    int i;
    for (i = 0; i < A->count; i++, partIdx++) {
        if (partIdx >= A->count) partIdx = 0;     /* wrap to the first slot  */
        if (A->p[partIdx].type == 0) break;       /* free slot found         */
    }
    if (i == A->count) return -1;                 /* NO_VALUE: buffer full   */
    A->p[partIdx].type = (uint8_t)partType;
    A->activeCount = partIdx + 1;
    return partIdx;
}

/* ---- Particle_AcidSpawn(from, to) — the throw, 1:1 (acid.c:11-29) ------ */
static void acid_spawn(Acid *A, int32_t fx, int32_t fy, int32_t fz,
                       int32_t tx, int32_t ty, int32_t tz) {
    int idx = acid_free_slot(A, ACID_TYPE);
    if (idx < 0) return;                          /* NO_VALUE -> return      */

    AcidPart *p = &A->p[idx];
    p->vx      = fx;
    p->vy      = acid_s16(fy);
    p->vz      = fz;
    p->heading = acid_s16(r2_ratan2(tx - fx, tz - fz));
    p->pitch   = acid_s16(r2_ratan2(ty - fy, acid_mag2_q6(tx - fx, tz - fz)));
    p->timer   = acid_s16((int32_t)A->cfg.field_8);   /* field_10.s_0.field_0 = field_8 */
    p->landed  = 0;
    p->alpha   = acid_s16(4096);                  /* Q12(1.0f)               */
    p->draw    = 0;
    p->globs   = 0;
    p->killNext = 0;
}

/* ---- sharedFunc_800CBE54_4_s03(pos, arg1) — the spray, 1:1 (acid.c:233-261) */
static void acid_spray(Acid *A, int32_t x, int32_t y, int32_t z, int arg1) {
    for (int i = 0; i < ACID_SPRAY_COUNT; i++) {
        int idx = acid_free_slot(A, ACID_SPRAY_TYPE);
        if (idx < 0) break;                       /* NO_VALUE -> break       */

        AcidPart *p = &A->p[idx];
        p->vx     = acid_add_gen(A, x, ACID_Q12F(-0.25f), ACID_Q12F(0.25f) - 1);
        p->vy     = acid_s16(acid_add_gen(A, y, ACID_Q12F(-0.25f), ACID_Q12F(0.25f) - 1));
        p->vz     = acid_add_gen(A, z, ACID_Q12F(-0.25f), ACID_Q12F(0.25f) - 1);
        p->landed = (uint8_t)arg1;
        p->age    = acid_s16(acid_gen(A, 0, ACID_Q12F(0.35f) - 1));
        p->scale  = acid_s16(ACID_Q12_MULT_PRECISE(A->cfg.field_6, acid_gen(A, ACID_Q12F(0.5f), 4095)));
        p->seed   = (uint8_t)acid_gen(A, 64, 127);
        p->draw   = 0;
        p->killNext = 0;
    }
}

/* ---- sharedFunc_800CB1B0_4_s03, the stream's ADVANCE half — 1:1 -----
 * (acid.c:63-68 + :164-228). The draw half (the glob walk :70-160) runs in
 * the renderer on the recorded pre-advance state below. */
static void acid_stream_advance(Acid *A, int idx, int32_t dt) {
    AcidPart *p = &A->p[idx];
    const AcidCfg *c = &A->cfg;

    if (p->timer == 0 || p->alpha == 0) {         /* field_10.s_3.field_0/_2 == 0 */
        p->type = 0;
        return;
    }

    /* the draw record: the glob count + the pre-advance state (:70-81) */
    int32_t prod = ACID_Q12_MULT_PRECISE(c->field_0, (int32_t)c->field_8 - p->timer);
    if (prod > (int32_t)c->field_A) prod = (int32_t)c->field_A;   /* CLAMP_HIGH(.., field_A) */
    p->globs   = (uint8_t)(((int32_t)(c->field_C - 1) * prod / (int32_t)c->field_A) + 1);
    p->dx      = p->vx;
    p->dy      = p->vy;
    p->dz      = p->vz;
    p->dTimer  = p->timer;
    p->dAlpha  = p->alpha;
    p->draw    = 1;

    /* the advance (:164-180): the ray step at the full speed, or >> 2 landed */
    int32_t step = p->landed != 0 ? ACID_Q12_MULT_PRECISE(dt, (int32_t)c->field_0 >> 2)
                                  : ACID_Q12_MULT_PRECISE(dt, c->field_0);
    int32_t dirY = ACID_Q12_MULT(step, sh_sin_q12(p->pitch));
    int32_t t    = ACID_Q12_MULT(step, sh_cos_q12(p->pitch));
    int32_t dirX = ACID_Q12_MULT(t, sh_sin_q12(p->heading));
    int32_t dirZ = ACID_Q12_MULT(t, sh_cos_q12(p->heading));
    p->vx += dirX;
    p->vy  = acid_s16((int32_t)p->vy + dirY);
    p->vz += dirZ;

    /* the timer (s16 store of CLAMP_LOW(.., 0)) (:198) */
    p->timer = acid_s16(ACID_CLAMP_LOW(p->timer - dt, 0));

    if (p->landed != 0) {
        /* the landed fade: alpha -= dt << 2 (CLAMP_LOW 0) (:200-203) */
        p->alpha = acid_s16(ACID_CLAMP_LOW((int32_t)p->alpha - (dt << 2), 0));
    } else if (p->vy > 0) {
        /* the landing test (:204-228): Ray_GeomAndCharaTraceGet never hits
         * here (no geometry trace) and Collision_SurfaceGet's floor is the
         * y = 0 plane (floorHeight < vy — acid.c:204, with the stand-in
         * floorHeight 0 a STRICT > test; the >= form landed a glob resting
         * exactly ON the plane one tick early — W102 A1-F5). The
         * player-hit branch (two arg1 = 1 sprays + the attack) is
         * unreachable. */
        p->landed++;
        acid_spray(A, p->vx, p->vy, p->vz, 0);    /* sharedFunc_800CBE54_4_s03(&rayFrom, 0) */
    }
}

/* ---- sharedFunc_800CC004_4_s03, the spray's ADVANCE half — 1:1 -----
 * (acid.c:280-286): the age += dt (s16 store), dead past Q12(1.4f); the
 * splat never moves — the draw (:288-367) reads the post-advance age. */
static void acid_spray_advance(Acid *A, int idx, int32_t dt) {
    AcidPart *p = &A->p[idx];
    (void)A;
    p->age = acid_s16((int32_t)p->age + dt);
    if ((int32_t)p->age > ACID_Q12F(1.4f)) {      /* 5734 */
        p->type = 0;
        return;
    }
    p->draw = 1;
}

/* one 30 Hz engine frame: the throw event (Game_NpcUpdate runs the thrower
 * BEFORE func_8005E89C on the same frame), then the per-slot dispatch
 * (func_8005E89C's loop order, buffer index 0..count-1) */
static void acid_tick(Acid *A, int32_t dt) {
    /* the collect's c == 0 verdict retires BEFORE the throw event: the
     * engine's field_A = 0 latch (acid.c:134-137) lands mid-dispatch of
     * frame N, and Game_NpcUpdate's frame N+1 throw (which runs BEFORE
     * func_8005E89C, game_sys_states.c:183-184) may reuse the slot the
     * same frame — FreeSlotGet reads field_A == 0 (env_effects.c:364) */
    for (int i = 0; i < A->count; i++) {
        if (A->p[i].killNext) {
            A->p[i].type = 0;
            A->p[i].killNext = 0;
        }
    }
    if (A->throwTick >= 0) {
        /* the staged throw(s): once at throwTick, then every everyTicks */
        int fireAt = A->throwTick + (A->everyTicks > 0 ? A->throwsDone * A->everyTicks : 0);
        if ((A->throwsDone == 0 || A->everyTicks > 0) && A->ticksDone >= fireAt) {
            acid_spawn(A, A->fromX, A->fromY, A->fromZ, A->toX, A->toY, A->toZ);
            A->throwsDone++;
        }
    }
    int live = 0;
    for (int i = 0; i < A->count; i++) {
        AcidPart *p = &A->p[i];
        p->draw = 0;
        if (p->type == 0) continue;
        if (p->type == ACID_TYPE) acid_stream_advance(A, i, dt);
        else                      acid_spray_advance(A, i, dt);
        if (p->type != 0) live++;
    }
    A->liveCount = live;
}

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ----------- */
static unsigned g_acidSeed = ACID_SEED_DEFAULT;
static double  g_acidThrowT = 0.0;      /* --acid-throw (seconds)            */
static double  g_acidEveryT = 0.0;       /* --acid-every (seconds; 0 = once)   */
static int     g_acidAtSet = 0;          /* --acid-at (debug launch point)    */
static float   g_acidAt[3];              /* glTF metres                        */
static int     g_acidToSet = 0;          /* --acid-to (debug target)           */
static float   g_acidTo[3];              /* glTF metres                        */

/* the verbatim configs (Map_WorldObjectsInit; the normal-difficulty field_0
 * — Hard is Q12(5.0f) / Q12(5.5f), see the header) */
static const AcidCfg kAcidCfgMap4S03 = {
    (int16_t)ACID_Q12F(3.5f), (int16_t)ACID_Q12F(0.2f), (int16_t)ACID_Q12F(0.1f),
    (int16_t)ACID_Q12F(0.45f), (uint16_t)ACID_Q12F(6.0f), (uint16_t)ACID_Q12F(0.55f), 18,
};
static const AcidCfg kAcidCfgMap4S05 = {
    (int16_t)ACID_Q12F(3.75f), (int16_t)ACID_Q12F(0.2f), (int16_t)ACID_Q12F(0.1f),
    (int16_t)ACID_Q12F(0.45f), (uint16_t)ACID_Q12F(6.0f), (uint16_t)ACID_Q12F(0.55f), 18,
};

static void acid_reset(Acid *A) {
    memset(A->p, 0, sizeof(A->p));
    A->cfg        = A->overlay == 1 ? kAcidCfgMap4S05 : kAcidCfgMap4S03;
    A->activeCount = 0;
    A->rngSeed     = g_acidSeed;
    A->ticksDone   = 0;
    A->lastTickT   = 0;
    A->throwsDone  = 0;
    A->throwTick   = (int)floor(g_acidThrowT * 30.0 + 1e-9);
    if (A->throwTick < 0) A->throwTick = 0;
    A->everyTicks  = g_acidEveryT > 0.0 ? (int)floor(g_acidEveryT * 30.0 + 1e-9) : 0;
    A->liveCount   = 0;
    /* the staged throw: the launch point (--acid-at, glTF) and the target
     * (--acid-to, glTF; default = the launch point + (0, -1, -3) m), both
     * converted to the decomp frame (x, -y, -z) * Q12 */
    float fx = g_acidAtSet ? g_acidAt[0] : 0.0f;
    float fy = g_acidAtSet ? g_acidAt[1] : 1.5f;
    float fz = g_acidAtSet ? g_acidAt[2] : 0.0f;
    float tx = g_acidToSet ? g_acidTo[0] : fx;
    float ty = g_acidToSet ? g_acidTo[1] : fy - 1.0f;
    float tz = g_acidToSet ? g_acidTo[2] : fz - 3.0f;
    A->fromX = (int32_t)(fx * 4096.0f);
    A->fromY = (int32_t)(-fy * 4096.0f);
    A->fromZ = (int32_t)(-fz * 4096.0f);
    A->toX   = (int32_t)(tx * 4096.0f);
    A->toY   = (int32_t)(-ty * 4096.0f);
    A->toZ   = (int32_t)(-tz * 4096.0f);
}

static void acid_init(Acid *A, int overlay) {
    memset(A, 0, sizeof(*A));
    A->overlay = overlay;
    A->count   = ACID_COUNT_MAX;
    A->enabled = 1;
    acid_reset(A);
}

static void acid_sync_live(Acid *A, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < A->ticksDone || t < A->lastTickT - 1e-9) {
        acid_reset(A);                   /* backward jump: re-simulate (the throw re-fires) */
    }
    while (A->ticksDone < target) {
        acid_tick(A, ACID_TS30);
        A->ticksDone++;
    }
    A->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 */
static void acid_sync_live_stall(Acid *A, double t) {
    acid_tick(A, ACID_TS30_STALL);
    A->ticksDone += 2;
    A->lastTickT  = t;
}
