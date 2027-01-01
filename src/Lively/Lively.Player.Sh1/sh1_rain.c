/* ==================================================================== */
/* v8 — THE RAIN WEATHER SYSTEM (maps/particle.c, VERBATIM)              */
/*                                                                      */
/* The engine's particle system keeps TWO banks in one array:           */
/*   [0 .. addedCount[0])                     = SNOW (pass 0)            */
/*   [addedCount[0] .. +addedCount[1])        = RAIN (pass 1)            */
/* The weather state machine (Particle_EnvironmentSet +                  */
/* sharedFunc_800D0A60/D0B18 + the WeatherParticle_SystemUpdate transition */
/* driver) moves counts between the banks with the engine's sine        */
/* cross-fade. Everything below is transcribed 1:1 from the decomp.      */
/* ==================================================================== */

extern void sh1_blood_set_data190(int v);  /* sh1_blood.c (unity order: after rain) — *data_190's live writer */

#define RAIN_XZ_RANGE        24576  /* FP_TO(6, Q12_SHIFT) — rain box      */
#define RAIN_Y_START_SPEED   150    /* Q12(0.03675f) — rain fall speed     */
#define RAIN_INTENSITY_MAX   135000 /* sharedData_800E32D0 clamp           */

/* Particle_Spawn case 1 (RAIN) — 1:1.
 * W189: the RAIN spawn laws are PER-COMPILE (particle.c:3551-3557) —
 *   #if defined(MAP5_S00) || defined(MAP6_S03)          (the sewer pair)
 *       position1.vy = position0.vy - Q12(0.125f);   (= pos0.vy - 512)
 *       movement.vy  = Q12(0.0091f);                 (= 37 — TO_FIXED's
 *                                                  (s32) cast truncates
 *                                                  4096*0.0091 = 37.2736)
 *   #else (every other rain compile — MAP0_S00/MAP1_S02/MAP1_S03/
 *       MAP4_S02-S05/MAP6_S00)
 *       position1.vy = g_WeatherParticle_Position.vy; (= SNOW_BOX_Y)
 *       movement.vy  = Q12(0.03675f);                (= 150)
 * Note pos0.vy is read AFTER its own assignment (:3549 precedes :3552),
 * so the random 0-2 Q12 draw rides into the sewer tail — the port reads
 * p->pos[1] (already updated) the same way.                                        */
static void rain_spawn(Snow *S, SnowPart *p, uint16_t *randv) {
    p->type = 2;                 /* ParticleType_Rain */
    /* g_WeatherParticle_Position.vy + Q12(Rng_GenerateInt(0, 2)) — one fresh draw */
    p->pos[1] = SNOW_BOX_Y + (int32_t)((int32_t)snow_rand16(S) % 3) * 4096;
    if (S->sewerRain) {
        p->pos1[1] = p->pos[1] - 512;  /* pos0.vy - Q12(0.125f) (particle.c:3552) */
        p->mv[1]   = 37;               /* Q12(0.0091f)        (particle.c:3553) */
    } else {
        p->pos1[1] = SNOW_BOX_Y;     /* g_WeatherParticle_Position.vy (particle.c:3555) */
        p->mv[1] = RAIN_Y_START_SPEED;
    }
    snow_position_randomize_r(S, p, randv, RAIN_XZ_RANGE); /* RAIN_XZ_SPAWN_RANGE = 6 */
    p->pos1[0] = p->pos[0];
    p->pos1[2] = p->pos[2];
    p->state = 1;                /* stateStep_1E++ -> Active */
}

/* Particle_SpawnMovementApply case 1 (RAIN warm-up) — 1:1 */
static void rain_spawn_movement_apply(Snow *S, SnowPart *p, int dt) {
    (void)dt; /* TIMESTEP_SCALE_30_FPS(dt=Q12(1/30), x) == x at tick rate */
    p->pos1[0] = p->pos[0];
    p->pos1[2] = p->pos[2];
    p->pos1[1] = p->pos[1] - p->mv[1];
    p->mv[1] = (int16_t)(p->mv[1] + S->rainGravity);   /* += 800E32D4 */
    p->pos[1] += p->mv[1] << 2;                        /* TS30(dt, mv<<2) */
    if (p->pos[1] >= 0) p->pos[1] = 0;                 /* clamp Y at 0 */
}

/* Particle_MovementUpdate case 1 (RAIN steady state) — 1:1.
 * The anchor DELTA source is PER-COMPILE (the engine selects it at the
 * particle.c build): the GENERIC rain compiles take the VIEW delta
 * inside case 1 — g_ParticleVectors1.viewPosition (the PREVIOUS tick's
 * view position) minus g_ParticleVectors0.viewPosition
 * (particle.c:3273-3275, `#if !defined(MAP5_S00) && !defined(MAP6_S03)`) —
 * the PoC tracks prevViewX/Z (updated at the end of each SystemUpdate,
 * like g_ParticleVectors1 = g_ParticleVectors0); the SEWER pair
 * (MAP5_S00 || MAP6_S03) takes the BOX delta — the function-head
 * `#elif` (particle.c:3191-3194): deltaXCase1 = g_WeatherParticle_
 * PrevPosition - g_WeatherParticle_Position, the SAME source as the snow
 * pass's deltaXCase0 (particle.c:3189-3190) — snow_tick routes it in
 * (W189). The tail (position1) store points differ too: generic stores at
 * the case head (pre-update), the sewer pair AFTER the vy/vz updates. */
static void rain_movement_update(Snow *S, SnowPart *p, uint16_t *randv,
                                 int32_t deltaX, int32_t deltaZ, int dtQ12) {
    /* v43 (E-09-4): dtQ12 threads g_DeltaTime through the TS30 factors
     * (engine particle.c:3281-3289 — vx/vy/vz all TS30(dt, ·)). */
    if (!S->sewerRain) {
        /* the GENERIC head assignment (particle.c:3277-3279): the tail
         * snapshot BEFORE the updates — pos1.vy off the OLD movement.vy. */
        p->pos1[0] = p->pos[0];
        p->pos1[2] = p->pos[2];
        p->pos1[1] = p->pos[1] - p->mv[1];
    }
    p->pos[0] += (S->windX + deltaX) * dtQ12 / SNOW_TS30;
    p->mv[1] = (int16_t)(p->mv[1] + S->rainGravity);
    p->pos[1] += (p->mv[1] << 2) * dtQ12 / SNOW_TS30;
    if (S->sewerRain) {
        /* W189: the SEWER compile's tail stores — particle.c:3285-3287
         * (`#if defined(MAP5_S00) || defined(MAP6_S03)`):
         *   position1.vy = position0.vy - Q12(0.125f);
         * AFTER the vy update — the POST-update pos0.vy, with a FIXED
         * 0.125 tail (NOT movement.vy like the generic head store). */
        p->pos1[1] = p->pos[1] - 512;   /* pos0.vy - Q12(0.125f) */
    }
    p->pos[2] += (S->windZ + deltaZ) * dtQ12 / SNOW_TS30;
    if (S->sewerRain) {
        /* particle.c:3291-3294 (same sewer #if): the XZ tail copy AFTER
         * the vz update (the generic compile takes it at the head). */
        p->pos1[0] = p->pos[0];
        p->pos1[2] = p->pos[2];
    }
    if (S->camMoved) {
        p->pos1[0] = p->pos[0];
        p->pos1[2] = p->pos[2];
    }
    int ax = p->pos[0] < 0 ? -p->pos[0] : p->pos[0];
    int az = p->pos[2] < 0 ? -p->pos[2] : p->pos[2];
    if (ax + az > RAIN_XZ_RANGE) {
        if (S->camMoved) {
            snow_position_randomize_r(S, p, randv, RAIN_XZ_RANGE);
            p->pos1[0] = p->pos[0];
            p->pos1[2] = p->pos[2];
        } else {
            p->pos1[0] -= p->pos[0];
            p->pos1[2] -= p->pos[2];
            p->pos[0] = -p->pos[0];
            p->pos[2] = -p->pos[2];
            p->pos1[0] += p->pos[0];
            p->pos1[2] += p->pos[2];
        }
    }
    /* ground contact — Collision_SurfaceGet + the splash transition */
    if (p->pos[1] >= 0) {
        int32_t gh = snow_ground_engine(S, S->boxX + p->pos[0],
                                          S->boxZ + p->pos[2]);
        p->pos[1] = gh;
        /* movement_18.vx = surface.floorType — the engine stores the
         * floor type UNCONDITIONALLY (particle.c:3330-3331:
         * position0.vy = surface.floorHeight; movement.vx =
         * surface.floorType; — the two stores back-to-back), and only
         * the FloorType_11 puddle-DRIP conversion is conditional
         * (particle.c:3333-3339: type = SnowType_HeavyWindy, pos1.vy =
         * vy - 96). The room rip carries NO collision material data, so
         * the floorType is unknowable here — the store is a documented
         * stand-in gap (mv[0] stays 0), which also leaves the type-11
         * branch unreachable. */
        p->mv[2] = 0;
        p->mv[1] = 0;
        p->state++;
    }
}

/* sharedFunc_800D0690_1_s03 — the rain rest-state DRIP re-fall — 1:1
 * (particle.c:3408-3426, compiled under MAP_PARTICLE_HAS_800D0690 =
 * the rain overlays minus MAP0_S00/MAP1_S02/MAP4_S03, particle.c:76).
 * W221: the ONE call site is the WeatherParticle_Update rest branch's
 * else leg (particle.c:1372-1377): once a resting particle's stateStep
 * passes SNOW_REST_TICKS_UPDATE_MAX (32, :822), the 7 drip overlays
 * stop the CFFF8 world-anchor drift and re-fall the particle instead —
 * a landed drip (the FloorType_11 type-3 puddle conversion, :3333-3339)
 * gains downward speed and falls again with a fixed Q12(1/32)=128
 * streak, until the horizontal camera-relative distance leaves the 6 m
 * rain box (respawn). The engine pass/rand ABI args are unused by the
 * body (:3408-3411 reads only the BOX delta PrevPosition-Position and
 * deltaTime); the port mirrors the snow_rest_handler discipline — the
 * caller's deltaX/deltaZ ARE that box delta, dtQ12 the live g_DeltaTime.
 * Presently dead PoC code exactly as in engine rooms without FloorType_
 * 11 surfaces (the room rip carries no collision material — the
 * documented floorType stand-in gap above), but the type-3 lifecycle's
 * other half (the 49-reset RainDraw fold) already lives in snow_tick;
 * this completes it engine-verbatim. Every constant is the engine's:
 * Q12(0.001f) = (s32)(4096*0.001f) = 4 (TO_FIXED truncation — the W189
 * law), the <<2 vy pre-scale, the 128 streak, ABS+ABS > Q12(6.0f)=24576. */
static void rain_drip_refall(SnowPart *p, int32_t deltaX, int32_t deltaZ,
                             int dtQ12) {
    int32_t x = deltaX;   /* g_WeatherParticle_PrevPosition.vx - .Position.vx */
    int32_t z = deltaZ;   /* g_WeatherParticle_PrevPosition.vz - .Position.vz */
    p->pos1[1] = p->pos[1] - p->mv[1];            /* the OLD-movement tail  */
    p->pos[0] += x * dtQ12 / SNOW_TS30;           /* TS30(dt, x)            */
    p->mv[1]  = (int16_t)(p->mv[1] + 4);          /* += Q12(0.001f)         */
    p->pos[1] += (p->mv[1] << 2) * dtQ12 / SNOW_TS30;  /* TS30(dt, mv.vy<<2) */
    p->pos1[1] = p->pos[1] - 128;                 /* -= Q12(1.0f/32.0f)    */
    p->pos[2] += z * dtQ12 / SNOW_TS30;           /* TS30(dt, z)            */
    p->pos1[0] = p->pos[0];
    p->pos1[2] = p->pos[2];
    int ax = p->pos[0] < 0 ? -p->pos[0] : p->pos[0];
    int az = p->pos[2] < 0 ? -p->pos[2] : p->pos[2];
    if (ax + az > RAIN_XZ_RANGE)                  /* Q12(6.0f) = 24576      */
        p->state = 0;                             /* WeatherParticleState_Spawn */
}

/* sharedFunc_800D0A60 — the particle draw-case bit merge (1:1) */
static void sh_particle_draw_case_merge(Snow *S, int caseArg) {
    int var0, var1, var2;
    S->drawCase = caseArg;
    switch (caseArg) {
        case 0: case 2: case 3: case 7: case 9: case 11:
            var0 = 1; var1 = 0; var2 = 0; break;
        case 4:
            var0 = 0; var1 = 1; var2 = 0; break;
        case 5: case 10:
            var0 = 1; var1 = 1; var2 = 0; break;
        case 6: case 8:
            var0 = 1; var1 = 0; var2 = 1; break;
        default:
            var2 = 0; var1 = 0; var0 = 0; break;
    }
    S->weatherBits = (uint32_t)((uint16_t)S->weatherBits |
                                ((unsigned)(var0 | (var1 * 16) | (var2 << 8)) << 16));
    S->weatherSettings = (uint16_t)((S->weatherSettings & 0xF) |
                                    ((S->weatherBits >> 12) & 0x1110));
}

/* v43 (E-09-3): the sp64 splash-tier selection — WeatherParticle_Update
 * snapshots it at its HEAD (particle.c:839-854): E32D0 < 27000 -> 3,
 * < 135000 -> 4, else 5. The pass-1 intensity ramp (E32D0 += count,
 * particle.c:1393-1394) runs LATER, inside the draw loop — so tick-N
 * splash draws use the tier of E32D0 as it stood AFTER tick N-1's ramp. */
static int snow_sp64_of(int32_t rainIntensity) {
    return (rainIntensity < 27000) ? 3 :
           (rainIntensity < 135000) ? 4 : 5;
}

/* Particle_EnvironmentSet — 1:1 (the runtime weather dispatcher).
 * arg0: 0 none / 1 snow / 2 snow+windFlag / 5 rain / 6 rain+windFlag
 * arg1: the draw case (127 = keep; 2 maps to 3 — the engine quirk).     */
static void particle_environment_set(Snow *S, int arg0, uint32_t arg1) {
    int var_s0, var_s1;
    if (arg1 != 127) {
        S->drawCase = (arg1 == 2) ? 3 : (int)arg1;
    }
    S->rainIntensity = 0;                  /* 800E32D0 = 0 (rain maps) */
    switch (arg0) {
        case 0:
            var_s1 = 0; var_s0 = 0; S->snowEnable = 0; S->rainEnable = 0; break;
        case 1:
            var_s1 = 1; var_s0 = 0; S->snowEnable = 1; S->rainEnable = 0; break;
        case 2:
            var_s1 = 1; var_s0 = 1; S->snowEnable = 1; S->rainEnable = 0; break;
        case 5:
            var_s1 = 2; var_s0 = 0; S->snowEnable = 0; S->rainEnable = 1;
            S->rainIntensity = RAIN_INTENSITY_MAX; break;
        case 6:
            var_s1 = 2; var_s0 = 1; S->snowEnable = 0; S->rainEnable = 1;
            S->rainIntensity = RAIN_INTENSITY_MAX; break;
        default:
            var_s0 = 0; var_s1 = 0; S->snowEnable = 0; S->rainEnable = 0; break;
    }
    /* the engine's OWN flag write in this switch (particle.c:3758-3807):
     * sharedData_800DFB70_0_s00 = 1 on the explicit 5/6 cases only, 0
     * otherwise (3/4/7/8 fall to default -> 0). */
    S->data190 = (arg0 == 5 || arg0 == 6) ? 1 : 0;
    sh1_blood_set_data190(S->data190);
    if (var_s1 == 0) {
        S->weatherBits = (uint32_t)(var_s0 * 4096);
    } else {
        int temp_a1 = var_s0 + 4;
        int shiftAmount = (2 - var_s1) * 6;
        S->weatherBits = (uint32_t)((var_s1 * 16384) | (var_s0 * 4096) |
                                    (temp_a1 << shiftAmount) |
                                    (temp_a1 << (shiftAmount + 3)));
    }
    sh_particle_draw_case_merge(S, S->drawCase);
    S->weatherClass = var_s1;              /* 800E0CA8 */
    S->windFlag = var_s0;                  /* 800E0CAC */
    /* v43 (E-09-3): sp64 follows the rain intensity this call just set
     * (rain recipes 5/6 reset E32D0 to 135000 -> tier 5; everything else
     * zeroes it -> tier 3), so a render between this reset and the first
     * snow_tick draws the engine's tier (the next WeatherParticle_Update
     * head would snapshot the same value).                              */
    S->sp64 = snow_sp64_of(S->rainIntensity);
}

/* sharedFunc_800D0B18_0_s00 — 1:1 (the weather TARGET re-pack that starts
 * the sine cross-fade transition; the engine calls it right after a
 * Particle_EnvironmentSet + SystemUpdate(0) re-init — the map6_s00.c:184-186
 * snow->rain recipe). The bit alchemy below is transcribed verbatim.
 * v12 VERBATIM (D6): the ENTIRE function is gated on g_SysWork.field_234A
 * (engine line 3886) — the transition lock, true at map load and when a
 * 512-tick cross-fade completes, false while one is in flight. It also
 * carries the engine's side effects (lines 3888-3956):
 *   g_SysWork.field_2349 = arg0        (the pass-0 snow density selector)
 *   g_WeatherParticle_PrevPosition.vy = (windFlag == 0 || windFlag == 2)
 *                                ? Q12(0.0005f) : Q12(0.0f)
 *   field_234A = false when the target differs (transition started)
 * Returns 1 when the switch was accepted, 0 when the lock refused it. */
/* V42 D-1: the resolved boot weatherTarget (CLI --weather-target > the
 * camdat track/env weatherTarget; -1 = none) — the K_R restart must
 * re-arm the same cross-fade a fresh boot arms, else restart != fresh. */
static int g_bootWeatherTarget = -1;
/* V45 audit W7: the resolved boot snow seed (--snow-seed, default
 * SNOW_SEED_DEFAULT) — the K_R restart must re-seed the SnowInit warm-up
 * with the same seed the fresh boot's final snow_reset_seed uses, else
 * --snow-seed N restart != fresh. */
static unsigned g_bootSnowSeed = SNOW_SEED_DEFAULT;
/* V48 audit A23-F1: the resolved BOOT weather recipe — weatherBits (E0CB0)
 * exactly as the boot left it (CLI --weather > the camdat env boot > the
 * GLB room field_17 > the map0 default). The K_R restart must re-sync the
 * transition state from THIS, not the live weatherBits: the W key's
 * runtime event re-packs weatherBits (particle_environment_set(2, 127),
 * the map6_s00.c:184 recipe; E0CB0 re-packed at particle.c:3811 and
 * 3815-3820), so after a W press the live bits are the recipe-2 snow
 * packing, not the boot recipe. The engine's room reload never sees a
 * mutated recipe — every map load re-derives E0CB0 from the map header
 * (GameBoot_WorldEnvInit, load_screen.c:36:
 * particleEnviromentSet(field_17, field_16)); the stash is the PoC's
 * restart==fresh-session equivalent. */
static uint32_t g_bootWeatherBits = 0;
static int sh_particle_weather_target_set(Snow *S, int arg0) {
    if (!S->transitionLock) {
        /* engine line 3962: `return false` — the whole body is skipped */
        return 0;
    }
    /* engine lines 3888-3889: field_2349 = field_2348 = arg0 (density) */
    S->snowDensitySel = arg0;

    if (arg0 == 0) {
        S->weatherClass = 0;
    } else if (arg0 < 5) {
        S->weatherClass = 1;
    } else {
        S->weatherClass = 2;
    }
    if (S->weatherClass != 0) {
        S->windFlag = (arg0 - 1) % 4;
    }
    switch (S->weatherClass) {
        case 1:
            S->snowEnable = 1;
            break;
        case 2:
            S->rainEnable = 1;
            S->rainIntensity = 0;      /* 800E32D0 = 0 — ramps back up */
            /* v43 (E-09-3): the tier of the reset intensity — the engine's
             * first post-D0B18 draw uses sp64 = tier(0) = 3 (the next
             * WeatherParticle_Update head snapshots the same value)      */
            S->sp64 = snow_sp64_of(S->rainIntensity);
            /* W229 (F-2): the switch's OWN flag write — particle.c:3915
             * `case 2: sharedData_800DFB70_0_s00 = 1;` — the engine's
             * THIRD data_190 write site (the mode switch :3758-3807 and
             * the completion switch :606-616 are the other two, both
             * mirrored above). The blood pool's live gate
             * (*g_MapOverlayHdr.data_190, env_effects.c:1495/:1729/:1926/
             * :2609) turns on at the SWITCH EVENT, not the cross-fade
             * completion — the old twin delayed it by the full 512-tick
             * transition (~17 s). */
            S->data190 = 1;
            sh1_blood_set_data190(1);
            break;
        default:
            break;
    }
    /* --- the verbatim E0CB4 re-pack (particle.c lines 3927-3940) --- */
    S->weatherTarget &= 0xFFF;             /* E0CB4 &= 0xFFF */
    {
        uint32_t temp = (uint32_t)((S->weatherClass * 4) + S->windFlag) << 12;
        uint32_t temp_a0_2 = S->weatherTarget | temp;
        S->weatherTarget = (S->weatherTarget | temp) & 0xF000;
        temp_a0_2 = (temp_a0_2 * 8) & 0xE38;
        if (S->weatherClass != 0) {
            S->weatherTarget += temp_a0_2 +
                (uint32_t)(((uint32_t)(S->windFlag + 4) << 12) >>
                           (S->weatherClass * 6));
        } else {
            S->weatherTarget += temp_a0_2;
        }
    }
    /* engine line 3958: E0CB8 = (E0CB8 & ~0xF) + (E0CB4 >> 12) — the
     * settings byte follows the NEW target (drives the completion switch) */
    S->weatherSettings = (uint16_t)((S->weatherSettings & ~0xFu) +
                                    (S->weatherTarget >> 12));
    /* engine lines 3942-3945: the lock drops when a transition starts */
    if (S->weatherTarget != S->weatherCurrent) {
        S->transitionLock = 0;
    }
    /* engine lines 3947-3956 (MAP_USE_PARTICLES): the Unk1 vy-ramp feed */
    if (S->windFlag == 0 || S->windFlag == 2) {
        S->prevPosY = 2;                    /* Q12(0.0005f) */
    } else {
        S->prevPosY = 0;                    /* Q12(0.0f)    */
    }
    return 1;
}

/* The WeatherParticle_SystemUpdate weather TRANSITION driver — 1:1 (the
 * `E0CB6 != E0CB4` block: sine-driven bank counts + the 0x200 completion).
 * Runs once per 30 Hz tick BEFORE WeatherParticle_Update, exactly like the
 * engine's SystemUpdate default case. Math_Sin = the raw g_SineTable.
 * v12 VERBATIM (D3/D6): adds the i==0 800DD592 snow-spawn-type switch
 * (particle.c lines 513-592) and the g_SysWork.field_234A completion set
 * (line 599). */
static void sh_particle_weather_tick(Snow *S) {
    if (S->weatherCurrent == S->weatherTarget) return;
    {
        S->weatherTick++;                     /* 800DD598++ (unpaused)   */
        /* temp_s0_2 = sin(Q12_ANGLE(270) + count*2)*(MAX/2) + (MAX/2)
         * temp_a2   = sin(Q12_ANGLE(180) + count*2)*(MAX/2) + (MAX/2)
         * — the MAX/2 is the per-compile WEATHER_PARTICLE_COUNT_MAX/2
         * (particle.c:442-443): 225 on the MAP7_S03 endings compile, 150
         * on every other — W221: the runtime countMax, not the flat 150. */
        int ang270 = 3072 + S->weatherTick * 2;   /* Q12_ANGLE(270.0f) = 3072 */
        int ang180 = 2048 + S->weatherTick * 2;   /* Q12_ANGLE(180.0f) = 2048 */
        int halfMax = S->countMax / 2;            /* MAX/2 — the sine law */
        int temp_s0_2 = (int)(((int64_t)sh_math_sin(ang270) * halfMax) >> 12) + halfMax;
        int temp_a2   = (int)(((int64_t)sh_math_sin(ang180) * halfMax) >> 12) + halfMax;
        /* temp_t0 = E0CB6 >> 14 — the CURRENT weather class (engine line
         * 444; used by the i==0 800DD592 gate below)                        */
        int temp_t0 = (int)(S->weatherCurrent >> 14);
        for (int i = 0; i < 2; i++) {
            /* temp_v1_2 = (E0CB4 >> ((1-i)*6)) & 0x3F — the bank field  */
            int field = (int)((S->weatherTarget >> ((1 - i) * 6)) & 0x3F);
            /* temp_v0 = (E0CB4 >> 6) & 0x3F — the SNOW-bank field (the
             * 800DD592 switch keys on it regardless of i; engine sets
             * temp_v1_3 = temp_v0 unconditionally at lines 448-450)      */
            int snowField = (int)((S->weatherTarget >> 6) & 0x3F);
            int *count = (i == 0) ? &S->addedCount : &S->addedCount1;
            switch (field) {
                case 4: case 6:
                    *count = temp_s0_2; break;
                case 5: case 7:
                    *count = temp_s0_2 * 2; break;
                case 32: case 48:
                    *count = temp_a2; break;
                case 37: case 39: case 53: case 55:
                    *count = temp_s0_2 + halfMax; break;
                case 40: case 56:
                    *count = temp_a2 * 2; break;
                case 44: case 46: case 60: case 62:
                    *count = temp_a2 + halfMax; break;
                case 0:
                    *count = 0; break;
                case 36: case 38: case 52: case 54:
                    *count = halfMax; break;
                case 45: case 47: case 61: case 63:
                    *count = S->countMax; break;
                default: break;
            }
            /* v12 VERBATIM (D3) — the i==0 snow-spawn-type switch
             * (engine lines 513-592, MAP_PARTICLE_HAS_SNOW path):
             *   if (currentClass < 2 && (currentClass != 1 || targetClass < 2))
             *       { 800DD592 = 1; continue; }
             *   switch (snowField) {
             *     4/6/32/48: 800DD592 = (count >= (MAX/4) + 1)
             *     5/7/40/56: 800DD592 = (count >= (MAX/2) + 1)
             *     default:   800DD592 = 1
             *   } — the MAX/4 / MAX/2 are WEATHER_PARTICLE_COUNT_MAX's
             *   per-compile values (particle.c:531/:539): 75/150 on the
             *   300 compiles, 112/225 on the MAP7_S03 endings bank.       */
            if (i == 0) {
                if (temp_t0 < 2) {
                    if (temp_t0 != 1 ||
                        (int)(S->weatherTarget >> 14) < 2) {
                        S->snowTypeEnable = 1;
                        continue;
                    }
                }
                switch (snowField) {
                    case 4: case 6: case 32: case 48:
                        S->snowTypeEnable =
                            !(*count < (S->countMax / 4) + 1);
                        break;
                    case 5: case 7: case 40: case 56:
                        S->snowTypeEnable =
                            !(*count < (S->countMax / 2) + 1);
                        break;
                    default:
                        S->snowTypeEnable = 1;
                        break;
                }
            }
        }
        /* the banks are CONTIGUOUS in one array — clamp BOTH to the array
         * bound. NOTE: the ENGINE has no such clamp; its snow fields 5/7
         * (D0B18 args 2/4 — never called by the shipped game, which only
         * uses arg 6) would set count = temp_s0_2*2 (up to 2*MAX: 600 > 300
         * on the 300 compiles, 900 > 450 on MAP7_S03) and overrun
         * g_Particles[WEATHER_PARTICLE_COUNT_MAX]. We reproduce the
         * verbatim count math above but clamp the stored counts to the
         * per-map active bound — the closest lawful behavior (v11 had the
         * same latent overrun via the W key's snow state). */
        if (S->addedCount < 0) S->addedCount = 0;
        if (S->addedCount > S->countMax) S->addedCount = S->countMax;
        if (S->addedCount1 < 0) S->addedCount1 = 0;
        if (S->addedCount1 > S->countMax - S->addedCount)
            S->addedCount1 = S->countMax - S->addedCount;
        if (S->weatherTick >= 0x200) {
            S->weatherTick = 0;
            S->transitionLock = 1;     /* v12 (D6): g_SysWork.field_234A = true */
            S->weatherCurrent = S->weatherTarget;
            switch ((S->weatherSettings & 0xF) >> 2) {
                case 0: S->snowEnable = 0; S->rainEnable = 0; S->data190 = 0; break;
                case 1: S->snowEnable = 1; S->rainEnable = 0; S->data190 = 0; break;
                case 2: S->snowEnable = 0; S->rainEnable = 1; S->data190 = 1; break;
            }
            /* the completion switch writes the flag too (particle.c:606-616) */
            sh1_blood_set_data190(S->data190);
        }
    }
}

/* ---- WeatherParticle_SnowInit — 1:1 warm-up ---------------------------
 * v8: generalized VERBATIM to the weather class encoded in weatherSettings
 * (sharedData_800E0CB8): settingsState = (E0CB8 & 0xC) >> 2 selects the
 * PARTICLE BANK (1 = snow bank [0], 2 = rain bank [1] — after the engine's
 * settingsState-- the bank index drives g_WeatherParticle_ActiveCount[bank]). The
 * map0_s00 boot (EnvironmentSet(2, 1) -> E0CB8 = 5) keeps the EXACT v7
 * parameterization — settingsState 1 -> SnowType_Light types, density 3,
 * snowType 1 (Heavy) -> spawnMult 2 — with the byte-identical RNG order.
 * v41-ENGFX bug 2: the RNG seed is now a PARAMETER (snow_reset_seed).
 * The engine's WeatherParticle_SnowInit (particle.c:657-799) draws
 * Rng_Rand16() from the GLOBAL kernel RNG and never touches its seed
 * (the boot seed is not in the decomp sources); the PoC models every
 * snow_reset as a FRESH-BOOT stream — the parameter IS that stand-in
 * boot seed, so --snow-seed N drives the warm-up draws too (the old
 * `S.rngSeed = snowSeed;` at the three CLI sites landed BEFORE the
 * reset and was clobbered by SNOW_SEED_DEFAULT at the head — the flag
 * was dead: --snow-seed 999999 rendered identically to 1). */
static void snow_reset_seed(Snow *S, unsigned seed) {
    S->rngSeed = seed;
    int settingsState = (S->weatherSettings & 0xC) >> 2;
    int density;
    for (int i = 0; i < S->countMax; i++) {
        S->p[i].state = 0;
        S->p[i].hide  = 0;
        S->p[i].type  = (settingsState == 1)
                            ? 0               /* SnowType_Light */
                            : (uint8_t)settingsState;
    }
    S->addedCount = 0;
    S->addedCount1 = 0;
    S->spawnCount = 0;

    if (settingsState == 1) {
        /* v12 VERBATIM (D9): engine WeatherParticle_SnowInit line 696:
         *   density = (g_SysWork.field_2349 == 1) ? 1 : 3
         * (v11 hardcoded 3 — right for the map0_s00 boot, wrong after a
         * D0B18(1) switch sets the selector to 1). */
        density = (S->snowDensitySel == 1) ? 1 : 3;
    } else {
        /* W132-C1: the per-overlay warm-up density (particle.c:705-709) —
         * the sewer overlays' rain compile spawns 1 per draw, every other
         * overlay 10 (the old flat 10 gave the DR* rooms 10x the flakes). */
        density = S->sewerRain ? 1 : 10;  /* MAP5_S00 / MAP6_S03 : else    */
    }

    int dt = 136;                      /* Q12(0.1/3) = Q12(1/30)            */
    uint16_t randv = 0;

    if (settingsState) {
        int snowType = S->weatherSettings & 3;
        int bank = settingsState - 1;  /* settingsState-- : the bank index  */
        /* wind speeds (snowType >= SnowType_LightWindy) — never for the
         * runtime EnvironmentSet args (snowType is Heavy here); verbatim   */
        if (snowType >= 2) {
            S->windZ = SNOW_COUNT_LIGHT_MAX * 2;
            S->windX = SNOW_COUNT_LIGHT_MAX * 2;
        } else {
            S->windZ = 0;
            S->windX = 0;
        }
        int spawnMult = (snowType == 0 || snowType == 2) ? 1 : 2;
        int *count = (bank == 0) ? &S->addedCount : &S->addedCount1;

        /* W221: SNOW_SPAWN_COUNT_MAX = WEATHER_PARTICLE_COUNT_MAX/2
         * (particle.c:660/:740) — the per-compile warm-up iteration count
         * AND the Light/LightWindy count clamp (:751): 225 on the MAP7_S03
         * endings compile, 150 on every other. */
        for (int j = 0; j < S->countMax / 2; j++) {
            S->spawnCount = 0;
            randv = (uint16_t)snow_rand16(S);
            *count += spawnMult;
            if (snowType == 0 || snowType == 2) {
                if (*count > S->countMax / 2) *count = S->countMax / 2;
            } else {
                if (*count > S->countMax) *count = S->countMax;
            }
            /* bank 1 (rain) lives at [addedCount0, addedCount0+addedCount1) */
            int base = (bank == 0) ? 0 : S->addedCount;
            for (int i = 0; i < *count; i++) {
                SnowPart *p = &S->p[base + i];
                switch (p->state) {
                case 0:
                    if (S->spawnCount < density) {
                        S->spawnCount++;
                        if (bank == 0) snow_spawn(S, p, &randv);
                        else           rain_spawn(S, p, &randv);
                    }
                    break;
                case 1:
                    if (bank == 0) {
                        snow_spawn_movement_apply(S, p, &randv, dt);
                        if (p->pos[1] == 0) p->state++; /* land -> rest */
                    } else {
                        rain_spawn_movement_apply(S, p, dt);
                        /* S20 audit F1: the engine's Active case in
                         * WeatherParticle_SnowInit is SHARED by both banks
                         * (particle.c:771-781): SpawnMovementApply runs,
                         * then `if (part->position0.vy == 0)
                         * part->stateStep++;` — the check lives in the
                         * CALLER's loop, not inside SpawnMovementApply's
                         * case 1, so it advances warm-up rain to rest
                         * exactly like warm-up snow. The old comment
                         * misread the decomp as banking the advance
                         * inside the case-1 function body. */
                        if (p->pos[1] == 0) p->state++; /* land -> rest */
                    }
                    break;
                default:
                    p->state++;
                    if (p->state >= 16) p->state = 0; /* SNOW_REST_TICKS_MAX (init) */
                    break;
                }
            }
        }
    }
    S->ticksDone = 0;
    S->lastTickT = 0.0;
    S->prevX = 0; S->prevZ = 0;        /* g_WeatherParticle_PrevPosition at load   */
    S->prevYawQ12 = 0;                 /* PrevRotationY (BSS 0 at load)     */
    /* W117 (the v48 A3-1 correction): g_WeatherParticle_Vectors1 is BSS 0
     * only until the FIRST SystemUpdate call — and the map-load call IS a
     * case-0/-1 call (game_boot.c:283-291: vcInitCamera places the boot
     * camera, THEN g_MapOverlayHdr.weatherParticleSystemUpdate(0, ...)),
     * whose tail (particle.c:638, unconditional after the switch — case 0
     * breaks, never returns) writes Vectors1 = Vectors0 = the PLACED boot
     * camera position. The runtime weather switch runs the same case-0 form
     * (map6_s00.c:184-186). So the first STEADY tick's case-1 delta is
     * (bootCam - tick1Cam) ~ 0, NOT (0 - viewPosition) — the old BSS-zero
     * model teleported the whole rain bank by the full view position (one
     * frame of 6 m boundary-mirror hides on any reset with a live bank:
     * seek, K_R, K_B, the W switch). Model the tail write as "pending":
     * the next tick arms prevViewX/Z from its own camera read (the engine
     * wrote the map-load camera; the first steady tick's camera differs by
     * at most one frame of camera motion). */
    S->prevViewArmed = 0;  /* the case-0 tail write — armed at the next tick */
    S->boxX  = 0; S->boxZ = 0;
    S->camMoved = 0;
}

/* the engine-fresh boot seed everywhere the PoC models a fresh session
 * (snow_init, the boot-weather recipes, the seek/backward-jump re-sim,
 * the K_R restart, the B toggle) — identical to the pre-v41 form.
 * W229 (E-4): the BOOT seed is g_bootSnowSeed (= --snow-seed N), NOT
 * the SNOW_SEED_DEFAULT constant — the K_R restart already re-seeds
 * with it (the V45 W7 law: "re-seed with the BOOT seed, not the
 * default — else the re-seeded RNG stream differs from the fresh
 * session's, restart != fresh with any --snow-seed != 1"); the old
 * SNOW_SEED_DEFAULT here re-seeded the seek/backward-jump re-sim
 * (snow_sync_live's scrub arm + snow_sync_exact's target<ticksDone
 * arm — reachable on any camtrack phase wrap, Left-key scrub, or
 * backward seek past a tick already simulated) from seed 1, so any
 * --snow-seed != 1 session rendered differently after its first
 * wrap/scrub than its own fresh boot did. */
static void snow_reset(Snow *S) {
    snow_reset_seed(S, g_bootSnowSeed);
}

/* The engine's RUNTIME weather switch (the map6_s00.c:184-186 event
 * recipe: Particle_EnvironmentSet(2,127) + WeatherParticle_SystemUpdate(0,
 * mapIdx, 0) + sharedFunc_800D0B18_0_s00(6)): the case-0 arm re-runs
 * WeatherParticle_SnowInit on the LIVE state —
 *   - the warm-up draws Rng_Rand16() from the CONTINUING kernel stream
 *     (particle.c:745 — the engine never re-seeds; the fixed boot seed is
 *     the fresh-session stand-in only, snow_reset's law above);
 *   - the arm zeroes ONLY g_WeatherParticle_PrevPosition.vx/vz
 *     (particle.c:406-407) — g_WeatherParticle_PrevRotationY is written
 *     ONLY by the per-tick tail (particle.c:1424), so at the switch it
 *     CARRIES the pre-switch yaw. The old shared snow_reset zeroed it, so
 *     the first post-switch Particle_CameraMovedCheck compared the live
 *     yaw against 0 — |yaw| > Q12_ANGLE(45) (particle.c:641-655) fired a
 *     spurious camMoved, re-randomizing every out-of-box flake for one
 *     tick (particle.c:3226-3236) where the engine mirrored + hid
 *     (type += 240). The fresh-session sites (snow_init, the boot recipes,
 *     the seek/backward re-sim, K_R, the B toggle) keep snow_reset — a
 *     fresh process boot really does start the yaw at the BSS 0. */
static void snow_reset_switch(Snow *S) {
    unsigned liveSeed  = S->rngSeed;   /* the live stream (particle.c:745)  */
    int32_t liveYaw    = S->prevYawQ12;/* the carried tail value (:1424)     */
    snow_reset_seed(S, liveSeed);     /* warm-up FROM the live stream       */
    S->prevYawQ12 = liveYaw;          /* the arm never touches it (:406-407)*/
}

/* g_WeatherParticle_Position x/z = viewPos + horizontal-forward*3m (Q12) — the
 * per-tick box-origin update at the head of WeatherParticle_Update
 * (engine: viewPos + Q12_MULT(Math_Sin/Cos(viewRotY), Q12(3.0)))          */
static void snow_box_origin(Snow *S, v3 camPos, v3 camFwd) {
    float hx = camFwd.x, hz = camFwd.z;
    float hl = sqrtf(hx * hx + hz * hz);
    int32_t ox = (int32_t)floorf(camPos.x * 4096.0f + 0.5f);
    int32_t oz = (int32_t)floorf(camPos.z * 4096.0f + 0.5f);
    if (hl > 1e-6f) {
        ox += (int32_t)floorf((hx / hl) * 12288.0f + 0.5f);
        oz += (int32_t)floorf((hz / hl) * 12288.0f + 0.5f);
    }
    S->boxX = ox; S->boxZ = oz;
}

/* v43 (E-09-1): the engine's per-tick view yaw on the Q12-angle grid —
 * vwGetViewAngle -> vwMatrixToAngleYXZ -> ratan2(mat->m[0][2], mat->m[2][2])
 * (vw_calc.c:260). Math_Sin(yaw) ∝ fwd.x and Math_Cos(yaw) ∝ fwd.z — the
 * same relation snow_box_origin consumes (particle.c:859-860) — so the
 * yaw is atan2(fwd.x, fwd.z)·4096/2π with the ±2048 seam KEPT (the
 * consumer's ABS_DIFF has no wrap normalization). The r2_ratan2
 * quantization is the port's established ratan2 stand-in (declared below
 * at its definition site).                                                    */
static int32_t r2_ratan2(int32_t y, int32_t x);
static int32_t snow_view_yaw_q12(v3 camFwd) {
    int32_t y = (int32_t)floorf(camFwd.x * 4096.0f + 0.5f);
    int32_t x = (int32_t)floorf(camFwd.z * 4096.0f + 0.5f);
    return r2_ratan2(y, x);
}

/* ---- WeatherParticle_Update (steady state, BOTH passes) — 1:1 ----------
 * v8: the full two-bank update — pass 0 = snow [0, addedCount[0]), pass 1
 * = rain [addedCount[0], +addedCount[1]) — plus the weather transition
 * driver (SystemUpdate order), the wind ramp, the rain intensity ramp and
 * the folded RainDraw state mutations.                                   */
static void snow_tick(Snow *S, v3 camPos, v3 camFwd, int dtQ12) {
    /* v8: the weather transition (WeatherParticle_SystemUpdate, BEFORE the
     * particle update — the sine cross-fade between the banks)           */
    sh_particle_weather_tick(S);

    /* v43 (E-09-3): the sp64 snapshot at the head of WeatherParticle_Update
     * (particle.c:839-854) — BEFORE the movement passes and BEFORE the
     * pass-1 intensity ramp (1393-1394) — so tick-N splash draws use
     * tier(E32D0 after tick N-1's ramp): the renderer reads S->sp64 and
     * no longer re-derives the tier from the post-ramp intensity.        */
    S->sp64 = snow_sp64_of(S->rainIntensity);

    /* g_WeatherParticle_Position = viewPos + horizontal-forward * 3m             */
    snow_box_origin(S, camPos, camFwd);

    /* this tick's viewRotation.vy (vwGetViewAngle at the head of
     * SystemUpdate — particle.c:180)                                        */
    int32_t yawQ12 = snow_view_yaw_q12(camFwd);

    if (S->prevX == 0 && S->prevZ == 0) {
        S->prevX = S->boxX; S->prevZ = S->boxZ;   /* first-tick adoption   */
    }

    /* Particle_CameraMovedCheck (particle.c:641-655): dist > 10000 Q12
     * (~2.44m) OR rotY > Q12_ANGLE(45°) = 512 (fixed_point.h:450-451).
     * g_WeatherParticle_PrevRotationY IS written every tick at the end of
     * WeatherParticle_Update (particle.c:1424) — the old "dead check"
     * comment was wrong. ABS_DIFF = ABS(a-b) with NO wrap normalization
     * (arithmetic.h:147-148): a yaw change > 45°/tick (camera cuts, the
     * fixed-cam override, lookAt jumps) fires, and so does any ±180°
     * seam crossing (prev 2047, cur -2047 -> ABS_DIFF 4094 > 512) — a
     * 2-unit turn — which full-circle lookAt tracks hit once per
     * revolution while the translation clause stays false.              */
    {
        /* W142 F2: the engine computes the dist sum in the s32 domain —
         * SQUARE(x)=((x)*(x)) (arithmetic.h:9) on q19_12 = signed int
         * (types.h:26); the products AND the sum wrap mod 2^32 on MIPS,
         * and SquareRoot0(long) (psyq/libgte.h:429) reads the low 32
         * bits as an unsigned sqrt (particle.c:646-647). Emulate the u32
         * law exactly: the (uint32_t) casts + u32 mul/add below yield the
         * same wrapped bit pattern the MIPS s32 ops produce. (The old
         * 0xFFFFFFFF clamp diverged only for dx^2+dz^2 >= 2^32 — a
         * single-tick box-origin jump > ~16 m, e.g. a --cam hard cut:
         * the engine's sqrt of the WRAPPED bits can even come out <=
         * 10000 and leave camMoved FALSE, while the clamp forced 65535
         * -> TRUE.) */
        int32_t dx = S->prevX - S->boxX, dz = S->prevZ - S->boxZ;
        uint32_t dxu = (uint32_t)dx, dzu = (uint32_t)dz;
        uint32_t d2 = dxu * dxu + dzu * dzu;   /* MIPS s32 wrap (mod 2^32) */
        int32_t dyaw = S->prevYawQ12 - yawQ12;
        if (dyaw < 0) dyaw = -dyaw;               /* ABS_DIFF semantics    */
        S->camMoved = (snow_isqrt(d2) > 10000) ||
                      (dyaw > 512);
    }

    /* v12 VERBATIM (D4): the engine draws the per-tick rand BEFORE the
     * wind ramp (WeatherParticle_Update line 888 vs lines 891-933); v11 drew it
     * after the ramp. No behavioral difference while the wind ramp
     * consumes no RNG (non-windy boots), but with windy weather live
     * (D0B18 args 2-4/6-8) the ramp draws 2 per tick — the order must
     * match the engine exactly. */
    uint16_t randv = (uint16_t)snow_rand16(S);    /* per-tick rand draw    */

    /* v8: the wind-speed ramp (WeatherParticle_Update, verbatim). v12: the wind
     * flag (800E0CAC) >= 2 is now REACHABLE — D0B18 args 2-4 (snow wind
     * 1-3) and 6-8 (rain wind 1-3) set it via (arg0-1)%4 (the engine's
     * map-header field_17 path — the shipped game itself only ever calls
     * D0B18(6), but the full weather range is exposed for testing). */
    if (S->windFlag >= 2) {
        /* Wind is active: ramp to 200, then add bounded randomness */
        if (S->windX < 200) S->windX++;
        else {
            S->windX += (int)((uint32_t)snow_rand16(S) % 17) - 8; /* GEN(-8,8) */
            if (S->windX < 200) S->windX = 200;
            if (S->windX > 800) S->windX = 800;
        }
        if (S->windZ < 200) S->windZ++;
        else {
            S->windZ += (int)((uint32_t)snow_rand16(S) % 17) - 8;
            if (S->windZ < 20) S->windZ = 20;   /* engine quirk: 20, not 200 */
            if (S->windZ > 800) S->windZ = 800;
        }
    } else {
        /* Wind disabled: ramp the speeds down to 0 */
        if (S->windX != 0) S->windX--;
        if (S->windZ != 0) S->windZ--;
    }

    S->spawnCount = 0;                            /* shared spawn budget   */
    int32_t deltaX = S->prevX - S->boxX;          /* world-anchor delta    */
    int32_t deltaZ = S->prevZ - S->boxZ;
    /* v8: the RAIN anchor delta — g_ParticleVectors1.viewPosition minus
     * g_ParticleVectors0.viewPosition (the raw view positions, NOT the box
     * origins) — Particle_MovementUpdate case 1 (the GENERIC compile's
     * :3274-3275; W189: the sewer pair's build takes the box delta instead
     * — see the pass-1 routing below)                            */
    int32_t curViewX = (int32_t)floorf(camPos.x * 4096.0f + 0.5f);
    int32_t curViewZ = (int32_t)floorf(camPos.z * 4096.0f + 0.5f);
    /* W117: the pending case-0 tail write — Vectors1 takes THIS reset's
     * camera position (the engine's map-load/switch-moment write) */
    if (!S->prevViewArmed) {
        S->prevViewX = curViewX;
        S->prevViewZ = curViewZ;
        S->prevViewArmed = 1;
    }
    int32_t deltaX1 = S->prevViewX - curViewX;
    int32_t deltaZ1 = S->prevViewZ - curViewZ;

    /* ---- pass 0: SNOW bank [0, addedCount) ---- */
    for (int i = 0; i < S->addedCount &&
                    i < WEATHER_PARTICLE_COUNT_MAX; i++) {
        SnowPart *p = &S->p[i];
        p->type %= 240;                            /* curPart->type_1F %= 0xF0 */
        p->hide  = 0;
        if (p->type >= 2) { p->state = 0; p->type = 0; }  /* pass-0 policing */
        switch (p->state) {
        case 0:
            /* v12 VERBATIM (D9): pass-0 spawn density is
             * (g_SysWork.field_2349 == 1) ? 1 : 3 (WeatherParticle_Update line
             * 1293) — the selector is the map header's field_17 at boot
             * (= 2 for map0_s00) and the D0B18 arg after a runtime switch. */
            if (S->spawnCount < (S->snowDensitySel == 1 ? 1 : 3)) {
                S->spawnCount++;
                snow_spawn(S, p, &randv);
            }
            break;
        case 1:
            snow_movement_update(S, p, &randv, deltaX, deltaZ, dtQ12);
            if (p->type >= 240) p->hide = 1;      /* engine draw sees >=240 */
            break;
        default:
            p->state++;
            if (p->state < 32) snow_rest_handler(S, p, deltaX, deltaZ, 0);
            /* W221: the engine's rest branch is ONE switch shared by BOTH
             * passes (the pass loop wraps it, particle.c:1352-1379) — the
             * MAP_PARTICLE_HAS_800D0690 else leg (:1372-1377) is therefore
             * compiled for the snow pass too on the 7 drip overlays. It is
             * UNREACHABLE there engine-true: the same tick's Particle_
             * SnowDraw fold resets any resting snow particle at stateStep
             * >= 31 (:2611-2615, our fold right below) before it can pass
             * 32 — mirrored verbatim, dead like the engine's own leg. */
            else if (S->dripRefall)
                rain_drip_refall(p, deltaX, deltaZ, dtQ12);
            break;
        }
    }

    /* post-fixup: Particle_SnowDraw's state mutations, exactly once per
     * tick (the engine applies them during its 30Hz draw pass; our render
     * may run more often, so they are folded here and the render is pure) */
    for (int i = 0; i < S->addedCount &&
                    i < WEATHER_PARTICLE_COUNT_MAX; i++) {
        SnowPart *p = &S->p[i];
        if (p->hide) {
            p->type = (uint8_t)(p->type + 16);    /* engine u8 wrap        */
            if (p->state >= 31) p->state = 0;
        } else if (p->state >= 31) {
            p->state = 0;                         /* rest expiry           */
        }
    }

    /* ---- v8 pass 1: RAIN bank [addedCount, +addedCount1) — 1:1 ---- */
    /* W189: the rain anchor delta is COMPILE-SELECTED (the engine picks it
     * per particle.c build): the SEWER pair (MAP5_S00 || MAP6_S03) takes
     * the BOX delta — the MovementUpdate function-head `#elif`
     * (particle.c:3191-3194): deltaXCase1 = g_WeatherParticle_PrevPosition
     * - g_WeatherParticle_Position, the SAME source as the snow pass's
     * deltaXCase0 (particle.c:3189-3190, our deltaX/deltaZ above); every
     * other rain compile takes the VIEW delta inside case 1
     * (particle.c:3273-3275, `#if !defined(MAP5_S00) &&
     * !defined(MAP6_S03)`): Vectors1.viewPosition - Vectors0.viewPosition
     * (our deltaX1/deltaZ1). The old port passed the view delta
     * unconditionally. */
    int32_t rainDX = S->sewerRain ? deltaX : deltaX1;
    int32_t rainDZ = S->sewerRain ? deltaZ : deltaZ1;
    for (int i = S->addedCount;
         i < S->addedCount + S->addedCount1 &&
         i < WEATHER_PARTICLE_COUNT_MAX; i++) {
        SnowPart *p = &S->p[i];
        p->type %= 240;
        if (p->type < 2 || p->type > 3) {         /* pass-1 policing       */
            p->state = 0;
            p->type = 2;
        }
        switch (p->state) {
        case 0:
            /* W132-C1 (steady state): the tick's pass-1 density —
             * WeatherParticle_Update's default-case branch
             * (particle.c:1299-1303): 1 for the MAP5_S00/MAP6_S03
             * sewer overlays, 10 for every other rain compile (the
             * snow_reset_seed warm-up carries the same law). */
            if (S->spawnCount < (S->sewerRain ? 1 : 10)) {
                S->spawnCount++;
                rain_spawn(S, p, &randv);
            }
            break;
        case 1:
            rain_movement_update(S, p, &randv, rainDX, rainDZ, dtQ12);
            break;
        default:
            p->state++;
            if (p->state < 32)
                snow_rest_handler(S, p, deltaX, deltaZ, 1);
            /* W221 (particle.c:1372-1377): the drip overlays' else leg —
             * the resting particle re-falls instead of freezing at
             * stateStep 32..48 (the type-3 49-reset RainDraw fold below
             * bounds the drip window; splashes reset at 17, so only the
             * FloorType_11 puddle drips reach this leg). On the three
             * non-800D0690 rain overlays (MAP0_S00/MAP1_S02/MAP4_S03)
             * and every snow-only compile the leg is not compiled —
             * the resting particle simply freezes until the u8
             * stateStep wraps to Spawn at 256. */
            else if (S->dripRefall)
                rain_drip_refall(p, deltaX, deltaZ, dtQ12);
            break;
        }
    }
    /* post-fixup: the folded Particle_RainDraw state resets (once per
     * tick — the engine applies them during its 30Hz draw pass):
     *   type 2/242 (splash): state >= 17 -> respawn
     *   type 3     (drip):   state >= 49 -> respawn                        */
    for (int i = S->addedCount;
         i < S->addedCount + S->addedCount1 &&
         i < WEATHER_PARTICLE_COUNT_MAX; i++) {
        SnowPart *p = &S->p[i];
        if ((p->type == 2 || p->type == 242) && p->state >= 17)
            p->state = 0;
        else if (p->type == 3 && p->state >= 49)
            p->state = 0;
    }
    /* v8: the rain intensity ramp — E32D0 += g_WeatherParticle_ActiveCount[1],
     * clamped to 135000 (the engine does it entering the pass-1 DRAW loop;
     * drives the splash growth rate sp64 and the rain sound volume)      */
    S->rainIntensity += S->addedCount1;
    if (S->rainIntensity < 0) S->rainIntensity = 0;
    if (S->rainIntensity > RAIN_INTENSITY_MAX) S->rainIntensity = RAIN_INTENSITY_MAX;

    /* v12 VERBATIM (D5): the engine zeroes the tail beyond BOTH banks
     * after every update (WeatherParticle_SystemUpdate lines 631-634) —
     *   for (i = addedCount[0] + addedCount[1]; i < WEATHER_PARTICLE_COUNT_MAX; i++)
     *       g_Particles[i].stateStep_1E = 0;
     * so particles entering a GROWN bank (the sine ramp) start in the
     * Spawn state instead of resurrecting with stale state. */
    {
        int tail = S->addedCount + S->addedCount1;
        if (tail > S->countMax) tail = S->countMax;
        for (int i = tail; i < S->countMax; i++)
            S->p[i].state = 0;
    }

    /* g_WeatherParticle_PrevPosition = current position                         */
    S->prevX = S->boxX; S->prevZ = S->boxZ;
    /* g_WeatherParticle_PrevRotationY = viewRotation.vy (particle.c:1424) */
    S->prevYawQ12 = yawQ12;
    /* v8: g_ParticleVectors1 = g_ParticleVectors0 (end of SystemUpdate)  */
    S->prevViewX = curViewX;
    S->prevViewZ = curViewZ;
}

/* ==================================================================== */
/* W207 (ENDSNOW): THE CUTSCENE WEATHER ROWS — the walk's fire-hold      */
/* twin of the END-family drivers' own calls (the W197 smoke family's    */
/* pending-slot precedent: the walk has no Snow pointer, the module      */
/* consumes the queued calls at its own per-frame sync, which runs       */
/* right after playback_step in every session loop).                     */
/*                                                                       */
/* THE ENGINE LAWS (silent-hill-decomp @ ae9ba34f3):                     */
/*  Particle_EnvironmentSet(arg0, arg1) — particle.c:3733+: the runtime  */
/*    recipe re-pack (E0CB0 via sharedFunc_800D0A60; arg1 127 = keep the */
/*    draw case) — the port's particle_environment_set twin (1:1).       */
/*  WeatherParticle_SystemUpdate(0, mapIdx, 0) — the case-0 re-init arm  */
/*    (particle.c:186-423): E32D4 (the RAIN-compile gravity — inert on   */
/*    the snow-only MAP7_S03 compile), DD592 = 1, DD598 = 0, PrevPosition */
/*    = 0, field_234A = true (an in-flight cross-fade is ABORTED —       */
/*    E0CB6 = E0CB4 = E0CB0), then WeatherParticle_SnowInit re-runs (the */
/*    warm-up). NO WeatherParticle_Update that tick — nothing draws.     */
/*    The port: the K_W case-0 arm body verbatim (sh1_main.c:1836-1849)  */
/*    minus the D0B18 leg.                                               */
/*  WeatherParticle_SystemUpdate(0, mapIdx, 1) — the default case        */
/*    (particle.c:425-635): the transition driver + WeatherParticle_     */
/*    Update (the UPDATE *IS* THE DRAW) + the beyond-banks zero — the    */
/*    port's per-frame snow_tick already runs exactly this, so the row   */
/*    fires as the ARM of the MAP7_S03 draw window (game_sys_states.c:   */
/*    166-169: the automatic per-tick call is disabled on that map; the  */
/*    driver's own call is the ONLY tick source) + the trace.            */
/*  sharedFunc_800D0B18_0_s00(6) — particle.c:3881+: the snow->rain      */
/*    TARGET cross-fade (the 512-tick sine ramp) — the port's            */
/*    sh_particle_weather_target_set twin (RSU case 0, map6_s00.c:186).  */
/* ==================================================================== */

/* the pending fire-hold slots (one per form; the walk queues at most one
 * of each per tick — the engine's own per-tick call order) */
static int      g_weatherCsEnvSet;      /* 1 = queued */
static int      g_weatherCsEnvArg0;
static unsigned g_weatherCsEnvArg1;
static char     g_weatherCsEnvOverlay[12];
static int      g_weatherCsSysUpdate;   /* 1 = queued */
static int      g_weatherCsSysArg3;     /* the engine's arg3 */
static char     g_weatherCsSysOverlay[12];
static int      g_weatherCsTarget;      /* 1 = queued */
static int      g_weatherCsTgtArg0;
static char     g_weatherCsTgtOverlay[12];

/* the family binding check: the engine's driver fn runs only on ITS OWN
 * overlay (the ENDAA/ENDBA pair is compiled in map7_s03, RSU's recipe in
 * map6_s00); a row whose overlay does not match the booted room's
 * SH1X.env.overlay is an engine-impossible cross-map fire — the honest
 * no-op (the smoke family's own binding law, sh1_smoke.c:616-619). */
static int weather_cs_binding_ok(const Snow *S, const char *overlay) {
    return overlay[0] == '\0' ||
           (S->sc && S->sc->sh1x.envOverlay[0] &&
            !strcmp(S->sc->sh1x.envOverlay, overlay));
}

void sh1_weather_cutscene_env_set(const char *overlay, int arg0,
                                  unsigned arg1) {
    g_weatherCsEnvSet = 1;
    g_weatherCsEnvArg0 = arg0;
    g_weatherCsEnvArg1 = arg1;
    snprintf(g_weatherCsEnvOverlay, sizeof(g_weatherCsEnvOverlay), "%s",
             overlay);
}

void sh1_weather_cutscene_sys_update(const char *overlay, int arg3) {
    g_weatherCsSysUpdate = 1;
    g_weatherCsSysArg3 = arg3;
    snprintf(g_weatherCsSysOverlay, sizeof(g_weatherCsSysOverlay), "%s",
             overlay);
}

void sh1_weather_cutscene_target(const char *overlay, int arg0) {
    g_weatherCsTarget = 1;
    g_weatherCsTgtArg0 = arg0;
    snprintf(g_weatherCsTgtOverlay, sizeof(g_weatherCsTgtOverlay), "%s",
             overlay);
}

/* W207-salvage: the walk's re-arm (the K_R restart / the scrub-back /
 * the E-SPLIT re-boot) drops any queued call and lapses the draw
 * window — the engine has no restart, but a stale queue would fire a
 * dead driver's row into the re-armed walk's first frame. */
void sh1_weather_cutscene_reset(void) {
    g_weatherCsEnvSet = 0;
    g_weatherCsSysUpdate = 0;
    g_weatherCsTarget = 0;
}

/* the W207 draw gate: is the per-tick weather call-site ACTIVE on this
 * map right now? (game_sys_states.c:166-169 — every map but MAP7_S03
 * runs the automatic per-tick; MAP7_S03 needs the driver's own arm). */
int sh1_weather_draw_on(const Snow *S) {
    return !S->mapIdxGate || S->cutsceneArmedTicks > 0;
}

/* consume the walk's queued calls at the sync head (the engine's own
 * call order: the EnvironmentSet re-pack FIRST, then the same tick's
 * SystemUpdate arm — map7_s03_3.c:7258-7266 / map6_s00.c:184-186) */
static void weather_cutscene_consume(Snow *S) {
    if (g_weatherCsEnvSet) {
        g_weatherCsEnvSet = 0;
        if (weather_cs_binding_ok(S, g_weatherCsEnvOverlay)) {
            particle_environment_set(S, g_weatherCsEnvArg0,
                                     g_weatherCsEnvArg1);
        } else {
            LOG_INFO("[weather] cutscene EnvironmentSet(%d, %u) refused — "
                   "the family binding (the row's overlay %s vs the booted "
                   "%s; the engine's driver never runs cross-map)\n",
                   g_weatherCsEnvArg0, g_weatherCsEnvArg1,
                   g_weatherCsEnvOverlay,
                   S->sc ? S->sc->sh1x.envOverlay : "?");
        }
    }
    if (g_weatherCsSysUpdate) {
        int arg3 = g_weatherCsSysArg3;
        g_weatherCsSysUpdate = 0;
        if (weather_cs_binding_ok(S, g_weatherCsSysOverlay)) {
            if (arg3 == 0) {
                /* the case-0 re-init arm — the K_W body verbatim minus
                 * the D0B18 leg (E32D4 is the rain-compile constant; the
                 * snow-only MAP7_S03 compile skips the engine's write).
                 * W207-salvage: the grid bookkeeping rides AROUND the
                 * re-init — the engine's SystemUpdate(0) re-warms the
                 * bank (SnowInit, particle.c:418) but never rewinds the
                 * session clock, so the port's ticksDone/lastTickT (the
                 * 30Hz grid the sync advances against) must survive it
                 * too (snow_reset_seed zeroes them; without this the
                 * next sync would replay EVERY tick since boot in one
                 * frame and the fresh warm-up bank would arrive already
                 * thousands of ticks old). */
                int    gridTicks = S->ticksDone;
                double gridT     = S->lastTickT;
                S->rainGravity = S->sewerRain ? 3 : 30;
                S->snowTypeEnable = 1;   /* DD592 (particle.c:393)      */
                S->weatherTick = 0;      /* DD598 = 0 (particle.c:402)  */
                S->transitionLock = 1;   /* field_234A (particle.c:409) */
                S->weatherSettings = (uint16_t)(S->weatherBits >> 12);
                S->weatherCurrent = S->weatherBits;  /* E0CB6 = E0CB0  */
                S->weatherTarget = S->weatherBits;   /* E0CB4 = E0CB0  */
                snow_reset_switch(S);    /* SnowInit (particle.c:418)   */
                S->ticksDone = gridTicks;
                S->lastTickT = gridT;
            } else {
                /* arg3 != 0: the per-tick default case — the port's
                 * per-frame snow_tick already runs the transition driver
                 * + WeatherParticle_Update + the tail zero; the row's
                 * unique work is the ARM of the MAP7_S03 draw window */
                if (S->cutsceneArmedTicks < 3)
                    S->cutsceneArmedTicks = 3;
            }
        } else {
            LOG_INFO("[weather] cutscene SystemUpdate(0, mapIdx, %d) "
                   "refused — the family binding (the row's overlay %s vs "
                   "the booted %s)\n", arg3, g_weatherCsSysOverlay,
                   S->sc ? S->sc->sh1x.envOverlay : "?");
        }
    }
    if (g_weatherCsTarget) {
        int arg0 = g_weatherCsTgtArg0;
        g_weatherCsTarget = 0;
        if (weather_cs_binding_ok(S, g_weatherCsTgtOverlay)) {
            if (!sh_particle_weather_target_set(S, arg0))
                LOG_WARN("[weather] cutscene D0B18(%d) REFUSED — the "
                       "transition lock (a 512-tick cross-fade is in "
                       "flight, particle.c:3886)\n", arg0);
        } else {
            LOG_INFO("[weather] cutscene D0B18(%d) refused — the family "
                   "binding (the row's overlay %s vs the booted %s)\n",
                   arg0, g_weatherCsTgtOverlay,
                   S->sc ? S->sc->sh1x.envOverlay : "?");
        }
    }
}

/* fixed debug camera override (--cam x y z tx ty tz [fov]) */
typedef struct {
    int useFixed;
    v3 eye, target;
    float fovDeg;
    struct Sh1DmsPlayer *cut;   /* W80: the DMS cutscene source (--cutscene) —
                                 * playback_step advances g_Cutscene_Timer and
                                 * refreshes eye/target/fovDeg per tick BEFORE
                                 * the static branch reads them, so the DMS
                                 * camera rides this same override path */
    int cutDynamics;            /* W90b: --cutscene-dynamics — the camera
                                 * rides the REAL vcExecCamera machinery
                                 * (W134-A6/D3: warp=true re-armed EVERY
                                 * tick, the drivers' 43/43 form) instead
                                 * of the direct hard-glued apply */
} CamOverrideFixed;

/* snow camera source: during PLAYBACK the engine samples the ACTUAL view
 * camera (vwGetViewPosition/Angle) — for us that is the camdat turn-filter
 * camera; on deterministic seeks/backward jumps the editor snaps the turn
 * filter, so the exact track camera is the faithful re-simulation source. */

/* advance the 30Hz simulation with the exact TRACK camera (seek/shot path):
 * ticks at k/30 boundaries, camera = camtrack_eval(k/30)                  */
static void snow_sync_exact(Snow *S, double t, const CamTrack *track,
                            const CamOverrideFixed *ovr);

/* advance the 30Hz simulation with the LIVE (turn-filter) camera: called
 * per rendered frame; ticks 30Hz boundaries using the current smoothed
 * camera exactly like the engine ticks against its real view.
 * W207 (ENDSNOW): the frame's head consumes the walk's queued weather
 * calls (the engine's own driver body runs BEFORE the render), then the
 * MAP7_S03 call-site gate stands (game_sys_states.c:166-169 — that map's
 * per-tick update exists ONLY while an END driver's SystemUpdate(0,
 * mapIdx, 1) keeps the window armed); each executed tick spends one arm
 * unit, so the window lapses ~3 ticks after the driver stops calling —
 * the engine's own Gameplay-return leaves the map weatherless again.
 * The DORMANT branch (the gate closed) still advances the 30Hz grid
 * bookkeeping to the session clock — the engine simply runs no weather
 * update on that map, so no tick debt may pile up (the arm's case-0
 * re-init re-warms the bank at the window entry; a debt would replay
 * every dormant tick in one frame and age that fresh bank instantly). */
static void snow_sync_live(Snow *S, double t, v3 camPos, v3 camFwd,
                           const CamTrack *track, const CamOverrideFixed *ovr) {
    weather_cutscene_consume(S);
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (!sh1_weather_draw_on(S)) {
        /* the MAP7_S03 dormancy: the bank stays as the last re-init left
         * it (the engine seeds at boot, particle.c:186-423 via game_boot.
         * c:291, and never updates it on this map); the grid follows the
         * session clock so the next armed frame ticks from NOW */
        S->ticksDone = target;
        S->lastTickT = t;
        return;
    }
    if (target < S->ticksDone || t < S->lastTickT - 1e-9) {
        /* backward jump (scrub/restart): seek semantics — re-simulate
         * deterministically from the fixed seed with the exact track cam */
        snow_reset(S);
        snow_sync_exact(S, t, track, ovr);
        return;
    }
    while (S->ticksDone < target) {
        snow_tick(S, camPos, camFwd, SNOW_TS30);   /* live camera at the boundary */
        S->ticksDone++;
        if (S->cutsceneArmedTicks > 0) S->cutsceneArmedTicks--;
        S->lastTickT = (double)S->ticksDone / 30.0;
    }
    S->lastTickT = t;
}

/* v43 (E-09-4): the engine's V_BLANKS_MAX stall catch-up — ONE
 * WeatherParticle_Update with g_DeltaTime = 273 instead of two 1x ticks.
 * game_main.c:133-136 (H_BLANKS_PER_FRAME_MIN 1052, H_BLANKS_Q12_TO_SEC_
 * SCALE 1063, V_BLANKS_MAX 4) and :284-292 (g_VBlanks = MIN(·, 4),
 * vCount = MIN(GsGetVcount(), 1052), g_DeltaTime = Q12_MULT(vCount, 1063)
 * = 1052·1063>>12 = 273 ≈ 2.007× the 136 tick): one MainLoop frame that
 * spans >= 2 tick-times runs ONE particle update with that dt — one RNG
 * stream step, one spawn gate, one stateStep advance, one weatherTick,
 * one camera sample — while the session clock advances the full 2
 * tick-times. The grid bookkeeping advances 2 ticks to stay in lockstep
 * with the session clock for the next sync.
 * W189-E (known approximation — the intermediate 204): the engine's dt
 * is MIN(GsGetVcount(), 1052)·1063>>12 (game_main.c:287-292) — 136 (2
 * vblanks), 204 (3), 273 (4+ capped); only {136, 273} are modeled — a
 * frame spanning 1..2 tick-times runs one 136 tick vs the engine's ONE
 * dt=204 update: ~68 Q12 under-advance per such frame, RNG 1/frame.  */
static void snow_sync_live_stall(Snow *S, double t, v3 camPos, v3 camFwd) {
    weather_cutscene_consume(S);   /* W207: the stall frame's own consume */
    if (!sh1_weather_draw_on(S)) {  /* the MAP7_S03 dormancy: the grid still
         * advances 2 (the stall frame's own law) — no tick debt */
        S->ticksDone += 2;
        S->lastTickT  = t;
        return;
    }
    snow_tick(S, camPos, camFwd, 273);
    S->ticksDone += 2;
    if (S->cutsceneArmedTicks > 1) S->cutsceneArmedTicks -= 2;  /* W207 */
    S->lastTickT  = t;
}

/* deterministic variant: camera strictly from evalTrack (editor paused /
 * scrubbed semantics; also the --shot / benchmark path)                   */
static void snow_sync_exact(Snow *S, double t, const CamTrack *track,
                            const CamOverrideFixed *ovr) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (target < S->ticksDone) snow_reset(S);
    if (S->ticksDone == 0) {
        v3 pos, fwd;
        if (ovr && ovr->useFixed) {
            pos = ovr->eye;
            fwd = v3_norm(v3_sub(ovr->target, ovr->eye));
        } else {
            TrackEv ev = camtrack_eval(track, t);
            pos = ev.pos;
            /* the engine uses the view ROTATION (actual camera), which at
             * map load equals the track camera: forward = look direction */
            v3 lookDir = ev.hasLookAt ? v3_norm(v3_sub(ev.lookAt, ev.pos))
                                      : (v3){0.0f, 0.0f, -1.0f};
            fwd = lookDir;
        }
        snow_box_origin(S, pos, fwd);      /* no RNG consumed, no tick */
    }
    while (S->ticksDone < target) {
        double tk = (double)(S->ticksDone + 1) / 30.0;
        v3 pos, fwd;
        if (ovr && ovr->useFixed) {
            pos = ovr->eye;
            fwd = v3_norm(v3_sub(ovr->target, ovr->eye));
        } else {
            TrackEv ev = camtrack_eval(track, tk);
            pos = ev.pos;
            v3 lookDir = ev.hasLookAt ? v3_norm(v3_sub(ev.lookAt, ev.pos))
                                      : (v3){0.0f, 0.0f, -1.0f};
            fwd = lookDir;
        }
        snow_tick(S, pos, fwd, SNOW_TS30);
        S->ticksDone++;
        if (S->cutsceneArmedTicks > 0) S->cutsceneArmedTicks--;  /* W207 */
    }
    S->lastTickT = t;
}

static void snow_init(Snow *S, const Scene *sc, const CamTrack *trk) {
    memset(S, 0, sizeof(*S));
    S->sc = sc;
    S->enabled = 1;
    snow_ground_build(S, trk);
    /* v8: the map0_s00 boot weather — the engine's map-load sequence
     * (load_screen): Particle_EnvironmentSet(field_17 = 2, field_16 = 1)
     * then WeatherParticle_SystemUpdate(0,...) case 0:
     *   E0CB8 = FP_FROM(E0CB0, 12); E0CB4 = E0CB6 = E0CB0;
     *   E32D4 = 30 (rain gravity, not MAP5/MAP6); 800DD592 = 1;
     *   WeatherParticle_SnowInit (the warm-up) — snow class 1, SnowType_Heavy,
     *   density 3, spawnMult 2, wind 0 (engine-identical to the v7 boot).
     * The RNG order of the warm-up is UNCHANGED (EnvironmentSet and the
     * case-0 sync consume no draws).
     * v12 VERBATIM (D6/D9): the boot also arms the transition lock
     * (g_SysWork.field_234A = true, SystemUpdate case 0, particle.c:409).
     * W142 F1: the boot SETS the density selector from the map header —
     * the boot IS the NO_VALUE SystemUpdate (game_boot.c:291:
     * g_MapOverlayHdr.weatherParticleSystemUpdate(0, mapOvlId, NO_VALUE)),
     * whose branch (particle.c:396-400) copies g_MapOverlayHdr.field_17
     * (map0_s00 header.c:51 = 2) into g_SysWork.field_2349. The old "BSS
     * 0" provenance was wrong; 0 vs 2 is behaviorally inert (both select
     * density 3 via (field_2349 == 1) ? 1 : 3, particle.c:696/:1293 —
     * matching the sh1_snow.c header's density=3 (field_2349=2)). */
    particle_environment_set(S, 2, 1);
    S->weatherSettings = (uint16_t)(S->weatherBits >> 12);
    S->weatherCurrent = S->weatherBits;
    S->weatherTarget = S->weatherBits;
    S->rainGravity = 30;
    S->snowTypeEnable = 1;
    S->weatherTick = 0;
    S->transitionLock = 1;      /* field_234A = true at map load      */
    S->snowDensitySel = 2;      /* g_SysWork.field_2349 = map header field_17
                                 * (the boot's NO_VALUE call, game_boot.c:291) */
    S->prevPosY = 0;            /* g_WeatherParticle_PrevPosition.vy (BSS 0) */
    /* W207 (ENDSNOW): THE MAP7_S03 CALL-SITE GATE — GameState_InGame_
     * Update runs the per-tick weatherParticleSystemUpdate(0, mapIdx, 1)
     * for EVERY map EXCEPT MapIdx_MAP7_S03 (game_sys_states.c:166-169):
     * on the endings map the boot's case-0/NO_VALUE arm (game_boot.c:291)
     * seeds the bank but NOTHING updates or draws it (WeatherParticle_
     * Update IS the draw, particle.c:625) until the END drivers' own
     * pre-switch calls take over (map7_s03_3.c:7258-7266 func_800E787C
     * ENDAA step 31 / :7665-7673 func_800E86BC ENDBA step 8). The gate
     * stands in sh1_weather_draw_on (the sync + the renderer); the
     * drivers' per-tick SystemUpdate(0, mapIdx, 1) rows keep the window
     * armed (cutsceneArmedTicks). The room's overlay is the GLB's
     * SH1X.env.overlay (sc->sh1x.envOverlay — the endings rooms boot
     * "MAP7_S03"). */
    S->mapIdxGate = sc && sc->sh1x.envOverlay[0] &&
                    !strcmp(sc->sh1x.envOverlay, "MAP7_S03");
    /* W221: WEATHER_PARTICLE_COUNT_MAX is a PER-COMPILE constant
     * (particle.h:6-10: #if defined(MAP7_S03) 450 #else 300) — the
     * endings overlay's own bank bound. The runtime active bound rides
     * the SAME mapIdxGate set above (the one binary's per-map "compile"),
     * so the endings room's warm-up runs 225 iterations x spawnMult 2 =
     * 450 flakes engine-true (SnowInit SNOW_COUNT_MAX /
     * SNOW_SPAWN_COUNT_MAX, particle.c:659-660) and every count law
     * (the sine driver, the 800DD592 thresholds, the tail zero) scales
     * with it; every other overlay keeps the byte-identical 300-family
     * path. */
    S->countMax = S->mapIdxGate ? 450 : 300;
    /* W221: the MAP_PARTICLE_HAS_800D0690 compile gate (particle.c:76) as
     * the per-overlay runtime flag — the 7 rain overlays minus
     * MAP0_S00/MAP1_S02/MAP4_S03 (the sym.map census: exactly
     * map1_s03/map4_s02/map4_s04/map4_s05/map5_s00/map6_s00/map6_s03
     * carry sharedFunc_800D0690_1_s03). Read live by snow_tick's rest
     * branches; a session never changes overlays, so this one boot set
     * (the mapIdxGate/sewerRain pattern) covers every later re-warm. */
    S->dripRefall =
        sc && sc->sh1x.envOverlay[0] &&
        (!strcmp(sc->sh1x.envOverlay, "MAP1_S03") ||
         !strcmp(sc->sh1x.envOverlay, "MAP4_S02") ||
         !strcmp(sc->sh1x.envOverlay, "MAP4_S04") ||
         !strcmp(sc->sh1x.envOverlay, "MAP4_S05") ||
         !strcmp(sc->sh1x.envOverlay, "MAP5_S00") ||
         !strcmp(sc->sh1x.envOverlay, "MAP6_S00") ||
         !strcmp(sc->sh1x.envOverlay, "MAP6_S03"));
    snow_reset(S);
}

