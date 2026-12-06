/* ==================================================================== */
/* RENDER PIPELINE                                                       */
/* ==================================================================== */
typedef struct {
    const Scene *sc;
    const EngineFog *fog;
    const ShEnv *env;            /* v4: night/flashlight env (may be NULL) */
    RenderOpts opts;
    int quantize, dither;
    int fogEnabled;
    int fb_w, fb_h;
    float enginePixScale;        /* fb_w / 320 — the GTE SCREEN_WIDTH grid  */
    float enginePixScaleY;      /* v21: fb_h / 224 — the GTE raster rows of
                                  the engine's 320x224 PROGRESSIVE screen
                                  (FRAMEBUFFER_HEIGHT_PROGRESSIVE, game.h);
                                  at native 320x224 this is exactly 1.0 */
    int dbgItem;                 /* -1 = all; else render only this item */
    FILE *fpDump;                /* optional FP-determinism debug dump    */
    FILE *snowDump;              /* optional FOGPOC_SNOWDUMP flake dump   */
    const Snow *snow;            /* NULL = no snow (tim view / disabled)  */
    const Fire *fire;            /* W77: NULL = no fire particle family   */
} Renderer;

/* debug helper for the flake dump: is the flake center occluded? */
static int fd_depth_ge_z(float depth, const Frame *fb, int px, int py) {
    size_t pi = (size_t)py * fb->w + px;
    return depth >= fb->z[pi] ? 1 : 0;
}

/* GTE integer screen-coordinate snap (the PSX wobble) — v7, DuckStation-
 * byte-accurate. The GTE RTPS/RTPT screen coordinate is
 *      Sx = UNR_result * IR1 + OFX      (DuckStation gte.cpp:779, RTPS)
 *      SX2 = PushSXY(s32(Sx >> 16))     (gte.cpp:786 — TRUNCATION: the
 *                                        arithmetic >> discards the 16-bit
 *                                        fractional part; there is NO
 *                                        +0x8000 rounding — a rounded snap
 *                                        never moves a vertex more than half
 *                                        a raster cell, which the hardware
 *                                        does not do)
 * so every vertex lands on the INTEGER grid of the console framebuffer:
 * 320 columns x 224 rows on NTSC (SCREEN_WIDTH + gsScreenHeight=
 * FRAMEBUFFER_HEIGHT_PROGRESSIVE=224, game.h + data.h; vcInitCamera sets
 * the projection from that screen height — v40 note). This PoC
 * reproduces the exact raster quantization mapped onto its own
 * framebuffer: x quantizes on
 * the fb_w/320 grid, y on the fb_h/224 grid (each engine raster row/col),
 * with FLOOR (truncation) semantics — floorf() equals the s64 arithmetic
 * >>16 for all sign combinations. The flake center projection uses the same
 * snap (engine Particle_SnowDraw: gte_rtps + gte_stsxy -> integer sXY2).
 * Affine texture mapping + 15-bit framebuffer quantization are part of the
 * same authentic GTE/GPU package (the PS1 hardware always does all three
 * together).
 * v43 (E-11-2): PushSXY SATURATES every RTPS/RTPT screen coordinate to
 * the GTE's signed screen-FIFO range [-1024, 1023] (gte.cpp:353-380:
 *   if (x < -1024) { FLAG.sx2_saturated = 1; x = -1024; }
 *   else if (x > 1023) { FLAG.sx2_saturated = 1; x = 1023; }
 * ditto y — "ScrX FIFO -400h..+3FFh", gte.cpp:661-662) AFTER the >>16
 * truncation and BEFORE the 16-bit SXY2 store, so no vertex the engine
 * draws ever carries a screen coordinate beyond that range — geometry
 * projecting past the screen edge is pinned to it (the PS1 near-edge
 * warp). The light-path emulations below already implement the clamp
 * (fog_poc.c:5323-5324, 5535-5536); this extends it to the whole
 * transform pipeline (transform_item2 + every particle projection). The
 * clamp runs in ENGINE-pixel space (after the floor, before the rescale)
 * so it is resolution-independent, exactly like the GTE. (Written with
 * float intermediates: the sketch's (int)floorf() cast is undefined for
 * the near-plane mega-projections this float pipeline can feed it —
 * |sx/scaleX| > 2^31 — and the clamp windows are exactly representable
 * floats, so the form is the same clamp on the whole input domain.)
 *
 * w77: the window itself is shared with the behind-camera stretch in
 * transform_item2 (GTE_SAT_* below) — the same PushSXY saturation, one
 * definition.                                                             */
/* The GTE PushSXY saturation window (swanstation gte.cpp:353-380: Sx/Sy
 * saturate to [-1024, 1023] CENTER-relative) as ABSOLUTE engine pixels:
 * the engine screen center (160,112) = (SCREEN_WIDTH/2,
 * FRAMEBUFFER_HEIGHT_PROGRESSIVE/2) already applied. x in [-864,1183],
 * y in [-912,1135] — the w9-audit (F16-bounds) absolute form. */
#define GTE_SAT_X_MIN (-864.0f)      /* 160 - 1024 */
#define GTE_SAT_X_MAX (1183.0f)      /* 160 + 1023 */
#define GTE_SAT_Y_MIN (-912.0f)      /* 112 - 1024 */
#define GTE_SAT_Y_MAX (1135.0f)      /* 112 + 1023 */
#define GTE_SCREEN_CX  (160.0f)
#define GTE_SCREEN_CY  (112.0f)
static void gte_snap_screen(float *sx, float *sy, float scaleX, float scaleY) {
    if (scaleX < 1e-6f) scaleX = 1e-6f;
    if (scaleY < 1e-6f) scaleY = 1e-6f;
    float ex = floorf(*sx / scaleX);      /* Sx >> 16: TRUNCATE toward  */
    float ey = floorf(*sy / scaleY);      /* -inf == hardware floor     */
    /* w9-audit (F16-bounds): the input is the FB-ABSOLUTE coordinate
     * (the center is already in at every call site); the engine
     * saturates the CENTER-RELATIVE store to [-1024,1023] per axis
     * (gte.cpp:353-380; the world path runs OFX=OFY=0 — no
     * SetGeomOffset outside the item screen) and the center (160,112)
     * enters at raster — so the ABSOLUTE domain is [center-1024,
     * center+1023]: x [-864,1183], y [-912,1135]. The old [-1024,1023]
     * window applied the center-relative bounds to the absolute
     * coordinate (off by the center shift for far-offscreen corners). */
    /* PushSXY saturation (gte.cpp:353-380 — v43 E-11-2, w9 absolute form) */
    if (ex < GTE_SAT_X_MIN) ex = GTE_SAT_X_MIN;
    else if (ex > GTE_SAT_X_MAX) ex = GTE_SAT_X_MAX;
    if (ey < GTE_SAT_Y_MIN) ey = GTE_SAT_Y_MIN;
    else if (ey > GTE_SAT_Y_MAX) ey = GTE_SAT_Y_MAX;
    *sx = ex * scaleX;
    *sy = ey * scaleY;
}

/* full transform with explicit view matrix (fog needs view-space depth).
 * v5 — engine-exact Gfx_MeshDraw paths (bodyprog_80056D8C.c, verified
 * line-by-line incl. addPrim head-insertion order = last-added-drawn-
 * first-BELOW, confirmed via DuckStation's linked-list DMA walk):
 *  - fog ON (field_E!=0) + enum-1: vcolor = dpcl(tint, light<<5, fog<<4)
 *    (the fogColor==0 "no veil" branch and the fogColor!=0 dual-quad branch
 *    share the SAME DPCL vertex color; only the veil quad differs)
 *  - fog OFF + enum-1: vcolor = dpcs(tint, 4096 - light<<5) = tint*light/128
 *    with NO fog factor; light < 8 -> BLACK (0x3C000000)
 *  - fog ON + enum-0: vcolor = tintEff * (1 - f)  [dpcs chain, v4-exact]
 *  - the additive fog veil (fogColor * f): STP prims ONLY (semi-trans G4
 *    drawn ON TOP, ABR=1 additive); for OPAQUE prims the engine draws the
 *    veil BELOW the textured quad (visible only through per-texel holes —
 *    none in glTF OPAQUE materials) => skipped
 *  - enum-1 runs with the light intensity blend even at flashlight-OFF:
 *    with spot=0 the func_80057658 math yields light = wLI>>5 (the ambient
 *    term) — exactly how preset 7's 0.44 ambient reaches the screen
 *  w77: geomScreenH = the projection's focal length in ENGINE pixels — the
 *  GTE H (ReadGeomScreen(); SCREEN_GEOM_DIST = gsScreenHeight = 224 at the
 *  game fov 53.1301, decomp screen/data.h:47) — consumed by the billboard
 *  sprite rebuild below (Gfx_BillboardDraw's 1/OTZ half-sizes). The caller
 *  derives it from the SAME perspective matrix every vertex projects
 *  through (render_frame), so a --cam fov override scales the leaves with
 *  the rest of the world.                                                   */
static void transform_item2(const Renderer *R, const DrawItem *it,
                            const mat4 *view, const mat4 *viewProj, RVert *out,
                            float *depthAvgOut, float geomScreenH) {
    const Scene *sc = R->sc;
    const float *V = sc->verts;
    mat4 mv = mat4_mul(view, &it->model);
    mat4 mvp = mat4_mul(viewProj, &it->model);
    int n = it->vcount;
    double dsum = 0;
    const ShEnv *env = R->env;
    /* v7 FIX (engine-exact): Gfx_MeshDraw dispatches the light pipeline on
     * g_WorldEnvWork.field_0 ALONE (bodyprog_80056D8C.c:677/692 — the enum-0
     * DPCS pre-pass and the enum-1/2 light paths have NO renderer-fog-flag
     * gate). v4-v6 additionally gated this on the renderer's debug fog
     * flag, which diverged from the engine (--nofog / camdat fogon=false
     * suppressed the flashlight). The debug flag now only affects the fog
     * ramp/veil/clear (fogOn below), never the light mode. */
    const int lightMode = env ? env->field_0 : SHENUM_0;
    /* engine STP-prim flag: glTF alphaMode MASK/BLEND materials are the
     * engine's per-texel-STP prims. v11: the fog veil no longer keys on
     * this (Gfx_MeshDraw emits the fog G4 for EVERY prim — see the veil
     * block below); it still drives the raster pass split
     * (RP_BLEND_TEX per-texel binary alpha) via the item flags. */
    /* engine fog state: the ENV decides (field_E blend), not a user toggle;
     * the PoC --nofog/fogon debug flag additionally forces the ramp off so
     * the documented "raw unlit textures" debug look stays raw (engine has
     * no such toggle — the default paths are untouched) */
    const int fogOn = env ? (env->isFogEnabled && R->fog->isFogEnabled &&
                             R->fogEnabled) : 1;
    const int fogColNZ = (R->fog->fogColor[0] | R->fog->fogColor[1] |
                          R->fog->fogColor[2]) != 0;
    ShMeshLight ml;
    if (lightMode == SHENUM_1 || lightMode == SHENUM_2) {
        /* Gfx_MeshDraw's light paths dispatch on field_0 != UnkGfxEnum_0 —
         * BOTH enum-1 (func_80057658) and enum-2 (func_80057A3C) consume the
         * same WorldEnv_LightTransform outputs (field_28 light vector). */
        ml.r0[0] = env->light.field_28[0];
        ml.r0[1] = env->light.field_28[1];
        ml.r0[2] = env->light.field_28[2];
        ml.lp[0] = env->light.field_30[0];
        ml.lp[1] = env->light.field_30[1];
        ml.lp[2] = env->light.field_30[2];
        ml.dqa = (int16_t)env->light.dqa;
        ml.wliAmb = env->field_20 >> 5;
        ml.maxB = env->field_3;
        ml.wliRaw = env->field_20;   /* v8 enum-2: raw worldLightIntensity */
    } else {
        memset(&ml, 0, sizeof(ml));
    }

    /* v17 — THE BILLBOARD COLOR PATH for MASK (leaf) items. The engine
     * draws these with Gfx_BillboardDraw (NOT Gfx_MeshDraw): a per-cluster
     * NCT/NCS color computation over the four FIXED view normals, shared
     * by every quad of the cluster, corner j <- colors[j]. This replaces
     * the func_80057658 mesh light (whose light<8 cliff caused the bush
     * color flicker) for alphaMode==MASK items with the converter's leaf
     * cluster layout (48 verts = canopy, 20 = bush; quads in D_800AE204
     * table order, corners [top,right,left,bottom]).                       */
    uint8_t bbColors[4][3];
    uint8_t bbVeil[16][3];               /* per-quad flat fog veil color  */
    /* the converter's leaf cluster layout (48 verts = canopy, 20 = bush) on
     * a MASK material = an engine Gfx_BillboardDraw cluster — the ONE
     * discriminator for both halves of that draw: the per-cluster colors
     * (below, fog path) and the screen-aligned sprite geometry (the
     * post-pass after the vertex loop; independent of the fog flag).     */
    const int bbCluster = sc->mat[it->matIdx].alphaMode == 1 &&
                          (it->vcount == 48 || it->vcount == 20);
    int isBillboard = 0;
    if (env && R->fogEnabled && bbCluster) {
        isBillboard = 1;
        /* the cluster ANCHOR, recovered verbatim: quad 0's bottom vertex
         * (= anchor + slot-0 ring offset; the converter loops the
         * D_800AE204 table in order, SCALE = 1/256, glTF axes:
         * (x, -y, -z) of the source Q8 ring offset)                    */
        const float *b0 = V + (size_t)(it->vbase + 3) * 8;
        float rs, rc, py;
        if (it->vcount == 48) {          /* canopy slot 0: (89,102,160deg) */
            rs = 102.0f * 0.342020f;     /* sin(160)  */
            rc = 102.0f * -0.939693f;    /* cos(160)  */
            py = 89.0f;
        } else {                         /* bush slot 0: (13,30,220deg)    */
            rs = 30.0f * -0.642788f;     /* sin(220)  */
            rc = 30.0f * -0.766044f;     /* cos(220)  */
            py = 13.0f;
        }
        float awx = b0[0] - rs / 256.0f, awy = b0[1] + py / 256.0f,
              awz = b0[2] + rc / 256.0f;
        /* apply the item model matrix (identity for BILLBOARDS_* nodes) */
        const mat4 *M = &it->model;
        float wx2 = M->m[0]*awx + M->m[4]*awy + M->m[8]*awz  + M->m[12];
        float wy2 = M->m[1]*awx + M->m[5]*awy + M->m[9]*awz  + M->m[13];
        float wz2 = M->m[2]*awx + M->m[6]*awy + M->m[10]*awz + M->m[14];
        int anchorQ8[3];
        /* w64-s2: the defined saturated conversion (cvt.w.s) — a hostile
         * far cluster anchor overflowed the raw casts (UBSAN, reproduced);
         * the round-to-nearest grid reconstruction itself is kept.       */
        anchorQ8[0] = sh_f2i_sat(floorf(wx2 * 256.0f + 0.5f));
        anchorQ8[1] = sh_f2i_sat(floorf(wy2 * 256.0f + 0.5f));
        anchorQ8[2] = sh_f2i_sat(floorf(wz2 * 256.0f + 0.5f));
        /* the anchor's forward view depth (worldToScreenMat.t[2]) */
        float dvz = view->m[2]*wx2 + view->m[6]*wy2 + view->m[10]*wz2
                  + view->m[14];
        sh_billboard_colors(env, anchorQ8, view, fogOn, -dvz, bbColors);
        /* the per-QUAD fog veil (Gfx_BillboardDraw:291-323, fog ON): the
         * semi-trans G4 color = DPCS(fog.color, 4096-min(ramp*16+int,4096))
         * computed at the QUAD's ring-position depth — the bottom vertex
         * (= curPtr->position, the RotTransPers input)                      */
        memset(bbVeil, 0, sizeof(bbVeil));
        if (fogOn && fogColNZ) {
            int nq = it->vcount >> 2;
            if (nq > 16) nq = 16;
            for (int q = 0; q < nq; q++) {
                const float *bq = V + (size_t)(it->vbase + q * 4 + 3) * 8;
                float qx = M->m[0]*bq[0] + M->m[4]*bq[1] + M->m[8]*bq[2]  + M->m[12];
                float qy = M->m[1]*bq[0] + M->m[5]*bq[1] + M->m[9]*bq[2]  + M->m[13];
                float qz = M->m[2]*bq[0] + M->m[6]*bq[1] + M->m[10]*bq[2] + M->m[14];
                float qd = -(view->m[2]*qx + view->m[6]*qy + view->m[10]*qz
                             + view->m[14]);
                int zq8 = sh_f2i_sat(floorf(qd * 256.0f));   /* V44 D-3: SZ truncates; w64-s2: the defined saturated conversion (a hostile far MASK quad corner overflowed the raw cast — UBSAN, reproduced) */
                int ramp = engine_fog_vertex(R->fog, zq8);
                int fq12 = ramp * 16 + R->fog->fogIntensity;
                if (fq12 > 4096) fq12 = 4096;
                for (int c = 0; c < 3; c++)
                    bbVeil[q][c] = (uint8_t)((R->fog->fogColor[c] * fq12) >> 12);
            }
        }
    }

    const mat4 *M = &it->model;
    for (int i = 0; i < n; i++) {
        const float *src = V + (size_t)(it->vbase + i) * 8;
        float x = src[0], y = src[1], z = src[2];
        /* view space */
        float vx = mv.m[0]*x + mv.m[4]*y + mv.m[8]*z  + mv.m[12];
        float vy = mv.m[1]*x + mv.m[5]*y + mv.m[9]*z  + mv.m[13];
        float vz = mv.m[2]*x + mv.m[6]*y + mv.m[10]*z + mv.m[14];
        /* clip */
        float cx = mvp.m[0]*x + mvp.m[4]*y + mvp.m[8]*z  + mvp.m[12];
        float cy = mvp.m[1]*x + mvp.m[5]*y + mvp.m[9]*z  + mvp.m[13];
        float cz = mvp.m[2]*x + mvp.m[6]*y + mvp.m[10]*z + mvp.m[14];
        float cw = mvp.m[3]*x + mvp.m[7]*y + mvp.m[11]*z + mvp.m[15];
        RVert *o = &out[i];
        if (cw <= 1e-6f) {
            /* w77 — THE PS1 NO-NEAR-CLIP STRETCH. The GTE RTPS has NO near
             * plane and never clips: a vertex at/behind the camera gets
             *   SZ3 = 0             (PushSZ clamps the negative MAC3>>12 to
             *                         0 — swanstation gte.cpp:382-399/659)
             *   UNR  = 0x1FFFF      (UNRDivide(H, 0): rhs*2 <= lhs saturates
             *                         the reciprocal — gte.cpp:416-420)
             *   Sx/Sy = UNR*IR1/IR2 + OFX/OFY  (gte.cpp:679-700)
             * so the screen coordinate blows past the screen FIFO and
             * PushSXY SATURATES it to [-1024,1023] around the screen center
             * (gte.cpp:353-380) — in the direction of the VIEW-SPACE x/y
             * sign (IR1/IR2; the z sign never enters Sx/Sy). The vertex
             * lands ON the screen edge and every polygon touching it
             * STRETCHES out to that edge instead of vanishing (the PS1
             * near-plane warp). The old sentinel (sx = sy = z = -1e9, "the
             * pipeline skips tris touching it") was a near-plane CLIP the
             * hardware never performs — a wall crossing the near plane
             * showed a hole. The saturation window is the SAME absolute
             * engine-pixel window gte_snap_screen clamps far-offscreen
             * corners to (GTE_SAT_*); the depth is the saturated SZ3 = 0,
             * so a behind vertex never wins the engine's MAX-vertex OTZ
             * (Gfx_MeshDraw `OTZ <= 0 -> skip'; Gfx_BillboardDraw's
             * `OTZ > 32' on the anchor) — an ALL-behind quad has OTZ 0 and
             * the engine drops it exactly as before, a partially-behind one
             * is bucketed on its front corners and drawn stretched. The
             * vertex still takes the light/fog colors below (the engine
             * colors every vertex; SZ 0 indexes fogRamp[0] = unfogged), so
             * the stretched polygon carries its lit color to the edge
             * rather than a black gradient. IR1 > 0 is screen-right; IR2 is
             * the GTE's DOWN-positive screen y, i.e. -vy here (vy > 0 is
             * above the camera -> the TOP edge). */
            o->sx = (vx > 0.0f ? GTE_SAT_X_MAX : vx < 0.0f ? GTE_SAT_X_MIN
                                                              : GTE_SCREEN_CX)
                    * R->enginePixScale;
            o->sy = (vy > 0.0f ? GTE_SAT_Y_MIN : vy < 0.0f ? GTE_SAT_Y_MAX
                                                              : GTE_SCREEN_CY)
                    * R->enginePixScaleY;
            o->z = 0.0f;                   /* PushSZ saturation: SZ3 = 0 */
        } else {
            float ndcX = cx / cw, ndcY = cy / cw;
            o->sx = (ndcX + 1.0f) * 0.5f * (float)R->fb_w;
            o->sy = (1.0f - (ndcY + 1.0f) * 0.5f) * (float)R->fb_h;
            if (R->opts.ps1)
                gte_snap_screen(&o->sx, &o->sy, R->enginePixScale, R->enginePixScaleY);
            o->z = -vz;                   /* view depth, positive forward */
        }
        (void)cz;
        o->u = src[3]; o->v = src[4];

        /* ---- engine per-vertex fog + light (Gfx_MeshDraw, v5 engine-exact;
         * v17: MASK billboards take the Gfx_BillboardDraw color path) ---- */
        if (R->fogEnabled) {
            if (isBillboard) {
                /* v17 — the per-cluster billboard colors: corner j of every
                 * quad <- colors[j] (Gfx_BillboardDraw poly_gt4->r0..r3),
                 * plus the per-QUAD flat fog veil (the semi-trans G4 drawn
                 * on top at the ring-position depth). NO mesh light, NO
                 * light<8 cliff — the engine billboard path.              */
                int corner = i & 3;
                o->vcol[0] = bbColors[corner][0];
                o->vcol[1] = bbColors[corner][1];
                o->vcol[2] = bbColors[corner][2];
                if (fogOn && fogColNZ) {
                    int q = i >> 2; if (q > 15) q = 15;
                    o->ocol[0] = bbVeil[q][0];
                    o->ocol[1] = bbVeil[q][1];
                    o->ocol[2] = bbVeil[q][2];
                } else {
                    o->ocol[0] = o->ocol[1] = o->ocol[2] = 0;
                }
            } else {
            int ramp = 0, fq12 = 0, Tq12 = 4096;
            if (fogOn) {
                /* GTE SZ is Q8 (256/m) view depth — engine value for fogRamp
                 * (V44 D-3: truncates — the engine indexes fogRamp with the
                 * raw shifted SZ integer, bodyprog_80056D8C.c:564-578)      */
                int zq8 = sh_f2i_sat(floorf(o->z * 256.0f));  /* w64-s2: the defined saturated conversion — a hostile far-front vertex (o->z*256 past INT_MAX) overflowed the raw cast (UBSAN, reproduced on the far-vertex GLB) */
                ramp = engine_fog_vertex(R->fog, zq8);            /* 0..255 */
                fq12 = ramp * 16 + R->fog->fogIntensity;           /* Q12    */
                if (fq12 > 4096) fq12 = 4096;
                Tq12 = 4096 - fq12;                                /* 1 - f */
            }
            if (lightMode == SHENUM_1 || lightMode == SHENUM_2) {
                /* ---- engine light paths (Gfx_MeshDraw field_0 != 0) ----
                 * func_80057658 (enum-1): world delta Q8 (s16) + engine-frame
                 * normal (into-surface: NEGATED glTF normal, s8 127 = 1.0, <<5)
                 * func_80057A3C (enum-2): the same normals + the light vector
                 *   (field_28) through the engine's gte_ll (MVMVA LLM
                 *   cv=3 tx=NONE — full 3-term dot, zero_T)             */
                float wx = M->m[0]*x + M->m[4]*y + M->m[8]*z  + M->m[12];
                float wy = M->m[1]*x + M->m[5]*y + M->m[9]*z  + M->m[13];
                float wz = M->m[2]*x + M->m[6]*y + M->m[10]*z + M->m[14];
                float nx = M->m[0]*src[5] + M->m[4]*src[6] + M->m[8]*src[7];
                float ny = M->m[1]*src[5] + M->m[5]*src[6] + M->m[9]*src[7];
                float nz = M->m[2]*src[5] + M->m[6]*src[6] + M->m[10]*src[7];
                /* w64-s2: the inner (int) is the defined saturated
                 * conversion (cvt.w.s) — a hostile far world vertex
                 * (wx*256 past INT_MAX) overflowed the raw cast (UBSAN,
                 * reproduced on the far-vertex GLB, DR01FE night lit).
                 * The OUTER (int16_t) is the engine's own s16 store of
                 * the Q8 world delta (mat->m[2][*] = pos.vx - light.vx,
                 * func_80057658 :384-386/:396-398) — the s16 wrap is
                 * engine-true and stays.                              */
                int dx = (int16_t)sh_f2i_sat((wx * 256.0f) - (env->light.pos[0] >> 4));
                int dy = (int16_t)sh_f2i_sat((wy * 256.0f) - (env->light.pos[1] >> 4));
                int dz = (int16_t)sh_f2i_sat((wz * 256.0f) - (env->light.pos[2] >> 4));
                int nx5 = (int)(-(int)lrintf(nx * 127.0f)) * 32;
                int ny5 = (int)(-(int)lrintf(ny * 127.0f)) * 32;
                int nz5 = (int)(-(int)lrintf(nz * 127.0f)) * 32;
                if (nx5 > 4064) nx5 = 4064;
                if (nx5 < -4064) nx5 = -4064;
                if (ny5 > 4064) ny5 = 4064;
                if (ny5 < -4064) ny5 = -4064;
                if (nz5 > 4064) nz5 = 4064;
                if (nz5 < -4064) nz5 = -4064;
                int light;
                if (lightMode == SHENUM_1) {
                    light = sh_mesh_light_vertex(&ml, nx5, ny5, nz5, dx, dy, dz);
                } else {
                    /* v8 VERBATIM — func_80057A3C (enum-2 directional N.L):
                     *   IR1 = gte_ll(lightVec = field_28, normal << 5)
                     *        (MVMVA LLM cv=3 — full dot; see sh_gte_ll_buggy)
                     *   var_v1 = IR1 + g_WorldEnvWork.field_20 (RAW wLI)
                     *   var_v1 >>= 5
                     *   if (var_v1 > 0xFF) var_v1 = 0xFF
                     *   *var_a3 = (u8)var_v1   <- NEGATIVE VALUES WRAP (u8
                     *   truncation — the authentic engine quirk; no lower
                     *   clamp, no field_3 maxBrightness clamp on this path) */
                    int ir1 = sh_gte_ll_buggy(ml.r0[0], ml.r0[1], ml.r0[2],
                                              nx5, ny5, nz5);
                    int var_v1 = ir1 + ml.wliRaw;
                    var_v1 >>= 5;
                    if (var_v1 > 0xFF) var_v1 = 0xFF;
                    light = (int)(uint8_t)(unsigned)var_v1;
                }
                if (fogOn) {
                    /* fog ON: DPCL vcolor (fogColor 0 or not — same colors) */
                    int lightIR = light << 5;
                    int fogIR0 = ramp << 4;
                    o->vcol[0] = gte_dpcl_fc0(env->worldTintColor[0], lightIR, fogIR0);
                    o->vcol[1] = gte_dpcl_fc0(env->worldTintColor[1], lightIR, fogIR0);
                    o->vcol[2] = gte_dpcl_fc0(env->worldTintColor[2], lightIR, fogIR0);
                } else {
                    /* fog OFF (Gfx_MeshDraw fog-off path): dpcs(tint,
                     * 4096 - light<<5) = tint*light/128, NO fog factor;
                     * light < 8 -> BLACK (engine 0x3C000000)                */
                    if (light >= 8) {
                        o->vcol[0] = gte_dpcs_fc0(env->worldTintColor[0], 4096 - (light << 5));
                        o->vcol[1] = gte_dpcs_fc0(env->worldTintColor[1], 4096 - (light << 5));
                        o->vcol[2] = gte_dpcs_fc0(env->worldTintColor[2], 4096 - (light << 5));
                    } else {
                        o->vcol[0] = o->vcol[1] = o->vcol[2] = 0;
                    }
                }
                if (g_lightDump) {
                    fprintf(g_lightDump, "F%d I%d V%d L%d C%d,%d,%d P%.0f,%.0f D%d,%d,%d\n",
                            g_dbgFrame, (int)(it - sc->item), i, light,
                            o->vcol[0], o->vcol[1], o->vcol[2], o->sx, o->sy,
                            dx, dy, dz);
                }
            } else if (fogOn) {
                /* enum-0 + fog ON: vcolor_c = tintEff_c * T (dpcs chain) */
                o->vcol[0] = (R->fog->tintEff[0] * Tq12) >> 12;
                o->vcol[1] = (R->fog->tintEff[1] * Tq12) >> 12;
                o->vcol[2] = (R->fog->tintEff[2] * Tq12) >> 12;
            } else {
                /* enum-0 + fog OFF (debug/--nofog-like): the engine's
                 * __block19CC path draws a FLAT tintEff-colored quad (the
                 * enum-0 DPCS pre-pass result copied into every prim color);
                 * v6's neutral 128 diverged — engine-exact flat tintEff */
                o->vcol[0] = R->fog->tintEff[0];
                o->vcol[1] = R->fog->tintEff[1];
                o->vcol[2] = R->fog->tintEff[2];
            }
            /* The additive fog veil (fogColor * f) — v11 FIX (THE broken
             * normal fog). Gfx_MeshDraw (bodyprog_80056D8C.c:1005-1189,
             * enum-0 + isFogEnabled) emits the veil for EVERY textured
             * prim, STP or not:
             *   NON-STP prims (lines 1175-1183): setSemiTrans(poly3, 1) —
             *     the TEXTURED GT4 itself is semi-transparent; addPrim order
             *     poly3-then-poly2 with OT head insertion (LIFO draw) draws
             *     the OPAQUE fog G4 (poly2, color = fogColor*f via dpcs
             *     DP=T) as the BASE layer and composites the textured quad
             *     on top (tpage ABR=1 additive):
             *       final = fogColor*f + (texel * tintEff*T) >> 7
             *   STP prims (lines 1157-1174): opaque textured GT4 + the
             *     semi-trans fog G4 (setSemiTrans(poly2,1)) ON TOP — the
             *     SAME composite formula. The enum!=0 light paths
             *     (lines 694-883) use the identical dual-quad structure.
             * v5-v10 gated the veil on isStpPrim with a comment claiming
             * "OPAQUE prims get it BELOW the textured quad — invisible" —
             * a MISREADING: the decomp's setSemiTrans(poly3, 1) makes the
             * textured quad semi-trans, so the fog G4 base IS visible
             * through it. The misread dropped fogColor*f from every opaque
             * prim: distant geometry faded to BLACK (tintEff*T -> 0)
             * instead of the fog color. Restored to the v3/engine-exact
             * single formula (all prims, fog ON + fogColor != 0;
             * fogColor==(0,0,0) still skips it — a zero veil is a no-op). */
            if (fogOn && fogColNZ) {
                o->ocol[0] = (R->fog->fogColor[0] * fq12) >> 12;
                o->ocol[1] = (R->fog->fogColor[1] * fq12) >> 12;
                o->ocol[2] = (R->fog->fogColor[2] * fq12) >> 12;
            } else {
                o->ocol[0] = o->ocol[1] = o->ocol[2] = 0;
            }
            } /* end !isBillboard — the Gfx_MeshDraw light paths */
        } else {
            o->vcol[0] = o->vcol[1] = o->vcol[2] = 128;  /* neutral */
            o->ocol[0] = o->ocol[1] = o->ocol[2] = 0;
        }
        dsum += o->z > 0 ? o->z : 1e9;
    }

    /* w77 — THE SCREEN-ALIGNED SPRITE GEOMETRY (Gfx_BillboardDraw, decomp
     * billboard.c:259-301). The engine never transforms a leaf quad's
     * corners: it projects the ONE anchor per quad — curBillboardInfo->
     * position, the ring offset + height (= the quad's BOTTOM vertex, the
     * RotTransPers input, :263) — and builds a screen-space diamond around
     * its GTE-snapped screen position whose half-sizes scale with 1/depth:
     *   depthScaleFactor = Q12(ReadGeomScreen()) / (OTZ << 2)      (:274)
     *   w = Q12_MULT(field_6, dsf) = field_6 * H / SZ              (:294-295)
     *   h = Q12_MULT(field_8, dsf)
     *   setXY4(x, y-2h,  x+w, y-h,  x-w, y-h,  x, y)               (:297-301)
     * — the (top, right, left, bottom) packet corner order the converter's
     * static quad already carries, with the per-corner colors r0..r3 and
     * the engine UV window in place. The converter froze each diamond as a
     * STATIC world quad hung from the ring position (ipd2gltf.py
     * build_billboard_meshes: "the ONLY forced deviation" — a glTF file
     * cannot face a moving viewer), so a tangential quad seen edge-on
     * collapsed to a sliver and the canopy thinned with the view angle.
     * This pass re-derives the half-sizes from that static quad — field_6
     * = |right - bottom| and field_8 = |top - bottom| / 2 in WORLD units
     * through the item model, rounded back to the engine's Q8 integers
     * (the converter wrote field_6/256 and field_8/256 exactly) — and
     * rebuilds the engine's INTEGER-pixel diamond at the anchor's
     * projected (sx, sy): every leaf quad now faces the camera at the
     * engine's 1/z size like the game. An anchor nearer than OTZ 33
     * (including at/behind the camera, SZ3 = 0 -> OTZ 0) fails the
     * engine's `temp_v0_2 > 32' test (:266) and is not rebuilt — the
     * bucket cull in render_frame (the same anchor depth) skips the quad.
     * The GPU primitive size limit (raster_tri, >= 1024 x 512 engine px)
     * applies to the rebuilt diamond exactly as on the console.        */
    if (bbCluster && geomScreenH > 1.0f) {
        const int H = (int)lrintf(geomScreenH);       /* ReadGeomScreen(): 224 */
        int nq = n >> 2;
        if (nq > 16) nq = 16;
        for (int q = 0; q < nq; q++) {
            RVert *oT = &out[q * 4], *oR = &out[q * 4 + 1],
                   *oL = &out[q * 4 + 2], *oB = &out[q * 4 + 3];
            /* the anchor's GTE depth: SZ3 (Q8, truncating) and OTZ = SZ3>>2 */
            int zq8 = sh_f2i_sat(floorf(oB->z * 256.0f)) & ~3;   /* OTZ << 2 */
            if (!(oB->z > 0.0f) || (zq8 >> 2) <= 32)
                continue;                     /* billboard.c:266 — not drawn */
            /* field_6 / field_8 from the static quad (world units via the
             * item model's rotation — identity for the BILLBOARDS_* nodes) */
            const float *lb = V + (size_t)(it->vbase + q * 4 + 3) * 8;
            const float *lr = V + (size_t)(it->vbase + q * 4 + 1) * 8;
            const float *lt = V + (size_t)(it->vbase + q * 4) * 8;
            float drx = lr[0] - lb[0], dry = lr[1] - lb[1], drz = lr[2] - lb[2];
            float dtx = lt[0] - lb[0], dty = lt[1] - lb[1], dtz = lt[2] - lb[2];
            float rx = M->m[0]*drx + M->m[4]*dry + M->m[8]*drz;
            float ry = M->m[1]*drx + M->m[5]*dry + M->m[9]*drz;
            float rz = M->m[2]*drx + M->m[6]*dry + M->m[10]*drz;
            float tx = M->m[0]*dtx + M->m[4]*dty + M->m[8]*dtz;
            float ty = M->m[1]*dtx + M->m[5]*dty + M->m[9]*dtz;
            float tz = M->m[2]*dtx + M->m[6]*dty + M->m[10]*dtz;
            int hwQ8 = (int)lrintf(sqrtf(rx*rx + ry*ry + rz*rz) * 256.0f);
            int hhQ8 = (int)lrintf(0.5f * sqrtf(tx*tx + ty*ty + tz*tz) * 256.0f);
            if (hwQ8 <= 0 || hhQ8 <= 0) continue;
            int dsf = (H << 12) / zq8;        /* Q12(H) / (OTZ << 2)          */
            int w = (hwQ8 * dsf) >> 12;       /* Q12_MULT(field_6, dsf) = w px */
            int h = (hhQ8 * dsf) >> 12;       /* Q12_MULT(field_8, dsf) = h px */
            float sx = oB->sx, sy = oB->sy;   /* the anchor's snapped SXY      */
            float px = R->enginePixScale, py = R->enginePixScaleY;
            oT->sx = sx;                       oT->sy = sy - 2.0f * (float)h * py;
            oR->sx = sx + (float)w * px;       oR->sy = sy - (float)h * py;
            oL->sx = sx - (float)w * px;       oL->sy = sy - (float)h * py;
            /* the GPU has no z; the PoC's flake-occlusion reference for the
             * whole diamond is the anchor's OT depth (the engine buckets the
             * quad on it alone — one depth per sprite, not a gradient)     */
            oT->z = oR->z = oL->z = oB->z;
        }
    }
    /* v15: the avg-depth output is OPTIONAL (the v13 per-mesh sort is long
     * gone — render_frame passes NULL; kept for the audit/debug callers)   */
    if (depthAvgOut) *depthAvgOut = n ? (float)(dsum / n) : 1e9f;
}

/* ---- Particle_SnowDraw — 1:1 (render phase; mutations live in snow_tick) ----
 * POLY_FT3 semi-trans tpage 44 (VRAM 768, ABR=1 additive), flat prim color,
 * right triangle (x0,y0)/(x0,y0+size)/(x0+size,y0) sampling the flake sprite
 * (BG_ETC u..v 112..116, EMBEDDED). Screen size is in ENGINE pixels
 * (320-wide screen) -> PoC pixels scale with fb.w/320.                       */
typedef struct {
    int    sx, sy;        /* projected flake centre (PoC px, ps1-snapped)  */
    int    sizePx;        /* sprite size in PoC px (engine size * scale)   */
    int    u0t;           /* sprite texel origin u (0 base, 3 near)        */
    int    clutRow;       /* VRAM clut row 96..103                         */
    int    primR, primG, primB; /* flat prim color (engine u8 semantics)   */
    float  depth;         /* view depth (m) for occlusion ordering         */
} SnowFlakeDraw;

/* W79: the GPU semantics shared by the particle blitters (all four are
 * engine POLY_FT3/FT4 prims — NOT rectangles):
 *  - DITHER: the modulated foreground goes through the 4x4 dither LUT
 *    like every textured non-raw polygon (swanstation gpu_types.h:88-102
 *    IsDitheringEnabled: shading_enable || (texture_enable &&
 *    !raw_texture_enable) — TRUE for FT3/FT4; the engine keeps the draw
 *    mode's DTE on everywhere via SetDrawMode(...,dtd=1,...),
 *    bodyprog_80055028.c:130-131/164, billboard.c:117) —
 *    F5 = clamp5((((T5*C8) >> 4) + D[y&3][x&3]) >> 3) (the LUT build,
 *    gpu_sw_backend.cpp:60-77, indexed :136-139). quantize8(F8,d,x,y)>>3
 *    IS that entry (F8 = (T5*C8)>>4; the [0,255] clamp only bites past
 *    F8=252 where both forms give 31).
 *  - NO PER-PIXEL DEPTH: the PS1 GPU has no depth buffer — the ONLY
 *    ordering is the OT. The blitters are walked inside render_frame's
 *    PostEnt OT sort (bucket DESC, seq LIFO) exactly like the engine's
 *    DrawOTag, so occlusion by nearer opaque quads is the painter walk
 *    itself; the old `depth >= fb->z[pi] -> skip` was a hidden depth test
 *    the hardware never runs (it also SUPPRESSED flakes the engine draws:
 *    a flake in a nearer bucket than a wall's MAX-vertex-SZ bucket but
 *    behind the wall's local surface — the engine's OT draws it over the
 *    wall, the depth test skipped it). fb->z stays what it was designed
 *    to be: the flare probe's TILE-readback model, written by opaque
 *    quads only, never consulted by the blitters.                    */
static void snow_blit_flake(Frame *fb, const SnowFlakeDraw *fd,
                            int quantize, int dither) {
    int scale = fb->w / 320;               /* engine screen is 320-wide     */
    if (scale < 1) scale = 1;
    if (fd->sizePx < 1) return;
    for (int dy = 0; dy < fd->sizePx; dy++) {
        int py = fd->sy + dy;
        if (py < 0 || py >= fb->h) continue;
        for (int dx = 0; dx < fd->sizePx; dx++) {
            if (dx + dy >= fd->sizePx) continue;     /* right-triangle fill */
            int px = fd->sx + dx;
            if (px < 0 || px >= fb->w) continue;
            int texU = fd->u0t + dx / scale;         /* 1 engine texel =    */
            int texV = dy / scale;                   /* scale x scale PoC px*/
            if (texU < 0 || texU > 7 || texV < 0 || texV > 4) continue;
            int idx = kSnowSprite[texV][texU];       /* 4bpp index          */
            if (fd->clutRow < 96 || fd->clutRow > 103) continue;
            uint16_t entry = kSnowClut[fd->clutRow - 96][idx];
            if (entry == 0x0000) continue;           /* black+STP0: skip    */
            int t5r = entry & 31, t5g = (entry >> 5) & 31, t5b = (entry >> 10) & 31;
            int stp  = (entry >> 15) & 1;
            size_t pi = (size_t)py * fb->w + px;
            uint8_t *bp = fb->rgb + pi * 3;
            /* texel modulated by prim through the GPU's dither LUT — F5 =
             * s_dither_lut[y&3][x&3][(T5*C8)>>4] = clamp5((F8+D)>>3) (the
             * flat-color FT3 modulate, gpu_sw_backend.cpp:136-139)      */
            int fr, fg, fbb;
            if (quantize) {
                fr  = quantize8((t5r * fd->primR) >> 4, dither, px, py) >> 3;
                fg  = quantize8((t5g * fd->primG) >> 4, dither, px, py) >> 3;
                fbb = quantize8((t5b * fd->primB) >> 4, dither, px, py) >> 3;
            } else {
                fr = (t5r * fd->primR) >> 7;
                fg = (t5g * fd->primG) >> 7;
                fbb = (t5b * fd->primB) >> 7;
            }
            if (fr > 31) fr = 31;
            if (fg > 31) fg = 31;
            if (fbb > 31) fbb = 31;
            /* per-channel (decomp particle.c:2590-2620: the else-branch
             * colored path carries full SnowColor r/g/b into r0/g0/b0)  */
            if (stp) {
                /* tpage 44 bits 5-6 = ABR 1: B + F, saturating in 5-bit    */
                int or5 = (bp[0] >> 3) + fr; if (or5 > 31) or5 = 31;
                int og5 = (bp[1] >> 3) + fg; if (og5 > 31) og5 = 31;
                int ob5 = (bp[2] >> 3) + fbb; if (ob5 > 31) ob5 = 31;
                bp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));   /* 5->8 replication */
                bp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                bp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
            } else {
                /* STP=0 non-black: opaque modulated draw (unused by this   */
                /* sprite's indices; implemented for engine completeness)   */
                bp[0] = (uint8_t)((fr << 3) | (fr >> 2));
                bp[1] = (uint8_t)((fg << 3) | (fg >> 2));
                bp[2] = (uint8_t)((fbb << 3) | (fbb >> 2));
            }
        }
    }
}

/* v8 — the RAIN draw entries (Particle_RainDraw, 1:1 structure):
 * kind 2 = falling streak, kind 3 = landing splash, kind 4 = roof drip */
typedef struct {
    int    x0, y0;        /* streak TAIL screen px (position1_C)          */
    int    x1, y1;        /* streak HEAD screen px (position0_0)          */
    int    x2, y2, x3, y3;/* splash corner screen px (projected)          */
    int    clutRow;       /* VRAM clut row 104..111                        */
    int    primR, primG, primB; /* flat prim color (u8 semantics)          */
    float  depth;         /* view depth (m) for occlusion ordering        */
} RainFlakeDraw;

/* ---- v8: Particle_RainDraw blitters — 1:1 pixel semantics -------------
 * All rain prims are semi-trans (ABR=1 additive) tpage-44 sprites drawn
 * into the OT at org[zHalf], exactly like the snow flakes: the 5-bit
 * additive blend B+F with 5->8 replication, F5 = min(31, texel5*prim>>7),
 * CLUT entry 0x0000 skipped (see snow_blit_flake). Sizes are in ENGINE
 * pixels (320-wide screen) -> PoC pixels scale with fb.w/320.            */

/* the falling/drip STREAK: a 1-px-wide quad from the tail (x0,y0) to the
 * head (x1,y1) sampling the 3x16 streak sprite (kRainStreak) — the GPU
 * raster of the degenerate quad walks the major axis one pixel per step,
 * interpolating v (sprite rows 0..15) along it (u centers on the middle
 * texel column of the 3-wide sprite, matching the hardware's pixel-center
 * UV of a 1-px-wide quad). The 1-ENGINE-px width (x0+1 edge) paints a
 * scale-px-wide horizontal brush per step (v43 E-11-4).                        */
static void rain_blit_streak(Frame *fb, const RainFlakeDraw *rd,
                            int quantize, int dither) {
    int scale = fb->w / 320;
    if (scale < 1) scale = 1;
    int dx = rd->x1 - rd->x0, dy = rd->y1 - rd->y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int len = adx > ady ? adx : ady;
    if (len <= 0) len = 1;
    for (int s = 0; s < len; s++) {
        int px = rd->x0 + (dx * s) / len;
        int py = rd->y0 + (dy * s) / len;
        /* v43 E-11-5: the quad's texel rows run v=112 (tail edge) .. v=128
         * (head edge) — the len covered pixels sample at their CENTERS:
         * v = 112 + 16*(s+0.5)/len -> sprite row (16*s+8)/len, i.e.
         * (s*32+16)/(2*len). The s=len HEAD pixel (center on the v=128
         * edge) lies outside the quad and is never drawn (top-left fill
         * rule; engine particle.c:2846 streak / :3088 drip setUV4).      */
        int v = (s * 32 + 16) / (2 * len);
        if (v < 0) v = 0;
        if (v > 15) v = 15;
        if (py < 0 || py >= fb->h) continue;
        int idx = kRainStreak[v][1];   /* middle column of the 3-wide sprite */
        if (rd->clutRow < 104 || rd->clutRow > 111) continue;
        uint16_t entry = kRainClut[rd->clutRow - 104][idx];
        if (entry == 0x0000) continue;
        int t5r = entry & 31, t5g = (entry >> 5) & 31, t5b = (entry >> 10) & 31;
        int stp = (entry >> 15) & 1;
        /* v43 E-11-4: the engine quad is 1 ENGINE px wide (the x0+1 edge —
         * particle.c:2857-2861 streak / 3102-3106 drip) -> a scale-wide
         * horizontal brush in PoC px (the fb-scaled x0..x0+1 column).
         * The 3 kRainStreak sprite columns are identical ({v,v,v}) so the
         * whole brush samples the same middle texel column — the texel
         * choice is output-neutral (rain_tim_data.h).
         * W79: the F5 modulation is PER PIXEL through the dither LUT
         * (the FT4 is textured non-raw — IsDitheringEnabled,
         * gpu_types.h:88-102 — with the engine's dtd=1 draw mode), so it
         * moved INSIDE the brush loop (the dither offset is x&3).    */
        for (int o = 0; o < scale; o++) {
            int qx = px + o;
            if (qx < 0 || qx >= fb->w) continue;
            size_t pi = (size_t)py * fb->w + qx;
            uint8_t *bp = fb->rgb + pi * 3;
            int fr, fg, fbb;
            if (quantize) {
                fr  = quantize8((t5r * rd->primR) >> 4, dither, qx, py) >> 3;
                fg  = quantize8((t5g * rd->primG) >> 4, dither, qx, py) >> 3;
                fbb = quantize8((t5b * rd->primB) >> 4, dither, qx, py) >> 3;
            } else {
                fr  = (t5r * rd->primR) >> 7;
                fg  = (t5g * rd->primG) >> 7;
                fbb = (t5b * rd->primB) >> 7;
            }
            if (fr > 31) fr = 31;
            if (fg > 31) fg = 31;
            if (fbb > 31) fbb = 31;
            if (stp) {
                int or5 = (bp[0] >> 3) + fr; if (or5 > 31) or5 = 31;
                int og5 = (bp[1] >> 3) + fg; if (og5 > 31) og5 = 31;
                int ob5 = (bp[2] >> 3) + fbb; if (ob5 > 31) ob5 = 31;
                bp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                bp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                bp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
            } else {
                bp[0] = (uint8_t)((fr << 3) | (fr >> 2));
                bp[1] = (uint8_t)((fg << 3) | (fg >> 2));
                bp[2] = (uint8_t)((fbb << 3) | (fbb >> 2));
            }
        }
    }
}

/* the landing SPLASH: a ground-plane diamond (4 projected corners)
 * affine-mapping the 16x16 splash sprite (kRainSplash), flat prim color,
 * additive semi-trans. Rasterized as two triangles with barycentric UV.  */
static void rain_blit_splash_tri(Frame *fb,
                                 int x0, int y0, int u0, int v0,
                                 int x1, int y1, int u1, int v1,
                                 int x2, int y2, int u2, int v2,
                                 int primR, int primG, int primB,
                                 int clutRow, int quantize, int dither) {
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= fb->w) maxx = fb->w - 1;
    if (maxy >= fb->h) maxy = fb->h - 1;
    if (minx > maxx || miny > maxy) return;
    long area = (long)(x1 - x0) * (y2 - y0) - (long)(x2 - x0) * (y1 - y0);
    if (area == 0) return;
    /* v43 (E-11-1): the PS1 GPU has NO backface cull — swanstation's
     * rasterizer walks BOTH windings (gpu_sw_backend.cpp right_facing
     * only swaps the left/right x slots, nothing is culled), so the
     * engine's splash POLY_FT4 (particle.c:2995 setPolyFT4 + setSemiTrans)
     * always paints. The splash corners (engine order x0=(x-c,z-c),
     * x1=(x-c,z+c), x2=(x+c,z-c), x3=(x+c,z+c), particle.c:2907-2927)
     * project with NEGATIVE screen winding for every above-ground camera
     * (ground-plane signed area -4c^2 per triangle; the ground->screen
     * map is orientation-preserving), so a positive-only acceptance test
     * rasterized ZERO pixels — the splashes never appeared. Fix: accept
     * both windings — canonicalize by SWAPPING V1/V2 when the area is
     * negative (the raster_tri E-10-1 form: the tie-breaks below need
     * the canonical edge directions).
     * W79: the TOP-LEFT FILL RULE. The GPU draws an integer-lattice span
     * [x_start, x_bound) per row over rows [y_top, y_bottom) — a point
     * exactly ON the left/top boundary is drawn, on the right/bottom is
     * not (MakePolyXFP's (1-2^-21) bias + DrawSpan's half-open loops,
     * gpu_sw_backend.cpp:260-263/:281-284/:387-402 — the mesh raster's
     * v43 E-10-1 rule). The old all-inclusive `w < 0` test accepted
     * on-edge pixels on ALL THREE edges, so the FT4's two triangles
     * (v0,v1,v2)+(v2,v1,v3 — swanstation DrawPolygon :36-38) BOTH drew
     * the shared v1-v2 diagonal: the ABR-1 additive splash blended its
     * diagonal TWICE (a 2x-bright seam through every splash diamond).  */
    if (area < 0) {
        int sx = x1, sy = y1, su = u1, sv = v1;
        x1 = x2; y1 = y2; u1 = u2; v1 = v2;
        x2 = sx; y2 = sy; u2 = su; v2 = sv;
        area = -area;
    }
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            long w0 = (long)(x1 - x) * (y2 - y) - (long)(x2 - x) * (y1 - y);
            long w1 = (long)(x2 - x) * (y0 - y) - (long)(x0 - x) * (y2 - y);
            long w2 = area - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            /* w_i == 0 <-> P exactly ON edge (V_j -> V_k); accept only
             * TOP (dy == 0, dx > 0) and LEFT (dy < 0) edges, reject RIGHT
             * (dy > 0) and BOTTOM (dy == 0, dx < 0) — raster_tri's
             * verbatim tie-break forms (E-10-1)                       */
            if (w0 == 0 && (y2 > y1 || (y2 == y1 && x2 < x1))) continue;
            if (w1 == 0 && (y0 > y2 || (y0 == y2 && x0 < x2))) continue;
            if (w2 == 0 && (y1 > y0 || (y1 == y0 && x1 < x0))) continue;
            int64_t numU = (int64_t)w0 * u0 + (int64_t)w1 * u1 + (int64_t)w2 * u2;
            int64_t numV = (int64_t)w0 * v0 + (int64_t)w1 * v1 + (int64_t)w2 * v2;
            int u = (int)(numU / area);
            int v = (int)(numV / area);
            if (u < 0) u = 0;
            if (u > 15) u = 15;
            if (v < 0) v = 0;
            if (v > 15) v = 15;
            size_t pi = (size_t)y * fb->w + x;
            if (clutRow < 104 || clutRow > 111) continue;
            int idx = kRainSplash[v][u];
            uint16_t entry = kRainClut[clutRow - 104][idx];
            if (entry == 0x0000) continue;
            int t5r = entry & 31, t5g = (entry >> 5) & 31, t5b = (entry >> 10) & 31;
            int stp = (entry >> 15) & 1;
            uint8_t *bp = fb->rgb + pi * 3;
            /* W79: the F5 modulate through the dither LUT (textured
             * non-raw FT4 + the engine's dtd=1 — IsDitheringEnabled,
             * gpu_types.h:88-102; the LUT, gpu_sw_backend.cpp:60-77)     */
            int fr, fg, fbb;
            if (quantize) {
                fr  = quantize8((t5r * primR) >> 4, dither, x, y) >> 3;
                fg  = quantize8((t5g * primG) >> 4, dither, x, y) >> 3;
                fbb = quantize8((t5b * primB) >> 4, dither, x, y) >> 3;
            } else {
                fr  = (t5r * primR) >> 7;
                fg  = (t5g * primG) >> 7;
                fbb = (t5b * primB) >> 7;
            }
            if (fr > 31) fr = 31;
            if (fg > 31) fg = 31;
            if (fbb > 31) fbb = 31;
            if (stp) {
                int or5 = (bp[0] >> 3) + fr; if (or5 > 31) or5 = 31;
                int og5 = (bp[1] >> 3) + fg; if (og5 > 31) og5 = 31;
                int ob5 = (bp[2] >> 3) + fbb; if (ob5 > 31) ob5 = 31;
                bp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
                bp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
                bp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
            } else {
                bp[0] = (uint8_t)((fr << 3) | (fr >> 2));
                bp[1] = (uint8_t)((fg << 3) | (fg >> 2));
                bp[2] = (uint8_t)((fbb << 3) | (fbb >> 2));
            }
        }
    }
}

static void rain_blit_splash(Frame *fb, const RainFlakeDraw *rd,
                            int quantize, int dither) {
    /* the engine FT4: x0..x3 corners with UV (16,112) (16,127) (31,112)
     * (31,127) — sprite-space u,v 0..15 within kRainSplash. The GPU
     * rasterizes an FT4 as (v0,v1,v2)+(v2,v1,v3) — shared edge v1-v2
     * (swanstation gpu_sw_backend.cpp:36-38 DrawPolygon) — so the affine
     * seam runs along x1-x2, NOT the old x0-x3 diagonal (v43 E-11-1:
     * the old split also put the engine's corner UVs on the wrong
     * tris). Corner UV map: x0=(0,0) x1=(0,15) x2=(15,0) x3=(15,15). */
    rain_blit_splash_tri(fb, rd->x0, rd->y0, 0, 0,
                         rd->x1, rd->y1, 0, 15,
                         rd->x2, rd->y2, 15, 0,
                         rd->primR, rd->primG, rd->primB,
                         rd->clutRow, quantize, dither);
    rain_blit_splash_tri(fb, rd->x1, rd->y1, 0, 15,
                         rd->x3, rd->y3, 15, 15,
                         rd->x2, rd->y2, 15, 0,
                         rd->primR, rd->primG, rd->primB,
                         rd->clutRow, quantize, dither);
}

/* ---- W77: the FIRE family draw entry (fire.c func_64/func_68, the
 * projection/OT half) — one affine-textured semi-trans POLY_FT4 from the
 * FIRE sheet (g_fireTexIdx/g_fireTexClut: the VRAM (832,120) 4bpp image +
 * CLUT rows (224,8)/(224,9)), joined to the OT at bucket SZ>>3 (the mesh /
 * flake space). Corner order = the engine's x0..x3 with their u/v; the GPU
 * splits the quad as (v0,v1,v2)+(v2,v1,v3) (the rain splash convention).
 * The prim modulates the texel (F = min(31, texel5*prim>>7), flat FT4) and
 * the blend is the VERBATIM tpage ABR of each sprite: 3 = B + F/4 (flames,
 * tpage 0x6D/0x6E), 2 = B - F (puff/ember, 0x4D), 0 = B/2 + F/2 (smoke,
 * 0x0D) — 5-bit channels, 5->8 replication; CLUT entry 0x0000 = transparent.
 * (The task brief expected an additive blend; the decomp's tpages above are
 * what ships — ported verbatim.)                                      */
typedef struct {
    int x0, y0, x1, y1, x2, y2, x3, y3;   /* corners, absolute PoC px      */
    int u0, v0, u1, v1, u2, v2, u3, v3;   /* FIRE sheet texel coords         */
    int clutRow;                          /* 0 = clut 0x20E, 1 = clut 0x24E  */
    int ablend;                           /* tpage ABR 0 / 1 / 2 / 3          */
    int primR, primG, primB;
    float depth;
} FireDraw;

/* the PS1 semi-transparency modes on one 5-bit channel (B = framebuffer,
 * F = the modulated texel): 0 B/2+F/2, 1 B+F, 2 B-F, 3 B+F/4; saturating.
 * W79: ABR-0 is the exact per-channel blargg form — swanstation
 * gpu_sw_backend.cpp:163-167 HalfBackgroundPlusHalfForeground =
 * ((F+BG) - ((F^BG)&0x421)) >> 1 on the packed 15-bit words, which per
 * 5-bit channel is (F5 + B5 - ((F5 ^ B5) & 1)) >> 1 (numeric-verified
 * over all 1024 (F5,B5) pairs) — the old (b5>>1)+(f5>>1) lost the
 * shared low bit on 256/1024 pairs (e.g. F=B=3: engine 3, old 2). */
static inline int fire_abr(int b5, int f5, int mode) {
    int r;
    switch (mode) {
        case 1:  r = b5 + f5; break;
        case 2:  r = b5 - f5; break;
        case 3:  r = b5 + (f5 >> 2); break;
        default: r = (f5 + b5 - ((f5 ^ b5) & 1)) >> 1; break;
    }
    if (r < 0) r = 0;
    if (r > 31) r = 31;
    return r;
}

/* one affine triangle of a fire quad (the rain_blit_splash_tri raster:
 * barycentric edge functions, both windings — the GPU has no backface cull).
 * W79: the GPU's own sampling lattice + fill rule + dither:
 *  - the integer pixel coordinate, NOT the pixel center — DrawSpan steps
 *    x from x_start and shades AT the integer position (gpu_sw_backend.cpp
 *    :366-402; the mesh raster's v43 E-10-1 rule — the old doubled-lattice
 *    (x*2+1, y*2+1) center test was the same +0.5 overfill E-10-1
 *    removed for the mesh: it overfilled every near-horizontal edge and
 *    half-shifted the fire quads vs the console);
 *  - the TOP-LEFT rule — on-edge pixels accepted only on top/left edges
 *    (the tie-breaks below; the FT4's shared v1-v2 diagonal then paints
 *    exactly once — the old all-inclusive test double-blended it);
 *  - the F5 modulate through the dither LUT (textured non-raw FT4 + the
 *    engine's dtd=1 draw mode — IsDitheringEnabled gpu_types.h:88-102). */
static void fire_blit_tri(Frame *fb, const FireDraw *fd,
                          int x0, int y0, int u0, int v0,
                          int x1, int y1, int u1, int v1,
                          int x2, int y2, int u2, int v2,
                          int quantize, int dither) {
    sh_firetex_default();
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= fb->w) maxx = fb->w - 1;
    if (maxy >= fb->h) maxy = fb->h - 1;
    if (minx > maxx || miny > maxy) return;
    long area = (long)(x1 - x0) * (y2 - y0) - (long)(x2 - x0) * (y1 - y0);
    if (area == 0) return;
    if (area < 0) {           /* canonicalize: swap V1/V2 (raster_tri form) */
        int sx = x1, sy = y1, su = u1, sv = v1;
        x1 = x2; y1 = y2; u1 = u2; v1 = v2;
        x2 = sx; y2 = sy; u2 = su; v2 = sv;
        area = -area;
    }
    int row = (fd->clutRow & 1);
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            long w0 = (long)(x1 - x) * (y2 - y) - (long)(x2 - x) * (y1 - y);
            long w1 = (long)(x2 - x) * (y0 - y) - (long)(x0 - x) * (y2 - y);
            long w2 = area - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            /* the top-left fill rule (E-10-1 tie-breaks, see the splash) */
            if (w0 == 0 && (y2 > y1 || (y2 == y1 && x2 < x1))) continue;
            if (w1 == 0 && (y0 > y2 || (y0 == y2 && x0 < x2))) continue;
            if (w2 == 0 && (y1 > y0 || (y1 == y0 && x1 < x0))) continue;
            int64_t numU = (int64_t)w0 * u0 + (int64_t)w1 * u1 + (int64_t)w2 * u2;
            int64_t numV = (int64_t)w0 * v0 + (int64_t)w1 * v1 + (int64_t)w2 * v2;
            int u = (int)(numU / area);
            int v = (int)(numV / area);
            if (u < 0 || u >= FIRE_TEX_W || v < 0 || v >= FIRE_TEX_H) continue;
            size_t pi = (size_t)y * fb->w + x;
            int idx = g_fireTexIdx[v][u];
            uint16_t entry = g_fireTexClut[row][idx & 0xF];
            if (entry == 0x0000) continue;               /* transparent texel */
            int t5r = entry & 31, t5g = (entry >> 5) & 31, t5b = (entry >> 10) & 31;
            uint8_t *bp = fb->rgb + pi * 3;
            int fr, fg, fbb;
            if (quantize) {
                fr  = quantize8((t5r * fd->primR) >> 4, dither, x, y) >> 3;
                fg  = quantize8((t5g * fd->primG) >> 4, dither, x, y) >> 3;
                fbb = quantize8((t5b * fd->primB) >> 4, dither, x, y) >> 3;
            } else {
                fr  = (t5r * fd->primR) >> 7;
                fg  = (t5g * fd->primG) >> 7;
                fbb = (t5b * fd->primB) >> 7;
            }
            if (fr > 31) fr = 31;
            if (fg > 31) fg = 31;
            if (fbb > 31) fbb = 31;
            int or5 = fire_abr(bp[0] >> 3, fr, fd->ablend);
            int og5 = fire_abr(bp[1] >> 3, fg, fd->ablend);
            int ob5 = fire_abr(bp[2] >> 3, fbb, fd->ablend);
            bp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));   /* 5->8 replication */
            bp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
            bp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
        }
    }
}

static void fire_blit_quad(Frame *fb, const FireDraw *fd,
                           int quantize, int dither) {
    fire_blit_tri(fb, fd, fd->x0, fd->y0, fd->u0, fd->v0,
                  fd->x1, fd->y1, fd->u1, fd->v1,
                  fd->x2, fd->y2, fd->u2, fd->v2, quantize, dither);
    fire_blit_tri(fb, fd, fd->x2, fd->y2, fd->u2, fd->v2,
                  fd->x1, fd->y1, fd->u1, fd->v1,
                  fd->x3, fd->y3, fd->u3, fd->v3, quantize, dither);
}

/* render one full frame into fb with the given camera pose */
/* v14 — the transparent-pass OT entry, engine-verbatim (THE FIX for the
 * FENCE/BUSH layering bug).
 *
 * ENGINE TRUTH (silent-hill-decomp, read in full):
 *  - Gfx_MeshDraw (bodyprog_80056D8C.c:705-717): per-QUAD OTZ = MAX of the
 *    4 vertex SZs (Q8); `<=0 -> skip`, `<=32 -> 32`, `> field_1C -> skip`;
 *    addPrim(&tag[(OTZ >> otShift) >> 2]) — with WorldGfx_Draw(1)
 *    (game_sys_states.c:189, the ONLY call site) the mesh bucket =
 *    (Q8 >> 1) >> 2 = Q8 >> 3 (32 buckets per metre).
 *  - Gfx_BillboardDraw (billboard_draw.c:268-300): per-QUAD bucket from the
 *    projected CENTER depth (RotTransPers, Q6): addPrim(&ot->org[Q6 >>
 *    otShift]) = Q6 >> 1 = Q8 >> 3 — the SAME bucket space.
 *  - The OT (ORDERING_TABLE_SIZE 2048) is drawn FAR bucket -> NEAR bucket
 *    (DrawOTag walks from org[2047]; the background 2D effects are inserted
 *    at org[ORDERING_TABLE_SIZE-1], bodyprog_80055028.c:127, and must paint
 *    first); within one bucket addPrim is a HEAD insertion (libgpu.h:247),
 *    so the LAST-added prim draws FIRST — the LIFO order.
 *  - Frame add order (game_sys_states.c:163-191): particles (map update,
 *    :172) are added BEFORE WorldGfx_Draw's mesh quads (:189); mesh quads
 *    are added in chunk -> room-object -> mesh -> prim file order. So on a
 *    bucket tie: quads draw first (below), flakes last (on top) — exactly
 *    the tie behavior v13 already had (takeFlake strictly-greater).
 *  - Snow flakes: bucket = zHalf = OTZ>>1 (Q6>>1 = Q8>>3 — same space).
 *
 * v13 BUG: the whole blend pass was sorted by PER-MESH average vertex
 * depth (float, 1e9 for behind-camera verts). A fence mesh (30 quads
 * spanning ~2.7 m) and a bush ring (4+ quads) each carried ONE key, so
 * interleaved quads layered wrong (bush behind fence painting OVER the
 * fence), and the wrong-winner regions FLIP as the averages cross while
 * the camera moves — the reported multi-frame flicker at the FENCE/BUSH.
 * v14 replicates the engine's PER-QUAD OT exactly; the rasterization
 * itself (per-triangle culls, per-texel 0x0000 holes, v11 fog composite)
 * is UNCHANGED from the v13 baseline. */
typedef struct {
    int bucket;              /* OT bucket = Q8 depth >> 3 (32/m, otShift 1) */
    int seq;                 /* engine add order (flakes first, then quads) */
    int kind;                /* 0 = quad, 1 = snow, 2/3/4 = rain, 5 = TV paint,
                              * 7 = fire quad (W77)                        */
    int item;                /* DrawItem index (kind 0)                     */
    int tri0;                /* first triangle's index offset (kind 0) / the
                              * TvQuad index (kind 5)                       */
    int ntri;                /* triangles in this entry: 2 (quad) or 1      */
    SnowFlakeDraw fd;
    RainFlakeDraw rfd;
    FireDraw fdraw;          /* W77: kind 7                               */
} PostEnt;

/* OT walk order: bucket DESC (far first), then LIFO within a bucket
 * (later-added seq drawn FIRST = below). Total order — deterministic. */
static int postent_cmp(const void *pa, const void *pb) {
    const PostEnt *a = (const PostEnt *)pa, *b = (const PostEnt *)pb;
    if (a->bucket != b->bucket) return a->bucket > b->bucket ? -1 : 1;
    return a->seq > b->seq ? -1 : a->seq < b->seq ? 1 : 0;
}


/* v26.2: the GLOBAL engine RNG (main/rng.c verbatim; Rand16 = >>17).
 * Prop drivers draw from it exactly like the decomp's Rng_* calls. */
static uint32_t g_propRngSeed = 1u;
static int sh_rng_next(void) {
    g_propRngSeed = g_propRngSeed * 1664525u + 1013904223u;
    return (int)(g_propRngSeed >> 17);           /* Rand16 semantics */
}


/* ---- v27: driver DRAW path (bind -> pose -> apply) ------------------ */
/* Bind anims to DrawItems by name (node name = engine model name, e.g.
 * "FAN_HIDE"/"DOOR1_BA"). The SAME model is added per frame at MULTIPLE
 * poses (each fan has its own pos), so nodes carry "#N" instance suffixes
 * (ripper convention) while the anim object is the plain engine name.
 * Match rule: the anim object name is a PREFIX of the node name (or
 * equal), disambiguated by WORLD xz distance — v27 computes each item's
 * world center from its VERTEX DATA (works for both posed nodes with
 * translations and baked-vertex instances). Multi-instance drivers
 * (fanArray/ferrisWheel/lissajousOrbit/gravityScatter/sineBob) assign
 * the per-copy engine index i by ascending distance to the anim pos. */
static void sh1x_anims_bind(Scene *sc) {
    if (!sc || !sc->sh1x.nAnims) return;
    for (int i = 0; i < sc->itemCount; i++) {
        DrawItem *it = &sc->item[i];
        it->animIdx = -1;
        it->animInst = 0;
    }
    for (int k = 0; k < sc->sh1x.nAnims; k++) {
        const Sh1xPropAnim *a = &sc->sh1x.anims[k];
        if (a->object[0] == '<' || !a->object[0]) continue; /* <light> etc */
        const size_t ol = strlen(a->object);

        /* v33 (S20): bind by INSTANCE GROUP, not by single item. One
         * engine WorldObjects_Add copy = the parent node + its '_mN'
         * mesh pieces, and each mesh can yield several draw items (one
         * per primitive). v27-v32 bound ONE nearest ITEM per copy and
         * then ONE more per count>1 iteration — the OTHER items of the
         * same instance stayed unbound: the 12-capsule carnival ride
         * (WHEEL_BA lissajousOrbit, map6_s04_2.c:3844-3871) animated
         * one capsule's pieces while the other capsules floated STATIC
         * at their authored poses (user-reported: "only one capsule
         * spins, the others float in the air on top of it").
         * GROUP RULES (the engine's own one-rot/one-pos-per-Add
         * contract, world/draw.c:565-575):
         *   1. items with posedInst >= 0 group BY posedInst (the
         *      ripper's authoritative emission index — the node extras'
         *      animInst);
         *   2. unposed items group by stem + shared world translation:
         *      the '#N' duplicate and '_mN' piece suffixes stripped,
         *      two same-stem items at the same translation are one
         *      instance's pieces/prims.
         * Candidate names must be the object name followed by END,
         * '#' (duplicate) or '_m' (piece) — WHEEL_BAX never binds
         * WHEEL_BA (v33 hardening of the old prefix rule).           */
        typedef struct { int items[64]; int n; int posed; float cx, cy, cz; } Grp;
        Grp grps[64];
        int ngrp = 0;
        for (int i = 0; i < sc->itemCount; i++) {
            DrawItem *it = &sc->item[i];
            if (it->nbMerged) continue;   /* v43 (E-03-2): merged neighbor
                                  items never bind — the merge's documented
                                  "neighbors render static" contract        */
            if (it->animIdx >= 0) continue;    /* already bound */
            const size_t nl = strlen(it->name);
            if (ol > nl) continue;
            if (memcmp(it->name, a->object, ol) != 0) continue;
            char c = (nl > ol) ? it->name[ol] : 0;
            if (c != 0 && c != '#' &&
                !(c == '_' && nl > ol + 1 && it->name[ol + 1] == 'm'))
                continue;                       /* not this object's inst  */
            /* audit M-1: the LOCAL vertex centroid transformed through the
             * item's FULL world matrix (posed nodes carry the world
             * translation in model.m[12..14]; baked instances have identity
             * translations with world-space verts). The v33 first cut read
             * the RAW local verts — ER02FC's belt has BOTH a posed emission
             * (roots translated to (100,0,120/140/160), local meshes near
             * the origin) AND baked duplicates (identity roots, verts at
             * world (80..90,156..163)): the posed groups' LOCAL centroids
             * sat ~169 m off and the baked group won the distance rank —
             * one segment froze + a phantom animated copy (runtime-proven
             * by the audit). M = R*local + t is the correct world center. */
            float cx = 0, cy = 0, cz = 0; int n = 0;
            for (int v = 0; v < it->vcount && it->vbase + v < sc->vertCount; v++) {
                const float *vp = sc->verts + (size_t)(it->vbase + v) * 8;
                cx += vp[0]; cy += vp[1]; cz += vp[2]; n++;
            }
            if (!n) continue;
            cx /= n; cy /= n; cz /= n;
            {
                const mat4 *Mw = &it->model;
                float wx = Mw->m[0] * cx + Mw->m[4] * cy + Mw->m[8]  * cz
                           + Mw->m[12];
                float wy = Mw->m[1] * cx + Mw->m[5] * cy + Mw->m[9]  * cz
                           + Mw->m[13];
                float wz = Mw->m[2] * cx + Mw->m[6] * cy + Mw->m[10] * cz
                           + Mw->m[14];
                cx = wx; cy = wy; cz = wz;
            }
            /* find / make this item's group */
            int g = -1;
            if (it->posedInst >= 0) {
                for (int q = 0; q < ngrp; q++)
                    if (grps[q].posed == it->posedInst) { g = q; break; }
            } else {
                for (int q = 0; q < ngrp; q++) {
                    if (grps[q].posed >= 0) continue;
                    const DrawItem *b = &sc->item[grps[q].items[0]];
                    float dx = b->model.m[12] - it->model.m[12];
                    float dy = b->model.m[13] - it->model.m[13];
                    float dz = b->model.m[14] - it->model.m[14];
                    if (dx * dx + dy * dy + dz * dz > 1e-6f) continue;
                    g = q; break;   /* same stem family + same translation */
                }
            }
            if (g < 0) {
                if (ngrp >= 64) break;
                g = ngrp++;
                grps[g].n = 0;
                grps[g].posed = it->posedInst;
                grps[g].cx = 0; grps[g].cy = 0; grps[g].cz = 0;
            }
            if (grps[g].n < 64) {
                grps[g].items[grps[g].n++] = i;
                grps[g].cx += cx; grps[g].cy += cy; grps[g].cz += cz;
            }
        }
        if (!ngrp) continue;
        /* group centroids -> distance^2 (kept in the cx/cy/cz slot) */
        for (int q = 0; q < ngrp; q++) {
            if (grps[q].n) {
                float fx = grps[q].cx / grps[q].n;
                float fy = grps[q].cy / grps[q].n;
                float fz = grps[q].cz / grps[q].n;
                const float dx = fx - a->pos[0];
                const float dy = fy - (-a->pos[1]);   /* glTF y = -eng y */
                const float dz = fz - (-a->pos[2]);   /* glTF z = -eng z */
                grps[q].cx = dx * dx + dy * dy + dz * dz;
            } else {
                grps[q].cx = 1e30f;
            }
        }
        /* selection (audit M-4 rewrite): count==1 -> the nearest group;
         * count>1 -> fill `count` slots. POSED groups are the ripper's own
         * emission (the authoritative driver instances) — they bind FIRST
         * with their own posedInst index; UNPOSED groups only fill the
         * remaining slots, clamped to want-1 (the v33 first cut could mint
         * inst == count from the nth counter after a posed gap and could
         * double-bind an index alongside a posed group — both runtime-
         * proven by the audit on ER02FC).
         * v43 (E-12-2): the ripper's B-F4 numbering — same-object catalog
         * entries number their posed nodes CONTIGUOUSLY per object name
         * (ipd2gltf.py's _emitted_inst counter: entry j's nodes carry
         * animInst = i + base_j, base_j accumulating each same-name
         * entry's pose count), while each entry's own per-instance index
         * is 0-based. The old `posed < a->count` check rejected every
         * group of a SECOND same-name entry (posed >= count) in BOTH
         * passes — those nodes never bound: statics lost rot0 AND their
         * event gate (the gated-statics path requires animIdx >= 0).
         * Track the per-object running base over the anims array (same
         * object name, k order) and accept posed groups in
         * [base, base+count); animInst = posed - base. */
        {
            int want = (a->count > 1) ? a->count : 1;
            int base = 0;       /* E-12-2: per-object running base     */
            for (int j = 0; j < k; j++)
                if (strcmp(sc->sh1x.anims[j].object, a->object) == 0)
                    base += sc->sh1x.anims[j].count > 0
                                ? sc->sh1x.anims[j].count : 1;
            int posedBound = 0;       /* C-1: posed groups pass 1 binds  */
            int posedAvail = 0;
            for (int q = 0; q < ngrp; q++)
                if (grps[q].n && grps[q].posed >= base &&
                    grps[q].posed < base + a->count) posedAvail++;
            /* pass 1: every valid posed group */
            if (posedAvail > 0) {
                for (int q = 0; q < ngrp && posedAvail > 0; q++) {
                    if (grps[q].n == 0 || grps[q].posed < 0) continue;
                    if (grps[q].posed < base ||
                        grps[q].posed >= base + a->count) continue;
                    for (int j = 0; j < grps[q].n; j++) {
                        DrawItem *it = &sc->item[grps[q].items[j]];
                        it->animIdx = k;
                        it->animInst = grps[q].posed - base;
                    }
                    grps[q].n = 0;                 /* mark used */
                    posedAvail--;
                    posedBound++;
                }
            } else if (a->count <= 1) {
                /* E-12-2 malformed-data fallback: a posed group that fits
                 * NO same-name entry window (pre-B-F4 / hand-edited
                 * multi-entry GLBs number all same-name posed nodes from
                 * 0) would render static and lose rot0 + the event gate —
                 * for a count<=1 anim bind the NEAREST posed group with
                 * animInst clamped to 0, exactly the posed-0 case.
                 * posedBound++ keeps the C-1 fill discipline (fill =
                 * want - posedBound — omitting it would resurrect the
                 * pass-2 over-bind #140 removed). */
                int bg = -1; float bd = 1e30f;
                for (int q = 0; q < ngrp; q++) {
                    if (grps[q].n == 0 || grps[q].posed < 0) continue;
                    if (grps[q].cx < bd) { bd = grps[q].cx; bg = q; }
                }
                if (bg >= 0) {
                    for (int j = 0; j < grps[bg].n; j++) {
                        DrawItem *it = &sc->item[grps[bg].items[j]];
                        it->animIdx = k;
                        it->animInst = 0;
                    }
                    grps[bg].n = 0;              /* mark used */
                    posedBound++;   /* the fallback binds a slot */
                }
            }
            /* pass 2: unposed groups fill the remaining slots by distance.
             * C-1: the old took loop was provably dead — pass 1 decrements
             * posedAvail (initialized to the bindable-posed count) to 0
             * ALWAYS, and bound groups have n == 0 — so took stayed 0,
             * fill was always `want`, and pass 2 bound up to `want` MORE
             * unposed groups on top of the posed ones: phantom animated
             * baked copies + double-driven instance indices. The engine
             * draws exactly `count` WorldObjects_Add copies (world/draw.c
             * 556-579, one draw per object entry). */
            int fill = want - posedBound;
            if (fill < 0) fill = 0;
            int nth = 0;
            for (int taken = 0; taken < fill; ) {
                int bg = -1; float bd = 1e30f;
                for (int q = 0; q < ngrp; q++) {
                    if (grps[q].n == 0) continue;          /* already used */
                    if (grps[q].posed >= 0) continue;      /* posed: done  */
                    if (grps[q].cx < bd) { bd = grps[q].cx; bg = q; }
                }
                if (bg < 0) break;
                if (nth > want - 1) nth = want - 1;        /* clamp (M-4) */
                for (int j = 0; j < grps[bg].n; j++) {
                    DrawItem *it = &sc->item[grps[bg].items[j]];
                    it->animIdx = k;
                    it->animInst = nth;
                }
                nth++;
                grps[bg].n = 0;                            /* mark used */
                taken++;
            }
        }
    }
    /* v27.2: gravityScatter seeding — per-instance live pos from each
     * bean's AUTHORED posed translation (the ripper's verbatim RNG
     * ranges), + the scatter state rolls (map7_s02_2.c:3480-3488:
     * ang[i] = Rng(0,4095); amp[i] = FP_FROM(Sin(Rng(0,511)|0x200) *
     * Q12(2.2), 12) — the engine rolls at INIT with the boot RNG; the
     * consumer's deterministic sh_rng is the documented stand-in). */
    for (int k = 0; k < sc->sh1x.nAnims; k++) {
        Sh1xPropAnim *a = &sc->sh1x.anims[k];
        if (a->driver == 9 && !a->seeded) {
            a->seeded = 1;
            for (int i = 0; i < sc->itemCount; i++) {
                const DrawItem *it = &sc->item[i];
                if (it->animIdx != k) continue;
                int q = it->animInst;
                if (q < 0 || q > 15) continue;
                a->liveVy[q] = (int)(-it->model.m[13] * 4096.0f);
                a->liveVz[q] = (int)(-it->model.m[14] * 4096.0f);
                a->scatterAng[q] = (int)(sh_rng_next() & 0xFFF);
                a->scatterAmp[q] = (int)(((int64_t)
                    sh_sin_q12((int)(sh_rng_next() & 0x1FF) | 0x200) *
                    9011 /* Q12(2.2f) */) >> 12);
            }
        }
    }
}

/* v27: the LIVE WorldObject pose of one anim instance — engine rot in
 * DEGREES + engine pos in METERS + per-axis pos replace mask. All the
 * raw-unit drivers keep their state in raw Q12 angle ints (4096=360deg)
 * exactly like the engine accumulators; only this function converts to
 * the consumer's degree/meter floats. */
static void sh1x_anim_pose(const Sh1x *sx, const Sh1xPropAnim *a, int inst,
                           float rotDeg[3], float posEng[3],
                           unsigned *posReplaceMask) {
    rotDeg[0] = a->rot0[0]; rotDeg[1] = a->rot0[1]; rotDeg[2] = a->rot0[2];
    posEng[0] = a->pos[0];  posEng[1] = a->pos[1];  posEng[2] = a->pos[2];
    *posReplaceMask = 0;
    /* v36: the per-instance authored rot0 (the carousel horses'
     * D_800EBAFC yaws — the STATIC pose the engine's WorldObjects_Add
     * feeds from the table, map6_s04_2.c:3636) */
    if (a->rot0PerInstN > inst && inst >= 0) {
        rotDeg[0] = a->rot0PerInst[inst][0];
        rotDeg[1] = a->rot0PerInst[inst][1];
        rotDeg[2] = a->rot0PerInst[inst][2];
    }
    const float R2D = 360.0f / 4096.0f;
    if (a->sharedLeader >= 0 && a->sharedLeader < sx->nAnims) {
        /* follower: the engine adds this object with the LEADER's live
         * rotation vector (e.g. WHEEL2_H rides WHEEL1_H's spin,
         * map0_s00_2.c:1259-1267); its own pos stands. */
        const Sh1xPropAnim *L = &sx->anims[a->sharedLeader];
        sh1x_anim_pose(sx, L, 0, rotDeg, posEng, posReplaceMask);
        posEng[0] = a->pos[0]; posEng[1] = a->pos[1]; posEng[2] = a->pos[2];
        *posReplaceMask = 0;
        return;
    }
    switch (a->driver) {
    case 0:   /* spinRng / spinConst: live angle on the anim axis
               * (cur[axis] holds RAW Q12 angle counts — V44 C-7; the
               * deg->raw round-trip in sh1x_anim_apply is exact) */
        rotDeg[a->axis] = a->cur[a->axis] * R2D;
        break;
    case 1: { /* fanArray — map4_s02.c:140-155 VERBATIM: rot.vx = the
               * PER-FAN raw angle D_800ED8B0[i]; rot.vy = 180 for the
               * case-7-and-later fans (the switch's sticky y). */
        int i = inst > 0 ? inst : 0;
        if (i > 15) i = 15;
        rotDeg[0] = (float)a->fanAng[i] * R2D;
        if (i >= a->rotY180From) rotDeg[1] = 180.0f;
        if (i < a->posPerInstN) {
            posEng[0] = a->posPerInst[i][0];
            posEng[1] = a->posPerInst[i][1];
            posEng[2] = a->posPerInst[i][2];
            *posReplaceMask = 7;
        }
        break;
    }
    case 3:   /* translate (MOVACHES): vz slides toward the clamp */
        posEng[2] = a->cur[2];
        *posReplaceMask = 4;
        break;
    case 4:   /* doorRattle: vy in raw units */
    case 5:   /* dampedSwing (drawbridge door): vy in raw units */
    case 8:   /* kickSwing (TOBIRA2_): vy in raw units */
        rotDeg[1] = (float)a->rawVy * R2D;
        break;
    case 9: { /* gravityScatter — per-instance live pos (raw Q12 m).
               * Seeded at bind from each bean's authored pose; the tick
               * updates liveVy/liveVz verbatim (map7_s02_2.c:1179-1184).
               * x stays the authored 62.3. */
        int i = inst > 0 ? inst : 0;
        if (i > 15) i = 15;
        if (i < 16) {
            posEng[1] = (float)a->liveVy[i] / 4096.0f;
            posEng[2] = (float)a->liveVz[i] / 4096.0f;
        }
        *posReplaceMask = 6;               /* y + z */
        break;
    }
    case 12: { /* sineBob: horse y = (Q12(-1) - sin(master*4+phase))/5 */
        int master = 0;
        for (int m = 0; m < sx->nAnims; m++)
            if (sx->anims[m].driver == 13) { master = sx->anims[m].mvMaster; break; }
        /* v36: the GLOBAL horse index (map6_s04_2.c:3615-3644 loops ONE
         * 0..9 range; the UMA2_HID family = 0..5, the UMA1_HID family =
         * 6..9 = the catalog instRange base + the per-node inst) — the
         * i>=6 branch (i*4096/2 + Q12(0.5)) was UNREACHABLE for the
         * UMA1_HID nodes before the base existed. */
        int i = (inst > 0 ? inst : 0) + a->instBase;
        int phase = (i < 6) ? (int)(i * 4096 / 3) : (i * 2048 + 2048);
        int arg = master * 4 + phase;
        posEng[1] = (float)((-4096 - sh_sin_q12(arg)) / 5) / 4096.0f;
        *posReplaceMask = 2;
        break;
    }
    case 13:  /* carouselSpin: rot.vy = master + the per-object offset.
                 * S20-late FIX: the v27 pose REPLACED rotDeg[1] — dropping
                 * the ripper's rot0 offsets (MGR_STR_ +11.25, the fence
                 * spokes +90+i*45, map6_s04_2.c:3662-3693
                 * Math_SetSVectorFastSum(&rot, 0, D_800ED5B6+off, 0)) —
                 * all 8 fence spokes overlapped at ONE angle. rot0[1] is
                 * the authored offset: ADD it.
                 * V44 (C-2): + rotStepDeg per engine loop index. Engine
                 * (map6_s04_2.c:3664-3693): the fence sectors are added at
                 * rot.vy = master + 90 + i*45, i=1..7 (rot.vy += Q12_ANGLE
                 * (45) after each add); the dolls (:3696-3716) at master +
                 * i*90, i=0..3. The posed nodes carry the LOCAL animInst
                 * (0..6 fence / 0..3 dolls — the ripper's _base_i per-
                 * object counter starts 0), so the engine index i =
                 * animInst + instBase (instRange[0] = 1 for SAK_POL_; 0
                 * for the dolls — the case-12 horse precedent above).
                 * Without the instBase term every SAK_POL_ sector is one
                 * step (45 deg) low. */
        rotDeg[1] = a->rot0[1] +
                    a->rotStepDeg * (float)((inst > 0 ? inst : 0) + a->instBase) +
                    (float)a->mvMaster * R2D;
        break;
    case 14: { /* ferrisWheel — map6_s04_2.c:3814-3845 VERBATIM:
                 * arm angle a = (master >> 12) + (-739 + i*307) Q12_ANGLE
                 * counts; the WHEEL models ride (a,0,0) at radius 10.0,
                 * the CABINS (isCabin) ride (D_800EBB10[i]>>12,0,0) at
                 * radius 11.25 around the center (8.7,-13.8,-28).
                 * Pendulum slot for arm i: [0..3]; the 5th arm reads
                 * D_800EBB10[4] which ALIASES D_800EBB20[0] (the arrays
                 * are 16B apart: 0x800EDFE0/0x800EDFF0) — ported as-is. */
        int i = inst > 0 ? inst : 0;
        if (i > 15) i = 15;
        int ang = (a->mvMaster >> 12) + (-739 + i * 307);
        if (a->isCabin) {
            /* the pendulum POSITION is Q12-shifted counts: angle = >>12 */
            int pendPos = (i < 4) ? a->mvPend[i] : a->mvPendVel[0];
            rotDeg[0] = (float)(pendPos >> 12) * R2D;
        } else {
            rotDeg[0] = (float)ang * R2D;
        }
        {
            /* engine map6_s04_2.c:3816-3828 — the LUT + integer product:
             * vy = Q12_MULT(Math_Cos(ang), Q12(10.0f|11.25f)) - Q12(13.8f),
             * vz = Q12_MULT(Math_Sin(ang), ...) - Q12(28.0f), with
             * Q12(x) = (s32)(x*4096) trunc: 46080/40960/56524/114688/
             * 35635. V44 C-7: was float cosf/sinf — measured up to 6-7
             * Q12 counts (1-2 LUT counts x the 10/11.25 radius). */
            int radQ = a->isCabin ? 46080 : 40960; /* Q12(11.25f)|Q12(10.0f) */
            posEng[0] = (float)35635 / 4096.0f;    /* Q12(8.7f)             */
            posEng[1] = (float)((int)(((int64_t)sh_cos_q12(ang) * radQ) >> 12)
                             - 56524) / 4096.0f;   /* - Q12(13.8f)          */
            posEng[2] = (float)((int)(((int64_t)sh_sin_q12(ang) * radQ) >> 12)
                             - 114688) / 4096.0f;  /* - Q12(28.0f)          */
        }
        *posReplaceMask = 7;
        break;
    }
    case 15: { /* lissajousOrbit: balloon i pos/rot (map6_s04_2.c:3856-3874) */
        int i = inst > 0 ? inst : 0;
        int aq = sh_sin_q12(a->mvMaster + (i << 10)) / 30;
        int ryCnt = (int)((i << 12) / 12);
        rotDeg[1] = (float)(a->mvMaster2 + ryCnt) * R2D;
        {
            /* engine map6_s04_2.c:3859-3866 — the LUT + integer chain:
             * temp_s0 = Q12_MULT(Math_Cos(angle), Q12(4.0f));
             * vx = Q12_MULT(temp_s0, Math_Sin(rot.vy)) - Q12(16.0f);
             * vz = Q12_MULT(temp_s0, Math_Cos(rot.vy)) - Q12(64.0f);
             * vy = Q12_MULT(Math_Sin(angle), Q12(4.0f)) - Q12(1.5f)
             * (Q12(4)=16384, Q12(16)=65536, Q12(64)=262144, Q12(1.5)=6144).
             * V44 C-7: was float sinf/cosf on the ry product; rot.vy =
             * D_800EBB38 + (i<<12)/12 is fed to the LUT directly. */
            int temp_s0 = (int)(((int64_t)sh_cos_q12(aq) * 16384) >> 12);
            posEng[0] = (float)((int)(((int64_t)temp_s0 *
                          sh_sin_q12(a->mvMaster2 + ryCnt)) >> 12)
                         - 65536) / 4096.0f;
            posEng[1] = (float)((int)(((int64_t)sh_sin_q12(aq) * 16384) >> 12)
                         - 6144) / 4096.0f;
            posEng[2] = (float)((int)(((int64_t)temp_s0 *
                          sh_cos_q12(a->mvMaster2 + ryCnt)) >> 12)
                         - 262144) / 4096.0f;
            rotDeg[0] = -(float)aq * R2D;
        }
        *posReplaceMask = 7;
        break;
    }
    case 17:  /* rngWalk (SITAI_NE corpse, map6_s03.c:412-443): rot.vy =
               * D_800DFEF0 + 0x800; pos.vz = D_800DFEF2 + Q12(19.7) —
               * the walker REPLACES exactly those two channels (x/y and
               * rot x/z stay the authored WorldObject_Init pose).      */
        rotDeg[1] = (float)(a->rwVy + a->rwRotBase) * R2D;
        posEng[2] = (float)(a->rwVz + a->rwVzBaseQ12) / 4096.0f;
        *posReplaceMask = 4;
        break;
    case 16:  /* slideDoor: vz slides (sharedFunc_800D15F0_3_s01.h:341-353) */
        posEng[2] = a->cur[2];
        *posReplaceMask = 4;
        break;
    case 18:  /* fallOnce: rot.vx tilts to 90deg + pos.vy falls (engine
               * y-down; the apply side maps to glTF) — map4_s03.c:1708-1718 */
        rotDeg[0] = a->cur[0];
        posEng[1] = a->cur[1];
        *posReplaceMask = 2;
        break;
    case 10:  /* stoneChoreo: rotZ cur[0] + y cur[1] + z cur[2] (the
               * levitating stone; map7_s01_2.c:1545-1596) */
        rotDeg[2] = a->cur[0];
        posEng[1] = a->cur[1];
        posEng[2] = a->cur[2];
        *posReplaceMask = 6;
        break;
    case 19:  /* binSpin: rot.vx = D_800F482C (map7_s03_3.c:8238-8245) */
        rotDeg[0] = a->cur[0];
        break;
    case 20: { /* scrollBelt: 3 segment copies vz = base - scroll, -20,
               * +20 (map7_s03_3.c:8331-8344; inst = the segment index)   */
        int i = inst > 0 ? inst : 0;
        if (i > 2) i = 2;
        float off = (i == 0) ? 0.0f : (i == 1) ? -20.0f : 20.0f;
        posEng[2] = a->pos[2] - (float)g_sh1xBeltScroll / 4096.0f + off;
        *posReplaceMask = 4;
        break;
    }
    default:
        break;
    }
}

/* v27.2 (B-1): the ENGINE's WorldObjects rotation matrix, VERBATIM from
 * libkmath.s Math_RotMatrixZxyNeg (lines 360-384, incl. the two helper
 * subroutines 227-358) — register-exact port:
 *   * inputs negated: v0=-vz, v1=-vx, a3=-vy (the 'Neg' in the name);
 *   * Math_RotMatrix0 (v1=-vx masked, v0=-vz, a3=-vy):
 *       idx1 = (-(vz+vy)) & 0xFFF, idx2 = (vy-vz) & 0xFFF,
 *       S0 = table[-vx & 0xFFF];
 *       P1 = (S(idx1) * (S0 + 4096)) >> 12   (signed, floor)
 *       P2 = (C(idx1) * (S0 + 4096)) >> 12
 *       P3 = (-C(idx2)) * (S0 - 4096) >> 12
 *       P4 = (S(idx2) * (S0 - 4096)) >> 12
 *       t0=S0, t1=(P1+P4)/2, t2=(P3+P2)/2, t3=(P3-P2)/2, t4=(P1-P4)/2
 *       (the /2 uses the engine's trunc-toward-zero idiom
 *        (x + (u32)x>>31) >> 1 == C integer division)
 *   * Math_RotMatrix1 (v0=-vz, v1=-vx, a3=-vy):
 *       t3=cos(-vz), t2=-sin(-vz)negu=sin(vz), t8=cos(-vx)=cos(vx)
 *       t0=(cos(vy)*t8)>>12, t1=(sin(vy)*t8)>>12,
 *       t2=(sin(vz)*t8)>>12,  t3=(cos(vz)*t8)>>12
 *   * store map (s16 slots at $a1 offsets): m[0]=t2R0 m[1]=t4R0
 *     m[2]=t1R1 m[3]=t2R1 m[4]=t3R1 m[5]=t0R0 m[6]=t1R0 m[7]=t3R0
 *     m[8]=t0R1 — ROW-major M (v' = M·v, swanstation gte.cpp
 *     MulMatVec: MAC_i = M[i][0]Vx + M[i][1]Vy + M[i][2]Vz).
 * Algebraically (verified against pure-axis and mixed-angle probes):
 * M == Ry(vy)·Rx(vx)·Rz(vz) — the engine composes Y·X·Z with POSITIVE
 * angles; the v27 apply built a different composition that only matched
 * single-axis cases (audit B-1). */
static void sh1x_rot_matrix_zxy_neg(const int rotQ12[3], int m9[9]) {
    const int nA = -rotQ12[0], nB = -rotQ12[1], nC = -rotQ12[2];
    /* ---- Math_RotMatrix0 ---- */
    const int aMask = nA & 0xFFF;
    const int S0 = kSineTable[aMask];
    const int idx1 = (nC + nB) & 0xFFF;
    const int S1 = kSineTable[idx1];
    const int C1 = kSineTable[idx1 + 0x400];
    const int idx2 = (nC - nB) & 0xFFF;
    const int S2 = kSineTable[idx2];
    const int C2 = kSineTable[idx2 + 0x400];
    const int P1 = (int)(((int64_t)S1 * (S0 + 4096)) >> 12);
    const int P2 = (int)(((int64_t)C1 * (S0 + 4096)) >> 12);
    const int P3 = (int)(((int64_t)-C2 * (S0 - 4096)) >> 12);
    const int P4 = (int)(((int64_t)S2 * (S0 - 4096)) >> 12);
    const int r0_t0 = S0;
    const int r0_t1 = (P1 + P4) / 2;   /* C trunc division = engine idiom */
    const int r0_t2 = (P3 + P2) / 2;
    const int r0_t3 = (P3 - P2) / 2;
    const int r0_t4 = (P1 - P4) / 2;
    /* ---- Math_RotMatrix1 ---- */
    const int cA = kSineTable[aMask + 0x400];        /* cos(vx)   */
    const int cC = kSineTable[(nC & 0xFFF) + 0x400]; /* cos(vz)   */
    const int sC = kSineTable[nC & 0xFFF];           /* sin(-vz)  */
    const int cB = kSineTable[(nB & 0xFFF) + 0x400]; /* cos(vy)   */
    const int sB = kSineTable[nB & 0xFFF];           /* sin(-vy)  */
    const int r1_t0 = (int)(((int64_t)cB * cA) >> 12);
    const int r1_t1 = (int)(((int64_t)(-sB) * cA) >> 12);
    const int r1_t2 = (int)(((int64_t)(-sC) * cA) >> 12);
    const int r1_t3 = (int)(((int64_t)cC * cA) >> 12);
    /* ---- store map ---- */
    m9[0] = r0_t2; m9[1] = r0_t4; m9[2] = r1_t1;
    m9[3] = r1_t2; m9[4] = r1_t3; m9[5] = r0_t0;
    m9[6] = r0_t1; m9[7] = r0_t3; m9[8] = r1_t0;
}

/* Compose the live driver pose into the item transform — v27.2:
 * the rotation is built through the VERBATIM engine matrix builder
 * (above), then conjugated by the glTF axis flip S=diag(1,-1,-1)
 * (M_gl = S·M_eng·S — exactly what the ripper's static path bakes:
 * wp = R_eng·v + t, then gp = (x,-y,-z)); stored column-major.
 * The engine's WorldObjects_Add Q10 grid on rot x/z (>>2) and Q8 grid
 * on the translation (>>4, world/draw.c:503-504,572-574) are applied —
 * the live pose goes through the SAME quantizer on hardware. The
 * authored base rotation is REPLACED (the driver owns the whole
 * rotation, exactly like the engine). */
static void sh1x_anim_apply(Scene *sc, DrawItem *it, const Sh1xPropAnim *a) {
    if (!it || !a) return;
    float rotDeg[3], posEng[3];
    unsigned mask = 0;
    sh1x_anim_pose(&sc->sh1x, a, it->animInst, rotDeg, posEng, &mask);
    /* the engine rot vector in raw Q12_ANGLE — deg->raw with round-trip
     * exactness (the ripper emits grid-quantized degrees) */
    int rotQ12[3];
    for (int k = 0; k < 3; k++)
        rotQ12[k] = (int)floorf(rotDeg[k] * (4096.0f / 360.0f) + 0.5f);
    /* WorldObjects_Add: rot x/z stored Q12_TO_Q10 (>>2) then drawn
     * Q10_TO_Q12 (<<2) — the engine's own 0.3515625deg grid (floor). */
    rotQ12[0] = (rotQ12[0] >> 2) * 4;
    rotQ12[2] = (rotQ12[2] >> 2) * 4;
    int m9[9];
    sh1x_rot_matrix_zxy_neg(rotQ12, m9);
    /* M_gl = S·M_eng·S, column-major storage: entry (r,c) negated iff
     * exactly one of r,c in {1,2} (s = (1,-1,-1)). */
    mat4 M;
    memset(&M, 0, sizeof(M));
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++) {
            float sgn = ((r == 1 || r == 2) ^ (c == 1 || c == 2)) ? -1.0f : 1.0f;
            M.m[c * 4 + r] = sgn * (float)m9[r * 3 + c] / 4096.0f;
        }
    M.m[15] = 1.0f;
    /* translation: the authored base (glTF) with flagged axes replaced,
     * through the engine's Q8 grid on the LIVE values. VERBATIM
     * (world/draw.c:503-505 + :565-575): posX = Q12_TO_Q8(pos->vx) =
     * (q12 >> 4) — the engine stores the Q8 counts (256 = 1 m) and the
     * draw path feeds them to the coord matrix UNCHANGED, so meters =
     * ((q12>>4)<<4)/4096 = (q12>>4)/256. v31.3 FIX: the v27.2 formula
     * divided by 65536 — an extra 16x — collapsing every replaced
     * position channel 16x toward the origin (rngWalk vz 19.7 -> 1.23,
     * translate, gravityScatter, sineBob, ferrisWheel, lissajous,
     * fanArray posPerInst all affected). */
    float tx = it->model.m[12], ty = it->model.m[13], tz = it->model.m[14];
    if (mask & 1u) tx = (float)((int)floorf(posEng[0] * 4096.0f) >> 4) * 16.0f
                       / 4096.0f;
    if (mask & 2u) ty = -(float)((int)floorf(posEng[1] * 4096.0f) >> 4) * 16.0f
                        / 4096.0f;       /* glTF y = -engine y */
    if (mask & 4u) tz = -(float)((int)floorf(posEng[2] * 4096.0f) >> 4) * 16.0f
                        / 4096.0f;       /* glTF z = -engine z */
    M.m[12] = tx; M.m[13] = ty; M.m[14] = tz;
    if (getenv("FOGPOC_RWDBG"))
        fprintf(stderr, "APPLY '%s' rotQ12=(%d,%d,%d) t=(%.3f,%.3f,%.3f)\n",
                it->name, rotQ12[0], rotQ12[1], rotQ12[2], tx, ty, tz);
    it->model = M;
}

/* Per-frame: apply bound anims' CURRENT pose to their items. render_frame
 * may run more than once per tick (shots at multiple t), so apply from a
 * COPY of the pre-anim matrix each frame, not cumulatively. */
static mat4 *g_animBase = NULL;      /* snapshot of pre-anim item matrices  */
static int   g_animBaseN = 0;
static int   g_animBoundFor = -1;   /* v38-audit-A1: was a fn-local static */
/* v38-audit-A1: restart must re-run the bind-time seeding. Driver 9's
 * (gravityScatter) per-instance live state (liveVy/liveVz/scatter rolls)
 * is seeded INSIDE sh1x_anims_bind — which ran once per scene — and the
 * animsFresh snapshot predates the first bind, so a reset WITHOUT this
 * invalidation would leave driver 9 reading zero live state (the beans
 * teleport to the room origin after R). The bind is deterministic — a
 * re-run re-derives the same item bindings and re-seeds driver 9.
 * v43 (E-12-1): that determinism holds ONLY against the AUTHORED item
 * matrices. The bind's inputs read the LIVE it->model (world centroid,
 * same-translation grouping, driver-9 liveVy/liveVz seeding), and
 * sh1x_anim_apply leaves items ANIMATED at frame end — so a rebind fired
 * after any applied frame (R restart, multi-shot) consumed the LAST
 * FRAME'S poses. The restore-to-base below (before sh1x_anims_bind)
 * re-aligns the rebind with a fresh run: restart == fresh again. */
static void sh1x_anims_bind_invalidate(void) { g_animBoundFor = -1; }
static void sh1x_anims_draw_apply(Scene *sc) {
    if (!sc || !sc->sh1x.nAnims) return;
    if (g_animBoundFor != (int)(size_t)(void *)sc ||
        g_animBaseN != sc->itemCount) {
        /* v43 (E-12-1): restore the authored base BEFORE the rebind —
         * the bind must read the same (authored) matrices a fresh run
         * does, not the last applied frame's poses. Guard: the snapshot
         * must already be sized for this scene (first-ever bind: items
         * are still authored; item-count change: re-snapshotted below). */
        if (g_animBase && g_animBaseN == sc->itemCount) {
            for (int i = 0; i < sc->itemCount; i++)
                sc->item[i].model = g_animBase[i];
        }
        g_animBoundFor = (int)(size_t)(void *)sc;
        sh1x_anims_bind(sc);
    }
    if (g_animBaseN != sc->itemCount) {
        free(g_animBase);
        g_animBase = (mat4 *)malloc(sizeof(mat4) *
                                    (sc->itemCount ? (size_t)sc->itemCount : 1));
        g_animBaseN = sc->itemCount;
        for (int i = 0; i < sc->itemCount; i++)
            g_animBase[i] = sc->item[i].model;
    }
    for (int i = 0; i < sc->itemCount; i++) {
        DrawItem *it = &sc->item[i];
        it->model = g_animBase[i];            /* reset to authored pose  */
        if (it->animIdx >= 0 && it->animIdx < sc->sh1x.nAnims)
            sh1x_anim_apply(sc, it, &sc->sh1x.anims[it->animIdx]);
    }
}

/* ---- v27: prop anim drivers — the per-frame engine Update ------------
 * VERBATIM math per driver, in the engine's own units:
 *   * raw Q12 angle ints (4096 = 360deg) for the swing family state
 *     AND the spin accumulators (driver 0 — V44 C-7: raw counts with
 *     the per-frame Q12_MULT_PRECISE truncation, was float degrees),
 *   * raw Q12 meters/accumulators for the movement drivers,
 *   * the trig PRODUCTS run through the engine's own sine LUT + int64
 *     Q12_MULT exactly like the engine (cases 12/14/15 — V44 C-7;
 *     the ONE documented deviation is case 18's ratan2: the BIOS
 *     A(8F) table is extern-only, r2_ratan2 stands in — see there),
 *   * the discrete per-frame drivers (doorRattle, kickSwing) step once
 *     per 1/30s of elapsed time exactly like the 30Hz game frames.
 * Gates: chunkGate (the engine's PLAYER_IN_MAP_CHUNK — for a single-room
 * consumer the viewed room's cell) and eventGate WITH the engine's own
 * per-site polarity (v27.2, audit D1: map0_s00_2.c:1259 !Get(24) and
 * map1_s01.c:1233 !Get(76) are DRIVE-WHILE-CLEAR — the wheelchair wheel
 * and the reception rattle are LIVE at engine-fresh; 129/168/320/324/452/
 * 453 stay drive-when-SET). Cutscene/gated drivers idle at their
 * authored rot0 pose (engine-true). --anims-demo forces every gate open
 * (the cutscene state) exactly like the v27 behavior. */
static int anim_gate_on(const Sh1x *sx, const Sh1xPropAnim *a) {
    /* v31.4 (17-FIX1): MANIFEST-level entries (non-numeric pos) are
     * overlay-level — the room-cell chunk gate does not apply to them
     * (the ripper's consumer contract, ipd2gltf.py _room_prop_anims:
     * "consumers render the driver effects regardless of room cell —
     * the engine updates them per overlay, not per room"). The engine's
     * own gate for the TVs is the PLAYER-position PLAYER_IN_MAP_CHUNK
     * (3|4, 1) test (func_800DA3E0:1783-1786) — a spatial gate the
     * single-room viewer cannot express; the event gate (324, CLEAR
     * polarity) still applies below. Numeric-pos entries (SITAI_NE in
     * its own cell, fanArray, ...) keep the room-cell gate. */
    if (a->hasChunkGate && !a->manifestLevel) {
        int okx = (sx->chunkX == a->chunkGate[0]) ||
                  (a->chunkGateAlt[0] != 0 && sx->chunkX == a->chunkGateAlt[0]);
        int okz = (sx->chunkZ == a->chunkGate[1]) ||
                  (a->chunkGateAlt[1] != 0 && sx->chunkZ == a->chunkGateAlt[1]);
        if (!(okx && okz)) return 0;
    }
    if (g_animsDemo) return 1;          /* demo: every event gate is open  */
    if (a->eventGate) {
        /* engine-fresh: all savegame flags CLEAR. */
        /* v40: the OR-list (map3_s03's "265|266|267|268" set-polarity
         * colorsPos flags) — live while ANY listed flag carries the
         * polarity; engine-fresh (all clear) a SET-polarity list is
         * hidden, a CLEAR-polarity list live. */
        if (a->eventGateOrN) {
            /* fresh: all flags clear -> set-list hidden, clear-list live */
            return (a->eventGatePol == 1) ? 1 : 0;
        }
        if (a->eventGatePol == 1) {
            /* v40: the AND second flag (map1_s02 KEY_HIDE 114-clear AND
             * 113-set): live requires BOTH — at fresh the clear first
             * flag is satisfied, the second decides (set=hidden). */
            if (a->eventGate2 && a->eventGate2Pol == 0) return 0;
            return 1;               /* clear: live at fresh (gate2 clear
                                     * or absent — both live)            */
        }
        if (a->eventGatePol == 2) {
            if (!a->eventGateAlt) return 1;
            /* clear-or: live while EITHER flag is clear (map1_s03
             * !Get(101)||!Get(102)) — engine-fresh: BOTH clear -> live */
            return 1;
        }
        return 0;                      /* set: gated off until the event   */
    }
    return 1;
}

