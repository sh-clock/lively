/* ==================================================================== */
/* WEAPONFX — the env_effects.c weapon families (the W233 six-family     */
/* split's families 4-6), ported from the decomp:                        */
/*   the WEAPON-ATTACK SPAWN func_8006342C (:2121-2290) — the muzzle     */
/*       flash slot + the smoke puff claims (the 7 WEAPON_ATTACK ids,    */
/*       the per-type muzzle offsets, the exact slot-claim order and the */
/*       RNG draw order),                                               */
/*   the MUZZLE-FLASH drawer func_80063A50's ADVANCE half (:2292-2470 — */
/*       the fused lifetime law + the per-frame muzzle re-read; the DRAW */
/*       half lives in sh1_water.c's collect),                          */
/*   the SMOKE PUFF drawer func_80064334's ADVANCE half (:2472-2627 —   */
/*       the ONE per-frame RNG draw, the rise/death, the age),          */
/*   the FLARE RING spawn func_80064F04 (:2629-2642) — the type-31       */
/*       one-frame particle (the draw twin func_80064FC0 lives in the   */
/*       collect: the free-at-draw-head + the flare-core quad).         */
/*                                                                      */
/* Engine truth (silent-hill-decomp, read in full this session):         */
/*   spawn      func_8006342C(weaponAttack, rotY, rotX, coord): the      */
/*              switch-1 binds the weapon's bone (D_800C440C = the      */
/*              player weapon bones Handgun/Shotgun/HuntingRifle/        */
/*              Chainsaw/RockDrill; D_800C4410 = the NPC bones           */
/*              KaufmannHandgun/CybilHandgun) and the engine-Q8 LOCAL   */
/*              muzzle offset, then Vw_CoordHierarchyMatrixCompute       */
/*              (&coord[10]) + gte rt of the offset -> the Q27.4 muzzle  */
/*              (field_28), then switch-2 claims the slots: the FLASH    */
/*              slot FIRST (types 15/16/17/18/19 per weapon), then the   */
/*              smoke slots 0..count-1 (count 3, Shotgun 5; types 20/21/ */
/*              22 per weapon; Chainsaw/RockDrill claim NO flash),      */
/*              then the flash init (Kaufmann's fixed Q12_ANGLE(-90)/    */
/*              Q12_ANGLE(90), else the rotY/rotX args; field_B =       */
/*              Rng_GenerateUInt(0,1); field_10.s_0.field_0 =           */
/*              Rng_GenerateUInt(0,1023); field_10.s_0.field_2 =        */
/*              Q12_ANGLE(0) = 0) and the smoke loop (the pos =          */
/*              Rng_AddGeneratedUInt(Q4_TO_Q8(muzzle), -128, 127) per    */
/*              axis, x then y then z; field_B = i for i < 3 else        */
/*              Rng_GenerateInt(0,2) — the 4th draw ONLY for the         */
/*              Shotgun's slots 3..4; the heading field_C.s_0.field_0 =  */
/*              Rng_GenerateUInt(0,4095); the rise field_C.s_0.field_2   */
/*              = 0; the age field_10.s_0.field_0 = 0). A flash ==       */
/*              NO_VALUE RETURNS before the smoke loop for the non-      */
/*              melee weapons (:2240-2263). WEAPON_ATTACK(w, t) =        */
/*              w + t*10 (weapon_data.h:172-173), AttackInputType_Tap =  */
/*              0 (game.h:158) — the seven ids ARE the values.           */
/*   flash      func_80063A50 (:2292-2470), the ADVANCE half: the        */
/*              per-type constants (15: 1DC=0xCC, 1E0=0x333, 1E4=0xA3,   */
/*              1E8=Q12(1/16)=0x100, offset (2,-15,71); 16: 0xCC, 0x28F, */
/*              0xCC, 0x180, (3,-18,109); 17: 0xA3, 0x2E1, 0x51, 0xC0,   */
/*              (-2,-35,221); 18: 0x7A, 0x333, 0xA3, 0x100, (3,-24,91);  */
/*              19: 0xCC, 0x333, 0xA3, 0x100, (2,-13,67)) — types 18/19  */
/*              read the NPC bone D_800C4410, the rest D_800C440C; the   */
/*              lifetime (field_10.s_0.field_2 == 0 -> func_8003EDA8()   */
/*              the env one-shot flash; else 1DC < field_2 -> the free), */
/*              then field_2 += g_DeltaTime, then the MUZZLE RE-READ     */
/*              (gte rt of the type offset through the bone matrix each  */
/*              frame -> Q4_TO_Q8 -> the field_0/vy_8/vz_4 stores — the  */
/*              flash FOLLOWS the live gun bone).                        */
/*   smoke      func_80064334 (:2472-2627), the ADVANCE half: ONE RNG    */
/*              draw per particle per frame, FIRST — temp_s4 =           */
/*              Q12_MULT_PRECISE(dt, Rng_GenerateInt(Q12(0.8),           */
/*              Q12(1.2)-2)); types 20/21 rise Q12(0.05) die Q12(0.4),   */
/*              22 rise Q12(0.04) die Q12(0.35); the PRE-rise snapshot   */
/*              (field_15A), the rise += temp_s4 + the wind-magnitude    */
/*              term, the death at (u16)rise > deathVal -> free; the     */
/*              PRE-age snapshot (field_158, the s32) and the s16-half   */
/*              age add.                                                */
/*   ring       func_80064F04 (:2629-2642): the Q12_TO_Q8 position        */
/*              stores, field_C.s_1.field_0 = arg1 (s8), field_C.s_0.    */
/*              field_2 = angle. NO RNG. The caller: map1_s00.c:893 —    */
/*              inside PLAYER_IN_MAP_CHUNK(0,-1), if                     */
/*              Savegame_EventFlagGet(EventFlag_72): re-fired EVERY      */
/*              TICK, Q12_VECTOR3(20.58f, -1.14f, -17.41f), 0,           */
/*              Q12_ANGLE(79.2f) = 901. func_80064FC0 (:2644-2692) frees */
/*              the slot at the draw head (the one-frame ring) before    */
/*              the |sx|>200/|sy|>160 cull (NO SZ cull) and emits the    */
/*              flare-core quad (sh1_water.c's collect).                 */
/*   callers   ALL the engine callers are gameplay (player_control.c:    */
/*              7823/:7865, cybil.c:502, kaufmann.c:167,                 */
/*              monster_cybil.c:665/:1169 — combat states, out of the    */
/*              cutscene corpus): the module law + the public hands are  */
/*              the port's own rows, exercised by the W233 gate.         */
/*                                                                      */
/* PoC architecture: the weapon particles live in the BLOOD module's     */
/* buffer — the engine's ONE g_MapOverlayHdr.particleBuffer with ONE     */
/* g_Particle_ActiveCount cursor shared by every family (map.h:181-257), */
/* reproduced exactly: blood_free_slot claims across families and the    */
/* blood tick dispatches the weapon types from the SAME slot loop (the   */
/* global RNG stream stays exact — the smoke's per-frame draw            */
/* interleaves with the pools' regrow draws by slot index). The BONE     */
/* stand-in: the engine keeps the LIVE GsCOORDINATE2* bones              */
/* (D_800C440C/4410) and re-runs Vw_CoordHierarchyMatrixCompute every    */
/* draw; the PoC has no bone pipeline at module level, so the caller     */
/* feeds the muzzle WORLD position (Q8) at the fire (sh1_weaponfx_fire)  */
/* and may update it per tick (sh1_weaponfx_muzzle_follow — the blood    */
/* emitter-follow precedent, sh1_blood.c's g_bloodFollowNpc). The        */
/* engine's per-type LOCAL offsets ride the type tables for the record   */
/* (the gate checks them) — they are the inputs the caller's bone-rt     */
/* consumed, not something the module can re-derive without the bones.   */
/* ==================================================================== */

#define WEAPONFX_TS30 136   /* TIMESTEP_30_FPS = g_DeltaTime (BLOOD_TS30) */
/* Q12_ANGLE(deg) (fixed_point.h:450-451): (q3_12)Q12((deg) / 360.0f) —
 * the s32-truncated degree fraction on the 4096 circle (Q12_ANGLE(90)
 * = 1024, Q12_ANGLE(79.2f) = 901). */
#define WEAPONFX_Q12_ANGLE(deg) \
    ((int32_t)((float)(deg) / 360.0f * 4096.0f))

/* ---- the 22 WEAPON_ATTACK constants (weapon_data.h:12-61/:172-173) ---
 * WEAPON_ATTACK(weaponId, attackInputType) = weaponId + attackInputType*10;
 * AttackInputType_Tap = 0 (game.h:158) — the packed value IS the id. */
#define WEAPONFX_ATTACK_ROCKDRILL       2    /* AttackType_RockDrill       */
#define WEAPONFX_ATTACK_CHAINSAW        5    /* AttackType_Chainsaw        */
#define WEAPONFX_ATTACK_HANDGUN         32   /* AttackType_Handgun         */
#define WEAPONFX_ATTACK_HUNTINGRIFLE    33   /* AttackType_HuntingRifle    */
#define WEAPONFX_ATTACK_SHOTGUN         34   /* AttackType_Shotgun         */
#define WEAPONFX_ATTACK_CYBILHANDGUN    63   /* AttackType_CybilHandgun    */
#define WEAPONFX_ATTACK_KAUFMANNHANDGUN 70   /* AttackType_KaufmannHandgun */

/* the per-weapon LAW ROWS (func_8006342C :2128-2167 switch-1 +
 * :2177-2238 switch-2 + :2240-2263 the flash init):
 *   muzzleOffX/Y/Z — the engine-Q8 LOCAL bone-space offsets
 *   (Math_SetSVectorFast, math.h:245);
 *   boneNpc — 1 = the D_800C4410 NPC bone (Kaufmann/Cybil), 0 = the
 *   player's D_800C440C;
 *   flashType — the ParticleType_15..19 flash slot (NO_VALUE: the melee
 *   pair claims no flash);
 *   smokeType / smokeCount — the ParticleType_20..22 puffs (the Shotgun
 *   claims FIVE, the rest THREE). */
typedef struct {
    int attack;      /* the WEAPON_ATTACK(x, Tap) id                     */
    int muzzleOffX, muzzleOffY, muzzleOffZ;   /* the engine Q8 offsets    */
    int boneNpc;     /* D_800C440C (0) / D_800C4410 (1)                   */
    int flashType;   /* 15..19, or -1 for the melee no-flash pair         */
    int smokeType;   /* 20/21/22                                          */
    int smokeCount;  /* 3 (the Shotgun 5)                                  */
    int fixedRot;    /* 1 = Kaufmann's fixed Q12_ANGLE(-90)/Q12_ANGLE(90) */
} WeaponfxRow;
static const WeaponfxRow k_weaponfxRows[7] = {
    /* clang-format off */
    /* attack                          offX offY  offZ npc flash smoke count fixed */
    { WEAPONFX_ATTACK_HANDGUN,            2,  -15,   71,  0,   15,   20,   3,   0 },
    { WEAPONFX_ATTACK_SHOTGUN,            3,  -18,  109,  0,   16,   21,   5,   0 },
    { WEAPONFX_ATTACK_HUNTINGRIFLE,      -2,  -35,  221,  0,   17,   22,   3,   0 },
    { WEAPONFX_ATTACK_KAUFMANNHANDGUN,    3,  -24,   91,  1,   18,   20,   3,   1 },
    { WEAPONFX_ATTACK_CYBILHANDGUN,       2,  -13,   67,  1,   19,   20,   3,   0 },
    { WEAPONFX_ATTACK_CHAINSAW,           2,   20,   57,  0,   -1,   20,   3,   0 },
    { WEAPONFX_ATTACK_ROCKDRILL,          2,   24,   67,  0,   -1,   20,   3,   0 },
    /* clang-format on */
};

/* the per-FLASH-TYPE constants (func_80063A50 :2299-2351 — the fused
 * drawer's own per-type rows; the ADVANCE half consumes the lifetime
 * 1DC and the offsets ride the record; the DRAW half in sh1_water.c's
 * collect consumes the rest):
 *   life1DC — the age death (field_10.s_0.field_2 > 1DC frees);
 *   half1E4 — the flash quad's x half-width;
 *   len1E0  — the flash quad's forward length (the z of corners 0/1);
 *   jit1E8  — the angle/pitch jitter amplitude (Q12);
 *   offX/Y/Z — the engine-Q8 LOCAL muzzle offsets (the record — the
 *   module consumes the caller's bone-rt result instead). */
typedef struct {
    int type;       /* 15..19                                      */
    int life1DC, len1E0, half1E4, jit1E8;
    int offX, offY, offZ;
    int boneNpc;    /* the D_800C4410 NPC bone flag (types 18/19)   */
} WeaponfxFlashRow;
static const WeaponfxFlashRow k_weaponfxFlash[5] = {
    /* clang-format off */
    /* type  1DC  1E0  1E4  1E8   offX offY offZ npc */
    {   15, 0xCC, 0x333, 0xA3, 0x100,   2,  -15,  71,  0 },
    {   16, 0xCC, 0x28F, 0xCC, 0x180,   3,  -18, 109,  0 },
    {   17, 0xA3, 0x2E1, 0x51,  0xC0,  -2,  -35, 221,  0 },
    {   18, 0x7A, 0x333, 0xA3, 0x100,   3,  -24,  91,  1 },
    {   19, 0xCC, 0x333, 0xA3, 0x100,   2,  -13,  67,  1 },
    /* clang-format on */
};

/* the per-SMOKE-TYPE constants (func_80064334 :2484-2498): types 20/21
 * rise Q12(0.05) and die at Q12(0.4); the type-22 (rifle) pair
 * Q12(0.04)/Q12(0.35). */
static int weaponfx_smoke_consts(int type, int *riseOut, int *deathOut) {
    if (type == 20 || type == 21) {
        *riseOut = BLOOD_Q12F(0.05f);
        *deathOut = BLOOD_Q12F(0.4f);
        return 1;
    } else if (type == 22) {
        *riseOut = BLOOD_Q12F(0.04f);
        *deathOut = BLOOD_Q12F(0.35f);
        return 1;
    }
    return 0;
}

/* ---- the bone stand-ins: the LIVE muzzle anchors (D_800C440C/4410) ---
 * The engine stores the chara's GsCOORDINATE2* and re-derives the
 * muzzle every frame; the PoC stores the last-fed muzzle WORLD position
 * (Q8) per bone slot and the flash advance re-reads it per tick (the
 * follow). sh1_weaponfx_fire sets the slot its weapon binds; the walk
 * may update it per tick (sh1_weaponfx_muzzle_follow). */
static int32_t g_weaponfxMuzzle[2][3];   /* [boneNpc][x/y/z] — Q8 world */
static int     g_weaponfxMuzzleSet[2];

void sh1_weaponfx_muzzle_follow(int boneNpc, int32_t x, int32_t y,
                                int32_t z) {
    int s = boneNpc ? 1 : 0;
    g_weaponfxMuzzle[s][0] = x;
    g_weaponfxMuzzle[s][1] = y;
    g_weaponfxMuzzle[s][2] = z;
    g_weaponfxMuzzleSet[s] = 1;
}

/* the weather wind stand-in (*g_MapOverlayHdr.weatherParticleWindSpeedX/
 * Z, the smoke drift's operand, func_80064334 :2612-2623): the corpus
 * weapon rooms are INDOOR — the weather particle system never runs, the
 * winds read 0 and every drift branch adds 0. The setter exists for the
 * record (the rain/snow modules own the live values in the engine). */
static int32_t g_weaponfxWindX, g_weaponfxWindZ;
void sh1_weaponfx_wind_set(int32_t wx, int32_t wz) {
    g_weaponfxWindX = wx;
    g_weaponfxWindZ = wz;
}
void sh1_weaponfx_wind_get(int *wx, int *wz) {
    *wx = (int)g_weaponfxWindX;
    *wz = (int)g_weaponfxWindZ;
}
/* *data_18C — the drift's SECOND weather flag (func_80064334 :2617):
 * the engine's other dereferenced overlay pointer (the data_190
 * twin); the corpus weapon rooms are INDOOR — no weather overlay
 * flag is ever armed, so the stand-in reads 0 (the (x*2)/3 branch).
 * The setter exists for the record (the rain/snow modules own the
 * live values in the engine). */
static int g_weaponfxData18C;
void sh1_weaponfx_data18c_set(int v) { g_weaponfxData18C = v ? 1 : 0; }
int  sh1_weaponfx_data18c(void)       { return g_weaponfxData18C; }

/* the func_8003EDA8 one-shot env flash hook (func_80063A50 :2354-2357:
 * a flash's FIRST frame — field_10.s_0.field_2 == 0 at the draw head —
 * fires the env flash; the PoC's main loop consumes the arm and sets
 * A->env.flashEffect = 1, the sh1_main.c:1931 K_L precedent). */
static int g_weaponfxEnvFlash;
int sh1_weaponfx_env_flash_take(void) {
    int v = g_weaponfxEnvFlash;
    g_weaponfxEnvFlash = 0;
    return v;
}

/* ---- func_8006342C — the WEAPON-ATTACK SPAWN, 1:1 (:2121-2290) -------
 * The engine signature is (weaponAttack, rotY, rotX, GsCOORDINATE2*
 * coord): the bone-rt of the type's LOCAL offset through coord[10]'s
 * matrix gives the Q27.4 muzzle; the PoC caller feeds the muzzle WORLD
 * position (Q8) directly (the documented bone stand-in — no
 * Vw_CoordHierarchyMatrixCompute at module level). RNG order (the
 * verbatim stream): the slot claims are RNG-FREE; the flash init draws
 * Rng_GenerateUInt(0,1) THEN Rng_GenerateUInt(0,1023); the smoke loop
 * per slot draws the x/y/z scatter (three Rng_AddGeneratedUInt), then
 * Rng_GenerateInt(0,2) ONLY for i >= 3 (the Shotgun's slots 3..4), then
 * Rng_GenerateUInt(0,4095). */
void sh1_weaponfx_fire(Blood *B, int weaponAttack, int32_t rotY,
                       int32_t rotX,
                       int32_t muzzleX8, int32_t muzzleY8,
                       int32_t muzzleZ8) {
    const WeaponfxRow *row = NULL;
    int flashIdx = BLOOD_NO_VALUE;
    int smokeIdx[5];
    int i;

    for (i = 0; i < 7; i++) {
        if (k_weaponfxRows[i].attack == weaponAttack) {
            row = &k_weaponfxRows[i];
            break;
        }
    }
    if (row == NULL) return;                  /* the default: return */

    /* switch-1's bone bind + the muzzle: the caller's bone-rt result
     * (the engine: gte rt of the LOCAL offset through coord[10] ->
     * stlvnl Q27.4 -> Q4_TO_Q8, :2169-2175) */
    {
        int s = row->boneNpc ? 1 : 0;
        g_weaponfxMuzzle[s][0] = muzzleX8;
        g_weaponfxMuzzle[s][1] = muzzleY8;
        g_weaponfxMuzzle[s][2] = muzzleZ8;
        g_weaponfxMuzzleSet[s] = 1;
    }

    /* switch-2: the FLASH slot claim FIRST, then the smoke slots
     * 0..count-1 (:2177-2238 — the RNG-free acquisitions consume the
     * free-slot cursor in this exact order) */
    if (row->flashType >= 0) {
        flashIdx = blood_free_slot(B, (uint8_t)row->flashType);
    }
    for (i = 0; i < row->smokeCount; i++) {
        smokeIdx[i] = blood_free_slot(B, (uint8_t)row->smokeType);
    }

    /* the flash init (:2240-2263): the melee pair skips it entirely;
     * any other weapon's flash == NO_VALUE RETURNS — the smoke loop
     * never runs (a NO_VALUE flash means the buffer was FULL, so the
     * smoke claims are NO_VALUE too and the early return skips the
     * same empty set). The engine writes ONLY the listed fields — no
     * slot zeroing (the recycled bytes persist, the overlay BSS's own
     * boot-zero discipline; the PoC's blood_reset is the boot twin). */
    if (row->flashType >= 0) {
        if (flashIdx == BLOOD_NO_VALUE) return;
        BloodPart *p = &B->p[flashIdx];
        if (row->fixedRot) {
            /* KaufmannHandgun: the fixed pose (func_8006342C :2248-2252) */
            int32_t fy = WEAPONFX_Q12_ANGLE(-90.0f);
            int32_t fx = WEAPONFX_Q12_ANGLE(90.0f);
            p->c[0] = (uint8_t)((uint32_t)fy & 0xFF);
            p->c[1] = (uint8_t)(((uint32_t)fy >> 8) & 0xFF);
            blood_fC_set_u16_2(p, (uint16_t)(int16_t)fx);
        } else {
            p->c[0] = (uint8_t)((uint32_t)rotY & 0xFF);
            p->c[1] = (uint8_t)(((uint32_t)rotY >> 8) & 0xFF);
            blood_fC_set_u16_2(p, (uint16_t)(int16_t)rotX);
        }
        p->flags = (uint8_t)blood_gen(B, 0, 1);
        {
            int32_t a = blood_gen(B, 0, 1023);   /* field_10.s_0.field_0 */
            uint32_t u = (uint32_t)(int16_t)(uint16_t)a;
            p->t[0] = (uint8_t)(u & 0xFF);
            p->t[1] = (uint8_t)((u >> 8) & 0xFF);
            p->t[2] = 0;                          /* field_2 = Q12_ANGLE(0) */
            p->t[3] = 0;
        }
    }

    /* the smoke loop (:2266-2289): break on the first NO_VALUE. The
     * engine writes the listed fields only (the age's s16 half = 0;
     * the s32 union's upper bytes persist exactly as on hardware). */
    for (i = 0; i < row->smokeCount; i++) {
        BloodPart *p;
        if (smokeIdx[i] == BLOOD_NO_VALUE) break;
        p = &B->p[smokeIdx[i]];
        p->x = blood_add_gen(B, muzzleX8, -128, 127);   /* the x draw  */
        p->y = blood_s16(blood_add_gen(B, muzzleY8, -128, 127));
        p->z = blood_add_gen(B, muzzleZ8, -128, 127);   /* the z draw  */
        if (i < 3) {
            p->flags = (uint8_t)i;
        } else {
            p->flags = (uint8_t)blood_gen(B, 0, 2);     /* the 4th draw */
        }
        {
            int32_t h = blood_gen(B, 0, 4095);   /* field_C.s_0.field_0 */
            uint32_t u = (uint32_t)(int16_t)(uint16_t)h;
            p->c[0] = (uint8_t)(u & 0xFF);
            p->c[1] = (uint8_t)((u >> 8) & 0xFF);
        }
        blood_fC_set_u16_2(p, 0);                /* the rise accumulator */
        p->t[0] = 0;                             /* field_10.s_0.field_0 */
        p->t[1] = 0;
    }
}

/* ---- func_80063A50's ADVANCE half — the muzzle flash (:2354-2374) ---- */
static void weaponfx_flash_advance(Blood *B, int idx) {
    BloodPart *p = &B->p[idx];
    const WeaponfxFlashRow *row = NULL;
    int32_t age;
    for (int k = 0; k < 5; k++) {
        if (k_weaponfxFlash[k].type == (int)p->type) {
            row = &k_weaponfxFlash[k];
            break;
        }
    }
    if (row == NULL) { p->type = 0; return; }   /* unreachable: the
                                                 * dispatcher's own
                                                 * default-return */

    age = (int32_t)blood_f10_s16_2(p);          /* field_10.s_0.field_2 */
    if (age == 0) {
        /* the FIRST frame: func_8003EDA8() (:2354-2357) — the env
         * one-shot flash (the main loop consumes the arm) */
        g_weaponfxEnvFlash = 1;
    } else if (row->life1DC < age) {
        p->type = 0;                            /* the lifetime free */
        return;
    }
    blood_f10_add_s16_2(p, B->dt);              /* field_2 += g_DeltaTime */

    /* the MUZZLE RE-READ (:2366-2374): the engine re-derives the muzzle
     * from the LIVE bone each frame (gte rt of the type offset through
     * the coord[10] matrix -> Q4_TO_Q8 -> the position stores); the
     * PoC re-reads the caller-fed anchor (the documented bone
     * stand-in — sh1_weaponfx_muzzle_follow updates it per tick) */
    {
        int s = row->boneNpc ? 1 : 0;
        p->x = g_weaponfxMuzzle[s][0];
        p->y = blood_s16(g_weaponfxMuzzle[s][1]);
        p->z = g_weaponfxMuzzle[s][2];
    }
}

/* ---- func_80064334's ADVANCE half — the smoke puff (:2482-2510) ------ */
static void weaponfx_smoke_advance(Blood *B, int idx) {
    BloodPart *p = &B->p[idx];
    int rise, death;
    int32_t temp_s4;

    /* ONE RNG draw per particle per frame, FIRST (:2482) */
    temp_s4 = BLOOD_Q12_MULT_PRECISE(
        B->dt, blood_gen(B, BLOOD_Q12F(0.8f), BLOOD_Q12F(1.2f) - 2));
    p->fxS4 = temp_s4;                          /* the drift's own re-read */

    if (!weaponfx_smoke_consts((int)p->type, &rise, &death)) {
        p->type = 0;
        return;
    }

    /* the PRE-rise snapshot (field_15A, :2500) */
    p->agePre = (int32_t)blood_fC_u16_2(p);

    /* the rise accumulation (:2502-2504): += temp_s4 + the wind-
     * magnitude term ((Math_Vector2MagCalcSafeQ6(windX, windZ) *
     * temp_s4) >> 10 — the corpus's weapon rooms are INDOOR, the
     * weather winds read 0, so the term is 0; the u16 union wrap) */
    blood_fC_set_u16_2(p, (uint16_t)((int32_t)blood_fC_u16_2(p) + temp_s4));

    /* the death test (:2506-2507): (u16)rise > deathVal -> free */
    if ((int32_t)blood_fC_u16_2(p) > death) {
        p->type = 0;
        return;
    }

    /* the PRE-age snapshot (field_158, the s32 read, :2509) + the
     * s16-half age add (:2510) */
    p->fxAgePre = blood_f10_s32(p);
    blood_f10_add_s16_0(p, temp_s4);
}

/* ---- func_80064F04 — the FLARE-RING spawn, 1:1 (:2629-2642) -----------
 * NO RNG. The engine caller re-fires EVERY TICK while the player stands
 * in the chunk (map1_s00.c:885-897) — a persistent ring built from
 * one-frame particles. */
void sh1_weaponfx_ring_spawn(Blood *B, int32_t xQ12, int32_t yQ12,
                             int32_t zQ12, int arg1, int32_t angle) {
    int partIdx = blood_free_slot(B, 31);       /* ParticleType_31 */
    if (partIdx == BLOOD_NO_VALUE) return;
    BloodPart *p = &B->p[partIdx];
    p->x = BLOOD_Q12_TO_Q8(xQ12);               /* the Q8 position stores */
    p->y = blood_s16(BLOOD_Q12_TO_Q8(yQ12));
    p->z = BLOOD_Q12_TO_Q8(zQ12);
    p->c[0] = (uint8_t)arg1;                    /* field_C.s_1.field_0 */
    blood_fC_set_u16_2(p, (uint16_t)(int16_t)angle);  /* s_0.field_2 */
}
