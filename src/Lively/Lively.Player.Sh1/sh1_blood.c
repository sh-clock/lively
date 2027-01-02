/* ==================================================================== */
/* BLOOD — the env_effects.c blood family (the SPLASH func_8005F6B0,      */
/* the POOL func_800625F4 and their drawers), ported 1:1 from the decomp. */
/*                                                                      */
/* Engine truth (silent-hill-decomp, read in full):                      */
/*   splash     func_8005F6B0(chara, pos, size, type) (env_effects.c:     */
/*              782-1089) — the combat hit-splash AND the cutscene red-   */
/*              liquid throw. type is remapped through func_8005F55C    */
/*              (:678-762, the g_GameWork.config.extraBloodColor cheat  */
/*              menu; 15 -> 0); size 1..9 selects the burst shape        */
/*              (:808-870: the (var_s5 spray quads, count floor splats,  */
/*              unkCount size class) table — 9 = (1, 0, 16), 8 = (3, 0,  */
/*              16), 3 = (3, rng(1,2), 18)); extraBloodColor == 14       */
/*              forces type 5 + count 0 (:799-802/:872-875). arg2 != 8   */
/*              claims a D_800C42E8[24] emitter slot (field_0 = 1,       */
/*              field_1 = Chara_NpcIdxGet(chara), field_4/2/8 = the      */
/*              chara position + collision offset Q12, :879-900;        */
/*              Chara_SplitHead claims none — i = 24). The spray quads   */
/*              are ParticleType_1 at pos + rng(-255,256) per axis       */
/*              (size 9: the exact pos, :911-922), the sprite anim cell  */
/*              field_0 (:924-931), unkCount -> field_1, the color       */
/*              remap -> field_2, field_B = emitterIdx * 4, the age      */
/*              rng(0,255), the depth bias 32 (Floatstinger 96, size 9   */
/*              -> 33, :938-950). The FLOOR half: the camera-relative    */
/*              sort of the bloodSplats[] buffer (dists[150], the        */
/*              Q12(80) far-kill + the rng(0, Q12(4)) jitter, :968-1032) */
/*              recycles the nearest `count` splats and spawns           */
/*              ParticleType_2 at pos + rng(-1023,1024)x / rng(-2047,    */
/*              2048)y (:1045-1051), snapped to the floor by              */
/*              Collision_SurfaceGet (killed if the surface is not        */
/*              stainable (func_8005F680, :764-780 — FloorType_Default/  */
/*              None/7) or the floor is below pos->vy - Q12(0.2),        */
/*              :1053-1058), the sheet row rng(0,15), the radius class   */
/*              rng(6,21) (:1070-1075).                                  */
/*   pool       func_800625F4(pos, radius, colorArg, growthArg)          */
/*              (:1861-1882) — ONE ParticleType_4: the position verbatim,*/
/*              field_C.s_0.field_2 = radius (raw), the color remap      */
/*              func_8005F55C(colorArg) -> field_C.s_1.field_1, the      */
/*              sheet row field_B = rng(0,3), field_C.s_1.field_0 = 6,   */
/*              field_10.field_0 = growthArg * Q12(5.0f) — the initial  */
/*              growth state.                                            */
/*   clear      func_8005E70C (:311-344) — frees every slot of types     */
/*              {1,2,3,15,16,17,20,21,22}, clears ALL bloodSplats and    */
/*              D_800C4414. The POOL1 case-46 variant is the FILTERED    */
/*              forward clear (type 1 only, map5_s02_2.c:789-793) — a    */
/*              DIFFERENT law, carried by the row's own kind.            */
/*   per frame  func_8005E89C (:382-676): the D_800C42E8 emitter follow  */
/*              (the CLAMP_CUSTOM velocity toward the chara's current    */
/*              position, +-Q12(1.25)/s, :517-553), then the slot        */
/*              dispatch: case 1 -> func_80060044 (the spray), case 2 ->*/
/*              func_800611C0 (the splat), case 3/4 -> func_80062708     */
/*              (the pool), then the bloodSplats tail (the freed-splat   */
/*              compaction, :657-666).                                   */
/*   spray      func_80060044 (:1091-1415), the ADVANCE half: the age    */
/*              += g_DeltaTime (x4 under extraBloodColor 14, x2 when the */
/*              depth bias == 33, :1107-1118), the death at              */
/*              (u16)age >= 5233 (the slot freed + the emitter refcount  */
/*              --, :1120-1134), the emitter-follow position add         */
/*              (:1136-1140). The DRAW half: the projection, the culls   */
/*              (SZ - bias <= 0 / >> 3 >= OT / |sxy| > 200/160), the     */
/*              screen half-size ((field_1*3 + age*2/327 + (field_0 < 3  */
/*              ? field_1 : 0)) * 224 / SZ, :1163-1166), the 32x32 sheet */
/*              cell u = (field_0 & 7) + 2) << 5, v = MIN(age/327, 7)     */
/*              << 5 with the XOR corner flips (:1168-1265), tpage       */
/*              43 (ABR-1) / 75 (ABR-2), clut (304, color) = (color      */
/*              << 6) | 0x13, the lit path's FOUR stacked quads ([0]/   */
/*              [3] tpage 43, [1]/[2] tpage 75, the func_80055A90 fog-   */
/*              composite pass 1 + the dpcl pass 2 colors, :1337-1364)   */
/*              or the unlit single quad (flat 0xFF - age*16/327).      */
/*   splat      func_800611C0 (:1417-1780+), the ADVANCE half: field_B   */
/*              & 3 == 0 — FALLING: the gravity accumulator (MIN(+      */
/*              g_GravitySpeed >> 2, 0x2000), vy += it; when vy passes   */
/*              the floor y (field_10.s_0.field_2, the spawn's           */
/*              surface floorHeight) the 4-surface stainable test        */
/*              (the radius field_1 << 5 probes; kill or the landed      */
/*              state field_B = 1 + the age rng(0,255), :1452-1502);     */
/*              field_B == 1 — LANDED: the age += dt, at > 0xCC0 ->     */
/*              field_B = 2 + the brightness seed field_3 = 0x80;        */
/*              field_B == 2 — DRYING: the age += dt (capped Q12(50)    */
/*              while the map's data_190 list lives, :1508-1533); else   */
/*              (3, the recycled-splat marker) the age > 0xCC0 frees    */
/*              the slot. The DRAW half: the Q12(20) Manhattan camera   */
/*              cull (:1534-1548), the half-size MIN((age * field_1 *    */
/*              16) / 816, field_1 << 5) (:1549-1557), the floor quad    */
/*              (±half in x/z at the floor y), the 2x8 drying sheet     */
/*              grid u = (!(field_0 & 8)) << 5, v = (field_B == 3 ? 224  */
/*              : MIN(age/408, 7)) << 5 (:1595-1601), the brightness     */
/*              ramps (:1717-1728), the 3-quad lit emission ([0] tpage  */
/*              0x2B ABR-1, [1] tpage 0x4B ABR-2 with the second         */
/*              func_80055A90 color, [2] the [0] copy, :1731-1745).      */
/*   pool       func_80062708 (:1884-2119), the ADVANCE half: the        */
/*              field_A == 3 NPC-linked pools (var_s7 = 0xC OT shift;   */
/*              the free-on-Chara_None rule, :1898-1910); field_B &      */
/*              (1 << 2) — the 2.5 s shrink timer (no draw, :1912-      */
/*              1922); the growth age += dt (capped Q12(45) with the    */
/*              data_190 list, else Q12(5), :1924-1940); the Q12(20)    */
/*              Manhattan cull (:1942-1948); the radius: the full        */
/*              field_C.s_0.field_2 past Q12(5) of age, else the        */
/*              linear ramp + the 4-surface regrow check (the          */
/*              stainable / +-Q12(0.15) floor test snaps the radius     */
/*              back and parks the age at Q12(5), :1950-1993). The DRAW  */
/*              half: the 5x5 world lattice (x - r + (r >> 1) * j, the   */
/*              floor y, z - r + (r >> 1) * i — :1997-2006), the 16     */
/*              8x8-cell quads (u = 224 + j*8, v = sheetRow*32 + i*8,   */
/*              :2008-2063), the corner culls + the merged SZ, the      */
/*              brightness 160 - ((age - Q12(5)) >> 10) min 32 (:2065-  */
/*              2080), the 3-quad lit emission ([0]/[2] clut 147 =      */
/*              (304,2) tpage 43 ABR-1, [1] clut (color << 6) | 0x13    */
/*              tpage 0x4B ABR-2, :2082-2105).                          */
/*   deathspray func_800622B8 (:1803-1859) — the DEATH-ANIMATION blood   */
/*              spray: per animStatus tick the enemy driver fires        */
/*              D_800AE5CC[animStatus+1]-D_800AE5CC[animStatus]          */
/*              ParticleType_3 pool particles scattered around the       */
/*              chara by the D_800AE5F0 row (Rand16 % f0[0] + f0[1]      */
/*              along sin(rot.vy), Rand16 % f0[2] + f0[3] along cos),    */
/*              the surface test ABS_DIFF(floor, chara.vy) > Q12(0.15)   */
/*              frees the slot, the survivors take the radius            */
/*              D_800AE700[animStatus] + Rand16 % (D_800AE700 >> 2),     */
/*              the color remap, field_B = Rng(4,7), the owner npcIdx    */
/*              and the age Rng(0,8191). field_B's bit 2 IS the pool     */
/*              drawer's 2.5 s shrink-timer flag (func_80062708          */
/*              :1912-1922): every death pool spends 0.5-2.5 s           */
/*              invisible (the Rng(0,8191) age starts below Q12(2.5))    */
/*              before materializing as a growing pool on the rows       */
/*              0..3 (field_B -= 4). The 10 engine callers are all       */
/*              combat (air_screamer.c:1799, hanged_scratcher.c:922,     */
/*              romper.c:1069, creeper.c:644/648, stalker.c:1818,        */
/*              puppet_nurse.c:458, larval_stalker.c:732/737,            */
/*              groaner.c:1036) — out of the cutscene corpus; the        */
/*              module law + the queue hand are the port's rows.         */
/*   roomreset  func_8005E650 (:283-309) — the per-boot room reset       */
/*              (GameBoot_InGameInit, game_boot.c:297): EVERY slot's     */
/*              field_A = 0 (unlike the FILTERED func_8005E70C clear),   */
/*              every bloodSplat = NO_VALUE, g_Particle_ActiveCount = 0, */
/*              D_800C4414 = 0, then the overlay's initWorldObjects().   */
/*   type-3     the func_80062708 draw deltas vs the type-4 pool:        */
/*              var_s7 = 0xC (the +0xC OT bucket bias, :1900/:2100/      */
/*              :2111) and the advance-head free when the owner's model  */
/*              is Chara_None (:1898-1910).                              */
/*   buffer     g_Particle_Buffer[MAP_PARTICLE_COUNT_MAX] (particle.c:  */
/*              43) + g_Particle_BloodSplats[MAP_BLOOD_SPLAT_COUNT_MAX] */
/*              (:44) — PER-MAP sizes (300/150 map6_s04.h:32-33, 200/150*/
/*              map3_s00.h:21-22 / map5_s02.h:29-30 / map7_s03.h:47-48);*/
/*              Particle_FreeSlotGet starts at g_Particle_ActiveCount   */
/*              and wraps (env_effects.c:346-380). The PoC carries ONE   */
/*              global buffer at the corpus max (300/150).              */
/*   sheet      ALL THREE prims read the BLD.TIM boot atlas (VRAM (704, */
/*              0) tpage 11, the 16-row CLUT block (304..319, 0..15) —   */
/*              b_konami.c:43 / env_effects.c:125-128): the spray u      */
/*              64..191, the splat u 0..63, the pool u 224..255, the    */
/*              clut row = the func_8005F55C remap 0..9 (src/            */
/*              blood_bld_data.h, tools/extract_blood_tim.py). There is  */
/*              NO blood-specific TIM (BLOOD.TIM is the ACID family's   */
/*              own sheet at VRAM (832,0) tpage 13 — acid_tim_data.h).   */
/*   cutscene   the corpus rows (W181, the CS-P audit's §B.1): AMUSE1    */
/*              case 2 (the red-liquid throw — func_800E73B4            */
/*              map6_s04_2.c:3878-3905 re-fired every tick while the    */
/*              case-2 timer is in (Q12(6), Q12(8)), the pos = Harry's  */
/*              right-hand bone + (10,-17,30) Q8, (…, 9, 15) on USA),    */
/*              LAST3 case 49 (the birth spurts — every 0.2-0.3 s       */
/*              while the 418->498 timer advances, pos = NPC0 + (0.2,   */
/*              -0.9, 0.2) Q12, (…, 8, 1), map7_s03_3.c:6460-6471, the   */
/*              case-50 clear :6487), HP1F03 case 0 (three pools        */
/*              (95.8, 0, 101.27)/(96.05, 0, 101.07)/(96.1, 0, 100.68),  */
/*              radius 0x48, color 2, growth 1, map3_s00_2.c:163-165),   */
/*              POOL1 case 21 + case 45 (the skip-tail twin, guarded   */
/*              D_800D94F4 == 1 — the only route to case 43+ is the    */
/*              pre-switch skip gate :504-507, on which case 44's !   */
/*              guard sets 1, so the guard PASSES on every route that */
/*              reaches it; the linear walk ends at case 42's reset)  */
/*              — the pool (139.3, 0, 23.6), radius 120, color 3,      */
/*              growth 1, map5_s02_2.c:650/:781) + the case-46        */
/*              FILTERED type-1 clear (:789-793).                     */
/*                                                                      */
/* PoC architecture (the fire family's split): the TICK (30 Hz) runs     */
/* the emitter follow, the per-slot advance and records each live       */
/* particle's draw-frame state (the world position, the sheet cell, the */
/* size class, the color row, the ages); the RENDER (sh1_water.c pass 2, */
/* blood_collect) projects, computes the screen-space sizes / the pool   */
/* lattice corners, applies the culls / the OT buckets / the two        */
/* func_80055A90 colors, and the fire blit (sh1_render.c fire_blit_quad,*/
/* sheets 7/8/9 = the blood BLD regions) rasterizes. The engine's        */
/* Collision_SurfaceGet needs the IPD collision mesh the PoC does not   */
/* load — the FLAT-FLOOR stand-in (the floor = the spawn's own y, every */
/* surface stainable, the drool/glass precedent) is documented at each  */
/* site. The engine's own projections run from the PLAYER's integer     */
/* position (func_8005E89C posX/Y/Z); the PoC projects from the real    */
/* camera (the fire family's documented deviation).                     */
/* ==================================================================== */

#define BLOOD_COUNT_MAX      300   /* MAP_PARTICLE_COUNT_MAX (map6_s04.h:32, the corpus max) */
#define BLOOD_SPLAT_COUNT    150   /* MAP_BLOOD_SPLAT_COUNT_MAX (the corpus max) */
#define BLOOD_EMITTERS       24    /* ARRAY_SIZE(D_800C42E8), env_effects.c:98 */
#define BLOOD_TS30           136   /* TIMESTEP_30_FPS = g_DeltaTime          */
#define BLOOD_TS30_STALL     273   /* the V_BLANKS_MAX stall dt (fire parity) */
#define BLOOD_GRAVITY30      1337  /* g_GravitySpeed = (526 * 10419) >> 12   */
#define BLOOD_GRAVITY_STALL  2675  /* vCount 1052 -> (1052 * 10419) >> 12    */
#define BLOOD_OT_SIZE        2048  /* ORDERING_TABLE_SIZE                     */
#define BLOOD_GEOM_SCREEN    224   /* gte_ReadGeomScreen = SCREEN_GEOM_DIST   */
#define BLOOD_SPRAY_DEATH    5233  /* the spray's age death, env_effects.c:1120 */
#define BLOOD_SEED_DEFAULT   1u
/* the decomp's fixed-point macros, verbatim (fixed_point.h / arithmetic.h) */
#define BLOOD_Q12F(f)          ((int32_t)((float)(f) * 4096.0f))
#define BLOOD_Q12(x)           ((int32_t)((x) << 12))
#define BLOOD_Q12_MULT(a, b)   ((int32_t)(uint32_t)(((uint64_t)(uint32_t)(a) * (uint64_t)(uint32_t)(b)) & 0xFFFFFFFFu) >> 12)
#define BLOOD_Q12_MULT_PRECISE(a, b) ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> 12))
#define BLOOD_MIN(a, b)        (((a) < (b)) ? (a) : (b))
#define BLOOD_MAX(a, b)        (((a) > (b)) ? (a) : (b))
#define BLOOD_CLAMP_LOW(x, lo) (((x) < (lo)) ? (lo) : (x))
#define BLOOD_CLAMP_HIGH(x, hi) (((x) > (hi)) ? (hi) : (x))
#define BLOOD_ABS(x)           (((x) < 0) ? -(x) : (x))
#define BLOOD_Q12_TO_Q8(x)     ((x) >> 4)
#define BLOOD_NO_VALUE         (-1)

/* CLAMP_CUSTOM (func_8005E89C's macro, env_effects.c:384-386) — the
 * emitter follow's velocity clamp, VERBATIM: the macro is the engine's
 * own quirky two-arg expression (both call sites pass the same
 * expression twice — curPtr is &D_800C42E8[i] — so the observable law
 * is a clamp; the raw form is kept for fidelity). */
static int32_t blood_clamp_custom(int32_t a, int32_t b, int32_t lo, int32_t hi) {
    int32_t t1 = (a >= hi) ? hi : b;
    if (t1 < lo) return lo;
    return (b >= hi) ? hi : a;
}

/* the s_Particle fields the blood family touches (map.h:181-257), the
 * PoC split — the two unions kept as RAW BYTES so every width/aliasing
 * the engine's drawers perform (the u16 radius at field_C bytes 2-3,
 * the s32 age at field_10 bytes 0-3 vs the s16 halves) reproduces
 * exactly. Little-endian (the MIPS). */
typedef struct {
    int32_t  x, z;         /* field_0.vx_0 / field_4.vz_4 — Q12 world       */
    int16_t  y;            /* vy_8 — Q12, the s16 store                    */
    uint8_t  type;         /* field_A: 0 free / 1 spray / 2 splat / 4 pool */
    uint8_t  flags;        /* field_B: spray = emitterIdx*4; splat = the
                            * state machine (0 fall/1 land/2 dry/3 hold);
                            * pool = the sheet row (rng 0..3) | 1<<2 the
                            * shrink timer                              */
    uint8_t  c[4];        /* field_C's four bytes (s_1.field_0..3)         */
    uint8_t  t[4];        /* field_10's four bytes (s_0.field_0/field_2, the s32) */
    /* ---- the PoC split of the fused advance+draw ---- */
    uint8_t  draw;        /* emit the quads this frame                    */
    uint8_t  cullKill;    /* W183: the drawer's Manhattan cull KILL (the
                            * recycled-splat law, env_effects.c:1534-1537
                            * — field_B==3 beyond Q12(20) frees the slot;
                            * consumed at the NEXT tick's head, the fused
                            * order's own next-frame effect)             */
    int32_t  wx, wz;      /* the draw-frame world Q12 (post-advance)      */
    int32_t  poolAgeQ12;  /* the pool's field_10.field_0 snapshot (s32)   */
    int32_t  poolRadius;  /* the pool's field_C.s_0.field_2 snapshot (u16) */
    int32_t  agePre;      /* the PRE-advance age snapshot (the drawers'
                            * field_148/field_168 read, env_effects.c:1107/
                            * 1506 — the size + the color ramps)          */
    /* W233 (families 4-6, the weaponfx module's records): the smoke
     * drawer's own PRE reads — field_158 (the PRE-advance AGE, the
     * half-size ramp's input) and the per-frame temp_s4 (the ONE RNG
     * draw the fused head consumes, needed again by the POST-draw
     * drift block, func_80064334 :2482/:2500-2510/:2601-2623). */
    int32_t  fxAgePre;    /* the smoke's field_158 (the s32 PRE age)      */
    int32_t  fxS4;        /* the smoke's temp_s4 (the fused head's draw)  */
} BloodPart;

static inline int16_t blood_f10_s16_0(const BloodPart *p) {
    return (int16_t)(uint16_t)((uint32_t)p->t[0] | ((uint32_t)p->t[1] << 8));
}
static inline int16_t blood_f10_s16_2(const BloodPart *p) {
    return (int16_t)(uint16_t)((uint32_t)p->t[2] | ((uint32_t)p->t[3] << 8));
}
static inline int32_t blood_f10_s32(const BloodPart *p) {
    return (int32_t)((uint32_t)p->t[0] | ((uint32_t)p->t[1] << 8) |
                     ((uint32_t)p->t[2] << 16) | ((uint32_t)p->t[3] << 24));
}
static inline void blood_f10_set_s32(BloodPart *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p->t[0] = (uint8_t)(u & 0xFF);
    p->t[1] = (uint8_t)((u >> 8) & 0xFF);
    p->t[2] = (uint8_t)((u >> 16) & 0xFF);
    p->t[3] = (uint8_t)((u >> 24) & 0xFF);
}
static inline void blood_f10_add_s32(BloodPart *p, int32_t d) {
    blood_f10_set_s32(p, blood_f10_s32(p) + d);
}
static inline void blood_f10_add_s16_0(BloodPart *p, int32_t d) {
    int32_t v = (int32_t)blood_f10_s16_0(p) + d;   /* the s16 union member add */
    uint32_t u = (uint32_t)(int16_t)(uint16_t)v;   /* the s16 store wrap */
    p->t[0] = (uint8_t)(u & 0xFF);
    p->t[1] = (uint8_t)((u >> 8) & 0xFF);
}
static inline void blood_f10_add_s16_2(BloodPart *p, int32_t d) {
    int32_t v = (int32_t)blood_f10_s16_2(p) + d;   /* the s16 union member add */
    uint32_t u = (uint32_t)(int16_t)(uint16_t)v;   /* the s16 store wrap */
    p->t[2] = (uint8_t)(u & 0xFF);
    p->t[3] = (uint8_t)((u >> 8) & 0xFF);
}
static inline int16_t blood_fC_s16_0(const BloodPart *p) {  /* s_0.field_0 */
    return (int16_t)(uint16_t)((uint32_t)p->c[0] | ((uint32_t)p->c[1] << 8));
}
static inline uint16_t blood_fC_u16_2(const BloodPart *p) {  /* s_0.field_2 */
    return (uint16_t)((uint32_t)p->c[2] | ((uint32_t)p->c[3] << 8));
}
static inline void blood_fC_set_u16_2(BloodPart *p, uint16_t v) {
    p->c[2] = (uint8_t)(v & 0xFF);
    p->c[3] = (uint8_t)((v >> 8) & 0xFF);
}

/* s_800C42E8 (env_effects.c:96-99): the emitter slots the spray
 * particles follow — field_0 = the refcount/flags (0 free; bit0 the
 * spray count, bit1 the splat hold), field_1 = the npc idx (6 = the
 * player), field_4/2/8 = the tracked Q12 position. */
typedef struct {
    uint8_t  field_0;
    uint8_t  field_1;
    int32_t  field_4;      /* x */
    int32_t  field_2;      /* y */
    int32_t  field_8;      /* z */
    /* the per-frame follow velocities (the scratch field_34/64/94[idx]) */
    int32_t  velX, velY, velZ;
    /* the PoC's follow target (the engine reads the live chara's
     * position; the walk feeds the DMS track sample — the bone-emitter
     * stand-in, see the header) */
    int32_t  tgtX, tgtY, tgtZ;
} BloodEmitter;

typedef struct {
    BloodPart   p[BLOOD_COUNT_MAX];
    int         splats[BLOOD_SPLAT_COUNT];   /* bloodSplats[].field_0 (the slot idx / NO_VALUE) */
    int         splatCount;                  /* g_MapOverlayHdr.bloodSplatCount */
    int         activeCount;                 /* g_Particle_ActiveCount */
    BloodEmitter em[BLOOD_EMITTERS];         /* D_800C42E8 */
    uint32_t    rngSeed;                      /* g_RngSeed */
    int         enabled;
    int         ticksDone;
    double      lastTickT;
    int         liveCount;                    /* diagnostic */
    int32_t     dt, gravity;                  /* this tick's g_DeltaTime / g_GravitySpeed */
    int32_t     emFloorY;                     /* the flat-floor stand-in's floor y */
} Blood;

/* *data_190 (the overlay header's flag pointer -> sharedData_800DFB70_0_s00,
 * particle.c:3761-3802/:606-616): 1 iff the active particle weather is the
 * explicit 5/6 family (or a settled class-2 target), else 0. The corpus's
 * blood rooms are INDOOR (no weather) -> 0: the pools park at Q12(5) and
 * NEVER fade (env_effects.c:1926-1939). The weather writers in sh1_rain.c
 * keep it live; the default 0 is the indoor corpus's own state. */
static int g_bloodData190 = 0;
void sh1_blood_set_data190(int v) { g_bloodData190 = v ? 1 : 0; }
int  sh1_blood_data190(void)      { return g_bloodData190; }

/* ---- RNG: main/rng.c 1:1 (the fire's stream discipline) --------------- */
static uint32_t blood_rng(Blood *B) {
    B->rngSeed = B->rngSeed * 1664525u + 1013904223u;
    return B->rngSeed;
}
static int blood_rand16(Blood *B) {            /* Rng_Rand16 = Rand32 >> 17 */
    return (int)(blood_rng(B) >> 17);
}
/* Rng_GenerateUInt/Int(rand, low, high) (rng.h:62-73): Rand16 % range + low;
 * an empty/inverted range would divide by zero on the MIPS too — guarded. */
static int blood_gen(Blood *B, int lo, int hi) {
    int32_t n = (int32_t)(((uint32_t)hi - (uint32_t)lo) + 1u);
    if (n <= 0) return lo;
    return (int)((uint32_t)blood_rand16(B) % (uint32_t)n) + lo;
}
static int32_t blood_add_gen(Blood *B, int32_t base, int lo, int hi) {
    return base + blood_gen(B, lo, hi);
}
static inline int16_t blood_s16(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFFu); }

/* ---- Particle_FreeSlotGet (env_effects.c:346-380) — 1:1 ---------------- */
static int blood_free_slot(Blood *B, uint8_t type) {
    int partIdx = B->activeCount;
    int i;
    for (i = 0; i < BLOOD_COUNT_MAX; i++, partIdx++) {
        if (partIdx >= BLOOD_COUNT_MAX) partIdx = 0;   /* wrap */
        if (B->p[partIdx].type == 0) break;
    }
    if (i == BLOOD_COUNT_MAX) return BLOOD_NO_VALUE;    /* NO_VALUE */
    B->p[partIdx].type = type;
    B->activeCount = partIdx + 1;
    return partIdx;
}

/* ---- func_8005F55C — the blood color remap, 1:1 (env_effects.c:678-762).
 * extraBloodColor = the cheat-menu option (g_GameWork.config.extraBloodColor;
 * the port carries the default 0 — the W181 corpus has no cheat rows). */
static int g_bloodExtraColor = 0;

static int blood_color_remap(int arg0) {
    if (arg0 == 15) return 0;
    switch (g_bloodExtraColor) {
        case 3:  return 6;
        case 6:  return 7;
        case 9:  return 5;
        case 12: return 4;
        case 13: return 0;
    }
    switch (arg0) {
        case 4: return 9;
        case 1:
        case 14:
            switch (g_bloodExtraColor) {
                case 5:  return 7;
                case 2:  return 6;
                case 8:  return 5;
                case 11: return 4;
                default: return 0;
            }
        case 5:
        case 8:
        case 12: return 6;
        case 10: return 7;
    }
    switch (g_bloodExtraColor) {
        case 1:
        case 2:  return 6;
        case 4:
        case 5:  return 7;
        case 7:
        case 8:  return 5;
        case 10:
        case 11: return 4;
    }
    return 0;
}

/* ---- func_8005F680 — the stainable-floor test (env_effects.c:764-780).
 * The PoC's flat-floor stand-in reports EVERY surface stainable (the
 * drool/glass precedent: no IPD collision mesh); the type survives as
 * the documented data law. W183: func_8005F680 returns TRUE = NOT
 * stainable = the KILL answer (FloorType_Default/None/7 — the
 * engine's own floors at :768-776) — "every surface stainable" is
 * therefore the FALSE answer (0), at BOTH the spawn site and the
 * landing twin (the old body returned 1, killing every floor splat
 * at birth and contradicting the module's own documented stand-in
 * and its landing-site twin). */
static int blood_floor_stainable(int32_t floorHeight, int32_t vyQ12) {
    (void)floorHeight; (void)vyQ12;
    return 0;   /* stainable — the stand-in's own floor (func_8005F680 false) */
}

/* Collision_SurfaceGet's stand-in: the flat floor at the last spawn's
 * own y (the cutscene sites all spawn at floor level; the corpus's
 * sizes 8/9 floor-splat count is 0 — the stand-in never fires there,
 * the combat sites are out of corpus scope). */
static int32_t blood_floor_height(Blood *B, int32_t x, int32_t z) {
    (void)x; (void)z;
    return B->emFloorY;
}

/* ---- func_8005F6B0 — the SPLASH, 1:1 (env_effects.c:782-1089).
 * charaNpcIdx: the emitter's npc idx (Chara_NpcIdxGet); charaId: the
 * model id (the SplitHead/Floatstinger special cases); cx/cy/cz: the
 * chara's position + collision offset Q12 (the emitter claim + the
 * follow target — the engine's chara->position read each tick). */
#define BLOOD_CHARA_SPLITHEAD     1
#define BLOOD_CHARA_FLOATSTINGER  2

static void blood_splash(Blood *B, int32_t px, int32_t py, int32_t pz,
                         int32_t arg2, int32_t arg3,
                         int charaId, int charaNpcIdx,
                         int32_t cx, int32_t cy, int32_t cz) {
    int32_t dists[150];
    int32_t newPosX, newPosZ;
    int var_s5, unkCount, count;
    int i, j, k;

    if (g_bloodExtraColor == 14) {
        arg3 = 5;
    } else {
        arg3 = blood_color_remap(arg3);
    }

    /* the size table (env_effects.c:808-870) — verbatim */
    switch (arg2) {
        case 1:  var_s5 = 1; count = 0;                  unkCount = 6;   break;
        case 2:  var_s5 = 2; count = 1;                  unkCount = 12;  break;
        case 3:  var_s5 = 3; count = blood_gen(B, 1, 2); unkCount = 18;   break;
        case 4:  var_s5 = 3; count = blood_gen(B, 1, 4); unkCount = 24;   break;
        case 5:  var_s5 = 4; count = blood_gen(B, 2, 5); unkCount = 0x1E; break;
        case 6:  var_s5 = 4; count = blood_gen(B, 1, 8); unkCount = 36;   break;
        case 7:  var_s5 = 5; count = blood_gen(B, 2, 9); unkCount = 42;   break;
        case 8:  var_s5 = 3; count = 0;                  unkCount = 16;   break;
        case 9:  var_s5 = 1; count = 0;                  unkCount = 16;   break;
        default: var_s5 = 0; count = 0;                  unkCount = 0;   break;
    }

    if (g_bloodExtraColor == 14) {
        count = 0;
    }

    /* the emitter slot claim (:877-904) */
    if (arg2 != 8) {
        for (i = 0; i < BLOOD_EMITTERS; i++) {
            if (B->em[i].field_0 == 0) break;
        }
        if (charaId == BLOOD_CHARA_SPLITHEAD) {
            i = BLOOD_EMITTERS;
        }
        if (i != BLOOD_EMITTERS) {
            B->em[i].field_0 = 1;
            B->em[i].field_1 = (uint8_t)charaNpcIdx;
            B->em[i].field_4 = cx;
            B->em[i].field_2 = cy;
            B->em[i].field_8 = cz;
            B->em[i].tgtX = cx; B->em[i].tgtY = cy; B->em[i].tgtZ = cz;
        }
    } else {
        i = BLOOD_EMITTERS;
    }
    B->emFloorY = py;                    /* the flat-floor stand-in */

    /* the spray quads (:906-956) */
    for (j = 0; j < var_s5; j++) {
        int partIdx = blood_free_slot(B, 1);
        if (getenv("FOGPOC_ITDBG"))
            fprintf(stderr, "ITDBG spray spawn: tick=%d slot=%d\n",
                    B->ticksDone, partIdx);
        if (partIdx == BLOOD_NO_VALUE) return;
        BloodPart *p = &B->p[partIdx];
        memset(p, 0, sizeof(*p));
        p->type = 1;
        if (arg2 != 9) {
            p->x = blood_add_gen(B, px, -255, 256);
            p->y = blood_s16(blood_add_gen(B, py, -255, 256));
            p->z = blood_add_gen(B, pz, -255, 256);
        } else {
            p->x = px;
            p->y = blood_s16(py);
            p->z = pz;
        }
        if (blood_gen(B, 0, 1) != 0) {           /* 1 in 2 chance */
            p->c[0] = (uint8_t)(blood_gen(B, 0, 2) + (blood_gen(B, 0, 7) * 8));
        } else {
            p->c[0] = (uint8_t)(blood_gen(B, 3, 4) + (blood_gen(B, 0, 1) * 8));
        }
        p->c[1] = (uint8_t)unkCount;
        p->c[2] = (uint8_t)arg3;
        p->flags = (uint8_t)(i * 4);
        p->t[0] = (uint8_t)blood_gen(B, 0, 255);
        if (charaId == BLOOD_CHARA_FLOATSTINGER) {
            p->c[3] = 96;
        } else {
            p->c[3] = 32;
        }
        if (arg2 == 9) {
            p->c[3] = 33;
        }
    }

    if (count == 0) return;

    /* the floor-splat half (:958-1083). The engine's camera-relative
     * distance sort needs vwGetViewPosition; the PoC ticks BEFORE the
     * render (no camera yet) — the sort is run on the SPLAT POSITIONS'
     * own distance from the SPLASH ORIGIN (the camera proxy, the
     * document choice: the recycling order only matters when the
     * splat buffer overflows, which the corpus never reaches — 0-2
     * splats at once). */
    {
        int32_t camX = px, camZ = pz;
        for (j = 0; j < B->splatCount; j++) {
            if (B->splats[j] == BLOOD_NO_VALUE) {
                dists[j] = INT_MAX;
            } else {
                BloodPart *s = &B->p[B->splats[j]];
                if (s->flags != 2) {
                    dists[j] = 0;               /* Q12(0.0f) */
                } else {
                    newPosX = BLOOD_ABS(camX - s->x);
                    newPosZ = BLOOD_ABS(camZ - s->z);
                    dists[j] = BLOOD_MAX(newPosX, newPosZ) +
                               (BLOOD_MIN(newPosX, newPosZ) >> 1);
                    if (dists[j] > BLOOD_Q12(80)) {
                        s->type = 0;            /* the far kill */
                        B->splats[j] = BLOOD_NO_VALUE;
                        dists[j] = INT_MAX;
                    } else {
                        dists[j] += blood_gen(B, 0, BLOOD_Q12(4) - 1);
                    }
                }
            }
        }
        for (j = 0; j < count; j++) {
            if (dists[j] != INT_MAX) {
                for (k = j + 1; k < B->splatCount; k++) {
                    int32_t curDist = dists[j];
                    if (dists[k] <= curDist) continue;
                    dists[j] = dists[k];
                    dists[k] = curDist;
                    unkCount = B->splats[j];
                    B->splats[j] = B->splats[k];
                    B->splats[k] = unkCount;
                    if (dists[j] == INT_MAX) break;
                }
                if (dists[j] == 0) {           /* Q12(0.0f) */
                    count = j;
                    break;
                }
            }
        }
    }

    unkCount = 0;
    for (j = 0; j < count; j++) {
        if (B->splats[j] != BLOOD_NO_VALUE) {
            BloodPart *s = &B->p[B->splats[j]];
            s->flags = 3;                       /* the recycled-splat marker */
            blood_f10_set_s32(s, 0);             /* field_10.field_0 = 0 */
            B->splats[j] = BLOOD_NO_VALUE;
        }
        int partIdx = blood_free_slot(B, 2);
        if (partIdx == BLOOD_NO_VALUE) return;
        BloodPart *p = &B->p[partIdx];
        memset(p, 0, sizeof(*p));
        p->type = 2;
        p->flags = (uint8_t)(i * 4);
        p->x = blood_add_gen(B, px, -1023, 1024);
        p->y = blood_s16(blood_add_gen(B, py, -2047, 2048));
        p->z = blood_add_gen(B, pz, -1023, 1024);

        /* Collision_SurfaceGet + the stainable test (:1053-1058) — the
         * flat-floor stand-in: every surface stainable at the emitter's
         * own floor y; the floor-below-pos kill never fires (the corpus
         * sites spawn at floor level). */
        {
            int32_t floorHeight = blood_floor_height(B, p->x, p->z);
            if (blood_floor_stainable(floorHeight, p->y) ||
                floorHeight < (py - BLOOD_Q12F(0.2f))) {
                p->type = 0;                    /* the kill */
            } else {
                if (floorHeight < p->y) {
                    p->y = blood_s16(floorHeight);
                    unkCount++;
                    unkCount--;                 /* the engine's own @hack */
                }
                /* field_10.s_0.field_0 = -(Rng_Rand16() & 0x800) (the fall
                 * speed accumulator) + .field_2 = floorHeight (the floor
                 * y) — ONE RNG draw, the s32 store via the two s16 halves */
                blood_f10_set_s32(p, ((int32_t)(int16_t)-(blood_rand16(B) & 0x800)) |
                                     ((int32_t)(uint16_t)(int16_t)floorHeight << 16));
                p->c[0] = (uint8_t)blood_gen(B, 0, 15);
                p->c[2] = (uint8_t)arg3;
                p->c[1] = (uint8_t)blood_gen(B, 6, 21);
                B->splats[j] = partIdx;
                unkCount++;
            }
        }
    }

    if (unkCount != 0 && i != 24) {
        B->em[i].field_0 += 2;                  /* D_800C42E8[i].field_0 += 2 */
    }
}

/* ---- func_800625F4 — the POOL spawn, 1:1 (env_effects.c:1861-1882) ----- */
static void blood_pool_spawn(Blood *B, int32_t px, int32_t py, int32_t pz,
                             int32_t radius, int32_t colorArg, int32_t growthArg) {
    int var = blood_color_remap(colorArg);
    int idx = blood_free_slot(B, 4);
    if (idx == BLOOD_NO_VALUE) return;
    BloodPart *p = &B->p[idx];
    memset(p, 0, sizeof(*p));
    p->type = 4;
    p->x = px;
    p->y = blood_s16(py);
    p->z = pz;
    blood_fC_set_u16_2(p, (uint16_t)radius);    /* field_C.s_0.field_2 = angle */
    p->c[1] = (uint8_t)var;                     /* field_C.s_1.field_1 */
    p->flags = (uint8_t)blood_gen(B, 0, 3);     /* field_B = rng(0,3) */
    p->c[0] = 6;                                /* field_C.s_1.field_0 = 6 */
    blood_f10_set_s32(p, growthArg * BLOOD_Q12F(5.0f));
    B->emFloorY = py;                           /* the flat-floor stand-in */
}

/* ---- func_800622B8 — the DEATH-BLOOD spray, 1:1 (env_effects.c:1803-1859)
 * The engine signature is (s32 unused, s_SubCharacter* chara, s32
 * animStatus, s32 arg3); the PoC feeds the chara position/rotation/npcIdx
 * directly (the DMS-track stand-in, the splash family's own precedent —
 * no chara layer at module level). RNG STREAM (the verbatim order): per
 * particle — the slot claim, then TWO raw Rng_Rand16 draws (the s3/s2
 * scatter), then on the SURVIVING slots only — one more Rand16 (the
 * radius jitter), Rng_GenerateUInt(4,7) (the sheet row + the shrink bit),
 * Rng_GenerateUInt(0,8191) (the age); a floor-fail slot consumes ONLY
 * the two scatter draws (the else branch never runs, :1844-1847). */

/* D_800AE5CC[18] s16 (env_effects.c:42-49) — hex-verbatim. The per-
 * animStatus count = CC[animStatus+1] - CC[animStatus]; the scatter row
 * base = CC[animStatus] (+ i - 1 into the F0 table, :1820/:1829). */
static const int16_t k_bloodDeathCC[18] = {
    0x0,  0x1,  0x4,  0x7,
    0x09, 0xB,  0xD,  0xF,
    0x11, 0x14, 0x17, 0x18,
    0x19, 0x1C, 0x1E, 0x20,
    0x22, 0x0
};
/* D_800AE5F0[136] s16 (env_effects.c:53-88) — hex-verbatim: 34 rows of
 * (mod1, off1, mod2, off2), the s3/s2 scatter around the chara. */
static const int16_t k_bloodDeathF0[136] = {
    0x0001, 0x0000, 0x0001, 0x0000, 0x0360, 0x00C0, 0x03E0, 0xFD90,
    0x03E0, 0xFC20, 0x0320, 0xFE50, 0x09C0, 0xF950, 0x0100, 0xFFE0,
    0x0160, 0x05E0, 0x01C0, 0xFE30, 0x0360, 0x00F0, 0x02C0, 0xFDB0,
    0x0360, 0xFD70, 0x02C0, 0xFE40, 0x0640, 0x0130, 0x0220, 0xFF40,
    0x04E0, 0xFFA0, 0x02A0, 0xFEC0, 0x04E0, 0xFAC0, 0x0280, 0xFE70,
    0x05DC, 0xFCAE, 0x00C8, 0xFF9C, 0x0300, 0xFCB0, 0x02C0, 0x00C0,
    0x06E0, 0xFFC0, 0x01E0, 0xFF70, 0x0340, 0x00A0, 0x0360, 0xFF70,
    0x06E0, 0xFAA0, 0x0160, 0xFFC0, 0x03A0, 0x0070, 0x0320, 0xFD10,
    0x07A0, 0xF9F0, 0x0160, 0xFEF0, 0x0CC0, 0xFD90, 0x0100, 0xFFF0,
    0x04C0, 0x0080, 0x01C0, 0xFF00, 0x0400, 0xFD40, 0x0260, 0xFEA0,
    0x01C0, 0x0D40, 0x0180, 0x0070, 0x05A0, 0x01F0, 0x0B32, 0xFAD0,
    0x0AA0, 0xFAB0, 0x0200, 0xFF10, 0x05A0, 0xFE90, 0x0160, 0xFF20,
    0x0620, 0xFC80, 0x0140, 0xFF30, 0x0620, 0x0120, 0x0240, 0xFE70,
    0x0A20, 0x0090, 0x00E0, 0xFF70, 0x0140, 0x0920, 0x00E0, 0xFF70,
    0x0580, 0x0180, 0x0220, 0xFDF0, 0x0580, 0xFD80, 0x0220, 0xFE20,
    0x0300, 0x12E0, 0x02E0, 0x00F0, 0x0AE0, 0x0B60, 0x02E0, 0x0210,
    0x08A0, 0xEDF0, 0x02A0, 0x0220, 0x0300, 0xEDA0, 0x02E0, 0xFD70
};
/* D_800AE700[16] u8 (env_effects.c:90-95) — hex-verbatim: the base pool
 * radius per animStatus (the jitter's modulus is the base >> 2, :1850). */
static const uint8_t k_bloodDeath700[16] = {
    0x64, 0x48, 0x48, 0x3C, 0x3C, 0x6E, 0x6E, 0x6E,
    0x3A, 0x50, 0x3C, 0x3C, 0x48, 0x5E, 0x64, 0x64
};

static void blood_deathspray_spawn(Blood *B, int32_t cx, int32_t cy,
                                   int32_t cz, int32_t rotY, int animStatus,
                                   int32_t colorArg, int npcIdx) {
    int32_t i;
    if (g_bloodExtraColor == 14) {
        return;                                 /* :1812 */
    }
    colorArg = blood_color_remap(colorArg);     /* :1818 func_8005F55C */
    B->emFloorY = cy;   /* the flat-floor stand-in: Collision_SurfaceGet
                         * answers the chara's own floor y (the combat
                         * sites die standing on it), so the ABS_DIFF
                         * test below measures 0 — the corpus stand-in's
                         * own documented floor law (the splat twin) */
    i = (int32_t)k_bloodDeathCC[animStatus + 1] -
        (int32_t)k_bloodDeathCC[animStatus];    /* :1820 */
    while (i > 0) {
        int partIdx = blood_free_slot(B, 3);    /* ParticleType_3, :1823 */
        int32_t temp_s0, temp_s3, temp_s2, f0;
        if (partIdx == BLOOD_NO_VALUE) break;
        BloodPart *p = &B->p[partIdx];
        temp_s0 = ((int32_t)k_bloodDeathCC[animStatus] + i) - 1;  /* :1829 */
        f0 = temp_s0 * 4;
        temp_s3 = blood_rand16(B) % (int)k_bloodDeathF0[f0] +
                  (int)k_bloodDeathF0[f0 + 1];                    /* :1831 */
        temp_s2 = blood_rand16(B) % (int)k_bloodDeathF0[f0 + 2] +
                  (int)k_bloodDeathF0[f0 + 3];                    /* :1832 */
        p->x = cx + BLOOD_Q12_MULT(temp_s3, sh_math_sin(rotY)) -
                   BLOOD_Q12_MULT(temp_s2, sh_math_cos(rotY));    /* :1834 */
        p->y = blood_s16(cy);                                     /* :1837 */
        p->z = cz + BLOOD_Q12_MULT(temp_s3, sh_math_cos(rotY)) +
                   BLOOD_Q12_MULT(temp_s2, sh_math_sin(rotY));    /* :1838 */
        /* Collision_SurfaceGet (:1842) + ABS_DIFF(floor, chara.vy) >
         * Q12(0.15) -> the freed slot (:1844-1847) — the flat-floor
         * stand-in's test (floor == emFloorY == cy, diff 0: every slot
         * survives; the engine frees the slot whose scatter point
         * stands over a surface > 15 cm from the chara's feet). */
        {
            int32_t floorHeight = blood_floor_height(B, p->x, p->z);
            if (BLOOD_ABS(floorHeight - cy) > BLOOD_Q12F(0.15f)) {
                p->type = 0;                     /* field_A = 0, the free */
            } else {
                blood_fC_set_u16_2(p, (uint16_t)(
                    (int)k_bloodDeath700[animStatus] +
                    (blood_rand16(B) %
                     ((int)k_bloodDeath700[animStatus] >> 2)))); /* :1850 */
                p->c[1] = (uint8_t)colorArg;      /* field_C.s_1.field_1 */
                p->flags = (uint8_t)blood_gen(B, 4, 7);          /* :1852 */
                p->c[0] = (uint8_t)npcIdx;        /* Chara_NpcIdxGet, :1853 */
                blood_f10_set_s32(p, blood_gen(B, 0, 8191));     /* :1854 */
            }
        }
        i--;
    }
}

/* The type-3 advance-head NPC check (func_80062708:1898-1910): the pool
 * frees the frame its owner's model reads Chara_None (the dead/recycled
 * chara slot). The PoC has no NPC table — the registry stand-in is fed
 * by the walk/chara layer (sh1_blood_type3_npc_gone_set), default ALIVE
 * for every idx (all 10 engine callers are combat sites, out of corpus;
 * the queue-fed deathspray rows own their npcIdx). */
static uint8_t g_bloodNpcGone[64];
void sh1_blood_type3_npc_gone_set(int npcIdx, int gone) {
    if (npcIdx >= 0 && npcIdx < 64) g_bloodNpcGone[npcIdx] = gone ? 1 : 0;
}
static int blood_type3_npc_gone(int npcIdx) {
    return (npcIdx >= 0 && npcIdx < 64) ? (int)g_bloodNpcGone[npcIdx] : 0;
}

/* ---- func_8005E70C — the clear, 1:1 (env_effects.c:311-344) ------------ */
static void blood_clear(Blood *B) {
    for (int i = 0; i < BLOOD_COUNT_MAX; i++) {
        switch (B->p[i].type) {
            case 1: case 2: case 3:
            case 15: case 16: case 17:
            case 20: case 21: case 22:
                B->p[i].type = 0;
                break;
        }
    }
    for (int i = 0; i < B->splatCount; i++) {
        B->splats[i] = BLOOD_NO_VALUE;
    }
    /* D_800C4414 = 0 — the blood family sets no bit of its own; the
     * emitter slots are NOT cleared by the engine's clear (D_800C42E8
     * survives, reclaimed by the refcount law) */
}

/* the POOL1 case-46 FILTERED forward clear (map5_s02_2.c:789-793): the
 * type-1 (spray) slots only */
static void blood_clear_spray(Blood *B) {
    for (int i = 0; i < BLOOD_COUNT_MAX; i++) {
        if (B->p[i].type == 1) B->p[i].type = 0;
    }
}

/* ---- func_8005E650 — the ROOM-RESET boot clear, 1:1 (env_effects.c:
 * 283-309; the caller GameBoot_InGameInit, game_boot.c:297 — the
 * per-boot in-game init). DIFFERENT from func_8005E70C (the walk's
 * bloodClear rows, the type-FILTERED clear): this one frees EVERY slot
 * regardless of type, clears every bloodSplat, resets
 * g_Particle_ActiveCount and D_800C4414, then calls the overlay's
 * initWorldObjects. PoC stand-ins: the ONE global buffer at the corpus
 * max (the module header's own law); D_800C4414 — the blood family sets
 * no bit of its own (the blood_clear note); initWorldObjects — the
 * room-only rip carries no map-overlay world-object callbacks (the
 * documented no-op; the map1_s00 EventFlag_72 world object — the type-31
 * flare ring's own site — is armed by the walk, not the boot). */
void sh1_blood_boot_reset(Blood *B) {
    int i;
    for (i = 0; i < BLOOD_COUNT_MAX; i++) {
        B->p[i].type = 0;                    /* field_A = 0, ALL slots */
    }
    for (i = 0; i < B->splatCount; i++) {
        B->splats[i] = BLOOD_NO_VALUE;       /* bloodSplats[i].field_0 */
    }
    B->activeCount = 0;                      /* g_Particle_ActiveCount */
    /* D_800C4414 = 0 — the module's documented stand-in (no bit of the
     * flag byte belongs to the blood family). */
    /* g_MapOverlayHdr.initWorldObjects() — the documented no-op. */
}

/* ---- func_80060044's ADVANCE half — the spray (env_effects.c:1107-1140) */
static void blood_spray_advance(Blood *B, int idx) {
    BloodPart *p = &B->p[idx];
    int temp_a1 = p->flags >> 2;                /* field_B >> 2 = the emitter */
    p->agePre = (int32_t)(int16_t)(uint16_t)((uint32_t)p->t[0] |
                                             ((uint32_t)p->t[1] << 8));

    if (g_bloodExtraColor == 14) {
        blood_f10_add_s16_0(p, (int32_t)(uint16_t)B->dt * 4);
    } else if (p->c[3] == 33) {
        blood_f10_add_s16_0(p, (int32_t)(uint16_t)B->dt * 2);
    } else {
        blood_f10_add_s16_0(p, B->dt);
    }

    if ((uint16_t)blood_f10_s16_0(p) >= BLOOD_SPRAY_DEATH) {
        if (getenv("FOGPOC_ITDBG"))
            fprintf(stderr, "ITDBG spray die: tick=%d age=%d\n",
                    B->ticksDone, (int)(uint16_t)blood_f10_s16_0(p));
        p->type = 0;
        if (temp_a1 != 24) {
            if (B->em[temp_a1].field_0 & 1) {
                B->em[temp_a1].field_0 -= 1;
            }
        }
        return;
    }

    if (temp_a1 != 24) {
        p->x += B->em[temp_a1].velX;
        p->y = blood_s16((int32_t)p->y + B->em[temp_a1].velY);
        p->z += B->em[temp_a1].velZ;
    }
}

/* ---- func_800611C0's ADVANCE half — the splat (env_effects.c:1429-1502) */
static int blood_splat_advance(Blood *B, int idx) {
    BloodPart *p = &B->p[idx];
    int32_t idx0;
    p->agePre = blood_f10_s32(p);              /* field_168's own read */

    if (!(p->flags & 0x3)) {
        /* FALLING */
        idx0 = p->flags >> 2;
        if (idx0 != 24) {
            p->x += B->em[idx0].velX;
            p->y = blood_s16((int32_t)p->y + B->em[idx0].velY);
            p->z += B->em[idx0].velZ;
        }
        /* the gravity accumulator (field_10.s_0.field_0, the s16 half) */
        {
            int32_t acc = (int32_t)blood_f10_s16_0(p) + (B->gravity >> 2);
            if (acc > 0x2000) acc = 0x2000;
            uint16_t u = (uint16_t)(int16_t)acc;
            p->t[0] = (uint8_t)(u & 0xFF);
            p->t[1] = (uint8_t)((u >> 8) & 0xFF);
        }
        p->y = blood_s16((int32_t)p->y + blood_f10_s16_0(p));

        if ((int32_t)p->y > blood_f10_s16_2(p)) {
            /* the landing: the engine's 4-surface stainable test — the
             * flat-floor stand-in passes every probe (no kill) */
            if (idx0 != 24) {
                if (B->em[idx0].field_0 & (1 << 1)) {
                    B->em[idx0].field_0 -= 2;
                }
            }
            p->y = blood_s16(blood_f10_s16_2(p));
            p->flags = 1;                        /* LANDED */
            blood_f10_set_s32(p, blood_gen(B, 0, 255));
        }
        return 1;
    }

    /* LANDED / DRYING / HOLD (the age = field_10.field_0, the s32) */
    if (p->flags == 2) {
        /* W183 (the data_190 law, env_effects.c:1495-1506): the flag is
         * *g_MapOverlayHdr.data_190 — the DEREFERENCED VALUE (the
         * weather-rain flag sharedData_800DFB70_0_s00, set 1 only by
         * the rain particle system, particle.c:602-618) — NOT a
         * pointer-NULL test. The blood corpus scenes (AMUSE1 / LAST3 /
         * HP1F03 / POOL1) are all interiors: no weather, the flag
         * reads 0 → the drying branch does NOTHING (the age stays
         * frozen at 0xCC0, the brightness stays field_3 = 0x80). The
         * rain branch (age += dt capped Q12(50) + field_168 = 0xCC0)
         * is carried commented verbatim for the record. */
        if (g_bloodData190) {
            blood_f10_add_s32(p, B->dt);
            if (blood_f10_s32(p) > BLOOD_Q12F(50.0f)) {
                blood_f10_set_s32(p, BLOOD_Q12F(50.0f));
            }
            p->agePre = 0xCC0;   /* field_168 = 0xCC0 (:1503) */
        }
    } else {
        blood_f10_add_s32(p, B->dt);
        if (blood_f10_s32(p) > 0xCC0) {
            if (p->flags == 1) {
                blood_f10_set_s32(p, 0xCC0);
                p->flags = 2;
                p->c[3] = 0x80;                 /* the brightness seed */
            } else if (p->flags == 3) {
                p->type = 0;                    /* the recycled splat expires */
                return 0;
            }
        }
    }
    return 1;
}

/* ---- func_80062708's ADVANCE half — the pool (env_effects.c:1898-1993) */
static int blood_pool_advance(Blood *B, int idx) {
    BloodPart *p = &B->p[idx];
    p->agePre = blood_f10_s32(p);

    /* W233 (family 3): the type-3 head law (func_80062708:1898-1910) —
     * the death-spray pool frees the frame its owner's model reads
     * Chara_None (the registry stand-in, default alive). Runs BEFORE
     * the shrink branch, the engine's own head order. */
    if (p->type == 3 && blood_type3_npc_gone((int)p->c[0])) {
        p->type = 0;
        return 0;
    }

    if (p->flags & (1 << 2)) {
        /* the 2.5 s shrink timer — no draw this frame */
        blood_f10_add_s32(p, B->dt);
        if (blood_f10_s32(p) > BLOOD_Q12F(2.5f)) {
            p->flags -= 4;
            blood_f10_set_s32(p, 0);
        }
        return 0;
    }

    /* the growth gate VERBATIM (env_effects.c:1926-1939): the flag is
     * the WEATHER state (sharedData_800DFB70_0_s00 — the heavy
     * rain/snow recipe family, particle.c:3761-3802), NOT a
     * live-object list. data_190 != 0 -> age += dt capped Q12(45);
     * else -> age += dt only while < Q12(5) (the indoor corpus pools
     * PARK at Q12(5) and never fade). */
    if (g_bloodData190) {
        blood_f10_add_s32(p, B->dt);
        if (blood_f10_s32(p) > BLOOD_Q12F(45.0f)) {
            blood_f10_set_s32(p, BLOOD_Q12F(45.0f));
        }
    } else if (blood_f10_s32(p) < BLOOD_Q12F(5.0f)) {
        blood_f10_add_s32(p, B->dt);
    }

    /* the radius: the full field_C.s_0.field_2 past Q12(5) of age, else
     * the linear ramp + the 4-surface regrow check — the flat-floor
     * stand-in passes every probe (the radius never snaps back). W187:
     * the ramp branch's own per-frame Rng_GenerateUInt(0, 1) draw
     * (env_effects.c:1961 — consumed BEFORE the surface probe, every
     * frame a DRAWN pool's pre-advance age is below Q12(5)) lives in the
     * COLLECT (sh1_water.c's pool branch), at the engine's own point:
     * the fused drawer runs it AFTER the Q12(20) Manhattan cull — the
     * cullKill mutation's own precedent (W183). */
    return 1;
}

/* W187: the pool's REGROW RNG draw — env_effects.c:1961 verbatim:
 * `if (Rng_GenerateUInt(0, 1) != 0)` selects WHICH four surfaces the
 * regrow check probes (the cross :1963-1966 vs the corners :1970-1973);
 * both probe sets pass on the flat-floor stand-in, so the DRAW is the
 * branch's whole observable law at module level. One draw per frame per
 * drawn ramping pool — the engine's global-stream discipline (the fire
 * family's own per-frame draws, fire.c:237/:241, are the precedent). */
void sh1_blood_pool_regrow_draw(Blood *B) {
    blood_gen(B, 0, 1);
}

static int      g_bloodFollowNpc = -1;    /* -1 = no pending target */
static int32_t  g_bloodFollowX, g_bloodFollowY, g_bloodFollowZ;

static void blood_follow_apply(Blood *B) {
    if (g_bloodFollowNpc < 0) return;
    for (int i = 0; i < BLOOD_EMITTERS; i++) {
        BloodEmitter *e = &B->em[i];
        if (e->field_0 != 0 && e->field_1 == (uint8_t)g_bloodFollowNpc) {
            e->tgtX = g_bloodFollowX;
            e->tgtY = g_bloodFollowY;
            e->tgtZ = g_bloodFollowZ;
        }
    }
}

/* W233 (families 4-6): the WEAPONFX advances — defined in
 * src/sh1_weaponfx.c (included after this file in the unity TU; the
 * sh1_glass.c sh1x_rot_matrix_zxy_neg forward-declaration precedent).
 * The engine dispatches the flash/smoke/ring slots from the SAME
 * func_8005E89C loop (env_effects.c:559-624: case 15-19 ->
 * func_80063A50, 20-22 -> func_80064334, 31 -> func_80064FC0) — the
 * ONE-loop slot order keeps the global RNG stream exact (the smoke's
 * per-frame draw interleaves with the pools' regrow draws by slot
 * index), so the advances are called from THIS tick, not a second
 * pass. */
static void weaponfx_flash_advance(Blood *B, int idx);
static void weaponfx_smoke_advance(Blood *B, int idx);

/* one 30 Hz engine frame: the emitter follow (func_8005E89C :517-553),
 * the slot dispatch (:564-586), the bloodSplats tail (:657-666) */
static void blood_tick(Blood *B, int32_t dt, int32_t gravity) {
    B->dt = dt;
    B->gravity = gravity;
    blood_follow_apply(B);   /* the walk's live target, before the move */
    /* the emitter follow: the CLAMP_CUSTOM velocity toward the target
     * (env_effects.c:526-553) — VERBATIM bounds: the X/Z pair clamps to
     * ±Q12_MULT_PRECISE(dt, Q12(1.25)); the Y axis carries the engine's
     * own asymmetric pair (lo = -Q12_MULT_PRECISE(dt, Q12(1.25)) >> 4,
     * hi = +Q12_MULT_PRECISE(dt, Q12(1.25)) — the Y velocity climbs at
     * the FULL rate but falls at 1/16 of it) */
    for (int i = 0; i < BLOOD_EMITTERS; i++) {
        BloodEmitter *e = &B->em[i];
        if (e->field_0 != 0) {
            int32_t lim = BLOOD_Q12_MULT_PRECISE(dt, BLOOD_Q12F(1.25f));
            e->velX = blood_clamp_custom(e->tgtX - e->field_4, e->tgtX - e->field_4, -lim, lim);
            e->velY = blood_clamp_custom(e->tgtY - e->field_2, e->tgtY - e->field_2,
                                         (-lim) >> 4, lim);
            e->velZ = blood_clamp_custom(e->tgtZ - e->field_8, e->tgtZ - e->field_8, -lim, lim);
            e->field_4 += e->velX;
            e->field_2 += e->velY;
            e->field_8 += e->velZ;
        } else {
            e->velX = e->velY = e->velZ = 0;
        }
    }
    int live = 0;
    for (int i = 0; i < BLOOD_COUNT_MAX; i++) {
        BloodPart *p = &B->p[i];
        p->draw = 0;
        /* W183: the drawer's Manhattan-cull KILL (the recycled-splat
         * law, env_effects.c:1534-1537) — consumed at the tick head,
         * the fused order's own next-frame effect. */
        if (p->cullKill) {
            p->cullKill = 0;
            p->type = 0;
        }
        switch (p->type) {
            case 0: break;
            case 1: blood_spray_advance(B, i); break;
            case 2: blood_splat_advance(B, i); break;
            case 3:
            case 4: blood_pool_advance(B, i); break;
            /* W233 (families 4-6): the weapon particle slots — the same
             * func_8005E89C dispatch loop (env_effects.c:559-624). The
             * type-31 ring has NO advance: its func_80064FC0 twin frees
             * the slot at the DRAW head (the one-frame self-free, the
             * collect's own law). */
            case 15: case 16: case 17: case 18: case 19:
                weaponfx_flash_advance(B, i); break;
            case 20: case 21: case 22:
                weaponfx_smoke_advance(B, i); break;
            case 31: break;
        }
        if (p->type != 0) {
            p->wx = p->x;
            p->wz = p->z;
            /* the draw-frame record (the collect reads the POST-advance
             * world state, the engine's own fused order).
             * W183 (the visibility laws): the SPLAT draws only past the
             * falling state (env_effects.c:1488 returns before any
             * packet); the POOL draws unless the shrink timer holds it
             * (env_effects.c:1912-1922, the advance's own 0 return). */
            if (p->type == 1) {
                p->draw = 1;
            } else if (p->type == 2) {
                p->draw = (p->flags & 3) != 0;
            } else if (p->type >= 15 && p->type <= 19) {
                /* the muzzle flash: draws every live frame (the lifetime
                 * free lives in the advance, func_80063A50 :2354-2364) */
                p->draw = 1;
            } else if (p->type >= 20 && p->type <= 22) {
                /* the smoke puff: the death free lives in the advance
                 * (func_80064334 :2500-2507); the drift is the collect's
                 * own POST-draw mutation (the engine's fused order) */
                p->draw = 1;
            } else if (p->type == 31) {
                /* the one-frame ring: draws its single frame (the collect
                 * frees it at the draw head, func_80064FC0 :2648) */
                p->draw = 1;
            } else {
                p->poolAgeQ12 = blood_f10_s32(p);
                p->poolRadius = (int32_t)blood_fC_u16_2(p);
                p->draw = (p->flags & (1 << 2)) ? 0 : 1;
            }
            live++;
        }
    }
    B->liveCount = live;
    if (getenv("FOGPOC_ITDBG"))
        fprintf(stderr, "ITDBG blood_tick: live=%d\n", live);
    /* the bloodSplats tail: the freed splat compaction */
    for (int i = 0; i < B->splatCount; i++) {
        if (B->splats[i] != BLOOD_NO_VALUE &&
            B->p[B->splats[i]].type == 0) {
            B->splats[i] = BLOOD_NO_VALUE;
        }
    }
}

/* ---- boot / reset / sync (the fire's 30 Hz grid discipline) ----------- */
static unsigned g_bloodSeed = BLOOD_SEED_DEFAULT;

static void blood_reset(Blood *B) {
    memset(B->p, 0, sizeof(B->p));
    memset(B->em, 0, sizeof(B->em));
    for (int i = 0; i < B->splatCount; i++) B->splats[i] = BLOOD_NO_VALUE;
    B->activeCount = 0;
    B->rngSeed = g_bloodSeed;
    B->ticksDone = 0;
    B->lastTickT = 0;
    B->liveCount = 0;
    B->dt = 0;
    B->gravity = 0;
    B->emFloorY = 0;
}

static void blood_init(Blood *B) {
    memset(B, 0, sizeof(*B));
    B->splatCount = BLOOD_SPLAT_COUNT;
    B->enabled = 1;
    blood_reset(B);
}

/* ---- the walk's hands (the W181 cutscene rows) -------------------------
 * The engine's drivers call func_8005F6B0/func_800625F4/func_8005E70C
 * directly from the case bodies (the cites in the header); the walk's
 * bloodSplash/bloodPool/bloodClear rows route here as PENDING REQUESTS
 * (the #869 fire PR's queue discipline: the driver case body runs, then
 * the same tick's func_8005E89C advances the family — the queue is
 * consumed at the blood sync head, the engine's own order). The AMUSE1/
 * LAST3 positions are bone/NPC relative in the engine — the walk feeds
 * the DMS-track chara sample + the verbatim offset (the bone-world
 * stand-in, the smoke family's documented precedent: no bone pipeline
 * at the module layer). */
typedef struct {
    int32_t px, py, pz;
    int32_t size, type, charaId, charaNpcIdx;
    int32_t cx, cy, cz;
} BloodReqSplash;
typedef struct {
    int32_t x, y, z, radius, colorArg, growthArg;
} BloodReqPool;
typedef struct {
    int32_t cx, cy, cz;    /* the chara position Q12 (position.vx/vy/vz) */
    int32_t rotY;          /* chara->rotation.vy (the Q12 angle) */
    int32_t animStatus, colorArg, npcIdx;
} BloodReqDeath;
#define BLOOD_REQ_SPLASH 16
#define BLOOD_REQ_POOL   8
#define BLOOD_REQ_DEATH  8
static BloodReqSplash g_bloodReqSplash[BLOOD_REQ_SPLASH];
static int            g_bloodReqSplashN;
static BloodReqPool   g_bloodReqPool[BLOOD_REQ_POOL];
static int            g_bloodReqPoolN;
static BloodReqDeath  g_bloodReqDeath[BLOOD_REQ_DEATH];
static int            g_bloodReqDeathN;
static int            g_bloodReqClear;      /* 1 = the full clear, 2 = the
                                              * POOL1 case-46 filtered one */

void sh1_blood_cutscene_splash(int32_t px, int32_t py, int32_t pz,
                               int size, int type,
                               int charaId, int charaNpcIdx,
                               int32_t cx, int32_t cy, int32_t cz) {
    if (g_bloodReqSplashN >= BLOOD_REQ_SPLASH) return;
    BloodReqSplash *r = &g_bloodReqSplash[g_bloodReqSplashN++];
    r->px = px; r->py = py; r->pz = pz;
    r->size = size; r->type = type;
    r->charaId = charaId; r->charaNpcIdx = charaNpcIdx;
    r->cx = cx; r->cy = cy; r->cz = cz;
}

void sh1_blood_cutscene_pool(int32_t px, int32_t py, int32_t pz,
                             int32_t radius, int32_t colorArg,
                             int32_t growthArg) {
    if (g_bloodReqPoolN >= BLOOD_REQ_POOL) return;
    BloodReqPool *r = &g_bloodReqPool[g_bloodReqPoolN++];
    r->x = px; r->y = py; r->z = pz;
    r->radius = radius; r->colorArg = colorArg; r->growthArg = growthArg;
}

/* W233 (family 3): the death-spray queue hand — the engine's combat
 * drivers call func_800622B8(chara, animStatus, color) straight from the
 * death-animation tick; the PoC's walk/tests feed the chara sample
 * (position + rotation.vy) and the owner npcIdx (Chara_NpcIdxGet's
 * stand-in) through the same pending-request discipline. */
void sh1_blood_cutscene_deathspray(int32_t cx, int32_t cy, int32_t cz,
                                   int32_t rotY, int animStatus,
                                   int colorArg, int npcIdx) {
    if (g_bloodReqDeathN >= BLOOD_REQ_DEATH) return;
    BloodReqDeath *r = &g_bloodReqDeath[g_bloodReqDeathN++];
    r->cx = cx; r->cy = cy; r->cz = cz; r->rotY = rotY;
    r->animStatus = animStatus; r->colorArg = colorArg; r->npcIdx = npcIdx;
}

void sh1_blood_cutscene_clear(int filtered) {
    g_bloodReqClear = filtered ? 2 : 1;
}

/* the LIVE emitter-target update (func_8005E89C's own follow read,
 * env_effects.c:517-553: the engine re-reads the claimed chara's
 * position EVERY tick — `chara = NPC_CHARA(D_800C42E8[i].field_1)`,
 * :526-534 — the walk feeds the DMS track sample of the driver's NPC
 * each tick; the pending target is applied at the head of EVERY
 * blood_tick (a slot with a different npcIdx ignores it, an unclaimed
 * one has field_0 == 0 — the same pending-request discipline as the
 * splash/pool/clear queues: the driver case body runs, then the same
 * tick's family advance). */
void sh1_blood_emitter_follow(int npcIdx, int32_t x, int32_t y, int32_t z) {
    g_bloodFollowNpc = npcIdx;
    g_bloodFollowX = x;
    g_bloodFollowY = y;
    g_bloodFollowZ = z;
}

/* the pending rows, consumed at the sync head — the engine's own
 * driver-then-family order (the walk's tick fires the case body's row,
 * this same frame's blood_tick advances the family). */
static void blood_consume(Blood *B) {
    for (int i = 0; i < g_bloodReqSplashN; i++) {
        const BloodReqSplash *r = &g_bloodReqSplash[i];
        blood_splash(B, r->px, r->py, r->pz, r->size, r->type,
                     r->charaId, r->charaNpcIdx, r->cx, r->cy, r->cz);
    }
    g_bloodReqSplashN = 0;
    for (int i = 0; i < g_bloodReqPoolN; i++) {
        const BloodReqPool *r = &g_bloodReqPool[i];
        blood_pool_spawn(B, r->x, r->y, r->z, r->radius,
                         r->colorArg, r->growthArg);
    }
    g_bloodReqPoolN = 0;
    for (int i = 0; i < g_bloodReqDeathN; i++) {
        const BloodReqDeath *r = &g_bloodReqDeath[i];
        blood_deathspray_spawn(B, r->cx, r->cy, r->cz, r->rotY,
                               (int)r->animStatus, r->colorArg,
                               (int)r->npcIdx);
    }
    g_bloodReqDeathN = 0;
    if (g_bloodReqClear == 1) blood_clear(B);
    else if (g_bloodReqClear == 2) blood_clear_spray(B);
    g_bloodReqClear = 0;
}

static void blood_sync_live(Blood *B, double t) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < B->ticksDone || t < B->lastTickT - 1e-9) {
        blood_reset(B);                   /* backward jump: re-simulate */
    }
    blood_consume(B);                     /* the walk's pending rows */
    while (B->ticksDone < target) {
        blood_tick(B, BLOOD_TS30, BLOOD_GRAVITY30);
        B->ticksDone++;
    }
    B->lastTickT = t;
}

/* the engine's V_BLANKS_MAX stall frame: ONE update with dt = 273 */
static void blood_sync_live_stall(Blood *B, double t) {
    blood_consume(B);                     /* the walk's pending rows */
    blood_tick(B, BLOOD_TS30_STALL, BLOOD_GRAVITY_STALL);
    B->ticksDone += 2;
    B->lastTickT = t;
}


