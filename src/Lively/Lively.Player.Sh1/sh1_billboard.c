/* ==================================================================== */
/* v17 — THE ENGINE BILLBOARD COLOR PATH (Gfx_BillboardDraw, VERBATIM)   */
/* ==================================================================== */
/* The MASK (leaf billboard) items are NOT lit by the MESH per-vertex
 * flashlight path (func_80057658 with its light<8->BLACK cliff). The
 * engine routes them through Gfx_BillboardDraw (billboard.c:88-345):
 * a per-CLUSTER NormalColor3/NormalColor computation (GTE NCT/NCS,
 * 0x4AD80420/0x4AC8041E — sf=1, lm=1) over the FOUR FIXED view-space
 * leaf normals D_800AE500, using a light matrix built per frame from
 * func_8005A478 (enum-1) / func_8005A838 (enum-2), the color matrix
 * (g_WorldEnvWork.colorMat = the world tint), and the background color
 * BK. All leaf quads of the cluster share the SAME 4 colors; corner j
 * of every quad gets colors[j] (the engine's own cross-wiring:
 * top<-N0(DOWN-tilt), right<-N1(left-tilt), left<-N2(right-tilt),
 * bottom<-N3(UP-tilt) — the glosses are the TILT directions in the
 * engine's y-DOWN view frame below: N0's vy is POSITIVE (= down),
 * N3's vy NEGATIVE (= up); the old header's "(up)/(down)" glosses
 * read as directions were inverted — the corner assignments
 * themselves were and remain bit-exact, only the labels were wrong).
 *
 * Frame mapping (documented, math-preserving): the engine computes in
 * its view space (x-right, y-DOWN, z-into-screen) because
 * Vw_CoordHierarchyMatrixCompute(g_ViewCoord) returns the camera's
 * local->world matrix and gte_SetRotMatrix_custom loads its TRANSPOSE
 * (verified register-by-register in include/gpu.h:372-398) = world->view.
 * The PoC computes the glTF camera-local vectors with the float view
 * matrix (quantized to Q12 s16 like the GTE MACs), then reflects
 * (x,-y,-z) into the engine view frame — orthogonal, dot-preserving.
 *
 * D_800AE500 = SVECTOR(Q12_ANGLE(255.65deg)...): Q12_ANGLE(deg) =
 * (q3_12)Q12(deg/360.0f) = (s32)((deg/360.0f)*4096) — the TO_FIXED
 * TRUNCATION, exactly like PR #83's Q12_ANGLE(70.0f) = 796 (not 797):
 * float32(255.65) = 255.649993896484375, /360 = 0.7101388573646545
 * (float32), *4096 = 2908.728759765625 -> (s32) = 2908 (NOT the rounded
 * 2909 — v45 audit C1-2). All 8 ±255.65 literals -> ±2908; |N| =
 * sqrt(2)*2908 = 4112.53 (near-unit Q12; the old comment's 4115 was the
 * rounded-literal magnitude and still wrong — 2909 gives 4113.95).   */
static const int16_t SH_BB_NORMALS[4][3] = {
    { 0,  2908,  2908 },   /* D_800AE500[0]: down-tilt (serves top)    */
    { -2908, 0,  2908 },   /* D_800AE500[1]: left-tilt (serves right) */
    { 2908, 0,  2908 },    /* D_800AE500[2]: right-tilt (serves left)  */
    { 0, -2908,  2908 },   /* D_800AE500[3]: up-tilt (serves bottom)   */
};

/* Math_Vector3MagCalc = SquareRoot0(x^2+y^2+z^2) — the GTE integer floor
 * sqrt (snow_isqrt below is the PoC's established implementation; forward
 * declared here so the billboard path can use it) */
static uint32_t snow_isqrt(uint32_t n);
/* w64-s2: sh_f2i_sat likewise (defined with the depth-chain comment block
 * above render_frame) — the GTE-SZ float->Q8 sites of this family (the
 * cluster anchor t2q8 below) need the defined saturated conversion. */
static int sh_f2i_sat(float v);
static int sh_vec3_mag(int x, int y, int z) {
    int64_t s = (int64_t)x * x + (int64_t)y * y + (int64_t)z * z;
    if (s < 0) s = 0;
    if (s > 0xFFFFFFFFll) s = 0xFFFFFFFFll;
    return (int)snow_isqrt((uint32_t)s);
}

/* GTE NCS (single) — command 0x1E, sf=1 (shift 12), lm=1:
 *   IR_i = clamp((LLM_row_i . N) >> 12, 0, 0x7FFF)
 *   MAC_i = ((BK_i << 12) + LCM_row_i . IR) >> 12   (IR clamp again)
 *   RGB_i = clamp(MAC_i >> 4, 0, 255)  [DuckStation gte.cpp:862-872 (NCS):
 *   MulMatVec :462-490 + TruncateAndSetMACAndIR :128-142 +
 *   PushRGBFromMAC :401-412 + TruncateRGB :144-160]                  */
static void sh_gte_ncs(const int16_t llm[3][3], const int32_t bk[3],
                       const int16_t lcm[3][3], int16_t nx, int16_t ny,
                       int16_t nz, uint8_t out[3]) {
    int ir[3];
    for (int i = 0; i < 3; i++) {
        int64_t mac = (int64_t)llm[i][0] * nx + (int64_t)llm[i][1] * ny +
                      (int64_t)llm[i][2] * nz;
        int m = (int)(mac >> 12);            /* sf=1, arithmetic */
        if (m < 0) m = 0;                    /* lm=1 */
        if (m > 0x7FFF) m = 0x7FFF;
        ir[i] = m;
    }
    for (int i = 0; i < 3; i++) {
        int64_t mac = ((int64_t)bk[i] << 12) +
                      (int64_t)lcm[i][0] * ir[0] + (int64_t)lcm[i][1] * ir[1] +
                      (int64_t)lcm[i][2] * ir[2];
        int m = (int)(mac >> 12);
        if (m < 0) m = 0;                    /* lm=1 */
        if (m > 0x7FFF) m = 0x7FFF;
        int rgb = m >> 4;                    /* PushRGBFromMAC */
        if (rgb < 0) rgb = 0;                /* TruncateRGB (s32) */
        if (rgb > 0xFF) rgb = 0xFF;
        out[i] = (uint8_t)rgb;
    }
}

/* v17 — the per-cluster billboard light/color computation.
 * VERBATIM: billboard.c Gfx_BillboardDraw (the else branch, lines
 * 170-250) + bodyprog_80056D8C.c func_8005A478 (enum-1 light source +
 * BK) / func_8005A838 (enum-2) + the magnitude rescale (lines 191-239).
 * Inputs:
 *   env      — the live ShEnv (field_0/field_3/field_20/field_24,
 *              worldTintColor, light.{intensity,dqa,dir,pos}, fog)
 *   anchorQ8 — the cluster ANCHOR in glTF world, Q8 (s32[3])
 *   view     — the world->glTF-camera-local matrix (rows = cam axes)
 *   fogOn    — the env+debug fog gate (fogAlpha=1.0 when off)
 *   anchorDepth — the anchor's forward view depth in metres (>=0)
 *   colors   — OUT: 4 CVECTORs (per corner)                         */
static void sh_billboard_colors(const ShEnv *env, const int anchorQ8[3],
                                const mat4 *view, int fogOn, float anchorDepth,
                                uint8_t colors[4][3]) {
    const ShLight *L = &env->light;
    static FILE *bbf = NULL;   /* v20 diag: ONE handle, ONE clean stream */
    if (getenv("FOGPOC_BBDUMP")) {
        if (!bbf) bbf = fopen("bbdump.txt", "a");
        if (bbf)
            fprintf(bbf, "anchor=(%d,%d,%d) fogOn=%d depth=%.2f enum=%d\n",
                    anchorQ8[0], anchorQ8[1], anchorQ8[2], fogOn, anchorDepth,
                    env->field_0);
    }

    /* fogAlpha = Q12(1) - Q8_TO_Q12(min(func_80055A50(Q12 view depth),1))
     * = 4096 - ramp(anchorQ8)<<4  (billboard.c:137-144).
     * V44 (D-3) — FAMILY HEAD NOTE, the GTE-SZ float->Q8 sites: every one
     * of them TRUNCATES now (floorf, NO +0.5). The engine's SZ is
     * floor((T<<12 + Sum R*V) >> 12) off the s16-quantized view matrix
     * (RTPS PushSZ, swanstation gte.cpp:649-659) and every downstream step
     * is an arithmetic shift: gte_stszotz sra 2 (inline_o.h:883-889), the
     * mesh bucket (SZ>>otShift)>>2 (bodyprog_80056D8C.c:855), the fog
     * ramp index (fogRamp[(sz<<7)>>shift], bodyprog_80056D8C.c:564-578),
     * the AABB check RotTransPers(...)-1 (vw_calc.c:447-481), the bill-
     * board OTZ<<2 (billboard.c:263-266). Sites in this file: t2q8 here,
     * the billboard per-quad veil zq8 + the mesh per-vertex fog zq8 (the
     * per-vertex pass), the TV paint bucket, the subcell AABB szQ8, the
     * mesh per-vertex q8 + MASK cq8 OT buckets, the snow/rain particle
     * otz (D-2). The integer-grid RECONSTRUCTION sites (camera curPosX/Z,
     * billboard anchorQ8, R2/rot constants) KEEP round-to-nearest — they
     * rebuild exact engine integers from near-grid floats; round is the
     * right estimator there. RESIDUAL, documented: dropping the +0.5 does
     * NOT make these sites bit-exact — the port's FLOAT view matrix
     * carries ~±0.6 Q8 counts of noise at 20 m (0.5/4096 per matrix entry
     * x depth) vs the engine's s16 Q12 rotation + Q8 translation matrix,
     * the same order as the round-vs-floor difference itself. Full
     * bit-exactness needs the integer MAC chain (the pattern already used
     * by sh_mesh_light_vertex / sh_billboard_colors) — a possible
     * follow-up, out of this change's scope.                            */
    int fogAlpha = 4096;
    if (fogOn) {
        /* w64-s2: the defined saturated conversion — a hostile far MASK
         * cluster anchor (UBSAN float-cast-overflow on the raw cast,
         * reproduced THRF9FD w/ a far anchor) saturates like cvt.w.s;
         * engine_fog_vertex bounds the index either way.            */
        int t2q8 = sh_f2i_sat(floorf(anchorDepth * 256.0f));
        int ramp = engine_fog_vertex(&env->fog, t2q8);
        if (ramp > 4096) ramp = 4096;
        fogAlpha = 4096 - (ramp << 4);
    }

    if (env->field_0 == SHENUM_0) {
        /* UnkGfxEnum_0 (billboard.c:152-170): flat color
         * colors[4] = Q12_MULT(worldTint_c, field_20), *fogAlpha if fog  */
        for (int c = 0; c < 3; c++) {
            int v = (int)(((int64_t)env->worldTintColor[c] * env->field_20) >> 12);
            if (fogOn) v = (int)(((int64_t)v * fogAlpha) >> 12);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            for (int j = 0; j < 4; j++) colors[j][c] = (uint8_t)v;
        }
        return;
    }

    /* WorldEnv_LightTransform with worldMat = [R_view (=camL2W^T) | anchor]:
     * gte_SetRotMatrix_custom loads the TRANSPOSE -> GTE RT = world->view.
     *   field_28 = clamp16((RT * light.dir)>>12) then *intensity>>12 (gpf12)
     *   field_30 = clamp16((RT * (light.pos>>4 - anchorQ8))>>12)
     * In the PoC: RT = the glTF view rotation (rows of `view`), quantized
     * Q12 s16; results reflected (x,-y,-z) into the engine view frame.   */
    int rq[3][3];
    for (int i = 0; i < 3; i++) {
        /* PoC mat4: output comp i = m[i]*x + m[i+4]*y + m[i+8]*z (see
         * transform_item2's view-space rows) -> row i = (m[i], m[i+4], m[i+8]) */
        rq[i][0] = clamp16((int)lrintf(view->m[i]       * 4096.0f));
        rq[i][1] = clamp16((int)lrintf(view->m[i + 4]   * 4096.0f));
        rq[i][2] = clamp16((int)lrintf(view->m[i + 8]   * 4096.0f));
    }
    const int flip[3] = { 1, -1, -1 };    /* engine view = (x,-y,-z) glTF */
    int f28[3], f30[3];
    {
        int d[3], lp[3];
        for (int c = 0; c < 3; c++) {
            d[c]  = clamp16(L->dir[c]);
            /* w64-s2: the anchorQ8 saturation completed the far-anchor
             * family but left this downstream 32-bit subtrahend UB on the
             * same hostiles (UBSAN signed-integer-overflow: L->pos>>4
             * minus the saturated INT_MAX/INT_MIN anchor — reproduced on
             * the far-anchor GLB). The engine's own func_80057658 stores
             * mat->m[2][*] = pos.vx - light.vx as a plain 32-bit sub (the
             * MIPS integer pipeline has no signed-overflow trap; x86-64
             * wraps identically), so the two's-complement wrap is the
             * engine-true result EXACTLY — the unsigned-multiply/subtract
             * idiom (the W62-B F1 R2_ANGNORM precedent). In-range anchors
             * (every ripped GLB: room-scale Q8 deltas) never wrap — the
             * defined and raw forms agree bit-for-bit.
             * W154: the wrap is only the FIRST engine step — func_80057658
             * then feeds the delta to gte_LoadVector0_XYZ (gpu.h:399-409),
             * and the GTE vector register is 16-BIT: x/y pass an explicit
             * "sll 16; srl 16" (each truncated to its low 16 bits) and z's
             * mtc2 stores into VZ0's int16 lane (swanstation gte_types.h:
             * int16_t V0[3] — the register file itself). rtv0 therefore
             * transforms the s16-TRUNCATED delta; the PoC fed the full
             * s32 wrap. The mesh twin models this store (sh1_render.c's
             * (int16_t) cast, func_80057658 :384-398); the billboard path
             * now truncates identically. |delta| <= 32767 (128 m in Q8 —
             * every ripped GLB) is unchanged bit-for-bit.                 */
            lp[c] = (int)(int16_t)((unsigned)(L->pos[c] >> 4) - (unsigned)anchorQ8[c]);
        }
        for (int c = 0; c < 3; c++) {
            int64_t v28 = (int64_t)rq[c][0] * d[0] + (int64_t)rq[c][1] * d[1] +
                          (int64_t)rq[c][2] * d[2];
            int ir = clamp16((int)(v28 >> 12));
            f28[c] = clamp16((int)(((int64_t)ir * L->intensity) >> 12));
            int64_t v30 = (int64_t)rq[c][0] * lp[0] + (int64_t)rq[c][1] * lp[1] +
                          (int64_t)rq[c][2] * lp[2];
            f30[c] = clamp16((int)(v30 >> 12));
        }
        /* reflect into the engine view frame (dot-preserving) */
        for (int c = 0; c < 3; c++) { f28[c] *= flip[c]; f30[c] *= flip[c]; }
    }

    /* ---- build the light matrix LLM and background BK ---- */
    int llmRow0[3];
    int32_t bk[3];
    if (env->field_0 == SHENUM_1) {
        /* func_8005A478 (enum-1 flashlight): the rtps cone + light source */
        int off[3];
        for (int c = 0; c < 3; c++) off[c] = -f30[c];      /* anchor - light */
        int mag = sh_vec3_mag(off[0], off[1], off[2]);
        if (mag == 0) mag = 1;
        int row1[3];
        for (int c = 0; c < 3; c++) row1[c] = (off[c] * 4096) / mag;  /* int div */
        int row2[3] = { off[0], off[1], off[2] };

        /* rtps(V0=row2, rot=[f28; row1; row2], tr=0, OFX/OFY=Q8(-4), H=16,
         * DQA=light.field_0) — same GTE pipeline as sh_mesh_light_vertex */
        int ir1 = clamp16((int)(((int64_t)f28[0] * row2[0] +
                                 (int64_t)f28[1] * row2[1] +
                                 (int64_t)f28[2] * row2[2]) >> 12));
        int ir2 = clamp16((int)(((int64_t)row1[0] * row2[0] +
                                 (int64_t)row1[1] * row2[1] +
                                 (int64_t)row1[2] * row2[2]) >> 12));
        int64_t z = (int64_t)row2[0] * row2[0] + (int64_t)row2[1] * row2[1] +
                    (int64_t)row2[2] * row2[2];
        int sz3 = (int)(z >> 12);
        if (sz3 < 0) sz3 = 0;
        if (sz3 > 0xFFFF) sz3 = 0xFFFF;
        uint32_t unr = gte_unr_divide(16, (uint32_t)sz3);
        int64_t sx64 = (int64_t)(int32_t)unr * ir1 - ((int64_t)1024 << 16);
        int64_t sy64 = (int64_t)(int32_t)unr * ir2 - ((int64_t)1024 << 16);
        int sxC = (int)(sx64 >> 16), syC = (int)(sy64 >> 16);
        if (sxC < -1024) sxC = -1024; else if (sxC > 1023) sxC = 1023;
        if (syC < -1024) syC = -1024; else if (syC > 1023) syC = 1023;
        sxC = (int16_t)(sxC + 1024);
        syC = (int16_t)(syC + 1024);
        int dp = (int)(((int64_t)(int32_t)unr * L->dqa) >> 12);
        if (dp < 0) dp = 0; else if (dp > 0x1000) dp = 0x1000;

        /* the billboard L-value (func_8005A478, bodyprog_80056D8C.c:1644-1772) */
        int var_s0 = (sxC * syC + syC * (dp >> 4)) >> 5;
        var_s0 -= 16;
        if (var_s0 < 0) var_s0 = 0;
        int var_v1 = (sxC >> 1) + (dp >> 2);
        if (var_v1 > 48) var_v1 = 48;
        var_s0 += var_v1;
        var_s0 >>= 1;                             /* the billboard halving */
        if (env->field_3 < var_s0) var_s0 = env->field_3;
        var_s0 = (int)(((int64_t)var_s0 * fogAlpha) >> 12);   /* *alpha */
        if (var_s0 < 0) var_s0 = 0;

        int var_a2 = (var_s0 >> 2) > 40 ? var_s0 - 40 : var_s0 - (var_s0 >> 2);
        for (int c = 0; c < 3; c++) {
            int v = (row1[c] * var_a2) >> 7;
            if (v < -5734) v = -5734;             /* CLAMP(+-Q12(1.4f)) */
            if (v > 5734) v = 5734;
            llmRow0[c] = v;
        }
        int var_a1 = 40;
        if ((var_s0 >> 2) <= 40) var_a1 = var_s0 >> 2;
        if (var_a1 > 64) var_a1 = 64;             /* dead engine clamp */
        for (int c = 0; c < 3; c++) {
            int sum = env->field_24[c] + ((env->worldTintColor[c] * var_a1) >> 7);
            bk[c] = ((int)(((int64_t)sum * fogAlpha) >> 12)) * 16;  /* SetBackColor: BK = arg<<4; the <<4-on-negative is UB (w62-B F1) — *16 bit-identical */
        }
    } else {
        /* func_8005A838 (enum-2 directional): light source = field_28
         * scaled by fogAlpha/2 (DIV_FAST = >>1); BK = field_24*fogAlpha */
        for (int c = 0; c < 3; c++) {
            int v = (int)(((int64_t)f28[c] * fogAlpha) >> 12);
            llmRow0[c] = v >> 1;
        }
        for (int c = 0; c < 3; c++)
            bk[c] = ((int)(((int64_t)env->field_24[c] * fogAlpha) >> 12)) * 16;  /* <<4-on-negative UB (w62-B F1) — *16 bit-identical */
    }

    /* ---- Gfx_BillboardDraw:191-239 — fog scale, magnitude rescale,
     * BK scale, LLM rows 1-2 rebuild (verbatim) ---- */
    int lp[3];
    for (int c = 0; c < 3; c++) {
        lp[c] = llmRow0[c];
        if (fogOn) lp[c] = (int)(((int64_t)llmRow0[c] * fogAlpha) >> 12);
    }
    int lightMag = sh_vec3_mag(lp[0], lp[1], lp[2]);
    if (lightMag > 1024) {                        /* > Q12(0.25f) */
        int tv = (int)(((int64_t)(lightMag - 1024) * 1228) >> 12) + 1024;
        int capped = tv < 4096 ? tv : 4096;       /* MIN(temp, Q12(1)) */
        int var_v0 = capped * 4096;               /* Q12(MIN(...)) */
        int temp_lo = var_v0 / lightMag;          /* s32 division */
        for (int c = 0; c < 3; c++)
            lp[c] = (int)(((int64_t)lp[c] * temp_lo) >> 12);
        if (env->field_0 == SHENUM_1) {
            /* enum-1 only: BK = BK*temp_lo (gpf12 MAC=(IR*IR0)>>12 read
             * back by ldmac_stir — a Q12_MULT, DuckStation gte.cpp:1126-1143) */
            for (int c = 0; c < 3; c++)
                bk[c] = (int)(((int64_t)bk[c] * temp_lo) >> 12);
        }
    }
    int16_t llm[3][3];
    llm[0][0] = (int16_t)lp[0]; llm[0][1] = (int16_t)lp[1];
    llm[0][2] = (int16_t)lp[2];
    llm[1][0] = (int16_t)((-lp[2]) >> 4);         /* Q12_TO_Q8(-lZ): (-x)>>4 —
                                                   * the negation is INSIDE the macro arg (billboard.c:239,
                                                   * fixed_point.h:399-400); gcc/MIPS >> is arithmetic
                                                   * (floor), NOT -(x>>4) */
    llm[1][1] = (int16_t)(lp[1] >> 4);            /* Q12_TO_Q8(lY)  */
    llm[1][2] = (int16_t)(lp[0] >> 4);            /* Q12_TO_Q8(lX)  */
    llm[2][0] = (int16_t)(lp[2] >> 4);            /* Q12_TO_Q8(lZ)  */
    llm[2][1] = (int16_t)(lp[1] >> 4);            /* Q12_TO_Q8(lY)  */
    llm[2][2] = (int16_t)((-lp[0]) >> 4);         /* Q12_TO_Q8(-lX): (-x)>>4, as row 1 above */
    /* engine rows 1-2 from the SCALED row0 components (billboard.c:
     * 239-245): row1 = (-lZ>>4, lY>>4, lX>>4); row2 = (lZ>>4, lY>>4, -lX>>4) */

    /* the color matrix (g_WorldEnvWork.colorMat): every entry of row i
     * = the world tint Q12 (WorldEnvRender_WorldLightingParamSet,
     * bodyprog_80055028.c:173-194 — colorMat :179-190) */
    int16_t lcm[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            lcm[i][j] = (int16_t)env->cur.effectsInfo.worldTintQ12[i];

    /* NCT(D_800AE500[0..2] -> colors[0..2]) + NCS([3] -> colors[3]) */
    sh_gte_ncs(llm, bk, lcm, SH_BB_NORMALS[0][0], SH_BB_NORMALS[0][1],
               SH_BB_NORMALS[0][2], colors[0]);
    sh_gte_ncs(llm, bk, lcm, SH_BB_NORMALS[1][0], SH_BB_NORMALS[1][1],
               SH_BB_NORMALS[1][2], colors[1]);
    sh_gte_ncs(llm, bk, lcm, SH_BB_NORMALS[2][0], SH_BB_NORMALS[2][1],
               SH_BB_NORMALS[2][2], colors[2]);
    sh_gte_ncs(llm, bk, lcm, SH_BB_NORMALS[3][0], SH_BB_NORMALS[3][1],
               SH_BB_NORMALS[3][2], colors[3]);
    if (getenv("FOGPOC_BBDUMP") && bbf)
        fprintf(bbf, "  colors: (%d,%d,%d) (%d,%d,%d) (%d,%d,%d) (%d,%d,%d)\n",
                colors[0][0], colors[0][1], colors[0][2],
                colors[1][0], colors[1][1], colors[1][2],
                colors[2][0], colors[2][1], colors[2][2],
                colors[3][0], colors[3][1], colors[3][2]);
}

/* ---- per-frame env update — WorldEnv_Update, world/effects.c:404 (rendering subset) ---- */

static void sh_env_update_pose(ShEnv *env, v3 camPos, Quat camQ) {
    /* Gtx_FlashlightPositionUpdate camera-mount adaptation:
     * direction = camQuat * beamCamLocal ; position = camPos (v6: EXACT —
     * user directive; the engine torso-bone offset is documented, unused) */
    ShLight *L = &env->light;
    if (env->field_0 == SHENUM_2 && env->lensFlareType != 1 /* != Custom */) {
        /* v8 VERBATIM — func_8003F4DC, the enum-2 branch:
         *   if (arg3 == UnkGfxEnum_2) lensFlare = Vc_LensFlareTypeGet();
         * (arg3 != 2 forces Custom — the flashlight case, handled below).
         * With coord0 == NULL (all preset flare types) the light direction
         * is rot DIRECTLY (NO bone/camera rotation — a world-fixed
         * directional light):
         *   rot->vy = -Math_Sin(rot0.vx); t = Math_Cos(rot0.vx);
         *   rot->vz = Q12_MULT(t, Math_Cos(rot0.vy));
         *   rot->vx = Q12_MULT(t, Math_Sin(rot0.vy));
         * and lightWeightCpy = 0 for LensFlareType_Default (the authentic
         * no-directional-light interior: ambient only).
         * Q12_ANGLE(deg) = (s32)(deg/360*4096) — truncated; Math_Sin/Cos
         * are the RAW g_SineTable lookups (sh_sine_table.h).                */
        int rot0x = 0, rot0y = 0;
        int lightWeight = env->light.intensity;
        switch (env->lensFlareType) {
        case 0:  /* Default: (0 deg, -90 deg), lightWeight = 0 */
            rot0x = 0;      /* Q12_ANGLE(0.0f)   */
            rot0y = -1024;  /* Q12_ANGLE(-90.0f) */
            lightWeight = 0;
            break;
        case 2:  /* Preset1: (-20 deg, 195 deg) */
            rot0x = -227; rot0y = 2218; break;
        case 3:  /* Preset2: (-20 deg, -75 deg) */
            rot0x = -227; rot0y = -853; break;
        case 4:  /* Preset3: (-20 deg, 15 deg) */
            rot0x = -227; rot0y = 170;  break;
        case 5:  /* Preset4: (-20 deg, 105 deg) */
            rot0x = -227; rot0y = 1194; break;
        default: /* Custom: lightRotation = (-15 deg, 0, 0) */
            rot0x = -170; rot0y = 0;    break;
        }
        int evy = -sh_math_sin(rot0x);
        int t = sh_math_cos(rot0x);
        int evz = (int)(((int64_t)t * (int64_t)sh_math_cos(rot0y)) >> 12);
        int evx = (int)(((int64_t)t * (int64_t)sh_math_sin(rot0y)) >> 12);
        /* engine y-down -> glTF direction mapping: (x, -y, -z) */
        L->dir[0] = evx;
        L->dir[1] = -evy;
        L->dir[2] = -evz;
        /* lightIntensity = Q12_MULT(lightWeight, g_SysWork.lightIntensity)
         * — v27.2 (B-3): g_SysWork.lightIntensity is the lightFlicker
         * value when the boiler-room driver is LIVE (map1_s05.c:395:
         * g_SysWork.lightIntensity = Q12(1.35) + flicker; engine-fresh
         * the driver is flag-129-gated and the multiplier stays 1.0).
         * v40 audit (C-F1): the multiply itself now lives BELOW the
         * if/else — the decomp applies it for EVERY light mode
         * (effects.c:476, unconditional), and the old placement here
         * left the Spot/flashlight branch (the boiler room's own
         * lightMode) without the flicker. */
        env->light.intensity = lightWeight;
    } else {
    /* T7 (v35): the AUTHORED beam — sh_light_dir_from_rot (the verbatim
     * func_8003F4DC rot math) over the authored rot (CLI --userlightrot /
     * camdat light.rot / the Sh1x userLightRot EXTRAs — resolved at boot
     * into g_userLightRot with g_userLightHasRot); the verbatim -15deg
     * default reproduces SH_LIGHT_DIR_CAM_Q12 bit-exactly (the fixed
     * constant stays the no-author default). THE ANGLE DISTINCTION: the
     * light AIM is independent of the camera's own orientation.         */
    v3 d;
    /* W90c: the beamTowardViewer default (W54/W59) REMOVED — it was an
     * INVENTED aim (the beam from the light toward the viewer's shore),
     * not the verbatim engine behavior. The real game's flashlight is
     * camera-mounted: Gfx_FlashlightPositionUpdate (0x800554C4) sets
     * direction = the camera/bone frame * beamCamLocal (the lightRotation
     * -15deg pitch verbatim), i.e. the beam points where the CAMERA
     * FACES, pitched down 15deg. At the water shots that keeps angZ at
     * ~20-35deg -> the glint gate sin(clamp(angZ-40deg)) = 0 -> the glint
     * stays BLACK — exactly the reference photos (no specular sparkles;
     * the glint's mirror point projects below the frame) — and the FLARE
     * rate collapses (shLensFlareMakeEffectTargetRate's ang_z table
     * starts at 75deg; below it clamps to Q12(0.15) — no saturated
     * starburst). The POOL on the water is then the func_8008EA68 ring
     * composite: the anchor light+0.7*beam lands IN FRAME (the warm
     * (20,18,12) opaque G4 + the G3 wedges at bucket 641 UNDER the
     * subtractive water-floor dapple at 640, the semi (4,8,4) pair at
     * 639 OVER it) — the dappled olive pool the refs show. The W54
     * back-aim had pushed the ring anchor toward the camera (below the
     * frame) chasing a glint bloom the real game never shows.
     * The W54 rationale ("the dapple tiles subtract over nothing") was
     * misdiagnosed: with the verbatim forward beam the ring's opaque
     * base sits UNDER the floor quads, so the dapple subtracts over IT.
     * (The W59 note's owner-report workaround is hereby reverted to the
     * verbatim camera-forward default; authored rots/camdat lights and
     * the world mode keep their own paths below.)                       */
    int beamTowardViewer = 0;
    int rotIsAuthored = g_userLightHasRot && !g_userLightRotGlbDefault;
    /* W90c: the W54/W59 water-framing back-aim computation is REMOVED
     * (see the block comment above) — the mode-0 default is the verbatim
     * camera-forward beam below. */
    if (rotIsAuthored) {
        int dirOut[3];
        sh_light_dir_from_rot(g_userLightRot[0], g_userLightRot[1], dirOut);
        d.x = (float)dirOut[0]; d.y = (float)dirOut[1]; d.z = (float)dirOut[2];
    } else if (!beamTowardViewer) {
        d.x = (float)SH_LIGHT_DIR_CAM_Q12[0];
        d.y = (float)SH_LIGHT_DIR_CAM_Q12[1];
        d.z = (float)SH_LIGHT_DIR_CAM_Q12[2];
    }
    if (g_userLightMode == 1 || beamTowardViewer) {
        /* follow "world": the free-world light AIM is WORLD-FIXED — the
         * engine's NULL-bone path keeps lightRotation in world space
         * (func_8003F4DC's rot0 applied directly, no bone/camera matrix) */
        L->dir[0] = (int)d.x; L->dir[1] = (int)d.y; L->dir[2] = (int)d.z;
    } else {
    /* rotate by camera quaternion (three.js: v' = q * v * q^-1) */
    v3 X, Y, Z;
    quat_axes(camQ, &X, &Y, &Z);
    v3 dir;
    dir.x = X.x * d.x + Y.x * d.y + Z.x * d.z;   /* rows of R = basis vectors */
    dir.y = X.y * d.x + Y.y * d.y + Z.y * d.z;
    dir.z = X.z * d.x + Y.z * d.y + Z.z * d.z;
    L->dir[0] = (int)dir.x; L->dir[1] = (int)dir.y; L->dir[2] = (int)dir.z;
    }
    }

    /* v6 (user directive, SUPERSEDED by v49): the light rides the SHARED
     * anchor — the engine Harry offset (-0.08,+0.28,-0.12, now the Q8-grid
     * form, w5-audit A1-2) rotated by the camera frame + the ahead (the
     * engine TRAIL 2.5 m for the no-light default, the AUTHORED ahead
     * for camdat lights) — light.pos = torsoBoneWorld * offset —
     * Gfx_FlashlightPositionUpdate 0x800554C4. The beam direction below
     * still applies the engine rotation verbatim.
     * v26 SH1X v3 USER LIGHT: the camera-attached position stays the mesh-
     * lighting default; fx_pass (lens flare + water shimmer) uses the
     * engine anchor offset (-0.08,-0.28,0.12) rotated by the camera frame —
     * the verbatim Game_FlashlightAttribsSet anchor (effects.c:210-218),
     * giving the flare the engine's real light-ahead-of-eye geometry
     * (shLensFlareExec Gate 2 needs scr z > proj/2). The Sh1x userLight
     * extras can override it (programmable; movable like the camera).
     * T7 (v35): follow "world" (g_userLightMode 1) moves the MESH light
     * to the authored world pose too — the free-world light lights the
     * geometry from its OWN position, not the camera's eye (the 6-DOF
     * user light the task asked for).                                */
    {
    /* v49: ONE light — the mesh light rides the SAME anchor the FX light
     * rides (the engine's single g_WorldEnvRenderWork.light feeds both;
     * the pre-v49 camera-coincident mesh light split the flashlight's lit
     * floor circle from its water reflection). sh_user_light_world_pos
     * = the fx_light_anchor twin: the verbatim Harry offset rotated by
     * the camera frame + the engine TRAIL (ahead) — mode 1 the authored
     * world pose (the LINE travel included).                          */
        float wp[3];
        sh_user_light_world_pos(camPos, camQ, wp);
        /* w5-audit (A1-3, reimplemented): the engine has TWO stores —
         * bodyprog_80055028.c:254-259 (coord1==NULL) keeps the RAW Q12
         * posX (the map-script free light = the mode-1 free-world/line
         * analog: g_SysWork.lightPosition = Q12(139.7f) etc., NOT grid-
         * aligned), while the bone branch (:265-274) quantizes
         * Q12_TO_Q8 (>>4) BEFORE the transform and stores Q8_TO_Q12
         * (<<4) — the Harry-flashlight analog (modes 0/2) lands on the
         * EXACT Q8 grid. Mode-split: mode 1 keeps the verbatim NULL-
         * branch chain (TO_FIXED trunc, the pre-fix form = correct for
         * it); the rest chain all three macros (trunc -> >>4 -> <<4,
         * the identity-transform form of the bone branch — the engine
         * quantizes the OFFSET pre-transform in integer Q8, the float
         * pipeline's single-step equivalent). PR #235's original form
         * (trunc(wp*256)<<4 for ALL modes) was rejected: it quantized
         * the NULL-branch analog AND trunc(w*256) != (trunc(w*4096)>>4)
         * for negative w whose trunc(w*4096) is NOT an exact
         * multiple of 16 (w*4096 = -6143.5: trunc(-383.96875)<<4 = -6128
         * vs -6143>>4<<4 = -6144; at exact multiples the two agree). */
        if (g_userLightMode == 1) {
            L->pos[0] = (int)(wp[0] * 4096.0f);
            L->pos[1] = (int)(wp[1] * 4096.0f);
            L->pos[2] = (int)(wp[2] * 4096.0f);
        } else {
            L->pos[0] = (((int)(wp[0] * 4096.0f)) >> 4) * 16;  /* Q8 grid: (v>>4)<<4 — <<4 on the negative >>4 result is UB (w62-B F1); *16 bit-identical */
            L->pos[1] = (((int)(wp[1] * 4096.0f)) >> 4) * 16;
            L->pos[2] = (((int)(wp[2] * 4096.0f)) >> 4) * 16;
        }
    }

    /* v40 audit (C-F1): the decomp's ONE multiply site — effects.c:476
     *   lightIntensity = Q12_MULT(<the mode's light weight>, g_SysWork.lightIntensity)
     * runs for EVERY light mode (None/Spot/Directional), AFTER
     * func_8003F4DC produced the mode's weight. The enum-2 branch sets
     * env->light.intensity = lightWeight above; the flashlight/authored
     * branch carries the preset spotLightIntensity — this single shared
     * multiply covers both. g_sh1xLightFlicker is 1.0 unless the room
     * drives the lightFlicker driver (map1_s05 boiler room), so rooms
     * without the driver are bit-identical. */
    {
        int flickerQ12 = (int)(g_sh1xLightFlicker * 4096.0f);
        env->light.intensity = (int)(((int64_t)env->light.intensity *
                                      flickerQ12) >> 12);
    }

    /* WorldEnv_LightTransform (identity world matrix):
     * field_28 = clamp16(dir) then *intensity >> 12 (gpf12, s16) — with the
     * RAW intensity (spot 1.3 => 5324; no IR0 clamp on register writes).
     * field_30 = light position Q8.                                          */
    int intensity = env->light.intensity;
    for (int c = 0; c < 3; c++) {
        int ir = clamp16(L->dir[c]);
        L->field_28[c] = clamp16((int)(((int64_t)ir * intensity) >> 12));
        L->field_30[c] = (int16_t)(L->pos[c] >> 4);
    }
    L->dqa = intensity >> 8;                    /* Q12_TO_Q4 */

    /* func_80055648 uses the ENGINE-frame direction: the file's own
     * standing axis map is engine = (x,-y,-z)*glTF (see the frame-map
     * comment above), so BOTH y AND z must flip (MINOR-1: the v30 code
     * flipped only y — the probe table's z column was mirrored; only
     * the diagnostic probe sh_light_query_pos consumed it, the mesh
     * light path is unaffected).                                       */
    {
        ShLight tmp = *L;
        tmp.dir[0] = L->dir[0]; tmp.dir[1] = -L->dir[1]; tmp.dir[2] = -L->dir[2];
        sh_light_build_table(&tmp, intensity);
        /* store the table into the real light (dir fields stay glTF) */
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 2; j++)
                L->field_38[i][j] = tmp.field_38[i][j];
    }
}

/* W90c: the in-game brightness option (0..7; settings_reset.c:19 default 3)
 * — see the WorldEnv_Apply knob comment at its use below (--brightness N). */
static int g_cfgBrightness = 3;

/* WorldEnv_Update — world/effects.c:404-488, VERBATIM (flashlight ramp,
 * auto-force-off, FollowLight fog, slot copy, blend, the flashEffect
 * one-shot, field_10, the fog/lighting params, the light pose, the
 * dump). W230: this update BODY is also run OUTSIDE the 30 Hz tick grid
 * by the cutscene env-pair fire (sh_env_sync_live below) — the engine's
 * WorldEnv_PresetsSet (effects.c:301-305) is TransitionStart + an
 * IMMEDIATE WorldEnv_Update, and a driver-fired frame (the :139
 * updateWorldObjects call) gets a SECOND update from the loop's own
 * :164 WorldEnv_Update in the SAME iteration, so a fired frame's ramp
 * advances TWO dt-steps (2x544 Q12). The grid wrapper sh_env_tick adds
 * only the twin's frame-clock advance and the ticksDone++ (the engine
 * has no such clock/counter). */
static void sh_env_update(ShEnv *env, int dtQ12, v3 camPos, Quat camQ) {
    /* WorldEnv_Update (world/effects.c:404) — flashlight ramp + blend + fog params + light */
    if (env->isFlashlightOn)
        env->flashlightIntensity += (int)(((int64_t)dtQ12 * 16384) >> 12); /* dt*4.0 */
    else
        env->flashlightIntensity -= (int)(((int64_t)dtQ12 * 16384) >> 12);
    env->flashlightIntensity = clampi(env->flashlightIntensity, 0, 4096);

    /* engine: auto-force-off when the pair is identical (the day street
     * has no flashlight effect — gfx/env_effects.c:672-674)             */
    /* NOTE: the engine gate also requires g_SysWork.sysState == 0
     * (SysState_Gameplay; gfx/env_effects.c:672) — dropped here, always-true
     * in the viewer (see the sysState==0 note at the F-key gate below).  */
    if (env->isFlashlightUnavailable && env->isFlashlightOn)
        env->isFlashlightOn = 0;

    /* v8 VERBATIM (WorldEnv_Update, world/effects.c:429-435): field_E == 3 DYNAMIC
     * FOG — the fog wall rides at the light's VIEW-SPACE depth. The engine:
     *   Vw_CoordToViewSpaceMatrix(g_SysWork.lightBoneCoord, &viewMat);
     *   ApplyMatrixLV(&viewMat, &g_SysWork.lightPosition, &sp48);
     *   ptr->field_84[flashlightIntensity != 0].fogDistance =
     *       sp48.vz + Q8_TO_Q12(viewMat.t[2]);
     * With HERO == the camera (v6 user directive): the light bone IS the
     * view origin, so viewMat.t[2] = 0 and sp48 = camQuat * lightPosition
     * (the Game_FlashlightAttributesFix offset (-0.08,-0.28,0.12) engine
     * frame -> glTF camera-local (x,-y,-z) = (-0.08,+0.28,-0.12)). The
     * result is engine-exact for this anchor: the dynamic fog distance
     * tracks the offset's view z (~ -0.12 m for a level camera) — the
     * engine's classic "fog follows the flashlight holder" computed with
     * the light AT the eye. NO clamping (the engine does none). Only
     * preset 5 (pairs {6,5}/{5,5}) has field_E == 3.                          */
    {
        int slot = (env->flashlightIntensity != 0) ? 1 : 0;
        if (env->env84[slot].effectsInfo.field_E == 3) {
            /* With HERO == the camera, the light BONE is the view's own
             * coordinate: Vw_CoordToViewSpaceMatrix(bone) = IDENTITY with
             * t = 0 — ALWAYS, for any camera orientation. So
             *   sp48 = ApplyMatrixLV(identity, lightPosition)
             *        = the raw ENGINE-frame bone-local offset, and
             *   fogDistance = sp48.vz + Q8_TO_Q12(viewMat.t[2])
             *              = Q12(0.12f) + 0 = 491  (a CONSTANT).
             * (lightPosition = Game_FlashlightAttributesFix's
             * (-0.08, -0.28, 0.12): vz = Q12(0.12f) = (s32)(0.12*4096) =
             * 491 — TO_FIXED truncation.) The engine value is orientation-
             * independent for a camera-mounted bone; the fog wall sits
             * 0.12 m in front of the eye — total fog, engine-exact for
             * the HERO-anchored light.                                           */
            (void)camQ;
            env->env84[slot].fogDistance = 491 /* sp48.vz */ + 0 /* Q8_TO_Q12(viewMat.t[2]) */;
        }
    }

    /* v8 VERBATIM (WorldEnv_Update, world/effects.c:437-441, PrimitiveType_None path —
     * the engine re-copies the TARGET slots into the live slots EVERY tick;
     * idempotent for static pairs, REQUIRED for the dynamic fog above to
     * propagate into the blend). The PoC previously copied only at pair-set
     * time — same result while field_84 never changed; now verbatim.)      */
    /* W219: the progress branch moved into sh_env_progress_step
     * (src/sh1_env.c) — WorldEnv_Update :437-453 verbatim: the None
     * path keeps this old unconditional copy (the dynamic-fog
     * propagation above depends on it), the S32 path runs the eased
     * from->to blend at weight = func_8003F6F0(*progressValue, start,
     * end) until the weight reaches Q12(1.0) (the completion write
     * clears the type). */
    sh_env_progress_step(env);

    sh_env_blend(&env->cur, &env->env1C[0], &env->env1C[1], env->flashlightIntensity);

    /* v8 VERBATIM (WorldEnv_Update, world/effects.c:459-472): the flashEffect ONE-SHOT
     * (func_8003EDA8 — the lightning strike env reaction). On a DARK env the
     * CURRENT blended env is overwritten with preset 8 for exactly one tick
     * (WorldEnv_StateFromPreset(currentInGameGfx, &WORLD_ENV_PRESETS[8]),
     * world/effects.c:466); on a flashlight
     * env the spot intensity gets +Q12(0.3). The next tick's blend rebuilds
     * field_154 from the slots, so the flash lasts ONE frame — the authentic
     * lightning flicker. Triggered by the L key / --lightning (the engine's
     * trigger is the map overlay lightning-bolt actor, func_80063A50).      */
    if (env->flashEffect) {
        int flashFlags = env->cur.effectsInfo.flags[0];
        env->flashEffect = 0;
        if (flashFlags & SHENV_FLAG_DARKENV) {
            sh_env_entry_from_preset(&env->cur, &SH_MAP_EFFECTS_INFOS[8]);
        } else if (flashFlags & SHENV_FLAG_FLASHLIGHT) {
            env->cur.effectsInfo.spotLightIntensity += 1228; /* Q12(0.3f) */
        }
    }

    /* ptr->field_10 = func_8003FEC0(&current->effectsInfo) (verbatim) */
    if (env->isFogEnabled)
        env->field_10 = env->cur.effectsInfo.fogDistance;
    else if (env->field_0 == SHENUM_1)
        env->field_10 = sh_vw_oresen_hokan(SH_Y_ARRAY, 5,
                                           env->cur.effectsInfo.spotLightIntensity,
                                           0, 8192);
    else
        env->field_10 = 81920;                      /* Q12(20.0) */

    /* WorldEnv_FogLightingParamsUpdate (rendering subset) */
    ShEnvEntry *cur = &env->cur;
    env->field_0 = cur->effectsInfo.flags[2];
    env->field_3 = cur->effectsInfo.flags[1];
    env->field_20 = cur->effectsInfo.worldLightIntensity;
    for (int c = 0; c < 3; c++) {
        env->worldTintColor[c] = (uint8_t)(cur->effectsInfo.worldTintQ12[c] >> 5);
        /* v17 VERBATIM — WorldEnv_WorldLightingParamSet (0x80055330):
         * field_24.c = (tintQ12.c * worldLightIntensity) >> 17 (CVECTOR u8) */
        env->field_24[c] = (uint8_t)(int)((((int64_t)cur->effectsInfo.worldTintQ12[c] *
                                            cur->effectsInfo.worldLightIntensity) >> 17) & 0xFF);
    }
    env->isFogEnabled = cur->effectsInfo.field_E != 0;
    {
        /* W90c: the in-game BRIGHTNESS OPTION knob, VERBATIM.
         * WorldEnv_Apply (effects.c:909-910):
         *   temp_v1    = Q12_MULT(state->brightnessIntensity, (g_GameWork.config.brightness * 8) + 4);
         *   brightness = CLAMP(temp_v1, Q8_CLAMPED(0.0f), Q8_CLAMPED(1.0f));
         * g_GameWork.config.brightness = the Options screen's brightness
         * slider, 0..7 (options.c:2056-2066; the W87 port baked the default
         * 28 = 3*8+4 — settings_reset.c:19 `config.brightness = 3`). W90c
         * makes the setting live: g_cfgBrightness (default 3, the game's
         * own reset value) exposed as --brightness N so renders can match
         * a capture made at any slider position. The G4 overlay color is
         * the raw Q8 value 4..60; the GPU truncates to 5-bit at raster
         * (28>>3 = 3, 36>>3 = 4 — the one-level step the refs' capture
         * sits on: base 24@3 vs 33@4). */
        int br = (int)(((int64_t)cur->brightnessIntensity *
                        (g_cfgBrightness * 8 + 4)) >> 12);
        env->screenBrightness = clampi(br, 0, 255);
    }
    /* enum-0 pre-pass (Gfx_MeshDraw): field_8 = dpcs(tint, 4096 - wLI)
     * — negative IR0 extrapolates (the x1.1 day tint)                    */
    for (int c = 0; c < 3; c++)
        env->tintEff[c] = (uint8_t)gte_dpcs_fc0(env->worldTintColor[c],
                                                4096 - env->field_20);

    /* fog ramp rebuild: WorldEnv_FogDistanceSet(fogDist, fogDist + Q12(1))
     * (FogLightingParamsUpdate uses effectsInfo.fogDistance; the INTENSITY
     * update func_80055814 is fed the SLOT-level fogDistance — the blended
     * s_StructUnk3::fogDistance, which only differs for field_E=3 dynamic
     * fog; kept exact)                                                */
    {
        int fd = cur->effectsInfo.fogDistance;
        engine_fog_set_distances(&env->fog, fd, fd + 4096);
        env->fog.isFogEnabled = env->isFogEnabled;
        env->fog.fogColor[0] = cur->effectsInfo.fogColor[0];
        env->fog.fogColor[1] = cur->effectsInfo.fogColor[1];
        env->fog.fogColor[2] = cur->effectsInfo.fogColor[2];
        engine_fog_update_intensity(&env->fog, cur->fogDistance);
        /* tintEff for the fog vcolor path (enum-0) — same chain as v3 */
        for (int c = 0; c < 3; c++)
            env->fog.tintEff[c] = env->tintEff[c];
    }

    /* light intensity = blend spotLightIntensity (x g_SysWork.lightIntensity
     * = Q12(1)); position/direction follow the live camera                  */
    env->light.intensity = cur->effectsInfo.spotLightIntensity;
    sh_env_update_pose(env, camPos, camQ);

    if (env->envDump) {
        /* func_80055D78 probe grid: 2 m along the beam. v39: the query
         * takes GAME-frame positions (the in-query light-pos conversion)
         * — this ENGINE-frame probe position converts at the call.        */
        int probe = sh_light_query_pos(env,
            env->light.pos[0] + (env->light.dir[0] * 8192 >> 12),
            -(env->light.pos[1] + (env->light.dir[1] * 8192 >> 12)),
            -(env->light.pos[2] + (env->light.dir[2] * 8192 >> 12)));
        fprintf(env->envDump,
            "env tick=%d fi=%d on=%d night=%d fog=%d fdQ12=%d fc=(%d,%d,%d) "
            "wLI=%d tint=(%d,%d,%d) spot=%d enum=%d maxB=%d br=%d "
            "L=(%d,%d,%d) P=(%d,%d,%d) DQA=%d probe2m=%d\n",
            env->ticksDone, env->flashlightIntensity, env->isFlashlightOn, env->night,
            env->isFogEnabled, cur->effectsInfo.fogDistance,
            cur->effectsInfo.fogColor[0], cur->effectsInfo.fogColor[1],
            cur->effectsInfo.fogColor[2],
            cur->effectsInfo.worldLightIntensity,
            env->worldTintColor[0], env->worldTintColor[1], env->worldTintColor[2],
            cur->effectsInfo.spotLightIntensity, env->field_0, env->field_3,
            env->screenBrightness,
            env->light.field_28[0], env->light.field_28[1], env->light.field_28[2],
            env->light.pos[0], env->light.pos[1], env->light.pos[2], env->light.dqa,
            probe);
    }
}

/* the 30 Hz grid tick — one WorldEnv_Update + the frame bookkeeping.
 * v49: the LINE light's travel clock — the camtrack twin rides
 * state.t, its FRAME clock (t += min(dt,0.1)*rate, tickPlayback
 * camtrack.html:8540-8544 — the light phase is a pure function of
 * it; rate != 1 scales it). The PoC's own playback advances play.t
 * by exactly 1.0/30.0 per tick (live_advance). SHENV_DT30 (136) is the Q12-TRUNCATED
 * engine dt = 255/256 of the real tick — accumulating it left the
 * travel 1 tick behind every 256 (v49-audit A2-2). Advance the exact
 * tick dt; frozen when paused (no ticks fire) exactly like the
 * twin's state.t. W230: the clock rides the FRAME (one advance per
 * 30 Hz frame, never per update call — the engine's fired frame runs
 * TWO WorldEnv_Updates but is still ONE frame on the twin's clock). */
static void sh_env_tick(ShEnv *env, int dtQ12, v3 camPos, Quat camQ) {
    if (g_userLightLine && dtQ12 > 0)
        g_userLightLineT += 1.0 / 30.0;
    sh_env_update(env, dtQ12, camPos, camQ);
    env->ticksDone++;
}

/* engine snow base colors — func_8003EDB8: the slot selected by the
 * flashlight BOOLEAN (instant flip, not blended)                          */
static const uint8_t *sh_env_snow_base(const ShEnv *env) {
    return env->env1C[env->isFlashlightOn ? 1 : 0].effectsInfo.field_21;
}

/* v8: engine RAIN base colors — func_8003EDB8's color1 = field_25 of the
 * same flashlight-boolean slot (sharedData_800E325C, the rain prim base) */
static const uint8_t *sh_env_rain_base(const ShEnv *env) {
    return env->env1C[env->isFlashlightOn ? 1 : 0].effectsInfo.field_25;
}

/* ENGINE flashlight toggle gate — v10 FIX (the "permanently off" bug).
 * The player-facing toggle (the inventory On/Off command) is refused
 * EXACTLY when the two current presets are pointer-equal, i.e.
 * isFlashlightUnavailable — item_screens_2.c:1270-1271:
 *   if (!g_SysWork.field_2388.isFlashlightUnavailable ||
 *       g_SavegamePtr->items[idx].id != InvItemId_Flashlight)
 *       ... show the OnOff command ...
 * so the player can toggle iff !isFlashlightUnavailable (set by
 * the preset-pair set, world/effects.c:343-350). The FlashlightAllowed
 * env flag (e_WorldEnvFlags bit 1, effects.h:20) gates BGM layers
 * (Map_RoomBgmInit_*), monster AI (stalker/nurse/romper/creeper/...),
 * and the lightning +0.3 spot (world/effects.c:470) — it NEVER gates the
 * player toggle (verified across every FlashlightAllowed use site).
 * v5-v9 gated the F key on that flag instead: on flag-bearing IDENTICAL
 * pairs ({3,3} {9,9} {16,16} {18,18} ...) F was accepted and then silently
 * auto-off'd by the engine rule (gfx/env_effects.c:672-674:
 * isFlashlightUnavailable && sysState==0 -> Game_TurnFlashlightOff) within
 * one 30 Hz tick — the flashlight could NEVER light: the reported
 * "permanently off". The gate is now the verbatim inventory rule, so F
 * works on every mixed pair and is refused up-front (with the engine's
 * reason) on identical pairs; the auto-off itself stays engine-exact.   */
static int sh_env_flashlight_allowed(const ShEnv *env) {
    return !env->isFlashlightUnavailable;
}

/* 30 Hz live sync (same tick discipline as the snow system): advance the
 * env simulation to track time t. dt per tick = Q12(1/30) = 136 exactly
 * like g_DeltaTime on tick frames (non-tick frames pass dt = 0).         */
#define SHENV_DT30 136
/* W172: the cutscene env-preset request from src/sh1_env.c */
int  sh1_env_cutscene_pair_take(int *idx0, int *idx1);
void sh1_env_cutscene_pair_apply(ShEnv *env, int idx0, int idx1);
/* W219: the cutscene eased env-transition arm from src/sh1_env.c */
int  sh1_env_cutscene_transition_take(int *idx0, int *idx1, int *varId,
                                      int *startQ12, int *endQ12);
void sh1_env_cutscene_transition_apply(ShEnv *env, int idx0, int idx1,
                                       int varId, int startQ12,
                                       int endQ12);
/* W219: WorldEnv_Update's progress branch (effects.c:437-453) */
void sh_env_progress_step(ShEnv *env);

static void sh_env_sync_live(ShEnv *env, double t, v3 camPos, Quat camQ,
                             int forceTick) {
    (void)forceTick;
    /* W187-CULL2: bind the live env — this per-frame sync IS the port's
     * WorldEnv_Update (game_sys_states.c:164), and every later per-tick
     * WorldEnv_* read (the enemy-NPC cull's WorldEnv_IsFlashlightAllowed,
     * npc_main.c:335) queries the env this call just simulated. Re-binding
     * on every sync keeps whichever surface owns the env (the window's
     * App env, the dump's local Es) the live one. */
    sh1_env_live_bind(env);
    /* W172 (world-env audit): THE DRIVER'S INSTANT PRESET SWITCH. A cutscene
     * case body's WorldEnv_PresetsSet(idx0, idx1) (world/effects.c:301-305)
     * is dropped into this frame's env BEFORE anything reads it — the
     * engine's order (the driver runs, WorldEnv_Update then seeds the
     * frame's light/fog). No request = nothing happens (the room keeps its
     * boot pair, exactly the engine's own law for a driver that never
     * switches).
     * W230 (cadence): WorldEnv_PresetsSet's body is TransitionStart + an
     * IMMEDIATE WorldEnv_Update (effects.c:301-305) — and the driver fires
     * it inside the :139 updateWorldObjects call, while the loop's own
     * :164 WorldEnv_Update runs a SECOND update in the SAME iteration
     * (game_sys_states.c:139/:164). So the fired frame's ramp advances
     * TWO dt-steps (2x544 Q12, not one): the internal update runs the
     * full body with the frame's own g_DeltaTime (136), the tick grid
     * below then supplies the frame's regular update. The internal run
     * is NOT a grid tick (ticksDone counts the :164 family only — the
     * engine's clock advances once per frame however many updates ran). */
    {
        int p0 = 0, p1 = 0;
        if (sh1_env_cutscene_pair_take(&p0, &p1)) {
            sh1_env_cutscene_pair_apply(env, p0, p1);
            sh_env_update(env, SHENV_DT30, camPos, camQ); /* effects.c:305 */
        }
    }
    /* W219: the driver's EASED transition arm (the same one-frame
     * drain order as the instant pair above — the engine's driver
     * writes, WorldEnv_Update reads in the same tick; the from-state
     * snapshot happens here, AFTER any same-step instant pair apply,
     * matching the case body's own statement order — DWSTWY's default
     * clause runs PresetsSet(2,2) then TransitionStart(7,7),
     * map3_s02_2.c:371-372). */
    {
        int t0 = 0, t1 = 0, tv = 0, ts = 0, te = 0;
        if (sh1_env_cutscene_transition_take(&t0, &t1, &tv, &ts, &te))
            sh1_env_cutscene_transition_apply(env, t0, t1, tv, ts, te);
    }
    /* W219 (the W218-A3 flashlight spec): THE DRIVER'S FLASHLIGHT
     * FORCE-ON — the same drop-then-drain law as the pair switch: the
     * cutscene case body's Game_TurnFlashlightOn() (effects.c:270-274)
     * flips the ramp direction of the off/on preset crossfade before
     * this frame's tick. GATED by the inventory rule
     * (!isFlashlightUnavailable, item_screens_2.c:1270 — the engine's
     * own identical-pair auto-off makes the write a no-op there,
     * effects.c:343-350). No request = nothing happens — the user
     * toggle (the K_F surface, sh1_main.c:1799) stays the only writer
     * outside cutscenes (the aim-#3 surface untouched). */
    {
        int fl = 0;
        if (sh1_env_cutscene_flashlight_take(&fl)) {
            if (sh_env_flashlight_allowed(env)) {
                sh_flashlight_set(env, fl);
                LOG_INFO("[env] the cutscene's Game_TurnFlashlight%s() — "
                       "isFlashlightOn = %d (effects.c:270-274; the 0.25 s "
                       "crossfade rides this frame's tick)\n",
                       fl ? "On" : "Off", fl);
            } else {
                LOG_WARN("[env] the cutscene's Game_TurnFlashlight%s() — "
                       "REFUSED (isFlashlightUnavailable: the identical "
                       "pair's own auto-off makes the row a no-op, "
                       "effects.c:343-350)\n", fl ? "On" : "Off");
            }
        }
    }
    /* v19 FIX — THE ENGINE-EXACT 30 Hz TICK GRID (integer boundary counting).
     * The v18 code advanced a double accumulator (`lastTickT += 1.0/30.0`)
     * and compared it against the session clock `t` (itself accumulated by
     * repeated `+= 1/60` in the playback/benchmark/shot paths). Neither
     * 1/30 nor 1/60 is an exact binary fraction, so the two accumulators
     * DRIFT apart; the boundary test `t - lastTickT >= 1/30 - 1e-12` then
     * fired DOUBLE ticks on consecutive frames and skipped other
     * boundaries entirely (measured on the 19-frame 23.0..23.3 window of
     * updated_test_camdat.json: the light POSE advanced at frames
     * F3,F4,F6,F9,F10,F12,F15,F16,F18 — consecutive-frame double ticks the
     * engine NEVER produces). The engine's game loop is a fixed 2-VBlank
     * wait (game_main.c:274-279, g_IntervalVBlanks = 2 in
     * game_sys_states.c:90): game frame k happens at EXACTLY t = k/30 and
     * advances the clock by g_DeltaTime = Q12(1/30) = 136 — pure integer
     * tick counting with NO drift. The snow system already counts integer
     * ticks this way (snow_sync_live: `target = floor(t*30+1e-9)`); the env
     * now uses the SAME exact grid: tick k fires on the first session
     * frame with t >= k/30. NO tick math (SHENV_DT30, sh_env_tick) is
     * altered — only the boundary arithmetic becomes exact.             */
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (t < env->lastTickT - 1e-9) {
        /* v10 freeze fix (semantics unchanged): a backward jump (scrub /
         * restart / the camtrack cycle wrap) carries EVERY env state over
         * and moves the tick grid to the new time — the engine's clock is
         * monotonic and its env state is persistent game state.          */
        env->ticksDone = target;
        /* v49-audit (A2-3): the twin's light is a PURE function of the
         * phase (lightWorldPos(l, state.t)) — a scrub/wrap moves it back.
         * With the exact 1/30 advance the clock IS the phase, so re-base
         * it with the grid on backward jumps. */
        if (g_userLightLine)
            g_userLightLineT = (double)target / 30.0;
    }
    while (env->ticksDone < target) {
        if (getenv("FOGPOC_TICKDBG"))
            fprintf(stderr, "TICK %d fired at t=%.17g (target=%d)\n",
                    env->ticksDone, t, target);
        sh_env_tick(env, SHENV_DT30, camPos, camQ);   /* ticksDone++ inside */
    }
    env->lastTickT = t;
    /* v18 FIX — THE MESH FLICKER ROOT CAUSE (the 30 Hz light-pose cadence):
     * The v15-v17 code called sh_env_update_pose here EVERY 60 fps frame
     * ("the engine updates the light every frame" — FALSE). The engine's
     * game loop (game_main.c:274-279) waits g_IntervalVBlanks = 2 VBlanks
     * (game_sys_states.c:90) -> the ENTIRE update+render pipeline —
     * WorldEnv_Update -> Gfx_FlashlightPositionUpdate ->
     * WorldEnv_LightTransform -> WorldGfx_Draw — runs at 30 Hz. The light
     * pose (position/direction/field_28/field_30) is env state that only
     * ever changes on those 30 Hz game frames. The pose is updated
     * ONLY inside sh_env_tick (which runs on every tick, using the
     * tick-time camera exactly like WorldEnv_Update), plus once before
     * the first tick for the boot frame (the engine's first-frame
     * WorldEnv_Update runs before any 30 Hz boundary elapses).          */
    if (env->ticksDone == 0)
        sh_env_update_pose(env, camPos, camQ);
}

/* W136: the env family's STALL variant — the v43 (E-09-4) discipline the
 * snow/fire/glass/acid/smoke/drool families already carry (sh1_rain.c's
 * snow_sync_live_stall), for the 2-tick catch-up frame. THE ENGINE LAW:
 * WorldEnv_Update runs ONCE per MainLoop iteration (game_sys_states.c:164,
 * inside the not-paused world-scene block :148-188), and a frame that
 * spans >= 2 tick-times is ONE stall iteration whose g_DeltaTime is the
 * V_BLANKS_MAX clamp product: g_VBlanks = MIN(g_VBlanks, 4) and vCount =
 * MIN(GsGetVcount(), H_BLANKS_PER_FRAME_MIN 1052) (game_main.c:283-288,
 * constants :129-136) -> g_DeltaTime = Q12_MULT(1052, 1063) = 273
 * (game_main.c:292) ~ 2.007x the 136 tick. The live_advance stall frame
 * used to fall through to sh_env_sync_live, whose grid saw play.t +2/30
 * and fired TWO sh_env_tick(136) calls: the flashlight easing advanced
 * 2x544 = 1088 instead of the engine's single (273*16384)>>12 = 1092
 * (effects.c:420 Q12_MULT_FLOAT_PRECISE(g_DeltaTime, 4.0f) — ONE multiply
 * per update), and a coincident flashEffect one-shot was consumed by the
 * first tick then ERASED by the second's re-blend (effects.c:459-472 —
 * the engine's lightning flash lasts the whole frame). ONE sh_env_tick
 * with dt 273 is the engine-exact form.
 * THE LINE-light travel clock (v49): sh_env_tick advances it one tick
 * (1/30) per CALL, but the stall frame spans TWO ticks of playback time —
 * the twin's frame-clock law (camtrack.html:18834 dt = min(getDelta,
 * 0.1) feeding :13213's state.t += dt * rate; the PoC mirror is
 * playback_step, sh1_playback_selfview.c:344-348) advances the FULL frame
 * dt (2/30), so the second tick's step is added HERE, BEFORE the tick:
 * the pose update inside sh_env_tick then evaluates the light at the
 * frame-END phase, exactly where the twin's render reads state.t (the
 * pre-fix double tick left the same final clock — 2x1/30 — so the LINE
 * phase is unchanged by this fix; only the env double-tick goes).
 * GRID BOOKKEEPING: sh_env_tick already did the FIRST of the two steps
 * (ticksDone++ inside — unlike snow_tick), so one more ++ here is the
 * snow pattern's net +2, keeping the grid in lockstep with the session
 * clock; any residual catch-up (e.g. after a forward seek) completes
 * through sh_env_sync_live's while loop on the next frame, the family
 * discipline. The backward-jump guard and the ticksDone==0 boot-frame
 * pose tail are sh_env_sync_live's own, verbatim: a loop/pingPong wrap
 * INSIDE the stall step keeps the v10 freeze-fix law (carry state, rebase
 * the grid, no tick — the naive blind +2 would strand the grid ahead of
 * the post-wrap target with no recovery path and freeze the env for the
 * rest of the cycle), and a stall on the very first frame still gets its
 * pose from INSIDE sh_env_tick (the tick's own sh_env_update_pose — the
 * engine's single first-frame WorldEnv_Update).                            */
static void sh_env_sync_live_stall(ShEnv *env, double t, v3 camPos, Quat camQ) {
    int target = (int)floor(t * 30.0 + 1e-9);
    if (target < 0) target = 0;
    if (t < env->lastTickT - 1e-9) {
        /* backward jump (scrub / restart / a wrap inside the stall step):
         * sh_env_sync_live's branch verbatim — the engine's clock is
         * monotonic and its env state is persistent game state          */
        env->ticksDone = target;
        if (g_userLightLine)
            g_userLightLineT = (double)target / 30.0;
    } else if (env->ticksDone < target) {
        /* the second tick's LINE-travel step — BEFORE the tick so the
         * pose inside evaluates at the frame-end phase (see above).
         * The caught-up guard is the normal path's while-loop head: a
         * held once-track end clamps play.t at T, so the stall branch
         * keeps firing with the grid already at target — no tick there,
         * exactly like sh_env_sync_live's empty loop                   */
        if (g_userLightLine)
            g_userLightLineT += 1.0 / 30.0;
        sh_env_tick(env, 273, camPos, camQ);   /* ticksDone++ inside */
        env->ticksDone++;                      /* the second grid step */
    }
    env->lastTickT = t;
    if (env->ticksDone == 0)
        sh_env_update_pose(env, camPos, camQ);
}

static void sh_env_reset(ShEnv *env, double t) {
    env->ticksDone = 0;
    env->lastTickT = t;
}

