/* ==================================================================== */
/* ENGINE FOG — 1:1 from silent-hill-decomp                              */
/* ==================================================================== */
typedef struct {
    int32_t fogDistanceQ12;       /* the table's INTEGER Q12 — engine form:
                                   * map_info.c:37 .fogDistance = Q12(13.5f) =
                                   * (s32)(13.5f * 4096) = 55296 (TO_FIXED trunc,
                                   * fixed_point.h:30-31); the apply path passes
                                   * it through UNCHANGED (effects.c:366
                                   * arg0->params = *preset — the params copy; :390
                                   * arg0->fogDistance = preset->fogDistance —
                                   * the STATE field; :915 fogDistCpy =
                                   * state->params.fogDistance -> :917
                                   * WorldEnvRender_FogDistanceSet) — no float
                                   * re-derivation (a round form diverges +1 for any
                                   * literal whose Q12 product has fraction >= 0.5) */
    uint8_t fogColor[3];          /* WORLD_ENV_PRESETS[21] row [1] */
    uint32_t worldTintQ12[3];     /* Q12(0.95/1.00/1.08)           */
    uint32_t field6Q12;           /* Q12(1.1) -> g_WorldEnvRenderWork.field_20 */
} FogPreset;

/* WORLD_ENV_PRESETS[21] row [1] — src/bodyprog/sys/map_info.c:8/:27-44 (the
 * THR outdoor street preset, selected by effects.c:23 D_800A9F80 = {1, 1}) */
static const FogPreset FOG_PRESET_THR = {
    55296,                       /* fogDistance = Q12(13.5f) (map_info.c:37) */
    { 108, 100, 116 },           /* fogColor                       */
    { (uint32_t)(0.95f * 4096), (uint32_t)(1.00f * 4096), (uint32_t)(1.08f * 4096) },
    (uint32_t)(1.10f * 4096)     /* worldLightIntensity            */
};

typedef struct {
    /* g_WorldEnvRenderWork.fog (subset) — bodyprog_80055028.c:47 */
    int nearQ8, farQ8;            /* Q8: 256 units per meter */
    int depthShift;               /* 0x20 - Lzc(near-1)      */
    uint8_t fogRamp[128];         /* WorldEnvRender_FogDistanceSet LUT */
    int fogIntensity;             /* Q12                     */
    int isFogEnabled;
    uint8_t fogColor[3];          /* 0..255                  */
    uint8_t tintEff[3];           /* worldTint * field_20 (PS1 vertex color units) */
} EngineFog;

/* GTE Lzc — the LZCS/LZCR law, SIGN-AWARE (libgte smp_00.o's Lzc: mtc2
 * $a0,$30 = LZCS; mfc2 $v0,$31 = LZCR; swanstation gte.cpp:33-40
 * CountLeadingBits + :307-311 the LZCS write): a negative input counts
 * leading ONES (value ^= 0xFFFFFFFF first); 0 and -1 both return 32.
 * The engine call: bodyprog_80055028.c:362 fog.depthShift =
 * 0x20 - Lzc(nearDist - 1). */
static int lzc32(uint32_t v) {            /* GTE CountLeadingBits */
    if (v & 0x80000000u) v ^= 0xFFFFFFFFu;
    if (v == 0) return 32;
    int n = 0;
    while (!(v & 0x80000000u)) { v <<= 1; n++; }
    return n;
}

/* D_800AE1C0 — bodyprog_80055028.c */
static const int FOG_CURVE[17] = {
    0x00, 0x00, 0x26, 0x4C, 0x5E, 0x70, 0x85, 0x99,
    0xB0, 0xBD, 0xD1, 0xDC, 0xE6, 0xF0, 0xF5, 0xFA, 0xFF
};

/* WorldEnvRender_FogDistanceSet(nearQ12, farQ12) — bodyprog_80055028.c:346
 * (0x80055840) */
static void engine_fog_set_distances(EngineFog *f, int nearQ12, int farQ12) {
    int nearDist = nearQ12 >> 4;                    /* Q12_TO_Q8 */
    f->nearQ8 = nearDist;
    f->farQ8 = farQ12 >> 4;
    f->depthShift = 0x20 - lzc32((uint32_t)(nearDist - 1));

    /* W191: the engine's own division form is SIGNED
     * (bodyprog_80055028.c:364 — temp = (0x10 << (depthShift + 1)) /
     * nearDist), and depthShift comes from the GTE's sign-aware Lzc
     * (the law at lzc32 above: LZCS/LZCR, engine call :362) so it is
     * ALWAYS in [0,31]. On a negative nearDist (a negative fogDistance
     * reaching FogDistanceSet — no shipped preset has one; the
     * FollowLight tick's value feeds only the func_80055814 intensity
     * path, effects.c:482) temp goes NEGATIVE and the fill walk steps
     * var_t0 down through FOG_CURVE[negative] — the engine's own OOB
     * quirk, now faithfully ported (nearDist == 0 is the console's
     * unpredictable divide-by-zero). Identical to the old law for
     * every nearDist > 0 — all shipped presets/feeds are positive. */
    int temp = (0x10 << (f->depthShift + 1)) / nearDist;
    int var_t0 = 0, i = 0;
    for (; var_t0 < 4096 && i < 0x80; var_t0 += temp, i++) {
        int var_v1, var_a0, var_a1, var_a2;
        int x = var_t0 >> 8;
        if (x == 0) {
            var_a1 = 0x80;
            var_a2 = var_t0 & 0x7F;
            if (var_t0 & 0x80) { var_v1 = FOG_CURVE[0]; var_a0 = 0; }
            else               { var_a0 = FOG_CURVE[0]; var_v1 = FOG_CURVE[1]; }
        } else {
            var_a1 = 0x100;
            var_a2 = var_t0 & 0xFF;
            var_a0 = FOG_CURVE[x];
            var_v1 = FOG_CURVE[x + 1];
        }
        int lo = (var_a0 * (var_a1 - var_a2) + var_v1 * var_a2) / var_a1;
        f->fogRamp[i] = (uint8_t)clampi(lo, 0, 0xFF);
    }
    for (; i < 0x80; i++) f->fogRamp[i] = 0xFF;
}

/* func_800559A8(depthQ12) — Q12 fog factor via LUT interp */
static int engine_fog_ramp_lookup_q12(const EngineFog *f, int depthQ12) {
    int temp_v0 = 1 << f->depthShift;
    int var_a1 = temp_v0 >> 7;
    int t = depthQ12 >> 4;                     /* Q12 -> Q8 */
    int idx = t / var_a1;
    if (idx < 0) return 0;
    if (idx >= 0x80) return 4096;
    int a = f->fogRamp[idx] * 16;
    int frac = t % var_a1;
    int b = (idx == 0x7F) ? 4096 : (f->fogRamp[idx + 1] * 16);
    return a + (b - a) * frac / var_a1;
}

/* func_80055814(fogDistance) -> fog.intensity = 1 - rampLookup(fogDistance) */
static void engine_fog_update_intensity(EngineFog *f, int fogDistanceQ12) {
    f->fogIntensity = 4096 - engine_fog_ramp_lookup_q12(f, fogDistanceQ12);
}

/* func_80055A50-equivalent used by func_80057B7C: z is RAW Q8 (field_18C/SZ).
 * A HYBRID of the engine's two site forms: the raw-Q8 index is
 * func_80057B7C's (bodyprog_80056D8C.c:565-567 — NO negative
 * clamp there: a negative s16 SZ passes the `<` and reads
 * fogRamp[negative], an engine OOB), while the `if (zQ8 < 0) zQ8 = 0;`
 * clamp below is grounded ONLY in func_80055A90
 * (bodyprog_80055028.c:468-472: arg3>>4; if (arg3 < 0) arg3 = 0) + the caller-side clamp in Gfx_FogOverlayQuadDraw (bodyprog_80056D8C.c:77-80).
 * The PoC's shared helper takes the clamped form: the three engine site
 * forms are algebraically identical for all z >= 0 (the clamp is a no-op
 * there; each form reduces to the same ramp ternary — verified against
 * the :565-567 inline, func_80055A50 :449-461 and func_80055A90
 * :468-481); behind-camera geometry returns fogRamp[0], the GTE
 * SZ-saturation value the engine itself produces there. */
static int engine_fog_vertex(const EngineFog *f, int zQ8) {
    if (zQ8 < 0) zQ8 = 0;
    if (zQ8 >= (1 << f->depthShift)) return 255;
    return f->fogRamp[(zQ8 << 7) >> f->depthShift];
}

/* engine func_80055A50 — exact, with the >>4 temp shift the SNOW path uses
 * (it is fed the raw stszotz OTZ there, not the pre-shifted Q8 value) */
static int engine_fog_80055A50(const EngineFog *f, int x) {
    int temp = x >> 4;
    if (temp >= (1 << f->depthShift)) return 255;
    return f->fogRamp[(temp << 7) >> f->depthShift];
}

/* WorldEnvRender_Init (bodyprog_80055028.c:49, 0x80055028) + the THR row's
 * apply chain — WorldEnv_Apply (effects.c:903-919: WorldEnvRender_WorldLightingParamSet
 * :912, WorldEnvRender_FogParamsSet :913, WorldEnvRender_FogDistanceSet :917) +
 * WorldEnv_Update (effects.c:405-488, the func_80055814 intensity at :482)
 * for the THR outdoor preset WORLD_ENV_PRESETS[21] row [1].           */
static void engine_fog_init_from_preset(EngineFog *f, const FogPreset *p) {
    f->isFogEnabled = 1;                       /* fogMode On (map_info.c:36
                                                * WorldEnvFogMode_On) ->
                                                * FogParamsSet(fogMode != Off)
                                                * effects.c:913 */
    f->fogColor[0] = p->fogColor[0];
    f->fogColor[1] = p->fogColor[1];
    f->fogColor[2] = p->fogColor[2];

    int nearQ12 = p->fogDistanceQ12;             /* the table's integer Q12, verbatim */
    int farQ12 = nearQ12 + 4096;               /* + Q12(1.0) per WorldEnv_Apply (effects.c:917) */
    engine_fog_set_distances(f, nearQ12, farQ12);
    engine_fog_update_intensity(f, nearQ12);

    /* worldTintColor = tintQ12 >> 5  (WorldEnvRender_WorldLightingParamSet,
     * bodyprog_80055028.c:173-194, 0x80055330) — the store lands in the
     * CVECTOR u8 field (world.h:82; u_char r,g,b,cd — libgte.h:153-155),
     * truncating mod 256; the live path's twin store (sh1_billboard.c:695)
     * wraps the same way */
    int tint[3];
    for (int c = 0; c < 3; c++) tint[c] = (uint8_t)((int)p->worldTintQ12[c] >> 5);
    /* Gfx_MeshDraw pre-pass: field_8 = dpcs(DP=4096-field_20, RGB=tint, FC=0)
     *   -> out = tint * field_20 / 4096  (saturating, DPCS 8-bit output)   */
    for (int c = 0; c < 3; c++) {
        int v = (int)((int64_t)tint[c] * (int64_t)p->field6Q12 / 4096);
        f->tintEff[c] = (uint8_t)clampi(v, 0, 255);
    }
}

