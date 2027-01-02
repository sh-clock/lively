#include "sh1_log.h" /* W155: the canonical log law */
/* ==================================================================== */
/* RENDER PIPELINE                                                       */
/* ==================================================================== */
/* W148: sh1_anm.c's timer_C6 fade surface (unity include order: this file
 * precedes sh1_anm.c — the prototypes hoisted above the first use) */
extern int  sh1_anm_timer_c6_active(void);
extern int32_t sh1_anm_item_timer_c6(int vbase);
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
    const Glass *glass;          /* W82: NULL = no glass particle family  */
    Acid *acid;                  /* W83: NULL = no acid particle family (mutable: the
                                 * collect's c == 0 verdict sets killNext)  */
    const Smoke *smoke;          /* W83: NULL = no smoke particle family  */
    const Drool *drool;          /* W102 A1-F2: NULL = no drool family (MAP1_S05/
                                 * MAP1_S06). Read-only: every drool kill/free
                                 * verdict happens in the tick (the splat death,
                                 * the strand's own one-shot free) — the collect
                                 * has no c == 0-class verdict. */
    Ufo *ufo;                    /* W149: NULL = no UFO family (the five
                                 * Channeling-Stone overlays MAP1_S03/M4S05/
                                 * M5S01/M6S01/M6S02). MUTABLE (the acid's own
                                 * discipline): the fused draw's own head KILLS
                                 * the particle (field_A = 0, ufo.c:65 — the
                                 * one-shot) and latches the beam flag
                                 * (field_B & 1, ufo.c:66) for the post-walk
                                 * beam paint. */
    const Blood *blood;          /* W181 (S6): NULL = no blood family (the
                                 * engine's buffer is GLOBAL - every map
                                 * carries it; the splash/pool comes from the
                                 * cutscene walk rows alone). Read-only: the
                                 * advance's kill/free verdicts all happen
                                 * in the tick. */
} Renderer;

/* debug helper for the flake dump: is the flake center occluded? */
static int fd_depth_ge_z(float depth, const Frame *fb, int px, int py) {
    size_t pi = (size_t)py * fb->w + px;
    return depth >= fb->z[pi] ? 1 : 0;
}

/* GTE integer screen-coordinate snap (the PSX wobble) — v7, DuckStation-
 * byte-accurate. The GTE RTPS/RTPT screen coordinate is
 *      Sx = UNR_result * IR1 + OFX      (SwanStation gte.cpp:691, RTPS)
 *      SX2 = PushSXY(s32(Sx >> 16))     (gte.cpp:698 — TRUNCATION: the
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
 * (sh1_env.c:1288-1289, sh1_billboard.c:250-251); this extends it to
 * the whole transform pipeline (transform_item2 + every particle
 * projection). The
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
/* NOTE (W191, corrected W206, re-corrected W221/R1-A1a-F1): the swanstation
 * cites in this file use the C++ layout (gte.cpp / gpu_sw_backend.cpp /
 * gte_types.h line numbers, the pinned c79458a era) — MOST cites below are
 * written against it. The LIVE upstream has since PORTED GTE to C: the
 * checkout now carries src/core/gte.c + gpu_sw_backend.c (verified at
 * HEAD b3ba834 in the W221 audit tree — W206's claim "that checkout no
 * longer exists in any workspace (verified: no gte.c / gpu_sw_backend.c
 * anywhere)" was a FALSE verification: the C port IS the live upstream).
 * The W191 anchor set resolves directly against the C port (gte.c
 * :302-310 saturate_color, :312-325 saturate_sxy, :327-335 push_sxy with
 * the >>16 call at :699, :365-369 the UNR rhs*2<=lhs; gpu_sw_backend.c
 * :30-49 the dither LUT, :124-126 the 5-bit expand — all re-verified
 * W221 against the live files). The C port is a line-preserving
 * translation: to open a C++ cite, open the SAME law in the C port
 * (e.g. the file's gte.cpp:691 RTPS Sx store -> gte.c:699 push_sxy).
 * BOTH anchor styles resolve — verify against whichever layout your
 * checkout carries before editing.
 *
 * The GTE PushSXY saturation window (swanstation gte.cpp:353-380: Sx/Sy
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

/* ==================== W80-a: THE GTE FIXED-POINT TRANSFORM ====================
 * THE OWNER'S PRIORITY-1 RENDERER ITEM, VERBATIM: "GTE fixed-point transform
 * (UNR reciprocal saturation, s16 matrix, >>12 truncation)". Everything below
 * is the console's own vertex-transform pipeline on the console's own grids —
 * the s16 1.3.12 rotation matrices, Q8 world/view units, the 1.44-iteration
 * UNR reciprocal division with its exact saturation, the >>12 / >>16 integer
 * truncations, the OFX/OFY screen offsets — wired as the DEFAULT raster
 * transform (transform_item2's vertex stage). Sources, all read in full:
 *   - swanstation gte.cpp:632-698 (RTPS), 414-460 (UNRDivide), 71-80
 *     (SignExtendMACResult — the 44-bit MAC wrap), 93-126
 *     (TruncateAndSetIR — the IR saturations), 337-399 (SetOTZ/PushSZ —
 *     the [0,0xFFFF] depth clamp), 353-380 (PushSXY — the [-1024,1023]
 *     screen-FIFO clamp AFTER the >>16 truncation);
 *   - THE SHIPPED GTE ENCODINGS — read straight out of the decomp's own
 *     headers (include/inline_no_dmpsx.h — the REAL COP2 instruction
 *     words; verified: gte_rtps .word 0x4A180001 at :8-12, gte_rtpt
 *     0x4A280030 at :14-18, gte_rtir 0x4A49E012 at :44-48, gte_rtirtr
 *     at :74+) and re-verified byte-level in the shipped libgte objects
 *     (lib/libgte/smp_02.o, smp_03.o, mtx_*.o .text, COP2 words scanned):
 *       gte_rtps()   = 0x4A180001  (RTPS,  sf=1 lm=0)
 *       gte_rtpt()   = 0x4A280030  (RTPT,  sf=1 lm=0)
 *       gte_rtir()   = 0x4A49E012  (MVMVA mx=RT mv=IR tx=None, sf=1 lm=0)
 *       gte_rtirtr() = 0x4A498012  (MVMVA mx=RT mv=IR tx=TR,   sf=1 lm=0)
 *     ALL carry sf (bit 19) = 1 — the 12-bit-fraction shift — and lm
 *     (bit 10) = 0 — the SIGNED IR saturation window [-0x8000, 0x7FFF]
 *     (swanstation gte_types.h:126-133: GetShift() = sf ? 12 : 0; lm gates
 *     TruncateAndSetIR's floor) — exactly the RTPS(shift=12, lm=false)
 *     path ported below;
 *   - the decomp's own matrix chain: vw_calc.c:282-309
 *     (vbSetWorldScreenMatrix — GsWSMATRIX = R^T with the t zeroed on the
 *     rotation copy), vw_calc.c:264-280 (Vw_MultiplyAndTransformMatrix —
 *     the per-column gte_ldclmv + gte_rtir compose and the gte_ldlvl +
 *     gte_rtirtr + gte_stlvnl translation), vw_calc.c:412-423
 *     (Vw_CoordToWorldAndViewMatrices — worldMat.t -= camera t), vw_main.c:
 *     39-63 (Vw_SetLookAtMatrix — the camera translation is stored
 *     Q12_TO_Q8: the Q8 grid), and bodyprog_80056D8C.c:509-603
 *     (func_80057B7C — the mesh vertex loop: SetRotMatrix/SetTransMatrix(
 *     mat) then gte_ldv3c/gte_rtpt/gte_stsxy3c/gte_stsz3 per vertex trio).
 * UNITS: the mesh vertices are the raw s16 Q8 the IPD ships (256 = 1 m;
 * ipd2gltf.py SCALE = 1/256 — the GLB floats are those integers / 256,
 * exactly representable, so (int16)lrintf(v*256) recovers them bit-exactly);
 * the composed view translation is Q8 (vw_main.c:59-61); H is the
 * projection-plane distance in the 320x224 screen's pixels — SCREEN_GEOM_DIST
 * = gsScreenHeight = 224 (NTSC progressive; decomp screen/data.h:43-50 +
 * draw.c:35, applied per frame at vc_main.c:314 SetGeomScreen) — the GTE
 * focal length (px = H*x/z, so H = 224 IS the game's fov 53.1301deg with
 * the square-pixel projection the W78 note documents). OFX/OFY are ZERO on
 * the world path (InitGeom zeroes them and the world path never calls
 * SetGeomOffset — only the item-inspection screen camera.c:210 and the
 * light path bodyprog_80056D8C.c:359/461 do, and both save/restore);
 * the SXY2 FIFO is therefore CENTER-relative and the screen center
 * (160,112) enters at raster time exactly like gte_snap_screen's callers.
 * THE KNOWN QUIRKS, kept: the UNR saturation (rhs*2 <= lhs -> 0x1FFFF) is
 * the famous PS1 depth warp — with H = 224 every SZ3 <= 112 Q8 (0.4375 m)
 * pegs the reciprocal and blows the vertex outward; the >>16 of Sx/Sy is
 * a TRUNCATION (arithmetic shift, no +0x8000 rounding — the v7 note); the
 * IR saturation window is [-0x8000,0x7FFF] (lm=0); the 44-bit MAC
 * sign-extension wrap; SZ3 = 0 for behind-camera vertices (PushSZ clamps
 * the negative MAC3>>12 to 0 — the w77 no-near-clip stretch, which this
 * pipeline now produces from the hardware's own numbers instead of the
 * float approximation).
 *
 * W80-c: THE GATE is R->opts.ps1 (the engine's own PS1-look flag, ON by
 * default): --ps1 (default) runs the GTE transform, --modern keeps the
 * legacy float mvp/NDC path (the K_P live toggle flips both together,
 * and the camdat env psxWobble bit steers both on CLI-silent runs). The
 * per-vertex ARITHMETIC itself is src/sh1_gte.c (sh1_gte_rtps — the
 * committed W80-b TU, swanstation gte.cpp RTPS + UNRDivide verbatim,
 * called per vertex below); this file only builds the register inputs
 * (the s16 Q12 view rotation, the Q8 translations, H) and maps SXY2/SZ3
 * onto the PoC raster.
 * THE BAKED-GLB RESIDUALS (documented, both bounded away from anything
 * the engine draws): (1) the GLB ships WORLD-BASED verts for every
 * BAKED instance (the ripper bakes R*local + t + map-offset into the
 * positions, ipd2gltf.py:5688-5693 + the identity-transform emission
 * :7299-7315 — the
 * console feeds the LOCAL s16 verts and carries the world offset in the
 * s32 coord t), and the room map offsets reach hundreds of meters
 * (THRF9FD's world verts span x -274..1 m; its camdat camera sits at
 * (-256.3, 1.2, 110.9)) — a direct s16 cast of those verts WRAPS 256 m
 * per component. W80-a1: the baked items are therefore SPLIT at a
 * per-item Q8-grid anchor (the item's transformed vert centroid; see
 * transform_item2) — the anchor shifts the vertex and the translation by
 * the same integer, reproducing the console MAC shape exactly while
 * keeping the feed inside the s16 vertex register; the residual is the
 * console's OWN 128 m camera-relative tin wrap at gte_ldlvl (vw_calc.c:
 * 415-417) when the camera is > 128 m from the item. VERIFIED this wave
 * with the FOGPOC_GTECMP harness (fixed-vs-float screen coords): with the
 * anchor disabled (the raw world vert fed to the s16 cast) THRF9FD t=4
 * (the shipped camdat track) degenerates to cmp=0/far=23623/23709 (every
 * baked item a4-far'd or wrap-corrupted — the tinW goes s16-negative
 * through the model t alone), and WITH the anchor the final wiring
 * measures (t=4, the game cameras: THRF9FD camdat track / DR01FE
 * --fixcam 1 zone 13 / HP00FF --fixcam 0 zone 26) maxDx 2/4/1 px,
 * avg |dx| 0.54/0.69/0.69 px, eq 89.5%/63.7%/70.7% (the well-conditioned
 * set); (2) the baked world verts are
 * float32(R*local+t+off)/256 — NOT exactly the console's integers — so
 * the s16 recovery quantizes each component by <= 0.5 Q8 (2 mm), the
 * same baked-vert price every PoC path pays. */

/* the per-frame fixed-point world-to-view state (the game's GsWSMATRIX +
 * projection registers): rt = the s16 1.3.12 view ROTATION (the console's
 * only rotation form — gte_types.h:96 int16_t RT[3][3]; every Psy-Q MATRIX
 * is s16 Q12); camQ8 = the camera position on the Q8 world grid (the game's
 * own Q12_TO_Q8 of a Q12 position — floor(m*4096)>>4 == floor(m*256)
 * exactly); h = H (SetGeomScreen, an integer register). Built once per
 * frame in render_frame; the per-item compose runs in transform_item2. */
typedef struct {
    int16_t rt[3][3];
    int     camQ8[3];
    int     h;                  /* H in GTE px (the 320x224 grid)          */
} ShGteView;

/* The per-vertex RTPS arithmetic (UNRDivide + its 257-entry table, the
 * 44-bit MAC wraps, the IR/PushSZ/PushSXY saturations — swanstation
 * gte.cpp verbatim) lives in the committed W80-b TU, src/sh1_gte.c, which
 * keeps its OWN static copies (self-contained for the twin syncs); the
 * compose helpers below reuse the TU's sh1_gte_dot3 and sh1_gte_rtps and
 * sh1_env.c's clamp16 (one unity TU: fog_poc.c includes sh1_env.c:53,
 * sh1_gte.c:54, then sh1_render.c:121). */

/* the composed per-mesh world->view matrix the console feeds SetRotMatrix/
 * SetTransMatrix (func_80057B7C, bodyprog_80056D8C.c:518-519): an s16 Q12
 * rotation + an s32 Q8 translation. */
typedef struct {
    int16_t rt[3][3];
    int32_t tr[3];
} ShGteMat;

/* The verbatim model->view compose — Vw_CoordToWorldAndViewMatrices
 * (vw_calc.c:412-423) + Vw_MultiplyAndTransformMatrix (vw_calc.c:264-280):
 *   worldMat = the coord matrix [R_m Q12 | t_m Q8]; worldMat.t -= camPos
 *   per column j: gte_ldclmv(worldMat) loads the column into IR1..3
 *   (inline_c.h:150) and gte_rtir = MVMVA(mx=Rotation, mv=IR, tx=None,
 *   sf=1, lm=0) -> MAC_i = R_ws[i].IR (44-bit sign-extended),
 *   IR_i = sat16(MAC_i >> 12), gte_stclmv stores IR (s16, inline_c.h:1148)
 *   translation: gte_ldlvl (the s32 t, of which the IR write KEEPS 16
 *   bits — inline_c.h:112 lwc2 into the 16-bit IR registers) then
 *   gte_rtirtr = MVMVA(mx=Rotation, mv=IR, tx=TR, sf=1) — the TR term is
 *   the ZEROED VwCrdWsRotMat.t (vw_calc.c:291-293 zeroes it before the
 *   GsWSMATRIX copy), so MAC_i = R_ws[i].tin + 0 and gte_stlvnl stores
 *   the s32 MAC (inline_c.h:1111).
 * RmQ12/tmQ8 are the item's model matrix on the console grids: the static
 * IPD per-instance transformMat (authored s16 Q12 rotation + Q8 t — the
 * ripper emitted exactly k/4096 and k/256, so lrintf/floorf round-trips
 * them bit-exactly) and the driver anims (sh1x_anim_apply rebuilds its
 * s16 Q12 m9 through the engine's own sine-LUT builder before the float
 * store). W80-a1: tmQ8 is the VERTEX FEED's world anchor (the position
 * the s16 feed verts are relative to): the posed/local items pass their
 * node t; the baked/world items pass anchor + t (transform_item2) —
 * the feed and the translation shift by the same integer, so the MAC
 * product-sum is invariant under the anchor choice (see transform_item2).
 * W81-a2 (exactness): the invariance holds EXACTLY only when the anchor
 * shift d has R_i.d == 0 (mod 4096) — e.g. the 2^14-Q8 (64 m) grid
 * anchors gte_rtps_world uses; an arbitrary Q8 anchor (the mesh-path
 * vert centroid) leaves a bounded +-1 Q8 (4 mm) view-space residual per
 * axis from the truncating >>12 store. */
static void gte_compose_view(ShGteMat *out, const ShGteView *G,
                            const int16_t RmQ12[3][3], const int tmQ8[3]) {
    /* worldMat.t -= VwCrdVwMat.t (vw_calc.c:415-417) — then the s16 IR
     * keep of gte_ldlvl (the LWC2 IR write keeps the low 16 bits, sign-
     * extended — swanstation gte.cpp WriteRegister case 8..11) */
    int16_t tin[3];
    for (int i = 0; i < 3; i++)
        tin[i] = (int16_t)(int)((unsigned)tmQ8[i] - (unsigned)G->camQ8[i]);
    /* per column j: gte_ldclmv + gte_rtir + gte_stclmv — the rtir dot3
     * is MVMVA(mx=RT, mv=IR, tx=None, sf=1, lm=0): the tx=None zero_T form
     * of MulMatVec (gte.cpp:476-490,583-585), IR_i = clamp16(MAC_i >> 12)
     * (lm=0 window), stclmv stores the s16 IR. */
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            const int64_t mac = sh1_gte_dot3(G->rt[i], 0,
                                             RmQ12[0][j], RmQ12[1][j],
                                             RmQ12[2][j]);
            out->rt[i][j] = clamp16((int32_t)(mac >> 12));
        }
    }
    /* gte_ldlvl + gte_rtirtr + gte_stlvnl — rtirtr is MVMVA(mx=RT, mv=IR,
     * tx=TR, sf=1, lm=0) with TR = the ZEROED VwCrdWsRotMat.t, so the T
     * term is 0 and MAC_i = R_ws[i].tin; stlvnl stores the s32 MAC
     * (dr32[24..26]) — NO saturation on the translation. */
    for (int i = 0; i < 3; i++)
        out->tr[i] = (int32_t)(sh1_gte_dot3(G->rt[i], 0,
                                            tin[0], tin[1], tin[2])
                               >> 12);
}

/* ONE RTPS (the per-vertex half of RTPT), sf = 1, lm = 0 — the committed
 * W80-b TU's sh1_gte_rtps (swanstation gte.cpp:632-698 verbatim; the step
 * citations live in src/sh1_gte.c). V = the s16 Q8 mesh vertex; out:
 * sx2/sy2 = the PushSXY-saturated center-relative screen coords (the SXY2
 * FIFO ints), sz3 = the PushSZ depth (Q8 view units). The engine's screen
 * offset is OFX = OFY = 0 (world path) so Sx = UNR*IR1, Sy = UNR*IR2
 * directly. The RTPS 'last'-vertex DQA/DQB depth cue (gte.cpp:769-775,
 * IR0) is NOT computed: func_80057B7C reads only gte_stsxy3c/gte_stsz3
 * (the SXY + SZ FIFOs), never the depth-cue result.                      */
static void gte_rtps_vertex(int32_t *sx2Out, int32_t *sy2Out, int32_t *sz3Out,
                            const ShGteMat *M, int16_t vx, int16_t vy,
                            int16_t vz, int h) {
    int16_t sxy[2];
    uint16_t sz3;
    sh1_gte_rtps(vx, vy, vz, M->rt, M->tr, (uint16_t)h,
                 0, 0,             /* OFX/OFY — zero on the world path   */
                 0, 1,             /* lm=0 (signed IR window), sf=1       */
                 sxy, &sz3);      /* the game's encodings (sh1_gte.h)    */
    *sx2Out = sxy[0];
    *sy2Out = sxy[1];
    *sz3Out = (int32_t)sz3;
}

/* Build the per-frame fixed-point world->view state — the game's OWN camera
 * registers on the console grids (Vw_SetLookAtMatrix + vbSetWorldScreenMatrix):
 *   rt    = the s16 Q12 world->view rotation. The engine builds it as
 *           transpose(R_cam) from the camera coord matrix (vw_calc.c:288-303)
 *           on the Q12 sine grid; the PoC camera arrives as the float view
 *           (mat4_view_from_quat), so the same rotation is conjugated to
 *           ENGINE axes (S = diag(1,-1,-1): R_ws = S*V_rot*S — S*S = I) and
 *           stored per entry on the console's own s16 1.3.12 grid
 *           (lrintf*4096; the entries are in [-4096,4096], well inside s16).
 *           The CAMERA-CONSTRUCTION quantization (the engine's Q12-angle
 *           ratan2 + Math_RotMatrixZxyNeg path vs the PoC quat) is the
 *           separate W80 camera item and stays float-identical here.
 *   camQ8 = the camera position, the engine's own Q12_TO_Q8 grid (vw_main.c:
 *           59-61 stores Q12_TO_Q8(pos) — floor(m*4096) >> 4, exactly
 *           floor(m*256) for the Q12-grid camdat positions).
 *   h     = the H register (SetGeomScreen; SCREEN_GEOM_DIST =
 *           gsScreenHeight = 224 NTSC progressive — screen/data.h:17,49,
 *           draw.c:35, vc_main.c:314) — ENGINE pixels, the console's own
 *           320x224 raster. THE --res DECISION (W80-c): the engine does NOT
 *           scale H with the framebuffer — enginePixScale = fb_w/320 +
 *           enginePixScaleY = fb_h/224 (sh1_main.c:7718/:7737, the one
 *           setter pair) map the GTE's
 *           OWN 320x224 SXY lattice onto the --res framebuffer AFTER the
 *           transform, so H stays on that lattice regardless of --res
 *           (H = 224 * enginePixScale would double-count the scale and
 *           break the SXY2 -> fb mapping below). The register value itself
 *           is the ENGINE-px focal of the projection the rest of the PoC
 *           already renders through: geomScreenH = 112 * proj[1][1]
 *           (112/tan(fov/2); 224 at the shipped fov 53.1301 —
 *           bit-identical to SetGeomScreen(224) there), so a --cam/camdat
 *           authored fov keeps steering the whole render as one (the
 *           console's own cameras always carry 224; the PoC camera model
 *           is the separate W80 camsys item). The register store is the
 *           nearest integer with its LOW 16 BITS KEPT — the GTE H
 *           register's divide operand (W221, R1-A1a-F2: the MTC2 write
 *           sign-keeps s16 and the UNR divide reads the u16 union
 *           member, so the operand is h & 0xFFFF for ANY integer h; the
 *           old "clamped into u16" claim + clamp was value-identical
 *           only on [0, 0xFFFF]). */
static void gte_build_view(ShGteView *G, const mat4 *view, const v3 *camPos,
                           float geomScreenH) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            float v = view->m[j * 4 + i];       /* row i, col j (GLTF axes) */
            if ((i == 1 || i == 2) != (j == 1 || j == 2)) v = -v;
            G->rt[i][j] = (int16_t)llrintf(v * 4096.0f);
        }
    /* W81-a8: the raw (int)floorf is UB past INT_MAX (a hostile camera
     * position of 1e20 m reaches here via an authored camdat track or a
     * hostile DMS origin — W81-w2c: --cam and the GLB camera tables are
     * themselves |v|<=1e5-guarded, sh1_main.c:2041/sh1_scene.c:1131) —
     * the sh_f2i_sat saturated form (the w64-s2 cvt.w.s model) is
     * value-identical in range and defined on any input. */
    G->camQ8[0] = sh_f2i_sat(floorf(camPos->x * 4096.0f)) >> 4;
    G->camQ8[1] = sh_f2i_sat(floorf(-camPos->y * 4096.0f)) >> 4;
    G->camQ8[2] = sh_f2i_sat(floorf(-camPos->z * 4096.0f)) >> 4;
    /* W221 (R1-A1a-F2): the H keep — the register's low 16 bits (the MTC2
     * s16 keep, gte.c:171-175 + the u16 union read, gte_types.h:132:
     * uint16_t H -> the UNR divide operand is h & 0xFFFF for ANY integer
     * h, gte.c:675), value-identical to the old clamp on [0, 0xFFFF]
     * (every engine path: H in [16, 1000]) and the hardware law beyond it
     * (the CLI-permitted ultra-telephoto domain, fov < ~0.196 deg -> H
     * past 65,535: the console divides by H & 0xFFFF, not 65,535). The
     * floorf is in-domain safe (H <= 112/tan(fov/2) ~ 12.8M at the CLI
     * fov floor 1e-3 deg) but takes the W81-a8 saturated guard anyway. */
    G->h = sh_f2i_sat(floorf(geomScreenH + 0.5f)) & 0xFFFF;
}

/* W80-a3: ONE RTPS of a WORLD point — the particle/splash/water-corner/
 * TV-screen path, the SAME gte_rtps_vertex pipeline the mesh walk feeds.
 * THE ENGINE FORM: Particle_SnowDraw (particle.c:2562-2588: pos =
 * Q12_TO_Q8(p); gte_ldv0; gte_rtps; gte_stsxy; gte_stszotz) with the view
 * matrix gte_SetRotMatrix/gte_SetTransMatrix(&viewMat) built by
 * Vw_CoordToWorldAndViewMatrices from the camera-following weather-box
 * coord (particle.c:879-885); the streaks/splashes project tail+head+the
 * 4 ground corners the same way (particle.c:2780-2932), the TV screens
 * via RotTransPers (map4_s03.c func_800D88C8:1290-1292) and the water
 * strip row corners via gte_ldv3c/gte_rtpt/gte_stsxy3c (map5_s00.c:
 * 181-185, water.c:626-629).
 * THE FEED: the s16 Q8 world position split at a per-axis 64 m Q8 anchor
 * A = p & ~16383 (W80-a1's anchor discipline: p - A in [0, 16384) Q8,
 * always inside the s16 vertex register; the anchor shifts the feed and
 * the translation by the same integer, so the MAC is anchor-invariant —
 * EXACT because the shift is a multiple of 2^14 Q8: R_i*(k*2^14) is
 * always a multiple of 4096 = 2^12, so the truncating >>12 store of the
 * rtirtr compose cancels it exactly (W81-a2));
 * the translation TR_i = (R_ws[i] . (A - cam)) >> 12 — the truncating >>12
 * of Vw_MultiplyAndTransformMatrix's gte_rtirtr store (vw_calc.c:277-280,
 * the Q8 view-space form). NO s16 keep on (A - cam): the engine's keep
 * (gte_ldlvl's 16-bit IR write, vw_calc.c:277) operates on the camera-
 * following weather-box translation — always small on the console (the
 * box tracks the camera, particle.c:879-881; water/TV content is
 * room-local) — while the PoC's absolute-world anchor distance can
 * exceed the s16 window on map-offset rooms, where the keep would
 * fabricate the 256 m wrap the console cannot produce there; the s32 dot
 * is the console's exact integer arithmetic in the range the console
 * runs it (the same documented residual class as the W80-a1 mesh note).
 * The world point's Q8 quantization: FLOOR (Q12_TO_Q8 = >>4 = floor for
 * both signs, fixed_point.h:399) — the particle sites arrive already
 * Q8-lattice-snapped (sh_particle_pos_q8_snap, V44 D-2) so floorf is
 * exact; the water Q12 row corners (rowsX/4096) and the TV Q8 corners
 * (anchor + corner/256) quantize the same way the console feeds them.
 * Output: sx2/sy2 = the PushSXY ints (center-relative, engine px),
 * sz3 = the PushSZ Q8 depth. */
static void gte_rtps_world(int32_t *sx2Out, int32_t *sy2Out, int32_t *sz3Out,
                            const ShGteView *G, float wx, float wy,
                            float wz) {
    int32_t pQ8[3], aQ8[3];
    int16_t v[3];
    /* engine axes: (x, -y, -z) of the glTF world point, Q8 */
    pQ8[0] = (int32_t)floorf(wx * 256.0f);
    pQ8[1] = (int32_t)floorf(-wy * 256.0f);
    pQ8[2] = (int32_t)floorf(-wz * 256.0f);
    ShGteMat M;
    /* W81-a2 (HIGH): the anchor/feed pass runs in its OWN loop BEFORE the
     * matrix rows — the fused form read aQ8[1]/aQ8[2] inside iteration i==0
     * (and aQ8[2] at i==1) before those slots were written: an
     * uninitialized stack read that made M.tr[0]/M.tr[1] (and with them
     * every world-point projection — snow/streak/splash/fire/TV/water —
     * and the --ps1 PNG output) optimization-level-sensitive (gcc 14.2
     * proves it: `-O2 -fsanitize=address,undefined` warns
     * "sh1_render.c: 'aQ8' is used uninitialized"; -O0 vs -O2 renders
     * differed in 0.04-2.8% of pixels; with this fix they are
     * byte-identical at O0/O1/O2 on the full test set). */
    for (int i = 0; i < 3; i++) {
        aQ8[i] = pQ8[i] & ~16383;              /* the 64 m grid anchor */
        v[i] = (int16_t)(pQ8[i] - aQ8[i]);    /* [0, 16384) — s16-safe */
    }
    for (int i = 0; i < 3; i++) {
        M.rt[i][0] = G->rt[i][0];
        M.rt[i][1] = G->rt[i][1];
        M.rt[i][2] = G->rt[i][2];
        /* TR_i = (R_ws[i] . (A - cam)) >> 12 — the rtirtr store form
         * (the T-term-0 dot: sh1_gte_dot3, the 44-bit wraps included)   */
        M.tr[i] = (int32_t)(sh1_gte_dot3(G->rt[i], 0,
                                         aQ8[0] - G->camQ8[0],
                                         aQ8[1] - G->camQ8[1],
                                         aQ8[2] - G->camQ8[2]) >> 12);
    }
    gte_rtps_vertex(sx2Out, sy2Out, sz3Out, &M, v[0], v[1], v[2], G->h);
}

/* ---- FOGPOC_GTECMP: the numeric verification harness ---------------------
 * When set, transform_item2 computes BOTH the GTE and the legacy float
 * screen coords per vertex and this accumulates the deltas (native GTE px):
 *   n        — all vertices
 *   nCmp     — the COMPARED set (well-conditioned: in front of the camera,
 *              outside the UNR warp region, PushSXY-unsaturated)
 *   nBehind  — excluded: float cw <= 0 (the GTE handles it via SZ3 = 0 +
 *              PushSXY — the no-near-clip stretch) or a saturated screen
 *              edge coord
 *   nWarp    — excluded: the UNR saturation region (sz3*2 <= H — the
 *              famous small-z depth warp, BY DESIGN different from the
 *              float pinhole)
 *   nNear    — excluded: the near Q8-wobble band (sz3 < 512 Q8 = 2 m).
 *              MEASURED (the banded A/B over THRF9FD/DR01FE/HP00FF, this
 *              wave): the GTE divides by the INTEGER Q8 SZ3 (the >>12
 *              truncation, gte.cpp:645-647/659), so x/sz3 carries a
 *              0.5/sz3 relative quantization; the band report —
 *                sz3 <  128: maxD 11-13 px   sz3 128..256: maxD 5-8 px
 *                sz3 256..512: maxD 2-3 px    sz3 >= 512:  maxD <= 2 px
 *              — the classic near-camera PS1 vertex wobble (authentic,
 *              the console's own arithmetic; the float path divides by
 *              the continuous z). The well-conditioned set is sz3 >= 512.
 *   nFar     — excluded: the W80-a2 far pre-cull items (nothing draws)
 *   nEq      — compared vertices whose SNAPPED float coord equals the GTE int
 *   maxD     — the max snapped delta (what the raster would see)
 *   sumAbsC  — the sum of |continuous| deltas (the quantization measure)
 * gte_cmp_report (called by render_frame) prints the per-frame summary. */
static int g_gteCmpN, g_gteCmpBehind, g_gteCmpWarp, g_gteCmpNear, g_gteCmpCmp, g_gteCmpEq, g_gteCmpFar;
static int g_gteCmpMaxDx, g_gteCmpMaxDy;
static double g_gteCmpSumAbsCx, g_gteCmpSumAbsCy;
static int gteCmpOn(void) {
    static int on = -1;
    if (on < 0) on = getenv("FOGPOC_GTECMP") ? 1 : 0;
    return on;
}
/* W116-DIAG: the BLISA trace gate (see the transform_item2 site) */
static int blisaTraceOn(void) {
    static int on = -1;
    if (on < 0) on = getenv("FOGPOC_BLISA_TRACE") ? 1 : 0;
    return on;
}
#define g_blisaTrace blisaTraceOn()
static void gte_cmp_report(void) {
    if (!gteCmpOn() || !g_gteCmpN) return;
    const double n = g_gteCmpCmp ? (double)g_gteCmpCmp : 1.0;
    fprintf(stderr, "[GTECMP] n=%d cmp=%d behind=%d warp=%d near=%d far=%d eq=%d "
            "maxDx=%d maxDy=%d avgCx=%.4f avgCy=%.4f\n",
            g_gteCmpN, g_gteCmpCmp, g_gteCmpBehind, g_gteCmpWarp,
            g_gteCmpNear, g_gteCmpFar, g_gteCmpEq,
            g_gteCmpMaxDx, g_gteCmpMaxDy,
            g_gteCmpSumAbsCx / n, g_gteCmpSumAbsCy / n);
    g_gteCmpN = g_gteCmpBehind = g_gteCmpWarp = g_gteCmpNear = 0;
    g_gteCmpCmp = g_gteCmpEq = g_gteCmpFar = 0;
    g_gteCmpMaxDx = g_gteCmpMaxDy = 0;
    g_gteCmpSumAbsCx = g_gteCmpSumAbsCy = 0.0;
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
 *  - the additive fog veil (fogColor * f): EVERY textured prim — W221
 *    (R1-A1b1-F1) re-corrected against bodyprog_80056D8C.c:1005-1179:
 *    BOTH the STP (:1153-1169) and non-STP (:1171-1179) branches emit
 *    the fog G4, and the non-STP textured quad is set SEMI-TRANS
 *    (setSemiTrans(poly3, 1)) so the veil below shows through it —
 *    the v5-v10 'STP prims ONLY / veil skipped for OPAQUE' reading
 *    was the MISREADING the in-function v11 note (:1455-1480) already
 *    retracted (it faded distant opaque geometry to black instead of
 *    the fog color); this header bullet is now aligned with the code
 *  - enum-1 runs with the light intensity blend even at flashlight-OFF:
 *    with spot=0 the func_80057658 math yields light = wLI>>5 (the ambient
 *    term) — exactly how preset 7's 0.44 ambient reaches the screen
 *  w77: geomScreenH = the projection's focal length in ENGINE pixels — the
 *  GTE H (ReadGeomScreen(); SCREEN_GEOM_DIST = gsScreenHeight = 224 at the
 *  game fov 53.1301, decomp screen/data.h:49) — consumed by the billboard
 *  sprite rebuild below (Gfx_BillboardDraw's 1/OTZ half-sizes). The caller
 *  derives it from the SAME perspective matrix every vertex projects
 *  through (render_frame), so a --cam fov override scales the leaves with
 *  the rest of the world.                                                   */
static void transform_item2(const Renderer *R, const DrawItem *it,
                            const mat4 *view, const mat4 *viewProj, RVert *out,
                            float *depthAvgOut, float geomScreenH,
                            const ShGteView *G) {
    const Scene *sc = R->sc;
    const float *V = sc->verts;
    mat4 mv = mat4_mul(view, &it->model);
    /* W97 trace: the HERO chara item's transform inputs/outputs */
    static int heroTraceDone = 0;
    if (getenv("FOGPOC_CHARA_TRACE") && !heroTraceDone &&
        strstr(it->name, "HERO")) {
        heroTraceDone = 1;
        fprintf(stderr, "[hero-xf] item '%s' vbase %d vcount %d model T "
                "(%.3f %.3f %.3f)\n", it->name, it->vbase, it->vcount,
                it->model.m[12], it->model.m[13], it->model.m[14]);
        /* the view matrix's camera eye (eye = -R^T * t of the view) */
        {
            const float *v = mv.m;
            float ex = -(v[0]*v[12] + v[1]*v[13] + v[2]*v[14]);
            float ey = -(v[4]*v[12] + v[5]*v[13] + v[6]*v[14]);
            float ez = -(v[8]*v[12] + v[9]*v[13] + v[10]*v[14]);
            fprintf(stderr, "[hero-xf]   camera eye (GLB) (%.3f %.3f %.3f)"
                    " view row0 (%.3f %.3f %.3f)\n", ex, ey, ez,
                    v[0], v[4], v[8]);
        }
        for (int k = 0; k < 3 && k < it->vcount; k++) {
            const float *sv = V + (size_t)(it->vbase + k) * 8;
            fprintf(stderr, "[hero-xf]   raw v%d (%.3f %.3f %.3f)\n", k,
                    sv[0], sv[1], sv[2]);
            const float *mvv = mv.m;
            float vx = mvv[0]*sv[0]+mvv[4]*sv[1]+mvv[8]*sv[2]+mvv[12];
            float vy = mvv[1]*sv[0]+mvv[5]*sv[1]+mvv[9]*sv[2]+mvv[13];
            float vz = mvv[2]*sv[0]+mvv[6]*sv[1]+mvv[10]*sv[2]+mvv[14];
            fprintf(stderr, "[hero-xf]   view v%d (%.3f %.3f %.3f)\n", k,
                    vx, vy, vz);
        }
    }
    /* W80-c: with G (R->opts.ps1 — the DEFAULT) the fixed-point GTE
     * transform is the raster path; the float mvp/NDC block is computed
     * only when it can still be read — the --modern opt-out (G == NULL) or
     * the FOGPOC_GTECMP harness (both paths per vertex). mvp was the float
     * path's ONLY consumer of viewProj. */
    const int wantFloat = !G || gteCmpOn();
    /* mvp = the float clip matrix (the legacy path's ONLY consumer of
     * viewProj); zeroed when neither reader can touch it (the GTE branch
     * without the harness) — the compound-literal init keeps mvp fully
     * defined for -Wmaybe-uninitialized. */
    mat4 mvp = wantFloat ? mat4_mul(viewProj, &it->model) : (mat4){0};
    int n = it->vcount;
    double dsum = 0;
    const ShEnv *env = R->env;
    /* W148: THE timer_C6 FADE — the item's owning ANM instance's
     * SubCharacter fade factor (chara.h:160), set per tick by the
     * ending drivers' ramp rows. WorldGfx_CharaDraw's `timer` law
     * (draw.c:1250-1292): CLAMP(0, 1); while timer != 0 the chara's
     * draw lighting dims to (1 - timer) * the tint input (the world
     * tint restores after the draw) — LAST5 fn1 case 6's NPC4
     * 0.25/s ramp to 1.0 = THE GOD'S BIRTH FADE-TO-BLACK
     * (map7_s03_3.c:7147-7150). Non-chara items pay one branch. */
    const int32_t c6fade = sh1_anm_timer_c6_active()
                           ? sh1_anm_item_timer_c6(it->vbase) : 0;
    /* W191: the engine's timer_C6 law is INPUT-scaling — WorldGfx_
     * CharaDraw (draw.c:1271-1279) swaps the SCALED tint in as the
     * whole chara draw's lighting input while timer != 0:
     *   worldTintColor.c = Q12_MULT_PRECISE(Q12(1.0f) - timer, tint.c)
     *   (fixed_point.h:196-197 ((s64)a*b)>>12; the engine passes it
     *   << 5 into WorldEnvRender_WorldLightingParamSet which stores
     *   it back >> 5 — bodyprog_80055028.c:178, the roundtrip is
     *   value-neutral) — and the enum-0 pre-pass product re-runs on
     *   the scaled tint (Gfx_MeshDraw field_8 = dpcs(scaledTint,
     *   4096 - wLI) = sat8(scaledTint*wLI/4096),
     *   bodyprog_80056D8C.c:681-686). The 8-bit saturation lives at
     *   the END of the GTE chains (dpcl/dpcs -> TruncateRGB), so a
     *   saturated bright vertex HOLDS 255 until the scaled input
     *   itself leaves the band — scaling the chain OUTPUT instead
     *   (the pre-W191 form) dimmed saturated verts linearly from
     *   t=0. The world tint restores after the draw (draw.c:1284-
     *   1291) — the scaled values live in these item-locals, the
     *   world state is never touched. The fog veil (fog.color) is
     *   NOT part of the engine's swap — it stays the world's own. */
    int tintS[3], tintEffS[3];
    if (env) {
        tintS[0] = env->worldTintColor[0];
        tintS[1] = env->worldTintColor[1];
        tintS[2] = env->worldTintColor[2];
        tintEffS[0] = R->fog->tintEff[0];
        tintEffS[1] = R->fog->tintEff[1];
        tintEffS[2] = R->fog->tintEff[2];
        if (c6fade != 0) {
            int32_t c6 = c6fade > 4096 ? 4096
                       : (c6fade < 0 ? 0 : c6fade);
            int32_t f = 4096 - c6;   /* Q12(1.0f) - timer */
            for (int c = 0; c < 3; c++) {
                tintS[c] = (int)(((int64_t)f *
                                  (int64_t)env->worldTintColor[c]) >> 12);
                int v = (int)(((int64_t)tintS[c] *
                               (int64_t)env->field_20) / 4096);
                tintEffS[c] = v < 0 ? 0 : (v > 0xFF ? 0xFF : v);
            }
        }
    } else {
        /* no env: the enum-1/2 sites never run (lightMode 0) and the
         * C6 carriers are anm chara items — a boot without env has
         * none; the flat tintEff defaults stay the world's own */
        tintS[0] = tintS[1] = tintS[2] = 0;
        tintEffS[0] = R->fog->tintEff[0];
        tintEffS[1] = R->fog->tintEff[1];
        tintEffS[2] = R->fog->tintEff[2];
    }
    /* v7 FIX (engine-exact): Gfx_MeshDraw dispatches the light pipeline on
     * g_WorldEnvWork.field_0 ALONE (bodyprog_80056D8C.c:681/696/1001/1185/
     * 1324 — the enum-0 DPCS pre-pass and the enum-1/2 light paths have NO
     * renderer-fog-flag gate; :692 is SetBackColor(0,0,0) — the FC=black
     * law). v4-v6 additionally gated this on the renderer's debug fog
     * flag, which diverged from the engine (--nofog / camdat fogon=false
     * suppressed the flashlight). The debug flag now only affects the fog
     * ramp/veil/clear (fogOn below), never the light mode. W206 completes
     * the same law for the MASK-cluster color PATH: the isBillboard gate
     * below no longer tests R->fogEnabled either (the cluster billboard
     * colors are computed for every fog state, like the engine's). */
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
     * cluster layout (48 verts = canopy, 20 = bush; quads in the
     * g_BillboardInfos table order (billboard.c:15-42; the legacy
     * D_800AE204 address-name, the pre-rename vintage), corners
     * [top,right,left,bottom]).                       */
    uint8_t bbColors[4][3];
    uint8_t bbVeil[16][3];               /* per-quad flat fog veil color  */
    /* the converter's leaf cluster layout (48 verts = canopy, 20 = bush) on
     * a MASK material = an engine Gfx_BillboardDraw cluster — the ONE
     * discriminator for both halves of that draw: the per-cluster colors
     * (below, fog path) and the screen-aligned sprite geometry (the
     * post-pass after the vertex loop; independent of the fog flag).     */
    /* V45 (C1-F1): the matIdx sentinel guard — the one unguarded
     * sc->mat[it->matIdx] consumer in the codebase. DrawItem.matIdx
     * carries the documented -1 "no material" sentinel for hand-edited/
     * malformed GLBs (sh1_sh1x_ot.c:816-825 — the E-03-4 note; the -1 default originates at :133-136), and
     * render_frame calls transform_item2 for every item with no material
     * filter, so matIdx == -1 reached the bare sc->mat[-1].alphaMode
     * read (UB before the array; a hostile matIdx >= matCount reads past
     * the end the same way). Every other consumer guards the sentinel
     * (sh1_snow.c:187/:287/:333, sh1_water.c:3512) — this matches the
     * established convention. Practical impact: the malformed-input
     * class only (first-party GLBs always emit "material"; a mis-detected
     * cluster emits no quads anyway — the quad pass's material lookup
     * fails); no first-frame visual change. */
    const int bbCluster = it->matIdx >= 0 && it->matIdx < sc->matCount &&
                          sc->mat[it->matIdx].alphaMode == 1 &&
                          (it->vcount == 48 || it->vcount == 20);
    int isBillboard = 0;
    /* W206: the cluster gate is env+layout ALONE. The engine computes the
     * billboard colors for EVERY fog state — billboard.c:141-152: fogAlpha
     * is Q12(1.0f) when isFogEnabled is clear and the color law runs on
     * (only the *fogAlpha multiply* is skipped); the VEIL alone is
     * fog-gated (billboard.c:303). The old R->fogEnabled term here dropped
     * every fog-off boot (--nofog, a camdat with nighton=false,
     * --worldstage — sh1_main.c:7118) onto the func_80057658 mesh light,
     * re-introducing the light<8 cliff flicker this path exists to
     * replace, while the w77 diamond rebuild below (bbCluster-gated, NOT
     * fog-gated) kept billboard geometry — colors and geometry diverged.
     * The fog-off COLOR law rides fogOn (fogAlpha = 1) into
     * sh_billboard_colors; the veil stays fogOn-gated below. */
    if (env && bbCluster) {
        isBillboard = 1;
        /* the cluster ANCHOR, reconstructed (W206 precision: the engine's
         * ring offsets are the Q12_MULT(offsetDistance, Math_Sin/Cos(
         * offsetAngle)) INTEGER lattice, billboard.c:81-84 — the float
         * form below (102.0f*sin) differs by <= ~1 Q8 per axis; the
         * anchor steers only the light-color evaluation point, visual
         * impact nil): quad 0's bottom vertex
         * (= anchor + slot-0 ring offset; the converter loops the
         * g_BillboardInfos table in order, SCALE = 1/256, glTF axes:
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
        /* Gfx_BillboardDraw (billboard.c:174-180): the light anchor is
         * Q12_TO_Q8(posY) + g_BillboardWorks[2].offsetY. The bush work's
         * offsetY is q7_8 0xFF67 = -153 in the engine's y-down frame;
         * this anchorQ8 is glTF y-up (the converter's (x,-y,-z) map), so
         * the offset is +153. The canopy works carry offsetY 0. The veil
         * and the geometry keep the raw ring position (the engine uses
         * worldMat only for WorldEnvRender_LightTransform). */
        if (it->vcount == 20) anchorQ8[1] += 153;
        /* the anchor's forward view depth (worldToScreenMat.t[2]) */
        float dvz = view->m[2]*wx2 + view->m[6]*wy2 + view->m[10]*wz2
                  + view->m[14];
        sh_billboard_colors(env, anchorQ8, view, fogOn, -dvz, bbColors);
        /* the per-QUAD fog veil (Gfx_BillboardDraw:291-323, fog ON): the
         * semi-trans G4 color = DPCS(fog.color, 4096-min(ramp*16+int,4096))
         * computed at the QUAD's ring-position depth — the bottom vertex
         * (= curPtr->position, the RotTransPers input)                      */
        memset(bbVeil, 0, sizeof(bbVeil));
        /* W154: the engine's billboard veil gate is isFogEnabled ALONE
         * (billboard.c:303) — the fog-COLOR-nonzero test exists only in
         * the mesh twin (Gfx_MeshDraw, bodyprog_80056D8C.c:698, the
         * field_C = fog.color & 0xFFFFFF test, mirrored below at the mesh
         * site). Output-neutral in this rasterizer's additive veil model
         * (a zero fog color gives ocol = 0 -> orr = 0 either way), but
         * the CONTROL FLOW is now engine-verbatim, and a future veil
         * model change no longer inherits a gate the billboard path
         * never had.                                                        */
        if (fogOn) {
            int nq = it->vcount >> 2;
            if (nq > 16) nq = 16;
            for (int q = 0; q < nq; q++) {
                const float *bq = V + (size_t)(it->vbase + q * 4 + 3) * 8;
                float qx = M->m[0]*bq[0] + M->m[4]*bq[1] + M->m[8]*bq[2]  + M->m[12];
                float qy = M->m[1]*bq[0] + M->m[5]*bq[1] + M->m[9]*bq[2]  + M->m[13];
                float qz = M->m[2]*bq[0] + M->m[6]*bq[1] + M->m[10]*bq[2] + M->m[14];
                float qd = -(view->m[2]*qx + view->m[6]*qy + view->m[10]*qz
                             + view->m[14]);
                int zq8 = sh_f2i_sat(floorf(qd * 256.0f)) & ~3;   /* V44 D-3: SZ truncates; w64-s2: the defined saturated conversion (a hostile far MASK quad corner overflowed the raw cast — UBSAN, reproduced). W122: the veil rides the OTZ — RotTransPers returns OTZ (SZ3>>2, gte_stszotz sra $12,$12,2), billboard.c:312 feeds it back <<6 and func_80055A50 >>4's it: net input = OTZ<<2 = SZ3 & ~3 (the same law the diamond block below carries at its own zq8) */
                int ramp = engine_fog_vertex(R->fog, zq8);
                int fq12 = ramp * 16 + R->fog->fogIntensity;
                if (fq12 > 4096) fq12 = 4096;
                for (int c = 0; c < 3; c++)
                    bbVeil[q][c] = (uint8_t)((R->fog->fogColor[c] * fq12) >> 12);
            }
        }
    }

    const mat4 *M = &it->model;
    /* W80-a — the composed fixed-point model->view matrix (the verbatim
     * engine compose above): the item rotation conjugated to engine axes
     * (S = diag(1,-1,-1): M_eng = S*M_gl*S — the same flip sh1x_anim_apply
     * bakes) and stored on the console's s16 Q12 grid; the translation on
     * the Q8 world grid (engine axes: (tx, -ty, -tz)). Both round-trip the
     * authored IPD/driver values exactly (see gte_compose_view).
     * W80-a1 — THE TWO EMISSION FORMS (ipd2gltf.py) and the s16 FEED:
     *   (a) POSED nodes (posedInst >= 0, ipd2gltf.py:7240-7295): LOCAL
     *       verts (the fake instance's translation cancels the map
     *       offset, so the bake R*lp + t + m emits lp + 0) + the pose
     *       node translation — the console's own form: compose RT =
     *       R_ws*Rm (s16 verbatim) + tin = t - cam, feed the raw LOCAL
     *       vert (as before);
     *   (b) BAKED instances (posedInst < 0, ipd2gltf.py:5688-5693 +
     *       :7117-7119 identity nodes): WORLD verts (R*lp + t + the MAP
     *       OFFSET baked in) — the shipped rooms' world verts reach
     *       hundreds of meters from the origin (THRF9FD spans x
     *       -274..1 m around its camdat camera (-256.3, 1.2, 110.9)),
     *       far past the s16 Q8 vertex register (+-128 m), and casting
     *       them directly WRAPS every component 256 m (verified with the
     *       FOGPOC_GTECMP harness this wave: the anchor disabled,
     *       THRF9FD t=4 degenerates to cmp=0 / far=23623 of 23709 —
     *       every baked item wrap-corrupted or a4-far'd). The console
     *       never sees absolute world verts: its rtpt feed is the LOCAL
     *       s16 vert and the world position rides the s32 coord t
     *       (map.c:1414-1417 modelCoord.workm.t += chunkEdge;
     *       vw_calc.c:412-423 worldMat.t -= cam; the s16 keep bites only
     *       the IR tin at gte_ldlvl).
     *       The port therefore SPLITs at a per-item Q8-grid anchor A
     *       (the item's model-rotation-transformed vert centroid): feed
     *       = (int16)(Rm*v - A) and tin = A + t - cam, which reproduces
     *       the float path's M*v + t - cam (and the console's MAC shape
     *       for the identity-model statics, A cancels exactly) for ANY
     *       Q8-grid A — the anchor shifts the vertex and the translation
     *       by the same integer, so only the s16 RANGE uses it. W81-a2
     *       (exactness): the cancellation is exact only when R_i*A is a
     *       multiple of 4096 (true for the 2^14-Q8 grid anchors of
     *       gte_rtps_world, NOT for this centroid anchor): MAC_i =
     *       ((R_i*(A+t-cam))>>12<<12) + R_i*(v-A) differs from the
     *       console's ((R_i*(t-cam))>>12<<12) + R_i*v by (R_i*A mod
     *       4096) — a bounded +-1 Q8 (4 mm) per axis, sub-pixel at draw
     *       depth (<= 0.9/z px at H=224), the same class as the
     *       documented baked-vert <= 0.5 Q8 residual. (A 2^14 snap of the
     *       centroid anchor would make it exact but can push tinW past
     *       the a4 s16 window for far items.) The
     *       rotation is float-folded into the feed (the s16 matrix
     *       compose gets identity): the baked verts already carry the
     *       authored static rotation in float, and the bind-replaced
     *       model of a baked-duplicate item (the audit-M-4 phantom class,
     *       sh1x_anims_bind:1660-1730) matches the float mvp path
     *       exactly this way. tin = A + t - cam stays inside the console's
     *       own s16 ldvl window (the W80-a4 test below — the console's
     *       subchunk + frustum window never feeds the GTE a wrap). */
    ShGteMat gm;
    int gteLocalVerts = 0;            /* (a) posed: LOCAL verts           */
    int gteFarItem = 0;               /* W80-a2: the item-level far cull  */
    float gteAnchorM[3] = {0, 0, 0};  /* (b) baked: the anchor (glTF m)   */
    int tinW[3] = {0, 0, 0};          /* W80-a4: the item's tin (Q8, eng) */
    if (G) {
        /* W80-a2 — THE ITEM-LEVEL FAR PRE-CULL. The console never feeds a
         * far item to the GTE: WorldMap_Draw's subchunk window (map.c:
         * 1348-1446 — the 5x5-subchunk cell around the camera, :1373-1379)
         * + the buffer AABB frustum check (WorldMap_SubchunkVisibleCheck,
         * map.c:1396/:1450+) keep every drawn item near the camera, so the
         * s16 tin keep at gte_ldlvl NEVER wraps on the console. The PoC has no
         * subchunk window — without this pre-cull, an item > 128 m from
         * the camera WRAPS tin 256 m and the GTE draws a PHANTOM at
         * wrapped-close depth (the wrapped tin/feed class — the anchor-off
         * experiment in the W80-a banner: every baked item's tin wraps and
         * the frame degenerates to far=23623/23709). The
         * PoC's own far cull (the SAME field_1C expression
         * render_frame uses, sh1_water.c:3066-3069) drops every quad
         * whose max-vertex SZ exceeds it, so the item is invisible in the
         * float path too — the pre-cull just marks the whole item far
         * BEFORE the wrap poisons sz3, reproducing the console's own
         * never-far-into-the-GTE contract. EXACT (not conservative): a quad
         * draws iff its own max-vertex SZ lands in (0, farCull] (the
         * render_frame per-quad cull), and the max is itself a vertex — so
         * ONE vert with SZ in (0, farCull] anywhere is exactly the
         * necessary condition, no such vert means no quad can draw. The
         * test mirrors the float path's own z semantics bit-exactly: cw =
         * -vz here (so cw <= 1e-6 <=> -vz <= 1e-6 -> z = 0, never near) and
         * the quad cull reads floorf(z*256) (so near iff 1 <= -vz*256 <
         * farCullQ8+1 — the boundaries flip no quads either side). W206
         * scope note: bit-exact for the FLOAT path; the DEFAULT GTE
         * path's per-quad depth is o->z = sz3/256 (below) — the GTE's own
         * Q8-quantized SZ, which differs from floor(-vz*256) by the
         * fixed-point quantization (<= ~6 Q8 at the 60.875 m far cull),
         * so a vertex inside that thin band past farCull can flip the
         * ITEM-level far verdict where the per-quad cull would keep a
         * quad (and the 1-Q8 near boundary likewise) — the same wording
         * in WORKLOG W130 inherits this scoping.        */
        {
            int farCullQ8 = 0x79C << 3;      /* Gfx_MeshDraw field_1C  */
            if (R->fogEnabled && R->fog->isFogEnabled &&
                R->fog->farQ8 < farCullQ8)
                farCullQ8 = R->fog->farQ8;
            int hasNear = 0;
            for (int i = 0; i < n && !hasNear; i++) {
                const float *sv = V + (size_t)(it->vbase + i) * 8;
                /* the float path's own depth: o->z = -vz of mv = view*model
                 * (the cw > 1e-6 branch; this PoC's projection has cw = -vz
                 * exactly, so the behind branch is -vz <= 1e-6 -> z = 0)   */
                float vz = mv.m[2]*sv[0] + mv.m[6]*sv[1] + mv.m[10]*sv[2]
                           + mv.m[14];
                float zq = -vz * 256.0f;
                if (-vz > 1e-6f && zq >= 1.0f &&
                    zq < (float)farCullQ8 + 1.0f)
                    hasNear = 1;
            }
            gteFarItem = !hasNear;
        }
        int16_t RmQ12[3][3];
        int tmQ8[3];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) {
                float v = M->m[c * 4 + r];
                if ((r == 1 || r == 2) != (c == 1 || c == 2)) v = -v;
                RmQ12[r][c] = (int16_t)llrintf(v * 4096.0f);
            }
        /* the Q8 translation — FLOOR, not llrintf: the authored node t is
         * the engine's own Q12 pose /4096 (the posed emission,
         * ipd2gltf.py:7293-7295 "engine meters"), so floorf(t*256) ==
         * Q12>>4 == the engine's Q12_TO_Q8 conversion EXACTLY (vw_main.c:
         * 59-61; a llrintf would sit 1 Q8 high for Q12 % 16 >= 8)         */
        /* (W81-a8 companion: the tinQ8/tinW adds/subs below are spelled
         * unsigned — the MIPS wrap — so the saturated INT_MAX/INT_MIN hostile
         * values stay defined through the compose; bit-identical in range.) */
        tmQ8[0] = sh_f2i_sat(floorf(M->m[12] * 256.0f));
        tmQ8[1] = sh_f2i_sat(floorf(-M->m[13] * 256.0f));
        tmQ8[2] = sh_f2i_sat(floorf(-M->m[14] * 256.0f));
        if (it->posedInst >= 0) {
            /* (a) the posed emission: LOCAL verts + the pose node t */
            gteLocalVerts = 1;
            for (int c = 0; c < 3; c++)
                tinW[c] = (int)((unsigned)tmQ8[c] - (unsigned)G->camQ8[c]);
            gte_compose_view(&gm, G, RmQ12, tmQ8);
        } else {
            /* (b) the baked emission: WORLD verts — the anchor A = the
             * item's model-rotation-transformed vert centroid, rounded
             * onto the Q8 grid (any Q8-grid point works — see above);
             * compose with IDENTITY (the rotation is float-folded into
             * the feed below) and tin = A + t */
            int anchorQ8[3];
            /* W167b — THE INSTANCE ANCHOR. The console feeds the GTE ONE
             * composed matrix per MODEL INSTANCE (map.c:1408-1420 /
             * vw_calc.c:277-280), so every mesh buffer / material group of
             * an instance must decompose a shared vertex IDENTICALLY — the
             * per-instance Q8 centroid anchor resolved at load
             * (sh1_sh1x_ot.c, "ONE GTE FEED ANCHOR PER MODEL INSTANCE")
             * does exactly that. The legacy per-item centroid below stays
             * for untagged items (legacy GLBs, merged neighbours, posed
             * nodes). */
            if (it->hasInstAnchor) {
                for (int c = 0; c < 3; c++) gteAnchorM[c] = it->instAnchor[c];
            } else if (n > 0) {
                float mn[3] = {1e30f, 1e30f, 1e30f};
                float mx[3] = {-1e30f, -1e30f, -1e30f};
                for (int i = 0; i < n; i++) {
                    const float *sv = V + (size_t)(it->vbase + i) * 8;
                    float p[3];
                    p[0] = M->m[0]*sv[0] + M->m[4]*sv[1] + M->m[8]*sv[2];
                    p[1] = M->m[1]*sv[0] + M->m[5]*sv[1] + M->m[9]*sv[2];
                    p[2] = M->m[2]*sv[0] + M->m[6]*sv[1] + M->m[10]*sv[2];
                    for (int c = 0; c < 3; c++) {
                        if (p[c] < mn[c]) mn[c] = p[c];
                        if (p[c] > mx[c]) mx[c] = p[c];
                    }
                }
                for (int c = 0; c < 3; c++)
                    gteAnchorM[c] =
                        floorf((mn[c] + mx[c]) * 0.5f * 256.0f) * (1.0f / 256.0f);
            }
            /* W81-a8: the raw (int)llrintf is the unspecified/UB
             * out-of-range float->int family on hostile far verts — the
             * same w64-s2 saturated idiom the billboard anchor above
             * (:604-606) already uses; floorf(x+0.5) == llrintf(x) for
             * every in-range value (gteAnchorM*256 is exactly integral).
             * W81-w2c: the axis negation rides INSIDE the float (the
             * engine-axis value is -y*256 — the same form as tmQ8 below)
             * — negating the SATURATED result was -INT_MIN (signed
             * overflow, UBSAN-reproduced on a hostile far-negative-Y
             * scale GLB); floorf(-x*256+0.5) == -llrintf(x*256) for
             * every in-range integral x, and saturates defined.        */
            anchorQ8[0] = sh_f2i_sat(floorf(gteAnchorM[0] * 256.0f + 0.5f));
            anchorQ8[1] = sh_f2i_sat(floorf(-gteAnchorM[1] * 256.0f + 0.5f));
            anchorQ8[2] = sh_f2i_sat(floorf(-gteAnchorM[2] * 256.0f + 0.5f));
            static const int16_t kIdentQ12[3][3] = {
                {4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}};
            int tinQ8[3];
            for (int c = 0; c < 3; c++)
                tinQ8[c] = (int)((unsigned)anchorQ8[c] + (unsigned)tmQ8[c]);
            for (int c = 0; c < 3; c++)
                tinW[c] = (int)((unsigned)tinQ8[c] - (unsigned)G->camQ8[c]);
            gte_compose_view(&gm, G, kIdentQ12, tinQ8);
        }
        /* W80-a4 — THE s16 TIN WINDOW (the console's never-wraps contract,
         * the lateral half of the a2 pre-cull). The item's tin — the ONE
         * translation value the GTE path feeds the ldvl s16 keep — must
         * sit inside the s16 IR window (-32768..32767 Q8 = +-128 m) or
         * the keep wraps it 256 m and the GTE draws a PHANTOM at the
         * mirrored position (a laterally-wrapped tin keeps a plausibly-
         * correct sz3 from its in-range component — the depth-only a2
         * test cannot see it). The console never feeds such an item: the
         * subchunk window (map.c:1373-1379, the 5x5 subchunk cell around
         * the camera) + the buffer AABB frustum check
         * (WorldMap_SubchunkVisibleCheck -> Vw_AabbVisibleInFrustumCheck,
         * map.c:1396/:1450+) keep every drawn item's coord t near the
         * camera (buffers are chunk-local; the frustum check bounds the
         * extent), so the ldvl keep NEVER wraps on the console. The PoC
         * (absolute-world GLBs) marks the out-of-window item far — the
         * SAME a2 sentinel: the float path's own screen coords for it
         * are far offscreen (the raster bbox-clips everything), so both
         * the console and the float path draw nothing there. MEASURED:
         * the guard fires on NO item of the t=4 test set (THRF9FD camdat
         * track / DR01FE --fixcam 1 / HP00FF --fixcam 0 — a pure safety
         * net this wave, kept for the legacy no-SH1X GLB class). */
        if (!gteFarItem) {
            for (int c = 0; c < 3; c++)
                if (tinW[c] < -32768 || tinW[c] > 32767) {
                    gteFarItem = 1;
                    break;
                }
        }
    }
    for (int i = 0; i < n; i++) {
        const float *src = V + (size_t)(it->vbase + i) * 8;
        float x = src[0], y = src[1], z = src[2];
        RVert *o = &out[i];
        if (G && gteFarItem) {
            /* W80-a2 — the pre-culled far item (see the pre-cull note
             * above): every quad's max-vertex SZ exceeds the far cull in
             * BOTH paths (the float path's own z fails the same test), so
             * the whole item is marked far — the depth sentinel makes the
             * per-quad cull drop it (sh_f2i_sat clamps it past farCull,
             * exactly like a far-out float vert), the quads never raster,
             * and the center sx/sy are never read.                        */
            o->sx = GTE_SCREEN_CX * R->enginePixScale;
            o->sy = GTE_SCREEN_CY * R->enginePixScaleY;
            o->z = 1e9f;
            if (gteCmpOn()) {
                g_gteCmpN++;
                g_gteCmpFar++;   /* excluded: nothing of this item draws */
            }
        } else if (G) {
            /* W80-a — the GTE fixed-point vertex transform (the default
             * raster path). The feed vertex (W80-a1): a POSED item feeds
             * the raw LOCAL vert; a BAKED item feeds the model-rotation-
             * transformed WORLD vert minus the item anchor (see the a1
             * note above) — both conjugated to ENGINE axes (S =
             * diag(1,-1,-1): v_eng = (x, -y, -z) of the glTF feed, the
             * ripper's emission flip, ipd2gltf.py:286) and quantized onto
             * the console's own s16 Q8 vertex grid; the matrix is the
             * composed console matrix; the result is the SXY2 FIFO int
             * pair + the Q8 SZ3 depth, mapped to the engine's own absolute
             * pixel space (the screen center (160,112) enters here, exactly
             * where the float path puts it — the GTE's OFX/OFY are 0 on
             * the world path).
             * o->z carries the Q8 SZ3 exactly, so every downstream consumer
             * (fogRamp index, the OT bucket, the far cull — all
             * `floorf(z*256)`) reads the console's own depth integers. */
            int32_t sx2, sy2, sz3;
            float fx = x, fy = y, fz = z;
            if (!gteLocalVerts) {
                /* the baked emission: fold the item's model rotation into
                 * the feed (float, as the baked verts already carry the
                 * authored static rotation), then split at the anchor */
                fx = M->m[0]*x + M->m[4]*y + M->m[8]*z;
                fy = M->m[1]*x + M->m[5]*y + M->m[9]*z;
                fz = M->m[2]*x + M->m[6]*y + M->m[10]*z;
                fx -= gteAnchorM[0];
                fy -= gteAnchorM[1];
                fz -= gteAnchorM[2];
            }
            gte_rtps_vertex(&sx2, &sy2, &sz3, &gm,
                            (int16_t)llrintf(fx * 256.0f),
                            (int16_t)llrintf(-fy * 256.0f),
                            (int16_t)llrintf(-fz * 256.0f), G->h);
            o->sx = (GTE_SCREEN_CX + (float)sx2) * R->enginePixScale;
            o->sy = (GTE_SCREEN_CY + (float)sy2) * R->enginePixScaleY;
            o->z = (float)sz3 * (1.0f / 256.0f);
            /* W167b DIAG (env-gated, no logic change): the exact GTE feed and
             * SXY2/SZ3 for an item selected by name substring, so two items
             * that share a world vertex can be compared bit for bit. */
            {
                static int s_vfOn = -1;
                static const char *s_vfName;
                if (s_vfOn < 0) {
                    s_vfName = getenv("FOGPOC_VFEED");
                    s_vfOn = s_vfName ? 1 : 0;
                }
                if (s_vfOn && strstr(it->name, s_vfName)) {
                    fprintf(stderr,
                            "[VF] item='%s' mat=%d v%d world=(%.8f,%.8f,%.8f) "
                            "anchor=(%.8f,%.8f,%.8f) feed=(%d,%d,%d) "
                            "tinW=(%d,%d,%d) sx2=%d sy2=%d sz3=%d "
                            "tr=(%d,%d,%d) rt0=(%d,%d,%d)\n",
                            it->name, it->matIdx, i, x, y, z,
                            gteAnchorM[0], gteAnchorM[1], gteAnchorM[2],
                            (int)(int16_t)llrintf(fx * 256.0f),
                            (int)(int16_t)llrintf(-fy * 256.0f),
                            (int)(int16_t)llrintf(-fz * 256.0f),
                            tinW[0], tinW[1], tinW[2],
                            (int)sx2, (int)sy2, (int)sz3,
                            gm.tr[0], gm.tr[1], gm.tr[2],
                            gm.rt[0][0], gm.rt[0][1], gm.rt[0][2]);
                }
            }
            /* W116-DIAG: per-vertex GTE-vs-float trace for one named item
             * (the W115-B BLISA zero-pixel diagnosis). Env-gated, OFF by
             * default; prints the raw world vert, the anchor, the composed
             * fixed-point matrix, the GTE SXY2/SZ3 and the float screen. */
            if (g_blisaTrace && strstr(it->name, "BLISA")) {
                const float *v0 = mv.m;
                float ex = -(v0[0]*v0[12] + v0[1]*v0[13] + v0[2]*v0[14]);
                float ey = -(v0[4]*v0[12] + v0[5]*v0[13] + v0[6]*v0[14]);
                float ez = -(v0[8]*v0[12] + v0[9]*v0[13] + v0[10]*v0[14]);
                float fcx = viewProj->m[0]*x + viewProj->m[4]*y + viewProj->m[8]*z  + viewProj->m[12];
                float fcy = viewProj->m[1]*x + viewProj->m[5]*y + viewProj->m[9]*z  + viewProj->m[13];
                float fcw = viewProj->m[3]*x + viewProj->m[7]*y + viewProj->m[11]*z + viewProj->m[15];
                float fsx = -1e9f, fsy = -1e9f;
                if (fcw > 1e-6f) {
                    float ndcX = fcx / fcw, ndcY = fcy / fcw;
                    fsx = (ndcX + 1.0f) * 0.5f * (float)R->fb_w;
                    fsy = (1.0f - (ndcY + 1.0f) * 0.5f) * (float)R->fb_h;
                }
                fprintf(stderr,
                        "[BLISA-T] item='%s' v%d w=(%.3f,%.3f,%.3f) "
                        "anchor=(%.3f,%.3f,%.3f) eye=(%.3f,%.3f,%.3f) "
                        "camQ8=(%d,%d,%d) h=%d gm.tr=(%d,%d,%d) "
                        "gm.rt0=(%d,%d,%d) sx2=%d sy2=%d sz3=%d "
                        "fsx=%.1f fsy=%.1f\n",
                        it->name, i, x, y, z,
                        gteAnchorM[0], gteAnchorM[1], gteAnchorM[2],
                        ex, ey, ez,
                        G->camQ8[0], G->camQ8[1], G->camQ8[2], G->h,
                        gm.tr[0], gm.tr[1], gm.tr[2],
                        gm.rt[0][0], gm.rt[0][1], gm.rt[0][2],
                        (int)sx2, (int)sy2, (int)sz3, fsx, fsy);
            }
            /* FOGPOC_GTECMP — the numeric harness: the same vertex through
             * the legacy float path, deltas in native GTE px. The stats
             * exclude the BY-DESIGN divergent sets: behind-camera (float
             * cw<=0, the GTE's SZ3=0 stretch), the UNR warp region
             * (sz3*2 <= H) and the PushSXY-saturated edges. */
            if (gteCmpOn()) {
                float cx = mvp.m[0]*x + mvp.m[4]*y + mvp.m[8]*z  + mvp.m[12];
                float cy = mvp.m[1]*x + mvp.m[5]*y + mvp.m[9]*z  + mvp.m[13];
                float cw = mvp.m[3]*x + mvp.m[7]*y + mvp.m[11]*z + mvp.m[15];
                g_gteCmpN++;
                if (cw > 1e-6f) {
                    if ((uint32_t)sz3 >= 512u &&
                        (uint32_t)sz3 * 2u > (uint32_t)G->h &&
                        sx2 > -1024 && sx2 < 1023 && sy2 > -1024 && sy2 < 1023) {
                        g_gteCmpCmp++;
                        float ndcX = cx / cw, ndcY = cy / cw;
                        float fsx = (ndcX + 1.0f) * 0.5f * (float)R->fb_w;
                        float fsy = (1.0f - (ndcY + 1.0f) * 0.5f) * (float)R->fb_h;
                        double gx = 160.0 + (double)sx2, gy = 112.0 + (double)sy2;
                        g_gteCmpSumAbsCx += fabs(fsx / R->enginePixScale - gx);
                        g_gteCmpSumAbsCy += fabs(fsy / R->enginePixScaleY - gy);
                        int ex = (int)floorf(fsx / R->enginePixScale);
                        int ey = (int)floorf(fsy / R->enginePixScaleY);
                        int dx = ex - (int)gx, dy = ey - (int)gy;
                        if (dx == 0 && dy == 0) g_gteCmpEq++;
                        if (dx > g_gteCmpMaxDx) g_gteCmpMaxDx = dx;
                        if (dx < -g_gteCmpMaxDx) g_gteCmpMaxDx = -dx;
                        if (dy > g_gteCmpMaxDy) g_gteCmpMaxDy = dy;
                        if (dy < -g_gteCmpMaxDy) g_gteCmpMaxDy = -dy;
                        if (getenv("FOGPOC_GTECMPDBG") &&
                            (dx > 8 || dx < -8) && g_gteCmpN < 40000)
                            fprintf(stderr, "[GTECMPDBG] item '%s' v%d "
                                    "w=(%.2f,%.2f,%.2f) sz3=%d sx2=%d "
                                    "floatsx=%.1f dx=%d\n",
                                    it->name, i, x, y, z, sz3, sx2,
                                    fsx / R->enginePixScale, dx);
                    } else if ((uint32_t)sz3 * 2u <= (uint32_t)G->h) {
                        g_gteCmpWarp++;   /* the UNR small-z warp region */
                    } else if ((uint32_t)sz3 < 512u) {
                        g_gteCmpNear++;   /* the near Q8-wobble band (see
                                              the banner: the integer-SZ3
                                              divide, 2 m and closer) */
                    } else {
                        g_gteCmpBehind++; /* saturated edge coords */
                    }
                } else {
                    g_gteCmpBehind++;     /* float cw<=0 (the stretch set) */
                }
            }
        } else {
        /* view space */
        float vx = mv.m[0]*x + mv.m[4]*y + mv.m[8]*z  + mv.m[12];
        float vy = mv.m[1]*x + mv.m[5]*y + mv.m[9]*z  + mv.m[13];
        float vz = mv.m[2]*x + mv.m[6]*y + mv.m[10]*z + mv.m[14];
        /* clip */
        float cx = mvp.m[0]*x + mvp.m[4]*y + mvp.m[8]*z  + mvp.m[12];
        float cy = mvp.m[1]*x + mvp.m[5]*y + mvp.m[9]*z  + mvp.m[13];
        float cw = mvp.m[3]*x + mvp.m[7]*y + mvp.m[11]*z + mvp.m[15];
        if (cw <= 1e-6f) {
            /* w77 — THE PS1 NO-NEAR-CLIP STRETCH. The GTE RTPS has NO near
             * plane and never clips: a vertex at/behind the camera gets
             *   SZ3 = 0             (PushSZ clamps the negative MAC3>>12 to
             *                         0 — swanstation gte.cpp:382-399/659)
             *   UNR  = 0x1FFFF      (UNRDivide(H, 0): rhs*2 <= lhs saturates
             *                         the reciprocal — gte.cpp:416-420)
             *   Sx/Sy = (UNR*IR1/IR2 + OFX/OFY) >> 16  (gte.cpp:679-700)
             * so Sx = (0x1FFFF*IR1 + OFX)>>16 = ~2*IR1 + OFX (0x1FFFF is
             * ~2.0 in Q16) — INSIDE the PushSXY window [-1024,1023] around
             * the screen center (gte.cpp:353-380) for |IR1| below ~512
             * (the ~±2 m lateral band); ONLY outside that band does the
             * window saturate to its edges. (W206 precision: the old text
             * claimed the coordinate always "blows past" into saturation —
             * it does only for the out-band vertices; an in-band
             * behind-camera vertex lands MID-WINDOW at ~2x its lateral
             * offset. This float path approximates by pinning to the
             * window EDGE in the direction of the VIEW-SPACE x/y sign
             * (IR1/IR2; the z sign never enters Sx/Sy) — exact at the
             * edges, approximate inside the band; the DEFAULT GTE path
             * (sh1_gte_rtps) carries the exact 2*IR1 law. LEDGERED as a
             * documented --modern-path approximation.) Every polygon
             * touching an EDGE-pinned vertex STRETCHES out to that edge
             * instead of vanishing (the PS1 near-plane warp). The old sentinel (sx = sy = z = -1e9, "the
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
        }   /* end !G — the legacy float vertex path (--modern) */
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
                /* W154: the engine law again — the billboard veil rides
                 * isFogEnabled alone (billboard.c:303); the fogColNZ test
                 * is the MESH twin's own gate (bodyprog_80056D8C.c:698),
                 * kept at the mesh site below.                              */
                if (fogOn) {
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
                    /* fog ON: DPCL vcolor (fogColor 0 or not — same colors);
                     * W191: the (possibly C6-scaled) tint INPUT — draw.c:1271-1279 */
                    int lightIR = light << 5;
                    int fogIR0 = ramp << 4;
                    o->vcol[0] = gte_dpcl_fc0(tintS[0], lightIR, fogIR0);
                    o->vcol[1] = gte_dpcl_fc0(tintS[1], lightIR, fogIR0);
                    o->vcol[2] = gte_dpcl_fc0(tintS[2], lightIR, fogIR0);
                } else {
                    /* fog OFF (Gfx_MeshDraw fog-off path): dpcs(tint,
                     * 4096 - light<<5) = tint*light/128, NO fog factor;
                     * light < 8 -> BLACK (engine 0x3C000000) — the W191
                     * scaled tint INPUT here too                            */
                    if (light >= 8) {
                        o->vcol[0] = gte_dpcs_fc0(tintS[0], 4096 - (light << 5));
                        o->vcol[1] = gte_dpcs_fc0(tintS[1], 4096 - (light << 5));
                        o->vcol[2] = gte_dpcs_fc0(tintS[2], 4096 - (light << 5));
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
                /* enum-0 + fog ON: vcolor_c = tintEff_c * T (dpcs chain) —
                 * W191: tintEffS is the pre-pass re-run on the scaled tint
                 * (dpcs(scaledTint, 4096-wLI), bodyprog_80056D8C.c:681-686) */
                o->vcol[0] = (tintEffS[0] * Tq12) >> 12;
                o->vcol[1] = (tintEffS[1] * Tq12) >> 12;
                o->vcol[2] = (tintEffS[2] * Tq12) >> 12;
            } else {
                /* enum-0 + fog OFF (debug/--nofog-like): the engine's
                 * __block19CC path draws a FLAT tintEff-colored quad (the
                 * enum-0 DPCS pre-pass result copied into every prim color);
                 * v6's neutral 128 diverged — engine-exact flat tintEff,
                 * W191: the scaled-tint pre-pass result (tintEffS) */
                o->vcol[0] = tintEffS[0];
                o->vcol[1] = tintEffS[1];
                o->vcol[2] = tintEffS[2];
            }
            /* The additive fog veil (fogColor * f) — v11 FIX (THE broken
             * normal fog). Gfx_MeshDraw (bodyprog_80056D8C.c:1005-1189,
             * enum-0 + isFogEnabled) emits the veil for EVERY textured
             * prim, STP or not:
             *   NON-STP prims (lines 1171-1179): setSemiTrans(poly3, 1) —
             *     the TEXTURED GT4 itself is semi-transparent; addPrim order
             *     poly3-then-poly2 with OT head insertion (LIFO draw) draws
             *     the OPAQUE fog G4 (poly2, color = fogColor*f via dpcs
             *     DP=T) as the BASE layer and composites the textured quad
             *     on top (tpage ABR=1 additive):
             *       final = fogColor*f + (texel * tintEff*T) >> 7
             *   STP prims (lines 1153-1169, the bits1-flag branch):
             *     opaque textured GT4 + the semi-trans fog G4
             *     (setSemiTrans(poly2,1)) ON TOP — the SAME composite
             *     formula. The enum!=0 light paths (lines 694-883) use
             *     the identical dual-quad structure.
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
     * = |right - left| / 2 and field_8 = |top - bottom| / 2 in WORLD units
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
        /* W93-A evidence toggle (FOGPOC_BBOLD >= 2): ALSO keep the
         * converter's STATIC quad geometry (the pre-w77 look — the frozen
         * world-space diamond hung from the ring) so the full before/after
         * can be rendered. Default OFF = the engine's screen-space diamond
         * rebuild verbatim (billboard.c:294-301).                     */
        const char *bboldG = getenv("FOGPOC_BBOLD");
        if (!(bboldG && atoi(bboldG) >= 2)) {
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
             * item model's rotation — identity for the BILLBOARDS_* nodes).
             * field_6 is the DIAMETER half-width: the converter's right and
             * left corners sit at +-field_6 along the ring tangent at the
             * same height (ipd2gltf.py build_billboard_meshes), so
             * |right - left| / 2 is the table field_6 — NOT the 3-D
             * |right - bottom| diagonal, which folds in field_8 and draws
             * every leaf 14-41 % wider than the engine (billboard.c:294-301
             * uses field_6 for x±w and field_8 for y-h). */
            const float *lb = V + (size_t)(it->vbase + q * 4 + 3) * 8;
            const float *lr = V + (size_t)(it->vbase + q * 4 + 1) * 8;
            const float *ll = V + (size_t)(it->vbase + q * 4 + 2) * 8;
            const float *lt = V + (size_t)(it->vbase + q * 4) * 8;
            float drx = lr[0] - ll[0], dry = lr[1] - ll[1], drz = lr[2] - ll[2];
            float dtx = lt[0] - lb[0], dty = lt[1] - lb[1], dtz = lt[2] - lb[2];
            float rx = M->m[0]*drx + M->m[4]*dry + M->m[8]*drz;
            float ry = M->m[1]*drx + M->m[5]*dry + M->m[9]*drz;
            float rz = M->m[2]*drx + M->m[6]*dry + M->m[10]*drz;
            float tx = M->m[0]*dtx + M->m[4]*dty + M->m[8]*dtz;
            float ty = M->m[1]*dtx + M->m[5]*dty + M->m[9]*dtz;
            float tz = M->m[2]*dtx + M->m[6]*dty + M->m[10]*dtz;
            int hwQ8 = (int)lrintf(0.5f * sqrtf(rx*rx + ry*ry + rz*rz) * 256.0f);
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
             * quad on it alone — one depth per sprite, not a gradient).
             * W93-A A/B (FOGPOC_BBOLD == 1) KEEPS the static quad's per-corner
             * z here so the pre-w77 corner-MEAN bucket in render_frame has
             * the old data to average — default (unset / 2) flattens.     */
            if (!(bboldG && atoi(bboldG) == 1))
                oT->z = oR->z = oL->z = oB->z;
        }
        }
    }
    /* v15: the avg-depth output is OPTIONAL (the v13 per-mesh sort is long
     * gone — render_frame passes NULL; kept for the audit/debug callers)   */
    if (depthAvgOut) *depthAvgOut = n ? (float)(dsum / n) : 1e9f;
    /* W116-DIAG: per-item depth/screen-extent summary (the W115-B BLISA
     * zero-pixel diagnosis — who occludes her). Env-gated, OFF by default.
     * FOGPOC_BLISA_TRACE=2: the full per-vertex dump + the item's index
     * list (the offline OT/painter replica consumes it). */
    if (blisaTraceOn() && n > 0) {
        int mnz = 0x7FFFFFFF, mxz = 0, hasZ = 0;
        float mnx = 1e30f, mxx = -1e30f, mny = 1e30f, mxy = -1e30f;
        for (int i = 0; i < n; i++) {
            const RVert *o = &out[i];
            int q8 = (int)floorf(o->z * 256.0f);
            if (q8 < mnz) mnz = q8;
            if (q8 > mxz) { mxz = q8; hasZ = 1; }
            if (o->sx < mnx) mnx = o->sx;
            if (o->sx > mxx) mxx = o->sx;
            if (o->sy < mny) mny = o->sy;
            if (o->sy > mxy) mxy = o->sy;
        }
        fprintf(stderr, "[ITEM-SUM] '%s' n=%d sz3=%d..%d screen=(%.0f..%.0f, %.0f..%.0f)\n",
                it->name, n, hasZ ? mnz : 0, mxz, mnx, mxx, mny, mxy);
        const char *blG = getenv("FOGPOC_BLISA_TRACE");
        if (blG && atoi(blG) >= 2) {
            int matOk = it->matIdx >= 0 && it->matIdx < sc->matCount;
            fprintf(stderr, "[ITEM-IDX] '%s' ibase=%d icount=%d vbase=%d vcount=%d "
                    "otBase=%d matIdx=%d alphaMode=%d posed=%d idxs:",
                    it->name, it->ibase, it->icount, it->vbase, it->vcount,
                    it->otBase, it->matIdx,
                    matOk ? sc->mat[it->matIdx].alphaMode : -1,
                    it->posedInst);
            for (int k = 0; k < it->icount; k++)
                fprintf(stderr, " %u", (unsigned)sc->idxs[it->ibase + k]);
            fprintf(stderr, "\n");
            for (int i = 0; i < n; i++)
                fprintf(stderr, "[V] '%s' %d sx=%.1f sy=%.1f z=%.4f\n",
                        it->name, i, out[i].sx, out[i].sy, out[i].z);
        }
    }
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
 *    bodyprog_80055028.c:130-131/164) —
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
 * interpolating v (sprite rows 0..15) along it (u samples the LEFT texel
 * column of the 3-wide sprite: DrawSpan evaluates the UV plane at the
 * INTEGER pixel position with only the constant +2048 Q12 half-texel
 * bias — gpu_sw_backend.cpp:491-492 the ig init, :389-393 the truncating
 * readout — so the 1-px-wide quad's single pixel x0 samples
 * floor(10 + 3*0 + 0.5) = 10; output-neutral: the 3 columns are
 * identical, rain_tim_data.h). The 1-ENGINE-px width (x0+1 edge) paints a
 * scale-px-wide horizontal brush per step (v43 E-11-4).                        */
static void rain_blit_streak(Frame *fb, const RainFlakeDraw *rd,
                            int quantize, int dither) {
    int scale = fb->w / 320;
    if (scale < 1) scale = 1;
    int dx = rd->x1 - rd->x0, dy = rd->y1 - rd->y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int len = adx > ady ? adx : ady;
    /* W206 note: len==0 (both endpoints on ONE pixel) is the engine's
     * zero-pixel degenerate quad — DrawPolygon's two halves both hit the
     * v0->y == v2->y return (gpu_sw_backend.cpp:449-450). The len=1
     * clamp below is an OUTPUT-NEUTRAL div-guard: its single s=0
     * iteration samples v=0 = the TRANSPARENT tail row (kRainClut[*][15]
     * = 0x0000 for all 8 rows, rain_tim_data.h) and paints nothing —
     * zero pixels either way, engine-true. */
    if (len <= 0) len = 1;
    for (int s = 0; s < len; s++) {
        int px = rd->x0 + (dx * s) / len;
        int py = rd->y0 + (dy * s) / len;
        /* v46-B7-2: the quad's texel rows run v=112 (tail edge) .. v=128
         * (head edge) — the GPU evaluates UV at the INTEGER pixel
         * position with the constant +0.5-TEXEL accumulator bias
         * (swanstation gpu_sw_backend.cpp:491-492 ig.u = (u<<12)+2048 at
         * the core vertex, :389-393 the >>24 truncating readout), so the
         * covered pixel s (integer offset from the tail along the major
         * axis; the s=len HEAD pixel is excluded by the top-left fill
         * rule) samples sprite row floor(112 + 16*s/len + 0.5) - 112 =
         * floor(16*s/len + 0.5) = (s*32 + len)/(2*len) — the v21 DDA's
         * own rule (the +2048 Q12 init bias, sh1_raster.c). The old
         * pixel-center form (s*32+16)/(2*len) = floor(16*s/len + 8/len)
         * matched ONLY at len=16 (8/len == 0.5); for every other projected
         * length it sat one sprite row further down the 16-step CLUT
         * gradient (len=8: rows {1,3,..,15} vs the GPU's {0,2,..,14}).
         * Engine UVs: particle.c:2846 streak / :3088 drip setUV4(10,112,
         * 10,128, 13,112, 13,128).                                        */
        int v = (s * 32 + len) / (2 * len);
        if (v < 0) v = 0;
        if (v > 15) v = 15;
        if (py < 0 || py >= fb->h) continue;
        int idx = kRainStreak[v][1];   /* left column (u=10) of the 3-wide
                                          sprite — the columns are identical
                                          (rain_tim_data.h), output-neutral */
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
    /* W130: THE GPU PRIMITIVE SIZE LIMITS (the W76-a5 law the mesh
     * raster_tri and fire_blit_tri carry — gpu_sw_backend.cpp:452-455,
     * the constants gpu_types.h:16 MAX_PRIMITIVE_WIDTH/HEIGHT): an
     * OVERSIZED triangle is DROPPED, not clipped — the console draws
     * NOTHING where a cropped-blit render paints (the drop is swan-
     * station's own `return;' at gpu_sw_backend.cpp:456-458; drawing-
     * area clipping is the SEPARATE span law, DrawSpan :370-382, which
     * the bbox clamp below implements — vertices outside the drawing
     * area are CLIPPED per span, primitives LARGER than 1024x512 are
     * dropped whole). Same per-TRIANGLE granularity as the GPU: the
     * FT4 walks (v0,v1,v2)+(v2,v1,v3), each DrawTriangle call runs
     * its own size test. In ENGINE pixels on the UNCLAMPED corner set
     * (fb px / the engine scale — the PR #557 fx_tri_gpu_oversize form,
     * consistent with the w129 water-blitter law).                              */
    {
        const float sX = (float)fb->w / 320.0f;
        const float sY = (float)fb->h / 224.0f;
        const float ex0 = (float)x0 / sX, ex1 = (float)x1 / sX,
                    ex2 = (float)x2 / sX;
        const float eyT = (float)miny / sY, eyB = (float)maxy / sY;
        if (fabsf(ex1 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex1) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            (eyB - eyT) >= (float)GPU_MAX_PRIMITIVE_HEIGHT)
            return;
    }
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
            /* v46-B7-3: the GPU's +0.5-TEXEL accumulator bias — the DDA
             * carries (u<<12)+2048 from the core vertex (gpu_sw_backend.
             * cpp:491-492) and reads it back truncated (:389-393), so the
             * hardware texel is floor(exact_plane + 0.5), the round-half-up
             * of the barycentric plane below (all terms non-negative after
             * the canonicalization, so numU/area truncation == floor).
             * The old numU/area read one texel lower on every covered
             * pixel whose exact plane value had frac < 0.5 — a
             * systematic half-texel sampling shift on the 16x16 splash
             * diamond (particle.c:2977 setUV4(16,112,16,127,31,112,31,
             * 127)). */
            int u = (int)((numU * 2 + area) / (2 * area));
            int v = (int)((numV * 2 + area) / (2 * area));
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

/* ---- W77: the FIRE family draw entry (W221/R1-A1b2-F1: the engine's
 * sharedFunc_800CB040_1_s05 (fire.c:156) / sharedFunc_800CB884_1_s05
 * (fire.c:320, 0x800CCF50) — the old 'func_64/func_68' names are
 * g_MapOverlayHdr function-pointer field SLOTS (env_effects.c:595/:600
 * invoke them; map3_s05/header.c:71 assigns .func_64 =
 * sharedFunc_800CB040_1_s05, map1_s05/map4_s01 the same class) — the
 * misattributed invocation slots for these very functions, not phantoms;
 * the laws cited below are theirs) — the
 * projection/OT half) — one affine-textured semi-trans POLY_FT4 from the
 * FIRE sheet (g_fireTexIdx/g_fireTexClut: the VRAM (832,120) 4bpp image +
 * CLUT rows (224,8)/(224,9)), joined to the OT at bucket SZ>>3 (the mesh /
 * flake space). Corner order = the engine's x0..x3 with their u/v; the GPU
 * splits the quad as (v0,v1,v2)+(v2,v1,v3) (the rain splash convention).
 * The prim modulates the texel (F = min(31, texel5*prim>>7), flat FT4) and
 * the blend is the VERBATIM tpage ABR of each sprite: 3 = B + F/4 (flames,
 * tpage 0x6D — fire.c:179's two v1 variants 0x6D8000/0x6DC000 BOTH carry
 * tpage 0x6D; no 0x6E tpage exists in the decomp), 2 = B - F (puff/ember,
 * 0x4D), 0 = B/2 + F/2 (smoke,
 * 0x0D) — 5-bit channels, 5->8 replication; CLUT entry 0x0000 = transparent.
 * (The task brief expected an additive blend; the decomp's tpages above are
 * what ships — ported verbatim.)                                      */
typedef struct {
    int x0, y0, x1, y1, x2, y2, x3, y3;   /* corners, absolute PoC px      */
    int u0, v0, u1, v1, u2, v2, u3, v3;   /* sheet texel coords              */
    int clutRow;                          /* 0 = clut 0x20E, 1 = clut 0x24E  */
    int ablend;                           /* tpage ABR 0 / 1 / 2 / 3          */
    int primR, primG, primB;
    float depth;
    int sheet;                            /* W82: 0 = FIRE sheet, 1 = GLASS sheet
                                             * (g_glassTexIdx / g_glassTexClut[16],
                                             * the 64x64 shard grid; the blend is
                                             * the glass tpage's ABR-1 = B + F —
                                             * the W87-D correction)
                                             * W83: 2 = the ACID sheet (g_acidTexIdx /
                                             * g_acidTexClut[clutRow], the BLOOD.TIM
                                             * 2x2 glob grid, 2 clut rows), 3 = the
                                             * SMOKE sheet (g_smokeTexIdx / g_smokeTexClut,
                                             * the BLD.TIM 32x96 puff region)
                                             * W102 A1-F2: 4 = the DROOL BLD region
                                             * (g_droolBldIdx / g_droolBldClut, the
                                             * 64x256 droplet/splat grid of BLD.TIM's
                                             * page 11, ONE clut row 0x0053), 5 = the
                                             * DROOL EF strand sheet (g_droolEfIdx /
                                             * g_droolEfClut, EF.TIM 128x48, row 0x010E)
                                             * — both ABR-3 = B + F/4 (tpages 0x6B/0x6D,
                                             * drool.c:118/:494)
                                             * W149: 6 = the UFO family's ENBAN sheet
                                             * (g_ufoTexIdx / g_ufoTexClut — the 128x128
                                             * disc sprite at VRAM (896,0) page 12
                                             * (page-local u 128), ONE clut row
                                             * (768,128)) — the tpage word 44's
                                             * ABR-1 = B + F (ufo.c:146)
                                             * W181 (S6): 7/8/9 = the BLOOD family's
                                             * BLD.TIM regions (g_bloodSprayIdx u 64..191,
                                             * g_bloodSplatIdx u 0..63, g_bloodPoolIdx u
                                             * 224..255 of the page at VRAM (704,0) — the
                                             * clut row = the func_8005F55C color remap
                                             * 0..9, g_bloodBldClut[row]; the tpages
                                             * 43/75's ABR-1/ABR-2 pairs, func_80060044/
                                             * func_800611C0/func_80062708) */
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
/* W82 (glass), W87-D CORRECTED: the GLASS prim's blend — its tpage 0x2D
 * carries ABR-1 = B + F, the PS1 semi-transparency mode 1
 * (BackgroundPlusForeground — swanstation gpu_types.h:53-60:
 *   0 HalfBackgroundPlusHalfForeground, 1 BackgroundPlusForeground,
 *   2 BackgroundMinusForeground, 3 BackgroundPlusQuarterForeground;
 * the tpage's ABR bits 5-6 = (0x2D >> 5) & 3 = 1, glass.c:276
 * `*(s32*)&(*poly)->u1 = ... + 0x2D0000`), implemented by the software
 * GPU as the blargg per-5-bit-channel SATURATING ADD
 * (gpu_sw_backend.cpp:170-178 — mode 1's carry form == min(31, B5 + F5)).
 * The W82 port wrote B + F/2 here — that is NOT a PS1 ABR mode (the four
 * are B/2+F/2, B+F, B-F, B+F/4); nothing on the console halves the
 * foreground of a mode-1 prim. Fixed to the hardware's own saturating
 * add (identical to fire_abr's mode-1 branch — kept as its own function
 * for the W82 sheet's call sites and the acid/smoke mode-1 passes below). */
static inline int glass_abr(int b5, int f5) {
    int r = b5 + f5;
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
                          int quantize, int dither,
                          float engScaleX, float engScaleY) {
    sh_firetex_default();
    if (fd->sheet == 1) sh_glasstex_default();     /* W82: the GLASS sheet */
    if (fd->sheet == 2) sh_acidtex_default();      /* W83: the ACID sheet  */
    if (fd->sheet == 3) sh_smoketex_default();     /* W83: the SMOKE sheet */
    if (fd->sheet == 6) sh_ufoTex_default();       /* W149: the UFO sheet  */
    /* W102 A1-F2: the DROOL sheets are the VERBATIM compiled-in TIM
     * regions (drool_tim_data.h) — no EXTRAs override exists, so there
     * is no default-init indirection (no sh_drooltex_default). */
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    /* W76-a5: THE GPU PRIMITIVE SIZE LIMITS (the same test the mesh
     * raster_tri runs since W77 — gpu_sw_backend.cpp:452-455, the
     * constants gpu_types.h:16): the PS1 GPU draws no polygon wider
     * than 1024 or taller than 512 ENGINE pixels — an oversized
     * primitive is DROPPED, not clipped. The fire quad is the only
     * particle family that can exceed it (var_s1 = field_D8/SZ grows
     * without bound as SZ shrinks — e.g. 3360 engine px at SZ=8 on
     * map1_s05); the old code clamped the bbox to the framebuffer
     * and drew cropped where the console shows nothing. Test in
     * ENGINE pixels (fb px / the engine scale), on the UNCLAMPED
     * corner set: the three pairwise x spans + the full y span. */
    {
        float sX = engScaleX > 1e-6f ? engScaleX : 1.0f;
        float sY = engScaleY > 1e-6f ? engScaleY : 1.0f;
        float ex0 = (float)x0 / sX, ex1 = (float)x1 / sX, ex2 = (float)x2 / sX;
        float eyTop = (float)miny / sY, eyBot = (float)maxy / sY;
        if (fabsf(ex1 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex1) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            (eyBot - eyTop) >= (float)GPU_MAX_PRIMITIVE_HEIGHT)
            return;
    }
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
    const int glassSheet = (fd->sheet == 1);
    const int acidSheet  = (fd->sheet == 2);       /* W83 */
    const int smokeSheet = (fd->sheet == 3);       /* W83 */
    const int droolBldSheet  = (fd->sheet == 4);   /* W102 A1-F2 */
    const int droolEfSheet   = (fd->sheet == 5);   /* W102 A1-F2 */
    const int ufoSheet   = (fd->sheet == 6);       /* W149 */
    const int bloodSpraySheet  = (fd->sheet == 7);  /* W181 (S6) */
    const int bloodSplatSheet  = (fd->sheet == 8);  /* W181 (S6) */
    const int bloodPoolSheet   = (fd->sheet == 9);  /* W181 (S6) */
    /* W233 (families 4-6, the weaponfx families): 10 = the BLD MUZZLE
     * cell (u 224..255 v 128..159, clut row 3 via the blood rows);
     * 11 = the FLARE CORE 64x64 (kFlareCore/kFlareClutCore, the
     * type-31 ring's tpage-44 sheet); 12 = the BLD SMOKE region read
     * through g_smokeTexIdx (the SAME texels as sheet 3 — the smoke
     * family's own sheet) but through the BLOOD clut rows (the lit
     * second pass's clut 0x93 = (304,2) override, func_80064334
     * :2572-2576). */
    const int bloodMuzzleSheet = (fd->sheet == 10);   /* W233 */
    const int flareCoreSheet   = (fd->sheet == 11);   /* W233 */
    const int bldSmokeSheet    = (fd->sheet == 12);   /* W233 */
    const int bloodSheet = bloodSpraySheet || bloodSplatSheet ||
                           bloodPoolSheet || bloodMuzzleSheet ||
                           bldSmokeSheet;
    /* W181 (S6): the blood sheets' clut row = the func_8005F55C color
     * remap 0..9 (the FULL row index); the fire/acid sheets carry their
     * own 0/1 row pair. */
    int row = bloodSheet ? (fd->clutRow & 0xF) : (fd->clutRow & 1);
    int sheetW = FIRE_TEX_W, sheetH = FIRE_TEX_H;
    if (glassSheet) { sheetW = GLASS_TEX_W; sheetH = GLASS_TEX_H; }
    else if (acidSheet) { sheetW = ACID_TEX_W; sheetH = ACID_TEX_H; }
    else if (smokeSheet) { sheetW = SMOKE_TEX_W; sheetH = SMOKE_TEX_H; }
    else if (droolBldSheet) { sheetW = DROOL_TIM_SPLAT_W; sheetH = DROOL_TIM_SPLAT_H; }
    else if (droolEfSheet) { sheetW = DROOL_TIM_EF_W; sheetH = DROOL_TIM_EF_H; }
    else if (ufoSheet) { sheetW = UFO_TEX_W; sheetH = UFO_TEX_H; }
    else if (bloodSpraySheet) { sheetW = BLOOD_TIM_SPRAY_W; sheetH = BLOOD_TIM_SPRAY_H; }
    else if (bloodSplatSheet) { sheetW = BLOOD_TIM_SPLAT_W; sheetH = BLOOD_TIM_SPLAT_H; }
    else if (bloodPoolSheet)  { sheetW = BLOOD_TIM_POOL_W;  sheetH = BLOOD_TIM_POOL_H;  }
    else if (bloodMuzzleSheet) { sheetW = BLOOD_TIM_MUZZLE_W; sheetH = BLOOD_TIM_MUZZLE_H; }
    else if (flareCoreSheet)  { sheetW = 64; sheetH = 64; }  /* kFlareCore */
    else if (bldSmokeSheet)   { sheetW = SMOKE_TEX_W; sheetH = SMOKE_TEX_H; }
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
            /* v46-B7-3: the same +0.5-TEXEL DDA bias as the splash —
             * the hardware texel is floor(exact_plane + 0.5) (the (u<<12)+
             * 2048 accumulator init, gpu_sw_backend.cpp:491-492, read back
             * truncated :389-393); the sheet cells (fire 64x64 tiers,
             * glass/acid/smoke grids) sampled a half texel low before. */
            int u = (int)((numU * 2 + area) / (2 * area));
            int v = (int)((numV * 2 + area) / (2 * area));
            if (u < 0 || u >= sheetW || v < 0 || v >= sheetH) continue;
            size_t pi = (size_t)y * fb->w + x;
            int idx;
            uint16_t entry;
            if (glassSheet) {
                idx = g_glassTexIdx[v][u];
                entry = g_glassTexClut[idx & 0xF];      /* clut 0x000E: ONE row */
            } else if (acidSheet) {                     /* W83: clut 0x000E / 0x004E */
                idx = g_acidTexIdx[v][u];
                entry = g_acidTexClut[row][idx & 0xF];
            } else if (smokeSheet) {                    /* W83: clut 0x0113: ONE row */
                idx = g_smokeTexIdx[v][u];
                entry = g_smokeTexClut[idx & 0xF];
            } else if (droolBldSheet) {                 /* W102: clut 0x0053: ONE row */
                idx = g_droolBldIdx[v][u];
                entry = g_droolBldClut[idx & 0xF];
            } else if (droolEfSheet) {                  /* W102: clut 0x010E: ONE row */
                idx = g_droolEfIdx[v][u];
                entry = g_droolEfClut[idx & 0xF];
            } else if (ufoSheet) {                     /* W149: clut 0x02030: the
                                                       * ONE (768,128) row */
                idx = g_ufoTexIdx[v][u];
                entry = g_ufoTexClut[idx & 0xF];
            } else if (bloodSpraySheet) {              /* W181 (S6): clut
                                                       * (304, color) 0..9 */
                idx = g_bloodSprayIdx[v][u];
                entry = g_bloodBldClut[row][idx & 0xF];
            } else if (bloodSplatSheet) {              /* W181 (S6) */
                idx = g_bloodSplatIdx[v][u];
                entry = g_bloodBldClut[row][idx & 0xF];
            } else if (bloodPoolSheet) {               /* W181 (S6) */
                idx = g_bloodPoolIdx[v][u];
                entry = g_bloodBldClut[row][idx & 0xF];
            } else if (bloodMuzzleSheet) {            /* W233: clut
                                                       * (304,3) — the
                                                       * blood rows */
                idx = g_bloodMuzzleIdx[v][u];
                entry = g_bloodBldClut[row][idx & 0xF];
            } else if (flareCoreSheet) {              /* W233: the type-31
                                                       * ring — clut
                                                       * 0x018C = (192,6),
                                                       * ONE row */
                idx = kFlareCore[v][u];
                entry = kFlareClutCore[idx & 0xF];
            } else if (bldSmokeSheet) {               /* W233: the smoke
                                                       * region's texels,
                                                       * the BLOOD clut
                                                       * rows (the lit
                                                       * pass-1 clut
                                                       * (304,2)) */
                idx = g_smokeTexIdx[v][u];
                entry = g_bloodBldClut[row][idx & 0xF];
            } else {
                idx = g_fireTexIdx[v][u];
                entry = g_fireTexClut[row][idx & 0xF];
            }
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
            int or5, og5, ob5;
            if (glassSheet) {
                or5 = glass_abr(bp[0] >> 3, fr);
                og5 = glass_abr(bp[1] >> 3, fg);
                ob5 = glass_abr(bp[2] >> 3, fbb);
            } else if (fd->sheet >= 2 && fd->ablend == 1) {
                /* W83: the acid/smoke dark passes + the smoke puff ride tpage
                 * 0x2D / 0x2B = ABR-1 = B + F (the saturating add — the
                 * W87-D glass_abr correction; their ABR-2 passes (tpage
                 * 0x4D) take the fire_abr mode-2 B - F branch below)     */
                or5 = glass_abr(bp[0] >> 3, fr);
                og5 = glass_abr(bp[1] >> 3, fg);
                ob5 = glass_abr(bp[2] >> 3, fbb);
            } else {
                or5 = fire_abr(bp[0] >> 3, fr, fd->ablend);
                og5 = fire_abr(bp[1] >> 3, fg, fd->ablend);
                ob5 = fire_abr(bp[2] >> 3, fbb, fd->ablend);
            }
            bp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));   /* 5->8 replication */
            bp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
            bp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
        }
    }
}

static void fire_blit_quad(Frame *fb, const FireDraw *fd,
                           int quantize, int dither,
                           float engScaleX, float engScaleY) {
    fire_blit_tri(fb, fd, fd->x0, fd->y0, fd->u0, fd->v0,
                  fd->x1, fd->y1, fd->u1, fd->v1,
                  fd->x2, fd->y2, fd->u2, fd->v2, quantize, dither,
                  engScaleX, engScaleY);
    fire_blit_tri(fb, fd, fd->x2, fd->y2, fd->u2, fd->v2,
                  fd->x1, fd->y1, fd->u1, fd->v1,
                  fd->x3, fd->y3, fd->u3, fd->v3, quantize, dither,
                  engScaleX, engScaleY);
}

/* render one full frame into fb with the given camera pose */
/* v14 — the transparent-pass OT entry, engine-verbatim (THE FIX for the
 * FENCE/BUSH layering bug).
 *
 * ENGINE TRUTH (silent-hill-decomp, read in full):
 *  - Gfx_MeshDraw (bodyprog_80056D8C.c:707-734): per-QUAD OTZ = MAX of the
 *    4 vertex SZs (Q8); `<=0 -> skip`, `<=32 -> 32`, `> field_1C -> skip`;
 *    addPrim(&tag[(OTZ >> otShift) >> 2]) — with WorldGfx_Draw(1)
 *    (game_sys_states.c:186, the ONLY call site) the mesh bucket =
 *    (Q8 >> 1) >> 2 = Q8 >> 3 (32 buckets per metre).
 *  - Gfx_BillboardDraw (billboard.c:259-301, the bucket addPrim :329-338):
 *    per-QUAD bucket from the
 *    projected CENTER depth (RotTransPers, Q6): addPrim(&ot->org[Q6 >>
 *    otShift]) = Q6 >> 1 = Q8 >> 3 — the SAME bucket space.
 *  - The OT (ORDERING_TABLE_SIZE 2048) is drawn FAR bucket -> NEAR bucket
 *    (DrawOTag walks from org[2047]; the background 2D effects are inserted
 *    at org[ORDERING_TABLE_SIZE-1], bodyprog_80055028.c:137, and must paint
 *    first); within one bucket addPrim is a HEAD insertion (libgpu.h:247),
 *    so the LAST-added prim draws FIRST — the LIFO order.
 *  - Frame add order (game_sys_states.c:163-191): particles (map update,
 *    :168) are added BEFORE WorldGfx_Draw's mesh quads (:186); mesh quads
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
    int slabQ8;              /* W128-D (D3-F2): the quad's flat OTZ — the
                              * clamped MAX-vertex SZ (Q8) the bucket itself
                              * came from; 0 = no slab (the 2D fx families
                              * keep the legacy per-pixel reference)      */
    int seq;                 /* engine add order (flakes first, then quads) */
    int kind;                /* 0 = quad, 1 = snow, 2/3/4 = rain, 5 = TV paint,
                              * 7 = fire quad (W77; sheet 1 = the W82 glass quad,
                              * sheet 2 / 3 = the W83 acid / smoke quads) */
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
         * (WHEEL_BA lissajousOrbit, map6_s04_2.c:3845-3871) animated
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
     * ranges), + the scatter state rolls (map7_s02_2.c:3434-3445,
     * W195 re-anchor: ang[i] = Rng(0,4095); amp[i] = FP_FROM(Sin(Rng(0,511)|0x200) *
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
     * feeds from the table, map6_s04_2.c:3637) */
    if (a->rot0PerInstN > inst && inst >= 0) {
        rotDeg[0] = a->rot0PerInst[inst][0];
        rotDeg[1] = a->rot0PerInst[inst][1];
        rotDeg[2] = a->rot0PerInst[inst][2];
    }
    const float R2D = 360.0f / 4096.0f;
    if (a->sharedLeader >= 0 && a->sharedLeader < sx->nAnims) {
        /* follower: the engine adds this object with the LEADER's live
         * rotation vector (e.g. WHEEL2_H rides WHEEL1_H's spin,
         * map0_s00_2.c:1188-1189 the WHEEL1_H/WHEEL2_H name pair, :1239-1240
         * both added on the SAME live rot &D_800E3AAC); its own pos
         * stands. */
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
    case 1: { /* fanArray — map4_s02.c:113-165 VERBATIM (the loop head
               * :113, the core rot.vx write :156): rot.vx = the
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
               * updates liveVy/liveVz verbatim (map7_s02_2.c:1137-1138:
               * position.vy += Q12_MULT_PRECISE(dt, D_800E9ED0 +
               * FP_FROM(amp*Sin(ang),12)) and the vz twin).
               * x stays the authored 62.3. (W195 re-anchor) */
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
                 * spokes +90+i*45, map6_s04_2.c:3666-3692
                 * Math_SetSVectorFastSum(&rot, 0, D_800ED5B6+off, 0)) —
                 * all 8 fence spokes overlapped at ONE angle. rot0[1] is
                 * the authored offset: ADD it.
                 * V44 (C-2): + rotStepDeg per engine loop index. Engine
                 * (map6_s04_2.c:3675-3691): the fence sectors are added at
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
    case 14: { /* ferrisWheel — map6_s04_2.c:3814-3842 VERBATIM:
                 * arm angle a = (master >> 12) + (-739 + i*307) Q12_ANGLE
                 * counts; the WHEEL models ride (a,0,0) at radius 10.0,
                 * the CABINS (isCabin) ride (D_800EBB10[i]>>12,0,0) at
                 * radius 11.25 around the center (8.7,-13.8,-28).
                 * Pendulum slot for arm i: [0..3]; the 5th arm reads
                 * D_800EBB10[4] which ALIASES D_800EBB20[0] (the arrays
                 * are 16B apart: 0x800EDFE0/0x800EDFF0) — ported as-is.
                 * W221 (R1-A2-F1): the LOCAL -> ENGINE arm map. The
                 * ripper's V45 R2-F1 parity filter (ipd2gltf.py:5272-5275
                 * `if parity is not None and (i & 1) != parity: continue`)
                 * keeps only the arms with (arm & 1) == parityMod, so a
                 * CABIN node's animInst is the LOCAL filtered-list index
                 * (FWBOX1_B parityMod 0 -> animInst 0,1,2 = engine arms
                 * 0,2,4; FWBOX2_B parityMod 1 -> animInst 0,1 = arms 1,3
                 * — live-verified in the APU00FF extras), NOT the engine
                 * arm — the old code posed FWBOX1_B#1/#2 and both FWBOX2_B
                 * cabins at arms 1/2/0/1 (arms 3,4 cabin-less, arms 0,1
                 * doubled). The engine arm loop is i=0..4 (:3814) and the
                 * cabin add rides THE arm's angle + the arm's pendulum
                 * slot (:3829-3838) — map: arm = 2*local + parityMod.
                 * The t=0 static node translations were already authored
                 * at the TRUE arm angles (the pose loop's a_cnt runs on
                 * the UNFILTERED i, ipd2gltf.py:5276-5279) — case 14's
                 * mask=7 overwrote them from the first applied frame.
                 * parityMod ABSENT (-1: the pre-V45 GLBs' unfiltered
                 * 5-node families, and the 3 wheel families whose animInst
                 * 0..4 IS the engine arm) -> identity — no double map.
                 * THE WRAP-PARITY LIMIT (documented, NOT replicated): the
                 * engine selects the cabin MODEL per arm as g_WorldObject7
                 * [(D_800EBB34+i)&1] (:3838) and the wrap counter
                 * D_800EBB34++ at EVERY 307.2-deg master wrap (:3750-3753)
                 * FLIPS the family-per-arm: wrap-even FWBOX1_B rides arms
                 * 0,2,4 (3 instances) + FWBOX2_B arms 1,3 (2); wrap-odd
                 * FWBOX1_B arms 1,3 (2) + FWBOX2_B arms 0,2,4 (3). The
                 * static GLB node set (3 FWBOX1_B + 2 FWBOX2_B posed
                 * nodes) models the WRAP-EVEN snapshot (V45 R2-F1's
                 * data-model choice) — wrap-odd needs 2+3 instances,
                 * which fixed per-family node counts cannot express; no
                 * approximation is invented (the arm mapping stays the
                 * wrap-even law at every wrap count). */
        int i = inst > 0 ? inst : 0;
        if (a->isCabin && a->ferrisParity >= 0)
            i = 2 * i + a->ferrisParity;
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
    case 15: { /* lissajousOrbit: the carnival-ride capsule i pos/rot
               * (map6_s04_2.c:3856-3874 — the ripper's relabel: the old
               * "balloon" label was wrong, ipd2gltf.py:1919-1924) */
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
    case 17:  /* rngWalk (SITAI_NE corpse, map6_s03.c:266-335): rot.vy =
               * D_800DFEF0 + 0x800 (:301); pos.vz = D_800DFEF2 +
               * Q12(19.7) (:334) — the walker REPLACES exactly those two
               * channels (x/y and rot x/z stay the authored
               * WorldObject_Init pose). (W195 re-anchor)                   */
        rotDeg[1] = (float)(a->rwVy + a->rwRotBase) * R2D;
        posEng[2] = (float)(a->rwVz + a->rwVzBaseQ12) / 4096.0f;
        *posReplaceMask = 4;
        break;
    case 16:  /* slideDoor: vz slides (sharedFunc_800D15F0_3_s01.h:341-353) */
        posEng[2] = a->cur[2];
        *posReplaceMask = 4;
        break;
    case 18:  /* fallOnce: rot.vx tilts to 90deg + pos.vy falls (engine
               * y-down; the apply side maps to glTF) — map4_s03.c:1701-1712 */
        rotDeg[0] = a->cur[0];
        posEng[1] = a->cur[1];
        *posReplaceMask = 2;
        break;
    case 10:  /* stoneChoreo: rotZ cur[0] + y cur[1] + z cur[2] (the
               * levitating stone; map7_s01_2.c:1538-1554) */
        rotDeg[2] = a->cur[0];
        posEng[1] = a->cur[1];
        posEng[2] = a->cur[2];
        *posReplaceMask = 6;
        break;
    case 19:  /* binSpin: rot.vx = D_800F482C (map7_s03_3.c:8200-8202:
               * D_800F482C -= Q12_DIV(dt, Q12(3.6)) — W195 re-anchor)  */
        rotDeg[0] = a->cur[0];
        break;
    case 20: { /* scrollBelt: 3 segment copies vz = base - scroll, -20,
               * +20 (map7_s03_3.c:8264-8298: the D_800F48A4 wrap :8264-
               * 8267, the 3-copy loop :8269-8284; inst = the segment
               * index — W195 re-anchor)                                   */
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
/* W88 (the Android settings-change animation freeze): the bind cache is
 * PROCESS state, but the Scene it caches is an ENGINE-SESSION object. The
 * Android wallpaper restarts the engine IN ONE PROCESS (Sh1Native.stop()/
 * start() on a settings change: --fps/--res/dither/backend edits, the
 * randomizer, the F6 fallback, the editor session hand-back), and the new
 * engine thread's stack-local Scene (main()'s `Scene sc`) lands at the
 * SAME ADDRESS as the previous session's — the pointer-keyed guard above
 * matched, sh1x_anims_bind never re-ran, and the fresh Scene's items kept
 * animIdx = -1 (the loader's unbound sentinel): EVERY propAnim (the fan,
 * the ferris wheel, doors, water props) rendered at its authored pose
 * while the camera/snow/env kept moving — "the animations freeze until
 * the app is force-stopped" (a fresh process starts the cache empty, so
 * force-stop + rebind "fixes" it). Resetting the cache at Scene LOAD ties
 * its lifetime to the Scene instance — exactly the state a fresh process
 * boots with. The stale g_animBase snapshot is dropped as well: the
 * restore-to-base branch must never feed a PREVIOUS session's matrices
 * into a fresh Scene (the v43 E-12-1 authored-base rule). The desktop
 * R-restart keeps its own sh1x_anims_bind_invalidate() (same-scene,
 * same-address — the restore-to-base there is CORRECT and stays). */
static void sh1x_anims_bind_scene_reset(void) {
    sh1x_anims_bind_invalidate();
    free(g_animBase);
    g_animBase = NULL;
    g_animBaseN = 0;
}
/* W130: the WORLDOBJ RUNTIME frame entry — defined in sh1_mapdata.c's tail
 * include (sh1_worldobj.c, later in the unity TU: after sh1_anm.c's
 * g_anmInsts it reads; the sh1_preview.c forward-declaration pattern for
 * the later-defined engine entry points). Called once per rendered frame
 * from sh1x_anims_draw_apply (the W115 component's wiring, landed W130). */
void sh1_worldobj_frame_tick(Scene *sc);
void sh1_worldobj_scene_bind(Scene *sc);
void sh1_worldobj_frame_tick_bound(void);
static void sh1x_anims_draw_apply(Scene *sc) {
    if (!sc) return;
    if (sc->sh1x.nAnims > 0) {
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
    } /* sc->sh1x.nAnims > 0 (W117: the cutscene world-object law below
       * runs even for an anim-less room GLB — the driver's ADOOR query is
       * the engine's own cutscene code, not a prop anim) */
    /* W130 — THE WORLDOBJ RUNTIME FRAME ENTRY (the W115 component's wiring,
     * landed now): sh1_worldobj_frame_tick (sh1_mapdata.c's tail include of
     * sh1_worldobj.c) runs the mapdata consumption once per rendered
     * frame — the collision-trigger location law per staged NPC
     * (draw.c:39-66 + collision.c:20 — npc_main.c:354-358; the player is
     * never a subject), the nearby collect (collision.c:44-81), the
     * map-event walk (events_main.c:15-212) and the speed-zone verdict
     * (draw.c:146-175 + player_control.c:4603-4605) at the staged player
     * subject (the PLAYER_CHARA() stand-in — the DMS HERO track during a
     * cutscene, the charaSpawns/--chara-pos pose otherwise; no instance =
     * the walk idles, the documented no-player case). The call sits AFTER the
     * propAnim apply loop exactly where the W115 report placed it; the
     * ADOOR DOOR consumption is the W117 inline law just below (the
     * k_dmsWorldObj 77.0 latch — the W115 door_tick variant is retired as
     * the superseded 76.0 form of the same write). The walk is READ-ONLY
     * for the scene (logs + module statics — the DrawItem matrices are
     * untouched), so every render stays bit-identical. */
    sh1_worldobj_scene_bind(sc);   /* W183-E1c: the playback tick's scene */
    sh1_worldobj_frame_tick(sc);
    /* W117 — the cutscene WORLD-OBJECT law (the NURSE2 ADOOR half): the
     * map drivers overwrite their cutscene's animated scenery world objects
     * with the DMS entry's TRS every tick (map7_s01_2.c:557-560:
     * `if (D_800E1671 != 0) Dms_CharacterTransformGet(&g_WorldObject_Door
     * .position, &g_WorldObject_Door.rotation, "ADOOR", timer, ...)`) and
     * the per-frame WorldObjects_Add (draw.c:463-537, submitted at the
     * driver's own chunk cell — map7_s01_2.c:2441-2442) feeds that pose to
     * WorldObjects_Draw (draw.c:557-580: the Q8/Q10-quantized pos/rot +
     * Math_RotMatrixZxyNeg at :577). The engine order per tick (W206
     * corrected): the STATE FUNC runs FIRST (game_sys_states.c:119 —
     * g_SysStateFuncs[g_SysWork.sysState](), which carries the ADOOR DMS
     * query) and updateWorldObjects AFTER (:137-140) — the DMS write
     * WINS because the add at map7_s01_2.c:2441-2442 reads
     * g_WorldObject_Door's pose AFTER the write; the
     * same net order here (the loop above, then this override). The gate is the
     * driver's own D_800E1671 latch (sh1_dms_worldobj_sample — live from
     * the timer's 77.0 clamp-up tick); before it the door holds the
     * WorldObject_Init pose (map7_s01_2.c:2155), which the authored item
     * matrix already carries. THE VISIBILITY BUG THIS FIXES: without the
     * ADOOR swing the door sits in its CLOSED pose all cutscene; the
     * death-shot camera (frames 77..100, eye crossing the doorway at x=
     * 182.4..179.8 looking east at BLS 4.5 m behind the door plane) had
     * the closed 1.07 m slab stretched across the whole screen — BLISA
     * contributed ZERO pixels for the entire pull-back segment (the W115-B
     * owner's test). With the swing (ADOOR kf 1..12 = 2.6..56 deg through
     * frames 76..87, the door open as the camera passes, closing behind
     * it to kf 24 (16 deg), slamming to kf 25 rot 0 at frame 100) she is
     * visible through the opening — the real game's own shot. */
    if (g_cutPlayer.dms.buf) {
        int32_t posQ12[3], rotQ12[3];
        if (sh1_dms_worldobj_sample(&g_cutPlayer, "ADOOR",
                                   posQ12, rotQ12)) {
            /* WorldObjects_Add (draw.c:504-506): rot x/z -> the Q10 grid
             * (Q12_TO_Q10 >>2), rot y RAW Q12 — the drawn Q10_TO_Q12 <<2
             * restores x/z exactly; the same quantizer sh1x_anim_apply
             * applies. */
            int rotQ[3] = { rotQ12[0], rotQ12[1], rotQ12[2] };
            rotQ[0] = (rotQ[0] >> 2) * 4;
            rotQ[2] = (rotQ[2] >> 2) * 4;
            int m9[9];
            sh1x_rot_matrix_zxy_neg(rotQ, m9);
            /* M_gl = S*M_eng*S, column-major (the engine rotation conjugated
             * by the glTF axis flip — the SAME compose sh1x_anim_apply
             * uses; entry (r,c) negated iff exactly one of r,c in {1,2}) */
            mat4 M;
            memset(&M, 0, sizeof(M));
            for (int c = 0; c < 3; c++)
                for (int r = 0; r < 3; r++) {
                    float sgn = ((r == 1 || r == 2) ^ (c == 1 || c == 2))
                                ? -1.0f : 1.0f;
                    M.m[c * 4 + r] = sgn * (float)m9[r * 3 + c] / 4096.0f;
                }
            M.m[15] = 1.0f;
            /* the translation: WorldObjects_Add's Q12_TO_Q8 pos grid
             * (draw.c:501-503, >>4) fed UNCHANGED by WorldObjects_Draw
             * (:568-570) — meters = (q12>>4)/256, the glTF axis map
             * (x,-y,-z), the same form sh1x_anim_apply's replace uses */
            M.m[12] =  (float)(posQ12[0] >> 4) * (16.0f / 4096.0f);
            M.m[13] = -(float)(posQ12[1] >> 4) * (16.0f / 4096.0f);
            M.m[14] = -(float)(posQ12[2] >> 4) * (16.0f / 4096.0f);
            for (int i = 0; i < sc->itemCount; i++) {
                DrawItem *it = &sc->item[i];
                if (strncmp(it->name, "DOOR_HID", 8) != 0) continue;
                it->model = M;
            }
        }
    }
    /* TEMP EXP: force the DOOR_HID items' rotation (deg) for the ADOO test */
    {
        const char *dh = getenv("FOGPOC_DOORHACK");
        if (dh && dh[0]) {
            double deg = atof(dh);
            for (int i = 0; i < sc->itemCount; i++) {
                DrawItem *it = &sc->item[i];
                if (strncmp(it->name, "DOOR_HID", 8) != 0) continue;
                mat4 M = it->model;
                /* glTF rot y = -engine rot y under (x,-y,-z) */
                double a = -deg * 3.14159265358979323846 / 180.0;
                float c = (float)cos(a), s = (float)sin(a);
                M.m[0] = c;  M.m[4] = 0.0f; M.m[8]  = s;
                M.m[1] = 0;  M.m[5] = 1.0f; M.m[9]  = 0;
                M.m[2] = -s; M.m[6] = 0.0f; M.m[10] = c;
                it->model = M;
            }
        }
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
 * per-site polarity (v27.2, audit D1, cites refreshed W206:
 * map0_s00_2.c:1232 !Get(24) and map1_s01.c:1209 !Get(76) are
 * DRIVE-WHILE-CLEAR — the wheelchair wheel and the reception rattle are
 * LIVE at engine-fresh; the SET-polarity set is 129/168/320
 * (map1_s05.c:336, map2_s00.c:2082, map4_s03.c:1686); 324/452/453 are
 * ALSO drive-while-CLEAR (map4_s03.c:1631, map6_s04_2.c:3493/:3499) —
 * the old "129/168/320/324/452/453 stay drive-when-SET" list was wrong
 * for those three). Cutscene/gated drivers idle at their
 * authored rot0 pose (engine-true). --anims-demo forces every gate open
 * (the cutscene state) exactly like the v27 behavior. */
static int anim_gate_on(const Sh1x *sx, const Sh1xPropAnim *a) {
    /* v31.4 (17-FIX1): MANIFEST-level entries (non-numeric pos) are
     * overlay-level — the room-cell chunk gate does not apply to them
     * (the ripper's consumer contract, ipd2gltf.py _room_prop_anims:
     * "consumers render the driver effects regardless of room cell —
     * the engine updates them per overlay, not per room"). The engine's
     * own gate for the TVs is the PLAYER-position PLAYER_IN_MAP_CHUNK
     * (3|4, 1) test (func_800DA3E0, map4_s03.c:1779-1780) — a spatial gate the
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

