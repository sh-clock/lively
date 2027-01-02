/* ====================================================================
 * sh1_vcam.c — the game's PER-TICK CAMERA RUNTIME (W82, branch w82-camsys)
 *
 * WHAT THIS IS: the engine's own camera system, ported tick for tick in
 * the engine's fixed point — the code that runs ONCE PER GAME TICK from
 * vcMoveAndSetCamera (vc_util.c:85-172; the per-tick
 * system fires via vcExecCamera() at :149): the near-road array build, the
 * cur-road selection WITH hysteresis, the ideal camera position, the
 * clamped target movement, the spring/velocity follow of the camera, the
 * base + offset angle smoothing, the camera matrix and the per-frame lens
 * flare read. tools/camera_roads.py is the SETTLED (converged) derivation
 * of the same system; this file is the DYNAMICS that converge to it (the
 * convergence is measured by tools/tests/vcam_convergence.py).
 *
 * STRUCTURE:
 *   A. fixed-point helpers (fixed_point.h / arithmetic.h / math.h macros)
 *   B. libgte primitives the decomp links but does not ship (documented
 *      semantics; the decomp's own libkmath Math_RotMatrixZxyNeg is the
 *      PoC's register-exact port sh1x_rot_matrix_zxy_neg, sh1_render.c)
 *   C. the vw_calc.c spring/velocity + angle family (verbatim)
 *   D. the vc_main.c system (verbatim, in vcExecCamera call order)
 *   E. the PoC runtime glue: the --vcam mode (Harry from the camdat track
 *      or a static spot, the GLB SH1X.cameras.zones road table, the
 *      engine matrix -> glTF camera pose, the per-tick lens flare read)
 *
 * FRAME: everything in D runs in the DECOMP world frame — Y-DOWN, metres
 * in q19.12, yaw 0 = +Z / 90 = +X. The glue (E) maps the PoC's glTF
 * frame with the exact axis map the ripper uses ((x, -y, -z), ipd2gltf.py)
 * at both ends, exactly like tools/camera_roads.py.
 * ==================================================================== */
#include "sh1_log.h" /* W155: the canonical log law */
#include "sh1_vcam.h"

/* ====================================================================
 * A. FIXED-POINT HELPERS (include/bodyprog/math/fixed_point.h,
 *    arithmetic.h, math.h) — the exact truncating semantics
 * ==================================================================== */
#define VC_Q12_SHIFT 12
/* TO_FIXED(x, shift) = (s32)((x) * (1 << shift)) — the float multiply is
 * single precision on the PSX (MIPS fp32) and truncates toward zero:
 * Q12(0.3f) = (s32)(1228.8) = 1228, Q12(-0.8f) = -3276. */
#define VC_Q12F(f)        ((int32_t)((float)(f) * 4096.0f))
#define VC_Q4F(f)         ((int32_t)((float)(f) * 16.0f))
/* Q12_ANGLE(deg) = (q3_12)Q12((deg) / 360.0f) (fixed_point.h:450-451):
 * the division is a float, the product truncates: 64.8 deg -> 737. */
#define VC_ANGF(deg)      ((int32_t)((float)(deg) / 360.0f * 4096.0f))
#define VC_Q8_CLAMPED(x)  VC_CLAMP((int32_t)((float)(x) * 256.0f), 0, 255)
#define VC_Q8_ANGLEF(deg) VC_Q8_CLAMPED((float)(deg) / 360.0f)
/* W87-E2 (UBSAN): the decomp's Q4_TO_Q12/Q8_TO_Q12 are raw << shifts
 * (fixed_point.h:335-360) — the Q4/Q8 fields they feed are SIGNED (road
 * rects on the negative-coordinate maps: THRF9FD lim_rd.min_hx = -248 m =
 * Q4 -3968), and a left shift of a negative s32 is UB in ISO C (C11
 * 6.5.7; UBSAN -fsanitize=undefined fires on every --vcam render of such
 * a room: sh1_vcam.c:563-570 rd/sw loads read -176/-144/-333...). The
 * PoC's own doctrine for the exact same class (the Q12_ANGLE_NORM_S note
 * below + R2_ANGNORM, sh1_playback_selfview.c:165): the unsigned-shift
 * idiom keeps the engine's exact wrap bit pattern, defined on every
 * host — byte-identical output on every validated build.             */
#define VC_Q4_TO_Q12(x)   ((int32_t)((uint32_t)(int32_t)(x) << 8))
#define VC_Q12_TO_Q4(x)   ((int32_t)(x) >> 8)
#define VC_Q8_TO_Q12(x)   ((int32_t)((uint32_t)(int32_t)(x) << 4))
#define VC_Q12_TO_Q8(x)   ((int32_t)(x) >> 4)
/* Q12_ANGLE_FROM_Q8(angle) (fixed_point.h:471) = (q3_12)Q8_TO_Q12(angle) =
 * (q3_12)((angle) << (Q12_SHIFT - Q8_SHIFT)) = (q3_12)((s8)angle << 4):
 * the q0_8 angle byte sign-extended (240 = -16 -> -256 == 337.5 deg) then
 * scaled 256 -> 4096. (W84 fix: the W82 port shifted by 8 — the Q8_SHIFT
 * value, not the Q12-Q8 difference — which folded every table angle onto a
 * multiple of 256: FIX_ANG 337.5/296.72 deg read as 0/67.5 deg.)          */
/* W87-E2 (UBSAN): the (s8)angle << 4 can shift a NEGATIVE q0_8 (table
 * fix_ang bytes 128..255 are the 180..354 deg angles — e.g. 208 = -48 ->
 * the HP0001 z18 FIX_ANG 296.72 deg); the unsigned idiom again — same
 * wrap bit pattern, defined everywhere. */
#define VC_Q12_ANGLE_FROM_Q8(a) ((int32_t)((uint32_t)(int8_t)(a) << 4))   /* (q3_12)Q8_TO_Q12(angle) */
#define VC_FP_FROM(x, shift) ((x) >> (shift))
#define VC_MIN(a, b)      (((a) < (b)) ? (a) : (b))
#define VC_MAX(a, b)      (((a) > (b)) ? (a) : (b))
#define VC_CLAMP(x, lo, hi) (((x) < (lo)) ? (lo) : (((x) > (hi)) ? (hi) : (x)))
#define VC_CLAMP_LOW(x, lo)  (((x) < (lo)) ? (lo) : (x))
#define VC_CLAMP_HIGH(x, hi) (((x) > (hi)) ? (hi) : (x))
#define VC_ABS(x)         (((x) < 0) ? -(x) : (x))
#define VC_LIMIT_RANGE(x, l, h) ((x) = ((x) < (l) ? (l) : (x) > (h) ? (h) : (x)))  /* libgpu.h:77 */
#define VC_NO_VALUE       (-1)
#define VC_INT_MAX_Q12    ((int32_t)0x7fffffff)
/* Q12_MULT (fixed_point.h:177): FP_MULTIPLY = ((a)*(b)) >> 12 — a 32-bit
 * product (the compiler emits mult/mflo, the high word is dropped) then an
 * ARITHMETIC shift (sra). The product is formed on uint32 to keep the exact
 * wrap bit pattern, then read back as the signed s32 mflo holds BEFORE the
 * shift. (W84 fix: the W82 port shifted the unsigned word — a LOGICAL shift —
 * so every negative product came back as ~2^20 + |p>>12|: Q12_MULT(1360,
 * -1000) read 1048243 instead of -333. Visible as the FIX_ANG watch target
 * landing 4096 m off the camera on any yaw with a negative sine, and it
 * would have broken the through-door offset_forward term below.)           */
static inline int32_t vc_q12_mult(int32_t a, int32_t b) {
    int32_t mflo = (int32_t)((uint32_t)(a) * (uint32_t)(b));
    return mflo >> VC_Q12_SHIFT;
}
/* Q12_MULT_PRECISE / Math_MulFixed (fixed_point.h:196, player_control.c:9367):
 * the 64-bit product shifted arithmetically; Math_MulFixed's
 * (hi << (32-shift)) | (lo >> shift) is the same low 32 bits. */
static inline int32_t vc_mul_fixed(int32_t a, int32_t b, int32_t shift) {
    return (int32_t)(((int64_t)a * (int64_t)b) >> shift);
}
static inline int32_t vc_q12_mult_precise(int32_t a, int32_t b) {
    return vc_mul_fixed(a, b, VC_Q12_SHIFT);
}
/* Math_MultiplyFloatPrecise(a, b, shift) = Math_MulFixed(a, TO_FIXED(b, shift), shift) */
static inline int32_t vc_mul_float_precise(int32_t a, float b, int32_t shift) {
    return vc_mul_fixed(a, (int32_t)((float)b * (float)(1 << shift)), shift);
}
/* DIV_FAST(a, b) (arithmetic.h:168-178): a >> log2(b) for the power-of-two
 * divisor set {2,4,8,16,32,64,128,256}; any OTHER divisor (or 0) shifts by
 * 0 — the identity (a >> 0 == a). The old port's default (a / b, and 0 for
 * b == 0) was a C-division fallback, NOT the engine's shift-0 fallback: for
 * every call site today b == 2 (a >> 1 either way — zero behavior change),
 * but a future 16..256 call would have hit the trunc-vs-floor split (a/b
 * rounds toward zero; a >> 4 floors for negative odd a) and b == 0 would
 * have read 0 instead of the engine's a. Now verbatim. */
static inline int32_t vc_div_fast(int32_t a, int32_t b) {
    switch (b) {
    case 2:   return a >> 1;
    case 4:   return a >> 2;
    case 8:   return a >> 3;
    case 16:  return a >> 4;
    case 32:  return a >> 5;
    case 64:  return a >> 6;
    case 128: return a >> 7;
    case 256: return a >> 8;
    default:  return a;  /* arithmetic.h:178 — the 0-shift fallback */
    }
}
/* Q12_ANGLE_NORM_S (fixed_point.h:489): ((angle) << 20) >> 20 — the
 * signed 12-bit wrap. The signed <<20 is UB in C; the unsigned-shift idiom
 * keeps the exact bit pattern (the R2 port's rule). */
static inline int32_t vc_ang_norm_s(int32_t a) {
    return (int32_t)((uint32_t)(a) << 20) >> 20;
}
/* Math_AngleNormalize (math.h:316) */
static inline int32_t vc_angle_normalize(int32_t a) { return vc_ang_norm_s(a); }
/* Q12_ANGLE_NORM_U (fixed_point.h:497) */
static inline int32_t vc_ang_norm_u(int32_t a) { return a & 0xFFF; }
/* the q3_12 storage of SVECTOR / q3_12 fields (s16) */
static inline int16_t vc_s16(int32_t v) { return (int16_t)v; }

/* ====================================================================
 * B. LIBGTE PRIMITIVES the decomp links in but ships no source for
 *
 * ratan2 / SquareRoot0 / Square0 / ApplyMatrixSV / TransposeMatrix /
 * MulMatrix0 / MulMatrix2 are PSYQ libgte (libgte.h:266-295, :446). Their
 * documented semantics are implemented here in integer Q12:
 *   ratan2(y, x)      the 12-bit angle of the direction (x, y) — the PoC
 *                     policy (r2_ratan2, sh1_playback_selfview.c): atan2f
 *                     truncated onto the 4096 circle, returned SIGNED
 *                     ([-2048, 2047]). DEVIATION, documented: libgte's
 *                     ratan2 is documented 0..4095; the decomp compares
 *                     its result against 0 / negative angles directly
 *                     (vcMakeNewBaseCamAng :2725/:2734 `angle < 0`
 *                     — the base PITCH sign) with no Math_AngleNormalize
 *                     in between, which is only meaningful for a signed
 *                     return; the SETTLE cameras look DOWN at Harry (the
 *                     target below the camera), so the sign must work.
 *                     The remaining consumers are sin/cos (mod 4096) or
 *                     normalized differences — identical either way —
 *                     EXCEPT the gimbal-equality tests (vwMatrixToAngleYXZ
 *                     :446/:449, vw_calc.c:247/:252: ang->vx ==
 *                     Q12_ANGLE(90.0f)/(-90.0f)): a hypothetical unsigned
 *                     0..4095 ratan2 would read -90 deg as 3072 and miss
 *                     the -90 branch, so the equality class needs the
 *                     signed form too (W232-A)
 *   SquareRoot0(a)   floor(sqrt(a)) on u32 (the GTE unsigned sqrt).
 *   ApplyMatrixSV    v1 = M * v0 per row, >> 12 (truncation), s16 stores.
 *   TransposeMatrix  m1 = m0^T (the t vector is cleared).
 *   MulMatrix0/2     the textbook row-by-column product with >> 12
 *                     truncation (m2 = m0*m1 / m1 = m0*m1); the decomp's
 *                     composition algebra (vcRenewalBaseCamAngAndAdjust-
 *                     OfsCamAng: ofs' = newB^T*oldB*ofs) fixes the order.
 * ==================================================================== */
static int32_t vc_ratan2(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    double a = atan2((double)y, (double)x);
    int32_t r = (int32_t)(a / (M_PI * 2.0) * 4096.0);   /* trunc toward 0 */
    return vc_ang_norm_s(r);
}
static uint32_t vc_sqrt0(uint32_t a) {
    /* exact integer floor(sqrt(a)): the double sqrt then a correction */
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}
/* Square0 (libgte): v1 = (v0.vx^2, v0.vy^2, v0.vz^2) — 32-bit products */
static void vc_square0(int32_t v[3]) {
    v[0] = (int32_t)((uint32_t)v[0] * (uint32_t)v[0]);
    v[1] = (int32_t)((uint32_t)v[1] * (uint32_t)v[1]);
    v[2] = (int32_t)((uint32_t)v[2] * (uint32_t)v[2]);
}
static void vc_apply_matrix_sv(const VcMatrix *m, int32_t v[3]) {
    int32_t x = v[0], y = v[1], z = v[2];
    for (int i = 0; i < 3; i++)
        v[i] = vc_s16((m->m[i][0] * x + m->m[i][1] * y + m->m[i][2] * z) >> 12);
}
static void vc_transpose_matrix(const VcMatrix *m0, VcMatrix *m1) {
    VcMatrix r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r.m[i][j] = m0->m[j][i];
    r.t[0] = r.t[1] = r.t[2] = 0;
    *m1 = r;
}
static void vc_mul_matrix(const VcMatrix *m0, const VcMatrix *m1, VcMatrix *m2) {
    /* only the 3x3 is written — the destination's t[] is left as the caller
     * set it: vcMakeCamMatAndCamAngByBaseAngAndOfsAng stores cam_pos into
     * cam_mat.t BEFORE MulMatrix0 and the view system reads it back as the
     * camera position afterwards (vc_main.c:2878-2884, vwSetViewInfo-
     * DirectMatrix :2892-2930); an aliasing m0/m1 == m2 is handled through
     * the local copy                                                    */
    int16_t r[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r[i][j] = vc_s16((m0->m[i][0] * m1->m[0][j] +
                              m0->m[i][1] * m1->m[1][j] +
                              m0->m[i][2] * m1->m[2][j]) >> 12);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            m2->m[i][j] = r[i][j];
}
/* Math_RotMatrixZxyNeg (libkmath.s:360-384) == the PoC's register-exact
 * port; the result is the camera WORLD matrix Ry(vy)*Rx(vx)*Rz(vz)
 * (sh1_render.c v27.2 B-1, verified against pure-axis + mixed probes). */
static void vc_rot_matrix_zxy_neg(const VcSVec *rot, VcMatrix *mat) {
    int m9[9];
    int rotQ12[3] = { rot->vx, rot->vy, rot->vz };
    sh1x_rot_matrix_zxy_neg(rotQ12, m9);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            mat->m[i][j] = vc_s16(m9[i * 3 + j]);
    mat->t[0] = mat->t[1] = mat->t[2] = 0;
}
static const VcMatrix vc_identity_matrix = {
    {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, {0, 0, 0}   /* GsIDMATRIX */
};

/* Math_Sin / Math_Cos (libkmath.s:19-57): the raw g_SineTable lookups */
static int32_t vc_sin(int32_t a) { return sh_math_sin(a); }
static int32_t vc_cos(int32_t a) { return sh_math_cos(a); }

/* Math_MagnitudeShiftGet (player_control.c:9390) */
static int32_t vc_magnitude_shift_get(int32_t mag) {
    if (mag < VC_Q12F(4.0f)) return 0;
    if (mag > (VC_Q12F(64.0f) - 1)) {
        if (mag > (VC_Q12F(1024.0f) - 1)) return VC_Q12_SHIFT;
        return 8;
    }
    return 4;
}
/* vwRet3DLength (vc_main.c:2944) — the overflow-safe 3D magnitude, q19.12 */
static int32_t vc_ret_3d_length(int32_t x, int32_t y, int32_t z) {
    int32_t mag   = VC_MAX(VC_MAX(VC_ABS(x), VC_ABS(y)), VC_ABS(z));
    int32_t shift = vc_magnitude_shift_get(mag);
    x >>= shift; y >>= shift; z >>= shift;
    /* Math_Vector3MagCalc = SquareRoot0(SQUARE(x)+SQUARE(y)+SQUARE(z)) */
    return (int32_t)vc_sqrt0((uint32_t)x * (uint32_t)x + (uint32_t)y * (uint32_t)y +
                             (uint32_t)z * (uint32_t)z) << shift;
}
/* ---- the engine globals the camera reads (game.h / screen/data.h) ----- */
/* g_DeltaTime — W103-C: the engine's own law is VARIABLE with the frame
 * load (game_main.c:287-293):
 *     vCount     = MIN(GsGetVcount(), H_BLANKS_PER_FRAME_MIN);   // 1052 = 4 VBlanks
 *     g_DeltaTime = Q12_MULT(vCount, H_BLANKS_Q12_TO_SEC_SCALE); // vCount * 1063 >> 12
 * GsGetVcount() is the HBLANK count since the previous frame's
 * GsClearVcount (the measured wall-clock frame duration), so a frame that
 * overruns its 2-VBlank slot reads a LARGER dt, capped at the 4-VBlank
 * V_BLANKS_MAX stall frame (1052 hblanks -> 273). The value here is the
 * LAST tick's (set per tick by vcam_set_step_dt below); 136 is the
 * nominal steady state (526 hblanks at the in-game interval 2).         */
static int32_t g_vc_delta_time = 136;     /* g_DeltaTime (the last tick's; nominal 526 hblanks * 1063 >> 12) */
static int32_t g_vc_screen_width = 320;   /* g_GameWork.gsScreenWidth (SCREEN_WIDTH, data.h:11) */
static int32_t g_vc_screen_height = 224;  /* g_GameWork.gsScreenHeight (FRAMEBUFFER_HEIGHT_PROGRESSIVE NTSC, draw.c:35) */
#define VC_SCREEN_GEOM_DIST  g_vc_screen_height   /* SCREEN_GEOM_DIST (data.h:49, NTSC) */
#define VC_TIMESTEP_60_FPS   VC_Q12F(1.0f / 60.0f) /* 68 */

/* W103-C — vcam_set_step_dt: THE ENGINE'S OWN g_DeltaTime LAW applied to
 * this tick's step (MainLoop's per-frame computation, game_main.c:
 *   #define H_BLANKS_PER_SECOND               15780              // :130
 *   #define H_BLANKS_PER_TICK                 (H_BLANKS_PER_SECOND / TICKS_PER_SECOND)        // 263 :131
 *   #define H_BLANKS_PER_FRAME_MIN            (H_BLANKS_PER_SECOND / TICKS_PER_SECOND_MIN)    // 1052 :133
 *   #define H_BLANKS_Q12_TO_SEC_SCALE         (s32)(H_BLANKS_TO_SEC_CONVERSION_FACTOR * (float)Q12(1.0f))   // 1063 :134
 *   #define V_BLANKS_MAX                      4                  // :136
 *   vCount     = MIN(GsGetVcount(), H_BLANKS_PER_FRAME_MIN);   // :287
 *   g_DeltaTime = Q12_MULT(vCount, H_BLANKS_Q12_TO_SEC_SCALE); // :292
 * ). The PoC's frame grid feeds the law the tick's step time in the same
 * hblank units the VSync counter measures (H_BLANKS_PER_SECOND 15780 =
 * 60 x 263): the nominal whole tick 1/30 s = 526 hblanks -> dt 136 (the
 * pre-W103 constant — every deterministic path bit-identical), the 2-tick
 * stall frame the particle path already runs (live_advance v43 E-09-4,
 * sh1_preview.c) 1052 -> 273 (the same value that path's own comment
 * cites). No new dt law is invented — the vCount source is the only
 * substitution (the engine measures the real frame; the PoC's grid is
 * the deterministic analog of "the frame fit its slot").                  */
#define VC_H_BLANKS_PER_SECOND      15780.0   /* game_main.c:130 */
#define VC_H_BLANKS_PER_FRAME_MIN   1052      /* game_main.c:133 (H_BLANKS_PER_SECOND / TICKS_PER_SECOND_MIN) */
#define VC_H_BLANKS_Q12_TO_SEC_SCALE 1063     /* game_main.c:134 (0.25956907477f * 4096, truncated) */
static void vcam_set_step_dt(double stepSec) {
    int32_t vCount = (int32_t)(stepSec * VC_H_BLANKS_PER_SECOND + 0.5);
    if (vCount > VC_H_BLANKS_PER_FRAME_MIN) vCount = VC_H_BLANKS_PER_FRAME_MIN;
    g_vc_delta_time = vc_q12_mult(vCount, VC_H_BLANKS_Q12_TO_SEC_SCALE);
}
#undef VC_H_BLANKS_PER_SECOND
#undef VC_H_BLANKS_PER_FRAME_MIN
#undef VC_H_BLANKS_Q12_TO_SEC_SCALE

/* ====================================================================
 * C. THE vw_calc.c FAMILY (verbatim)
 * ==================================================================== */

/* vwRenewalXZVelocityToTargetPos (vw_calc.c:17-78, 0x80048F28) */
static void vw_renewal_xz_velocity_to_target_pos(int32_t *velo_x, int32_t *velo_z,
                                                 const int32_t now_pos[3], const int32_t tgt_pos[3],
                                                 int32_t tgt_r, int32_t accel, int32_t total_max_spd,
                                                 int32_t dec_forwd_lim_spd, int32_t dec_accel_side) {
    int32_t cam2tgt_ang_y;
    int32_t ang_y;
    int32_t add_spd;
    int32_t spd;
    int32_t to_tgt_dist;
    int32_t lim_spd;
    int32_t deltaZ;
    int32_t deltaX;

    cam2tgt_ang_y = vc_ratan2(tgt_pos[0] - now_pos[0], tgt_pos[2] - now_pos[2]);

    /* `ratan2(*velo_x, *velo_z)` result unused (vw_calc.c:51) */
    add_spd  = vc_mul_fixed(accel, g_vc_delta_time, VC_Q12_SHIFT);
    *velo_x += vc_q12_mult(add_spd, vc_sin(cam2tgt_ang_y));
    *velo_z += vc_q12_mult(add_spd, vc_cos(cam2tgt_ang_y));

    lim_spd = vc_ret_3d_length(*velo_x, VC_Q12F(0.0f), *velo_z);
    if (total_max_spd < lim_spd) {
        spd   = lim_spd - total_max_spd;
        ang_y = vc_ratan2(*velo_x, *velo_z);
        *velo_x -= vc_mul_fixed(spd, vc_sin(ang_y), VC_Q12_SHIFT);
        *velo_z -= vc_mul_fixed(spd, vc_cos(ang_y), VC_Q12_SHIFT);
    }

    deltaX       = tgt_pos[0] - now_pos[0];
    deltaZ       = tgt_pos[2] - now_pos[2];
    {
        int32_t to_tgt_ang_y = vc_ratan2(deltaX, deltaZ);
        to_tgt_dist  = vc_mul_fixed(dec_forwd_lim_spd,
                                    vc_ret_3d_length(deltaX, VC_Q12F(0.0f), deltaZ) - tgt_r,
                                    VC_Q12_SHIFT);
        if (to_tgt_dist < VC_Q12F(0.0f)) to_tgt_dist = VC_Q12F(0.0f);

        /* vwLimitOverLimVector (vw_calc.c:80-95, 0x8004914C) */
        {
            int32_t lim_spd_dir_x = vc_sin(to_tgt_ang_y);
            int32_t lim_spd_dir_z = vc_cos(to_tgt_ang_y);
            int32_t over_spd = (vc_mul_fixed(*velo_x, lim_spd_dir_x, VC_Q12_SHIFT) +
                                vc_mul_fixed(*velo_z, lim_spd_dir_z, VC_Q12_SHIFT)) - to_tgt_dist;
            if (over_spd > VC_Q12F(0.0f)) {
                *velo_x -= vc_mul_fixed(over_spd, lim_spd_dir_x, VC_Q12_SHIFT);
                *velo_z -= vc_mul_fixed(over_spd, lim_spd_dir_z, VC_Q12_SHIFT);
            }
        }
        /* vwDecreaseSideOfVector (vw_calc.c:97-126) */
        {
            int32_t dec_val = vc_mul_fixed(dec_accel_side, g_vc_delta_time, VC_Q12_SHIFT);
            int32_t max_side_vec_len = to_tgt_dist >> 1;
            int32_t dir_ang_y = to_tgt_ang_y;
            int32_t perp = dir_ang_y + VC_ANGF(90.0f);
            int32_t temp_s1, var_s1;
            var_s1  = vc_mul_fixed(*velo_x, vc_sin(perp), VC_Q12_SHIFT) +
                      vc_mul_fixed(*velo_z, vc_cos(perp), VC_Q12_SHIFT);
            temp_s1 = var_s1;
            var_s1  = VC_CLAMP(var_s1, -max_side_vec_len, max_side_vec_len);
            if (dec_val < var_s1) {
                var_s1 = var_s1 - dec_val;
            } else if (var_s1 >= -dec_val) {
                var_s1 = VC_Q12F(0.0f);
            } else {
                var_s1 = var_s1 + dec_val;
            }
            *velo_x += vc_mul_fixed(var_s1 - temp_s1, vc_sin(perp), VC_Q12_SHIFT);
            *velo_z += vc_mul_fixed(var_s1 - temp_s1, vc_cos(perp), VC_Q12_SHIFT);
        }
    }
}

/* vwRetNewVelocityToTargetVal (vw_calc.c:128-171, 0x8004914C family) */
static int32_t vw_ret_new_velocity_to_target_val(int32_t now_spd, int32_t mv_pos, int32_t tgt_pos,
                                                 int32_t accel, int32_t total_max_spd,
                                                 int32_t dec_val_lim_spd) {
    int32_t pos_diff    = tgt_pos - mv_pos;
    int32_t new_spd;
    int32_t abs_pos_diff;
    int32_t spd_lim;
    int32_t result_spd;

    if (pos_diff >= VC_Q12F(0.0f))
        new_spd = vc_mul_fixed(accel, g_vc_delta_time, VC_Q12_SHIFT) + now_spd;
    else
        new_spd = now_spd - vc_mul_fixed(accel, g_vc_delta_time, VC_Q12_SHIFT);

    new_spd      = VC_CLAMP(new_spd, -total_max_spd, total_max_spd);
    abs_pos_diff = (pos_diff < VC_Q12F(0.0f)) ? -pos_diff : pos_diff;
    spd_lim      = vc_mul_fixed(dec_val_lim_spd, abs_pos_diff, VC_Q12_SHIFT);

    if (pos_diff >= VC_Q12F(0.0f)) {
        result_spd = spd_lim;
        if (result_spd >= new_spd) result_spd = new_spd;
        new_spd = result_spd;
    } else {
        result_spd = -spd_lim;
        if (result_spd < new_spd) result_spd = new_spd;
        new_spd = result_spd;
    }
    return new_spd;
}

/* vwRetNewAngSpdToTargetAng (vw_calc.c:173-177, 0x80049464) */
static int32_t vw_ret_new_ang_spd_to_target_ang(int32_t now_ang_spd, int32_t now_ang, int32_t tgt_ang,
                                                int32_t accel_spd, int32_t total_max_ang_spd,
                                                int32_t dec_val_lim_spd) {
    return vw_ret_new_velocity_to_target_val(now_ang_spd, VC_Q12F(0.0f),
                                             VC_ANGF(0.0f) + vc_ang_norm_s(tgt_ang - now_ang),
                                             accel_spd, total_max_ang_spd, dec_val_lim_spd);
}

/* vwAngleToVector (vw_calc.c:851-859, 0x8004A66C) */
static void vw_angle_to_vector(int32_t vec[3], const VcSVec *ang, int32_t r) {
    int32_t entou_r = vc_q12_mult(r, vc_cos(ang->vx));       /* 2D radius on XZ */
    vec[1] = vc_q12_mult(-r, vc_sin(ang->vx));
    vec[0] = vc_q12_mult(entou_r, vc_sin(ang->vy));
    vec[2] = vc_q12_mult(entou_r, vc_cos(ang->vy));
}

/* vwVectorToAngle (vw_calc.c:861-876, 0x8004A714) */
static int32_t vw_vector_to_angle(VcSVec *ang, const int32_t vec_in[3]) {
    int32_t localVec[3] = { vec_in[0], vec_in[1], vec_in[2] };
    int32_t ret_r;
    vc_square0(localVec);
    ret_r = (int32_t)vc_sqrt0((uint32_t)(localVec[0] + localVec[1] + localVec[2]));
    ang->vx = vc_s16(vc_ratan2(-vec_in[1], vc_sqrt0((uint32_t)(localVec[0] + localVec[2]))));
    ang->vy = vc_s16(vc_ratan2(vec_in[0], vec_in[2]));
    ang->vz = vc_s16(VC_ANGF(0.0f));
    return ret_r;
}

/* vwMatrixToAngleYXZ (vw_calc.c:239-262, 0x800495D4) */
static void vw_matrix_to_angle_yxz(VcSVec *ang, const VcMatrix *mat) {
    uint32_t r_xz = vc_sqrt0((uint32_t)mat->m[0][2] * (uint32_t)mat->m[0][2] +
                             (uint32_t)mat->m[2][2] * (uint32_t)mat->m[2][2]);
    ang->vx = vc_s16(vc_ratan2(-mat->m[1][2], (int32_t)r_xz));
    if (ang->vx == VC_ANGF(90.0f)) {
        ang->vz = vc_s16(VC_ANGF(0.0f));
        ang->vy = vc_s16(vc_ratan2(mat->m[0][1], mat->m[2][1]));
    } else if (ang->vx == VC_ANGF(-90.0f)) {
        ang->vz = vc_s16(VC_ANGF(0.0f));
        ang->vy = vc_s16(vc_ratan2(-mat->m[0][1], -mat->m[2][1]));
    } else {
        ang->vz = vc_s16(vc_ratan2(mat->m[1][0], mat->m[1][1]));
        ang->vy = vc_s16(vc_ratan2(mat->m[0][2], mat->m[2][2]));
    }
}

/* vwOresenHokan (vw_calc.c:878-919, 0x8004A7C8) — the PoC's port
 * (fx_oresen_hokan, sh1_lens_flare.c) is reused for the tables; NOT
 * strictly verbatim: the reused function carries its own annotated
 * degenerate-span guard (kukanW <= 0 -> dat[0]) which the engine's
 * vw_calc.c:897 straight-line form lacks (a kukan_w of 0 divides by
 * zero there) — unreachable at every call site (all spans positive). */

/* ====================================================================
 * D. THE vc_main.c SYSTEM (verbatim)
 * ==================================================================== */
#define VC_MIN_IN_ROAD_DIST VC_Q12F(1.0f)   /* vc_main.c:13 */

/* vcNullRoadArray (screen/data.c:18-49) + vcNullNearRoad (vc_main.c:19-28) */
static const VcRoadData vc_null_road_array[2] = {
    { { -7680, 7680, -7680, 7680 }, { -7680, 7680, -7680, 7680 },   /* Q8(-30) in the q11_4 fields */
      VC_RD_NOFLAG, VC_AREA_WIDE, VC_RD_TYPE_ROAD, VC_MV_SELF_VIEW,
      VC_Q4F(6.0f), VC_Q4F(-6.0f), VC_Q4F(0.5f), 1 /* LensFlareType_Custom */, VC_MV_CHASE,
      VC_Q8_ANGLEF(0.0f), VC_Q8_ANGLEF(0.0f) },
    { { 0, 0, 0, 0 }, { 0, 0, 0, 0 },
      VC_RD_END_DATA_F, VC_AREA_TINY, VC_RD_TYPE_ROAD, VC_MV_CHASE,
      0, 0, 0, 0, VC_MV_CHASE, 0, 0 }
};
static const VcNearRoadData vc_null_near_road = {
    &vc_null_road_array[0],
    VC_RD_DIR_Z, 0, 0, 0, 0,
    { VC_Q4F(3616.0f), VC_Q4F(480.0f), VC_Q4F(3616.0f), VC_Q4F(480.0f) },
    { VC_Q4F(3616.0f), VC_Q4F(480.0f), VC_Q4F(3616.0f), VC_Q4F(480.0f) }
};

/* the move parameters (vc_main.c:31-65) */
static const VcWatchMvParam deflt_watch_mv_prm = { VC_Q12F(1.2f), VC_Q12F(2.2f), VC_Q12F(0.22f), VC_Q12F(0.7f) };
static const VcWatchMvParam self_view_watch_mv_prm = { VC_Q12F(1.68f), VC_Q12F(3.08f), VC_Q12F(0.44f), VC_Q12F(1.4f) };
static const VcCamMvParam cam_mv_prm_user = { VC_Q12F(10.0f), VC_Q12F(3.0f), VC_Q12F(6.0f), VC_Q12F(2.0f) };
static const int32_t excl_r_ary[9] = {
    VC_Q12F(4.0f), VC_Q12F(4.0f), VC_Q12F(3.7f), VC_Q12F(3.2f), VC_Q12F(2.7f),
    VC_Q12F(2.3f), VC_Q12F(1.9f), VC_Q12F(1.5f), VC_Q12F(1.3f)
};
static VcWatchMvParam vc_watch_mv_prm_st;   /* vcWatchMvPrmSt */
static int32_t vc_self_view_timer;          /* vcSelfViewTimer */
static VcWork vc_work;                      /* vcWork — the single engine workspace */

static void Vc_CurNearRoadSet(VcWork *w, const VcNearRoadData *road) {
    w->cur_near_road = *road;
}
static void Vc_FlagClear(int32_t flags) { vc_work.flags &= ~(uint32_t)flags; }
static void Vc_FlagSet(int32_t flags)   { vc_work.flags |= (uint32_t)flags; }

/* vcInitVCSystem (vc_main.c:67-88, 0x80080940) */
static void vc_init_system(const VcRoadData *vc_road_ary_list) {
    vc_work.view_cam_active_f = 0;
    vc_work.vc_road_ary_list  = (vc_road_ary_list == NULL) ? vc_null_road_array : vc_road_ary_list;
    Vc_CurNearRoadSet(&vc_work, &vc_null_near_road);
    vc_work.old_cam_excl_area_r = VC_NO_VALUE;
    vc_work.watch_tgt_max_y     = VC_Q12F(30.0f);
    vc_work.updateLookAtPoint   = 0;
    vc_work.updateLookAtMat     = 0;
}
/* vcStartCameraSystem (vc_main.c:90-101, 0x800809DC) */
static void vc_start_camera_system(void) {
    vc_work.view_cam_active_f = 1;
    vc_work.updateLookAtPoint = 0;
    vc_work.updateLookAtMat   = 0;
    vc_work.geom_screen_dist  = vc_s16(VC_SCREEN_GEOM_DIST);
}
/* Vc_LensFlareTypeGet (vc_main.c:108-111, 0x80080A10) — the per-frame read */
static int32_t Vc_LensFlareTypeGet(void) {
    return vc_work.cur_near_road.road_p->lens_flare;
}
/* vcSetFirstCamWork (vc_main.c:123-147, 0x80080A4C) */
static void vc_set_first_cam_work(const int32_t cam_pos[3], int32_t chara_eye_ang_y, int use_through_door_cam_f) {
    vc_work.ofs_cam_ang_spd.vx = 0; vc_work.ofs_cam_ang_spd.vy = 0; vc_work.ofs_cam_ang_spd.vz = 0;
    vc_work.flags = VC_WARP_CAM_F | VC_WARP_WATCH_F | VC_WARP_CAM_TGT_F;
    vc_work.cam_pos.vx = cam_pos[0]; vc_work.cam_pos.vy = cam_pos[1]; vc_work.cam_pos.vz = cam_pos[2];
    vc_work.cam_mv_ang_y = 0;
    vc_work.cam_velo.vx = vc_work.cam_velo.vy = vc_work.cam_velo.vz = 0;
    vc_work.cam_tgt_pos = vc_work.cam_pos;
    vc_work.cam_tgt_velo.vx = vc_work.cam_tgt_velo.vy = vc_work.cam_tgt_velo.vz = 0;
    vc_work.cam_mv_ang_y = 0;
    vc_work.cam_tgt_spd  = 0;
    vc_work.cam_chara2ideal_ang_y = vc_s16(vc_angle_normalize(chara_eye_ang_y + VC_ANGF(180.0f)));
    Vc_CurNearRoadSet(&vc_work, &vc_null_near_road);
    vc_work.through_door_activate_init_f = (uint8_t)use_through_door_cam_f;
    /* vcSetTHROUGH_DOOR_CAM_PARAM_in_VC_WORK(VC_TDSC_END) (vc_main.c:853-856) */
    vc_work.through_door.active_f = 0;
    vc_work.through_door.timer    = 0;
}
/* vcSetSubjChara (vc_main.c:272-290, 0x80080F14) */
static void vc_set_subj_chara(const int32_t chara_pos[3], int32_t chara_bottom_y, int32_t chara_top_y,
                              int32_t chara_grnd_y, const int32_t chara_head_pos[3],
                              int32_t chara_mv_spd, int32_t chara_mv_ang_y, int32_t chara_ang_spd_y,
                              int32_t chara_eye_ang_y, int32_t chara_eye_ang_wy, int32_t chara_watch_xz_r) {
    vc_work.chara_pos.vx = chara_pos[0]; vc_work.chara_pos.vy = chara_pos[1]; vc_work.chara_pos.vz = chara_pos[2];
    vc_work.chara_bottom_y   = chara_bottom_y;
    vc_work.chara_top_y      = chara_top_y;
    vc_work.chara_center_y   = vc_div_fast(chara_bottom_y + chara_top_y, 2);
    vc_work.chara_grnd_y     = chara_grnd_y;
    vc_work.chara_head_pos.vx = chara_head_pos[0]; vc_work.chara_head_pos.vy = chara_head_pos[1]; vc_work.chara_head_pos.vz = chara_head_pos[2];
    vc_work.chara_mv_spd     = chara_mv_spd;
    vc_work.chara_eye_ang_y  = vc_s16(chara_eye_ang_y);
    vc_work.chara_mv_ang_y   = vc_s16(chara_mv_ang_y);
    vc_work.chara_ang_spd_y  = vc_s16(chara_ang_spd_y);
    vc_work.chara_eye_ang_wy = vc_s16(chara_eye_ang_wy);
    vc_work.chara_watch_xz_r = chara_watch_xz_r;
}

/* vcGetXZSumDistFromLimArea (vc_main.c:2957-3037, 0x80085C80) */
static int32_t vc_get_xz_sum_dist_from_lim_area(int32_t *out_vec_x_p, int32_t *out_vec_z_p,
                                                int32_t chk_wld_x, int32_t chk_wld_z,
                                                int32_t lim_min_x, int32_t lim_max_x,
                                                int32_t lim_min_z, int32_t lim_max_z,
                                                int can_ret_minus_dist_f) {
    int32_t cntr_x, cntr_z, x_dist, z_dist, ret_dist;
    if (lim_max_x < chk_wld_x) {
        cntr_x = lim_max_x - chk_wld_x;
        *out_vec_x_p = cntr_x;
        x_dist = -cntr_x;
    } else if (chk_wld_x < lim_min_x) {
        x_dist = lim_min_x - chk_wld_x;
        *out_vec_x_p = x_dist;
    } else {
        *out_vec_x_p = 0;
        if (chk_wld_x >= ((lim_max_x + lim_min_x) >> 1)) x_dist = chk_wld_x - lim_max_x;
        else                                            x_dist = lim_min_x - chk_wld_x;
    }
    if (lim_max_z < chk_wld_z) {
        cntr_z = lim_max_z - chk_wld_z;
        *out_vec_z_p = cntr_z;
        z_dist = -cntr_z;
    } else if (chk_wld_z < lim_min_z) {
        z_dist = lim_min_z - chk_wld_z;
        *out_vec_z_p = z_dist;
    } else {
        *out_vec_z_p = 0;
        if (chk_wld_z >= ((lim_max_z + lim_min_z) >> 1)) z_dist = chk_wld_z - lim_max_z;
        else                                            z_dist = lim_min_z - chk_wld_z;
    }
    if (x_dist >= 0) {
        ret_dist = x_dist;
        if (z_dist >= 0) ret_dist += z_dist;
    } else {
        ret_dist = z_dist;
        if (ret_dist < 0 && ret_dist < x_dist) ret_dist = x_dist;
    }
    if (!can_ret_minus_dist_f && ret_dist < 0) ret_dist = 0;
    return ret_dist;
}

/* vcRetRoadUsePriority (vc_main.c:1048-1064, 0x8008227C) */
static int32_t vc_ret_road_use_priority(int32_t rd_type) {
    switch (rd_type) {
    case VC_RD_TYPE_EVENT:  return 2;
    case VC_RD_TYPE_EFFECT: return 1;
    case VC_RD_TYPE_ROAD:   return 0;
    default:                return 0;
    }
}

/* vcSetNearRoadAryByCharaPos (vc_main.c:965-1046, 0x80081FBC) */
static void vc_set_near_road_ary_by_chara_pos(VcWork *w_p, const VcRoadData *road_ary_list,
                                              int32_t half_w, int near_enemy_f) {
    const VcRoadData *road_data_ptr = road_ary_list;
    int32_t diff_pos_x, sum_pos_x, diff_pos_z, sum_pos_z;
    w_p->near_road_suu = 0;
    diff_pos_x = w_p->chara_pos.vx - half_w;
    sum_pos_x  = w_p->chara_pos.vx + half_w;
    diff_pos_z = w_p->chara_pos.vz - half_w;
    sum_pos_z  = w_p->chara_pos.vz + half_w;
    while (!(road_data_ptr->flags & VC_RD_END_DATA_F)) {
        int32_t flag = near_enemy_f ? (road_data_ptr->flags & VC_RD_USE_NO_ENEMY_F)
                                    : (road_data_ptr->flags & VC_RD_USE_NEAR_ENEMY_F);
        if (!flag) {
            int32_t rd_min_hx = VC_Q4_TO_Q12(road_data_ptr->lim_rd.min_hx);
            int32_t rd_max_hx = VC_Q4_TO_Q12(road_data_ptr->lim_rd.max_hx);
            int32_t rd_min_hz = VC_Q4_TO_Q12(road_data_ptr->lim_rd.min_hz);
            int32_t rd_max_hz = VC_Q4_TO_Q12(road_data_ptr->lim_rd.max_hz);
            int32_t sw_min_hx = VC_Q4_TO_Q12(road_data_ptr->lim_sw.min_hx);
            int32_t sw_max_hx = VC_Q4_TO_Q12(road_data_ptr->lim_sw.max_hx);
            int32_t sw_min_hz = VC_Q4_TO_Q12(road_data_ptr->lim_sw.min_hz);
            int32_t sw_max_hz = VC_Q4_TO_Q12(road_data_ptr->lim_sw.max_hz);
            if ((sum_pos_x >= sw_min_hx && sw_max_hx >= diff_pos_x && sum_pos_z >= sw_min_hz && sw_max_hz >= diff_pos_z) ||
                (sum_pos_x >= rd_min_hx && rd_max_hx >= diff_pos_x && sum_pos_z >= rd_min_hz && rd_max_hz >= diff_pos_z)) {
                /* the engine writes w_p->near_road_ary[near_road_suu] unbounded
                 * (CAMERA_PATH_COLL_COUNT_MAX 10, structs.h:6); the PoC guards
                 * the write — a table with >10 roads inside the 40 m window
                 * would overrun the workspace on hardware                */
                if (w_p->near_road_suu < VC_CAMERA_PATH_COLL_COUNT_MAX) {
                    VcNearRoadData *ptr = &w_p->near_road_ary[w_p->near_road_suu];
                    int32_t dir_type = (rd_max_hz - rd_min_hz) < (rd_max_hx - rd_min_hx);
                    ptr->road_p = road_data_ptr;
                    ptr->chara2road_sum_dist = vc_get_xz_sum_dist_from_lim_area(
                        &ptr->chara2road_vec_x, &ptr->chara2road_vec_z,
                        w_p->chara_pos.vx, w_p->chara_pos.vz,
                        sw_min_hx, sw_max_hx, sw_min_hz, sw_max_hz,
                        road_data_ptr->flags & VC_RD_MARGE_ROAD_F);
                    ptr->rd_dir_type  = (uint8_t)dir_type;
                    ptr->use_priority = (uint8_t)vc_ret_road_use_priority(road_data_ptr->rd_type);
                    ptr->rd.min_hx = vc_s16(VC_Q12_TO_Q4(rd_min_hx));
                    ptr->rd.max_hx = vc_s16(VC_Q12_TO_Q4(rd_max_hx));
                    ptr->rd.min_hz = vc_s16(VC_Q12_TO_Q4(rd_min_hz));
                    ptr->rd.max_hz = vc_s16(VC_Q12_TO_Q4(rd_max_hz));
                    ptr->sw.min_hx = vc_s16(VC_Q12_TO_Q4(sw_min_hx));
                    ptr->sw.max_hx = vc_s16(VC_Q12_TO_Q4(sw_max_hx));
                    ptr->sw.min_hz = vc_s16(VC_Q12_TO_Q4(sw_min_hz));
                    ptr->sw.max_hz = vc_s16(VC_Q12_TO_Q4(sw_max_hz));
                    w_p->near_road_suu++;
                }
            }
        }
        road_data_ptr++;
    }
}

/* vcGetNearestNEAR_ROAD_DATA (vc_main.c:1314-1372, 0x80082908) */
static int32_t vc_get_nearest_near_road_data(VcNearRoadData **out_nearest_p_addr,
                                             int32_t chk_type, int32_t rd_type,
                                             const int32_t pos[3], VcWork *w_p,
                                             int chk_only_set_marge_f) {
    int32_t min_sum_dist = VC_INT_MAX_Q12;
    VcNearRoadData *nearest_p = NULL;
    int32_t dummy;
    for (int32_t i = 0; i < w_p->near_road_suu; i++) {
        VcNearRoadData *n_rd_p = &w_p->near_road_ary[i];
        if (n_rd_p->road_p->rd_type == rd_type && (!chk_only_set_marge_f || (n_rd_p->road_p->flags & VC_RD_MARGE_ROAD_F))) {
            int32_t min_x, max_x, min_z, max_z;
            switch (chk_type) {
            case VC_CHK_NEAREST_ROAD_TYPE:
                min_x = VC_Q4_TO_Q12(n_rd_p->rd.min_hx); max_x = VC_Q4_TO_Q12(n_rd_p->rd.max_hx);
                min_z = VC_Q4_TO_Q12(n_rd_p->rd.min_hz); max_z = VC_Q4_TO_Q12(n_rd_p->rd.max_hz);
                break;
            case VC_CHK_NEAREST_SWITCH_TYPE:
                min_x = VC_Q4_TO_Q12(n_rd_p->sw.min_hx); max_x = VC_Q4_TO_Q12(n_rd_p->sw.max_hx);
                min_z = VC_Q4_TO_Q12(n_rd_p->sw.min_hz); max_z = VC_Q4_TO_Q12(n_rd_p->sw.max_hz);
                break;
            default:
                continue;
            }
            {
                int32_t dist = vc_get_xz_sum_dist_from_lim_area(&dummy, &dummy, pos[0], pos[2],
                                                               min_x, max_x, min_z, max_z,
                                                               n_rd_p->road_p->flags & VC_RD_MARGE_ROAD_F);
                if (min_sum_dist >= dist) {
                    min_sum_dist = dist;
                    nearest_p    = n_rd_p;
                }
            }
        }
    }
    *out_nearest_p_addr = nearest_p;
    return min_sum_dist;
}

/* vcGetBestNewCurNearRoad (vc_main.c:1187-1312, 0x800826AC) */
static int32_t vc_get_best_new_cur_near_road(VcNearRoadData **new_cur_pp, int32_t chk_type,
                                             const int32_t pos[3], VcWork *w_p) {
    VcNearRoadData *evnt_nearest_p, *eff_nearest_p, *road_nearest_p;
    VcNearRoadData *new_cur_p = NULL;
    int32_t new_cur_dist = VC_INT_MAX_Q12;
    int32_t evnt_min_dist = vc_get_nearest_near_road_data(&evnt_nearest_p, chk_type, VC_RD_TYPE_EVENT,  pos, w_p, 0);
    int32_t eff_min_dist  = vc_get_nearest_near_road_data(&eff_nearest_p,  chk_type, VC_RD_TYPE_EFFECT, pos, w_p, 0);
    int32_t road_min_dist = vc_get_nearest_near_road_data(&road_nearest_p, chk_type, VC_RD_TYPE_ROAD,   pos, w_p, 0);
    int32_t new_cur_priority = 0;
    int renewal_f;
    int32_t dummy;

#define VC_NEAR_ROAD_RENEW(cand, cand_dist)                                             \
    renewal_f = 0;                                                                      \
    if (cand != NULL) {                                                                 \
        if (new_cur_priority < cand->use_priority) {                                    \
            if (cand_dist <= 0 || cand_dist < new_cur_dist) renewal_f = 1;              \
        } else if (cand->use_priority >= new_cur_priority) {                            \
            if (cand_dist < new_cur_dist) renewal_f = 1;                                \
        } else if (new_cur_dist > 0 && cand_dist < new_cur_dist) {                      \
            renewal_f = 1;                                                              \
        }                                                                               \
    }

    /* the decomp's three copies of the renewal block (vc_main.c:1211-1299)
     * in its EVENT -> ROAD -> EFFECT order                                */
    VC_NEAR_ROAD_RENEW(evnt_nearest_p, evnt_min_dist)
    if (renewal_f) { new_cur_p = evnt_nearest_p; new_cur_dist = evnt_min_dist; new_cur_priority = new_cur_p->use_priority; }
    VC_NEAR_ROAD_RENEW(road_nearest_p, road_min_dist)
    if (renewal_f) { new_cur_p = road_nearest_p; new_cur_dist = road_min_dist; new_cur_priority = new_cur_p->use_priority; }
    VC_NEAR_ROAD_RENEW(eff_nearest_p, eff_min_dist)
    if (renewal_f) { new_cur_p = eff_nearest_p; new_cur_dist = eff_min_dist; }
#undef VC_NEAR_ROAD_RENEW

    if (new_cur_p == NULL) {
        new_cur_p = (VcNearRoadData *)&vc_null_near_road;
        new_cur_dist = vc_get_xz_sum_dist_from_lim_area(&dummy, &dummy, pos[0], pos[2],
                                                        VC_Q4_TO_Q12(vc_null_near_road.rd.min_hx), VC_Q4_TO_Q12(vc_null_near_road.rd.max_hx),
                                                        VC_Q4_TO_Q12(vc_null_near_road.rd.min_hz), VC_Q4_TO_Q12(vc_null_near_road.rd.max_hz),
                                                        vc_null_near_road.road_p->flags & VC_RD_MARGE_ROAD_F);
    }
    *new_cur_pp = new_cur_p;
    return new_cur_dist;
}

/* vcAdvantageDistOfOldCurRoad (vc_main.c:1374-1386, 0x80082AD0) — the
 * hysteresis margin the current road keeps over a challenger          */
static int32_t vc_advantage_dist_of_old_cur_road(const VcNearRoadData *old_cur_p) {
    switch (old_cur_p->road_p->rd_type) {
    case VC_RD_TYPE_EVENT: return VC_Q12F(0.15f);
    default:               return VC_Q12F(0.35f);
    }
}

/* vcSetCurNearRoadInVC_WORK (vc_main.c:1066-1185, 0x800822B8) — returns warp_f */
static int vc_set_cur_near_road_in_vc_work(VcWork *w_p) {
    VcNearRoadData *new_cur_p;
    VcNearRoadData *old_cur_p = NULL;
    int32_t new_cur_sum_dist = vc_get_best_new_cur_near_road(&new_cur_p, VC_CHK_NEAREST_SWITCH_TYPE, (const int32_t *)&w_p->chara_pos, w_p);
    int ret_warp_f = 0;
    for (int32_t i = 0; i < w_p->near_road_suu; i++) {
        if (w_p->near_road_ary[i].road_p == w_p->cur_near_road.road_p) old_cur_p = &w_p->near_road_ary[i];
    }
    if (old_cur_p == NULL) {
        if (new_cur_p->road_p->flags & VC_RD_WARP_IN_F) ret_warp_f = 1;
        if (w_p->cur_near_road.road_p->flags & VC_RD_WARP_OUT_F) ret_warp_f = 1;
        w_p->cur_near_road = *new_cur_p;
        return ret_warp_f;
    }
    {
        int32_t adv_old_cur_dist = vc_advantage_dist_of_old_cur_road(old_cur_p);
        if (new_cur_p->use_priority < old_cur_p->use_priority &&
            old_cur_p->chara2road_sum_dist < (adv_old_cur_dist * 2)) {
            w_p->cur_near_road = *old_cur_p;
        } else {
            if (old_cur_p->use_priority < new_cur_p->use_priority &&
                new_cur_p->chara2road_sum_dist <= 0) {
                if (new_cur_p->road_p->flags & VC_RD_WARP_IN_F) ret_warp_f = 1;
                if (w_p->cur_near_road.road_p->flags & VC_RD_WARP_OUT_F) ret_warp_f = 1;
                w_p->cur_near_road = *new_cur_p;
                return ret_warp_f;
            }
            {
                int32_t old_cur_sum_dist = old_cur_p->chara2road_sum_dist;
                int32_t old_cur_rd_ang_y = (old_cur_p->rd_dir_type == VC_RD_DIR_X) ? VC_ANGF(90.0f) : VC_ANGF(0.0f);
                int32_t ofs_ang_y = vc_angle_normalize(w_p->chara_mv_ang_y - old_cur_rd_ang_y);
                int32_t proj_frame;
                if (ofs_ang_y < VC_ANGF(0.0f)) ofs_ang_y += VC_ANGF(180.0f);
                if (ofs_ang_y > VC_ANGF(90.0f)) ofs_ang_y = VC_ANGF(180.0f) - ofs_ang_y;
                proj_frame = old_cur_sum_dist - adv_old_cur_dist;
                if (new_cur_sum_dist >= proj_frame) {
                    w_p->cur_near_road = *old_cur_p;
                } else if (old_cur_sum_dist < 0 && ofs_ang_y < VC_ANGF(20.0f)) {
                    w_p->cur_near_road = *old_cur_p;
                } else {
                    if (new_cur_p->road_p->flags & VC_RD_WARP_IN_F) ret_warp_f = 1;
                    if (w_p->cur_near_road.road_p->flags & VC_RD_WARP_OUT_F) ret_warp_f = 1;
                    w_p->cur_near_road = *new_cur_p;
                }
            }
        }
    }
    return ret_warp_f;
}

/* ---- the game-config / pad inputs the far-watch reads (game.h, savegame.h
 * :128-129, vc_main.c:322/:451/:630/:769) — the PoC has no pad and no
 * options screen, so the glue (section E) sets these per tick:
 *   g_vc_view_button_held  Pad_ButtonHeldBind(view) — the look button
 *                          (VC_PRS_F_VIEW_F, vc_main.c:813)
 *   g_vc_extra_view_mode   config.extraViewMode (default false, Normal)
 *   g_vc_extra_view_ctrl   config.extraViewCtrl (default false, Normal: the
 *                          button HELD = far watch; Reverse inverts it)  */
static int g_vc_view_button_held = 0;
static int g_vc_extra_view_ctrl  = 0;
static int g_vc_extra_view_mode  = 0;
#define VC_CHECK_FLAG(bitfield, flag, isSet) (!((bitfield) & (flag)) == !(isSet))   /* math.h:81 */

/* Vc_IsInSelfViewRestrictedZone (vc_main.c:480-516, 0x8008150C) — the two
 * mid-town self-view exclusions, keyed on Map_TypeGet() (world/draw.c:34:
 * the MAP_INFOS index). The PoC carries the index as the GLB's area tag
 * (e_MapType, map.h:111-125); the ripper's "ER" tag is shared by the ER (9)
 * and the map7 "ER2" (10) MAP_INFOS rows, so the MAP7_S0x overlays (the
 * decomp headers' MapType_ER2) are told apart by the overlay name.       */
enum {
    VC_MAP_THR = 0, VC_MAP_SC, VC_MAP_SU, VC_MAP_SPR, VC_MAP_SPU, VC_MAP_RSR, VC_MAP_RSU,
    VC_MAP_APR, VC_MAP_APU, VC_MAP_ER, VC_MAP_ER2, VC_MAP_DR, VC_MAP_DRU, VC_MAP_HP, VC_MAP_HU
};
static int g_vc_map_type = VC_MAP_THR;
static int vc_is_in_self_view_restricted_zone(int32_t pos_x, int32_t pos_z) {
    switch (g_vc_map_type) {
    case VC_MAP_THR:
        if (pos_x < VC_Q12F(201.8f) || pos_x > VC_Q12F(230.0f)) return 0;
        else if (pos_z < VC_Q12F(-92.0f))                      return 0;
        else if (pos_z <= VC_Q12F(-68.0f))                     return 1;
        break;
    case VC_MAP_SPR:
        if (pos_x < VC_Q12F(-230.0f) || pos_x > VC_Q12F(-201.0f)) return 0;
        else if (pos_z < VC_Q12F(-12.0f))                       return 0;
        else if (pos_z <= VC_Q12F(12.0f))                       return 1;
        break;
    }
    return 0;
}

/* vcRetCurCamMvType (vc_main.c:447-478, 0x80081428) — the extraViewMode
 * SELF_VIEW dispatch (the "self view" option: the button HELD under the
 * Normal ctrl scheme puts the camera at Harry's head), then the rail       */
static void vc_set_through_door_cam_param(VcWork *w_p, int set_cmd_type);   /* below (:vcSetTHROUGH_DOOR_CAM_PARAM_in_VC_WORK) */
static int vc_ret_through_door_cam_end_f(VcWork *w_p) {
    int32_t rail2chara_dist = w_p->through_door.rail_sta_to_chara_dist;
    int32_t abs_ofs_ang_y;
    if (!w_p->through_door.active_f) return 1;
    if (w_p->through_door.timer > VC_Q12F(1.2f) && w_p->nearest_enemy_xz_dist < VC_Q12F(1.2f)) return 1;
    if (rail2chara_dist > VC_Q12F(2.3f)) return 1;
    if (rail2chara_dist > VC_Q12F(0.5f)) {
        abs_ofs_ang_y = vc_angle_normalize(w_p->chara_eye_ang_y -
                                           vc_ratan2(w_p->chara_pos.vx - w_p->through_door.rail_sta_pos[0],
                                                     w_p->chara_pos.vz - w_p->through_door.rail_sta_pos[2]));
        if (abs_ofs_ang_y < 0) abs_ofs_ang_y = -abs_ofs_ang_y;
        if (abs_ofs_ang_y > VC_ANGF(70.0f)) return 1;
    }
    return 0;
}
static int32_t g_vc_last_cam_mv_type;     /* the audit read (vcam_report) */
static int32_t vc_ret_cur_cam_mv_type(VcWork *w_p) {
    int32_t t;
    if (g_vc_extra_view_mode) {
        int has_view_flag = (vc_work.flags & VC_PRS_F_VIEW_F) == VC_PRS_F_VIEW_F;
        if ((g_vc_extra_view_ctrl && (has_view_flag ^ 1) != 0) ||
            (!g_vc_extra_view_ctrl && has_view_flag)) {
            if (!(w_p->flags & (VC_USER_CAM_F | VC_USER_WATCH_F | VC_INHIBIT_FAR_WATCH_F)) &&
                !vc_is_in_self_view_restricted_zone(w_p->chara_pos.vx, w_p->chara_pos.vz)) {
                g_vc_last_cam_mv_type = VC_MV_SELF_VIEW;
                return VC_MV_SELF_VIEW;
            }
        }
    }
    if (w_p->through_door.active_f) {
        if (!vc_ret_through_door_cam_end_f(w_p)) {
            g_vc_last_cam_mv_type = VC_MV_THROUGH_DOOR;
            return VC_MV_THROUGH_DOOR;
        }
        vc_set_through_door_cam_param(w_p, VC_TDSC_END);
    }
    t = w_p->cur_near_road.road_p->cam_mv_type;
    g_vc_last_cam_mv_type = t;
    return t;
}

/* vcRetFarWatchRate (vc_main.c:561-648, 0x800816B0) — the look-button rate:
 * CHASE/SETTLE = the button (0 or 1), THROUGH_DOOR = 1 held / the 0.9 ->
 * 0 fall-off with the distance from the rail start (and the 70 deg yaw
 * falloff beyond 0.5 m) when released, FIX_ANG/SELF_VIEW 0, plus the
 * extraViewMode restricted-zone override at the tail.                      */
static int32_t g_vc_last_far_watch_rate;   /* the audit read (vcam_report) */
static int32_t vc_ret_far_watch_rate(int far_watch_button_prs_f, int32_t cur_cam_mv_type, VcWork *w_p) {
    int32_t far_watch_rate;
    if (vc_work.flags & (VC_USER_WATCH_F | VC_INHIBIT_FAR_WATCH_F)) {
        far_watch_rate = VC_Q12F(0.0f);
    } else {
        switch (cur_cam_mv_type) {
        case VC_MV_CHASE:
        case VC_MV_SETTLE:
            far_watch_rate = (far_watch_button_prs_f != 0) ? VC_Q12F(1.0f) : 0;
            break;
        case VC_MV_THROUGH_DOOR: {
            far_watch_rate = VC_Q12F(1.0f);
            if (!far_watch_button_prs_f) {
                int32_t dist = w_p->through_door.rail_sta_to_chara_dist;
                far_watch_rate = VC_Q12F(0.9f) - ((dist * VC_Q12F(0.9f)) / VC_Q12F(2.3f));
                if (far_watch_rate < 0) far_watch_rate = 0;
                if (dist > VC_Q12F(0.5f)) {
                    int32_t railDistX = w_p->chara_pos.vx - w_p->through_door.rail_sta_pos[0];
                    int32_t railDistZ = w_p->chara_pos.vz - w_p->through_door.rail_sta_pos[2];
                    int32_t d = w_p->chara_eye_ang_y - vc_ratan2(railDistX, railDistZ);
                    int32_t abs_ofs_ang_y = (((uint32_t)d & 0x800) != 0) ? -vc_angle_normalize(d) : vc_angle_normalize(d);   /* the decomp's `(d << 20) < 0` sign test (vc_main.c:603) — bit 11 of d, not d < 0; the raw shift of a negative is UB in ISO C (W87-E2), the bit test is the exact engine semantics */
                    far_watch_rate = (far_watch_rate * (VC_Q12F(0.1945f) - abs_ofs_ang_y)) / VC_Q12F(0.1945f);
                    if (far_watch_rate < 0) far_watch_rate = 0;
                }
            }
            break;
        }
        default:
        case VC_MV_FIX_ANG:
        case VC_MV_SELF_VIEW:
            far_watch_rate = VC_Q12F(0.0f);
            break;
        }
    }
    if (g_vc_extra_view_mode) {
        /* the awkward VC_PRS_F_VIEW_F read (vc_main.c:633-634): bit 9 */
        int prs_f_view_flag = (vc_work.flags >> 9) & 1;
        if ((g_vc_extra_view_ctrl && (prs_f_view_flag ^ 1) != 0) ||
            (!g_vc_extra_view_ctrl && prs_f_view_flag)) {
            if (!(w_p->flags & (VC_USER_CAM_F | VC_USER_WATCH_F | VC_INHIBIT_FAR_WATCH_F)) &&
                vc_is_in_self_view_restricted_zone(w_p->chara_pos.vx, w_p->chara_pos.vz)) {
                far_watch_rate = VC_Q12F(0.0f);
            }
        }
    }
    g_vc_last_far_watch_rate = far_watch_rate;
    return far_watch_rate;
}

/* vcRetSelfViewEffectRate (vc_main.c:650-722, 0x800818D4) — Q8 units; the
 * far_watch_rate argument is read by the signature only (unused in the
 * body), kept so the call reads like vc_main.c:323                      */
static int32_t vc_ret_self_view_effect_rate(int32_t cur_cam_mv_type, int32_t far_watch_rate, VcWork *w_p) {
    int32_t xyz_dist, max_rate, mul_rate, ret_eff_rate;
    int32_t cam_max_rate;
    (void)far_watch_rate;
    if (cur_cam_mv_type > VC_MV_THROUGH_DOOR) return VC_Q12F(0.0f);
    if (cur_cam_mv_type < VC_MV_SELF_VIEW)   return VC_Q12F(0.0f);
    cam_max_rate = (cur_cam_mv_type == VC_MV_SELF_VIEW) ? 16 * 256 /* Q8(16.0f) */ : (int32_t)(5.6f * 256.0f) /* Q8(5.6f) = 1433 */;
    xyz_dist = vc_ret_3d_length(VC_Q12_TO_Q8(w_p->cam_pos.vx - w_p->chara_head_pos.vx),
                                VC_Q12_TO_Q8(w_p->cam_pos.vy - w_p->chara_head_pos.vy),
                                VC_Q12_TO_Q8(w_p->cam_pos.vz - w_p->chara_head_pos.vz));
    if (xyz_dist >= 128 /* Q8(0.5f) */) {
        if (xyz_dist > 307 /* Q8(1.2f) */) max_rate = 0;
        else max_rate = (cam_max_rate * (307 - xyz_dist)) / (int32_t)(0.7f * 256.0f);  /* / Q8(0.7) = 179 */
    } else {
        max_rate = cam_max_rate;
    }
    if (w_p->nearest_enemy_xz_dist > VC_Q12F(4.0f)) mul_rate = VC_Q12F(1.0f);
    else if (w_p->nearest_enemy_xz_dist < VC_Q12F(2.0f)) mul_rate = 0;
    else mul_rate = (w_p->nearest_enemy_xz_dist - VC_Q12F(2.0f)) / 2;
    max_rate = vc_q12_mult(max_rate, mul_rate);
    ret_eff_rate = cam_max_rate;
    if (max_rate >= 0) { if (max_rate <= ret_eff_rate) ret_eff_rate = max_rate; }
    else ret_eff_rate = 0;
    return ret_eff_rate;
}

/* vcSetFlagsByCamMvType (vc_main.c:724-798, 0x80081A0C) — the far watch
 * (rate != 0) hides the character-in-screen bias and WARPS the camera
 * target every tick it is active; SELF_VIEW warps the camera + target and,
 * on the button's press tick (PRS set, OLD_PRS clear) under extraViewMode,
 * the watch too.                                                            */
static void vc_set_flags_by_cam_mv_type(int32_t cam_mv_type, int32_t far_watch_rate, int all_warp_f) {
    if (far_watch_rate == 0) {
        switch (cam_mv_type) {
        case VC_MV_CHASE:
        case VC_MV_SETTLE:        Vc_FlagSet(VC_VISIBLE_CHARA_F);   break;
        case VC_MV_FIX_ANG:
        case VC_MV_SELF_VIEW:
        case VC_MV_THROUGH_DOOR:  Vc_FlagClear(VC_VISIBLE_CHARA_F); break;
        }
    } else {
        Vc_FlagClear(VC_VISIBLE_CHARA_F);
    }
    if (cam_mv_type == VC_MV_SELF_VIEW) {
        Vc_FlagSet(VC_WARP_CAM_F | VC_WARP_CAM_TGT_F);
        /* the awkward VC_PRS_F_VIEW_F / VC_OLD_PRS_F_VIEW_F reads (vc_main.c:763-786): bits 9 / 10 */
        {
            int vc_prs_f_view_flag     = (vc_work.flags >> 9) & 0x1;
            int vc_old_prs_f_view_flag = (vc_work.flags >> 10) & 0x1;
            if ((g_vc_extra_view_ctrl && (vc_prs_f_view_flag ^ 1) != 0) ||
                (!g_vc_extra_view_ctrl && vc_prs_f_view_flag)) {
                if (!(g_vc_extra_view_ctrl && (vc_old_prs_f_view_flag ^ 1) != 0) &&
                    !(!g_vc_extra_view_ctrl && vc_old_prs_f_view_flag)) {
                    if (g_vc_extra_view_mode) Vc_FlagSet(VC_WARP_WATCH_F);
                }
            }
        }
    }
    if (all_warp_f) Vc_FlagSet(VC_WARP_CAM_F | VC_WARP_WATCH_F | VC_WARP_CAM_TGT_F);
    if (far_watch_rate != 0) Vc_FlagSet(VC_WARP_CAM_TGT_F);
}

/* vcSetTHROUGH_DOOR_CAM_PARAM_in_VC_WORK (vc_main.c:836-869, 0x80081CBC) */
static void vc_set_through_door_cam_param(VcWork *w_p, int set_cmd_type) {
    VcThroughDoorCamParam *prm_p = &w_p->through_door;
    switch (set_cmd_type) {
    case VC_TDSC_START:
        w_p->through_door.active_f = 1;
        prm_p->timer = 0;
        prm_p->rail_ang_y = w_p->chara_eye_ang_y;
        prm_p->rail_sta_pos[0] = w_p->chara_pos.vx;
        prm_p->rail_sta_pos[1] = w_p->chara_grnd_y - VC_Q12F(1.95f);
        prm_p->rail_sta_pos[2] = w_p->chara_pos.vz;
        break;
    case VC_TDSC_END:
        w_p->through_door.active_f = 0;
        prm_p->timer = 0;
        break;
    case VC_TDSC_MAIN:
        if (w_p->through_door.active_f) {
            prm_p->rail_sta_to_chara_dist = vc_ret_3d_length(w_p->chara_pos.vx - w_p->through_door.rail_sta_pos[0], 0,
                                                             w_p->chara_pos.vz - w_p->through_door.rail_sta_pos[2]);
            prm_p->timer += g_vc_delta_time;
        }
        break;
    }
}

/* ====================================================================
 * W103-A — THE NEAREST-ENEMY SCAN (vcSetNearestEnemyDataInVC_WORK,
 * vc_main.c:871-963, 0x80081D90) — VERBATIM in its distance law
 *
 * THE ENGINE (cited verbatim):
 *   #define ENEMY_DEATH_TIME_MAX Q12(1.5f)
 *   #define ENEMY_DIST_MAX       Q12(15.0f)
 *   ...
 *   if (g_SysWork.sysFlags & SysFlag_NoEventWorldFreeze) {
 *       w_p->nearest_enemy         = NULL;
 *       w_p->nearest_enemy_xz_dist = ENEMY_DIST_MAX;
 *       return;
 *   }
 *   for (sc_p = &NPC_CHARA(0); sc_p < &NPC_CHARA(ARRAY_SIZE(g_SysWork.npcs)); sc_p++) {
 *       if (sc_p->model.charaId >= Chara_AirScreamer &&
 *           sc_p->model.charaId <= CHARA_LAST_ENEMY_ID &&
 *           (sc_p->deathTimer <= ENEMY_DEATH_TIME_MAX || sc_p->health >= Q12(0.0f)) &&
 *           !(sc_p->flags & CharaFlag_Unk5)) {
 *           ofs_x = sc_p->position.vx - w_p->chara_pos.vx;
 *           ofs_z = sc_p->position.vz - w_p->chara_pos.vz;
 *           if (abs(ofs_x) >= ENEMY_DIST_MAX || abs(ofs_z) >= ENEMY_DIST_MAX)
 *               continue;
 *           xz_dist = vwRet3DLength(ofs_x, 0, ofs_z);
 *           ratan2(ofs_x, ofs_z);                       // @unused result
 *           if (xz_dist < all_min_dist) { all_min_dist = xz_dist; all_min_sc_p = sc_p; }
 *           ... the active/all split (CharaFlag_Unk2 / targetNpcIdx /
 *               PLAYER_COMBAT().isAiming — the "prefer an ACTIVE enemy"
 *               heuristic, vc_main.c:927-946) ...
 *           if (set_active_data_f && xz_dist < active_min_dist) { ... }
 *       }
 *   }
 *   if (active_min_sc_p) { w_p->nearest_enemy = active_min_sc_p; ...; }
 *   else { w_p->nearest_enemy = all_min_sc_p; w_p->nearest_enemy_xz_dist = all_min_dist; }
 *
 * THE PoC SUBSTITUTION (documented, the task's own framing): the PoC has
 * no NPCs with health/deathTimer/CharaFlag state — the staged chara GLBs
 * (the charaSpawns + the DMS auto-actors) ARE the analog, so the scan
 * keys off ANY spawned instance (the engine's Chara_AirScreamer..
 * Chara_MonsterCybil charaId gate would leave the PoC empty-handed: of
 * the staged ids only Creeper 11 is an engine enemy id). Every instance
 * is "alive" (no health/deathTimer/flag gates exist to fail), and every
 * instance is both an all_min and an active_min candidate — the engine's
 * active/all split (its Unk2/targetNpcIdx/isAiming gates) therefore
 * collapses to the single nearest, exactly the form below. The ENEMY_DIST_
 * MAX window law (the |ofs| pre-culls + the XZ length + the 15 m cap) is
 * the engine's own, verbatim. The one debug extension: --far-chara
 * X,Y,Z registers ONE synthetic instance (the scan cannot tell).
 * ==================================================================== */
#define VC_ENEMY_DIST_MAX       VC_Q12F(15.0f)   /* vc_main.c:874 (ENEMY_DEATH_TIME_MAX :873 has no analog — the PoC insts have no death timers) */
/* the debug forced chara (--far-chara X,Y,Z, GLB metres): one extra scan
 * candidate so the enemy branch is provable without a spawned chara GLB */
static int      g_vc_far_chara_set = 0;
static int32_t  g_vc_far_chara_q12[3];

static void vc_set_nearest_enemy_data_in_vc_work(VcWork *w_p) {
    int32_t pos[VC_CAMERA_PATH_COLL_COUNT_MAX * 2][3];
    int     ids[VC_CAMERA_PATH_COLL_COUNT_MAX * 2];
    int     n = sh1_chara_inst_list((int)(sizeof(pos) / sizeof(pos[0])), pos, ids);
    if (g_vc_far_chara_set && n < (int)(sizeof(pos) / sizeof(pos[0]))) {
        for (int k = 0; k < 3; k++) pos[n][k] = g_vc_far_chara_q12[k];
        ids[n] = 0 /* Chara_None: the CHARA_FILE_INFOS[0] row (0.0/Character) */;
        n++;
    }
    /* SysFlag_NoEventWorldFreeze: the PoC's no-event analog never freezes */
    {
        int32_t all_min_dist = VC_ENEMY_DIST_MAX;
        int     all_min_i = -1;
        for (int i = 0; i < n; i++) {
            int32_t ofs_x = pos[i][0] - w_p->chara_pos.vx;
            int32_t ofs_z = pos[i][2] - w_p->chara_pos.vz;
            /* the engine's pre-cull (vc_main.c:910-914) */
            if (VC_ABS(ofs_x) >= VC_ENEMY_DIST_MAX || VC_ABS(ofs_z) >= VC_ENEMY_DIST_MAX)
                continue;
            {
                int32_t xz_dist = vc_ret_3d_length(ofs_x, 0, ofs_z);
                /* `ratan2(ofs_x, ofs_z)` result unused (vc_main.c:919) */
                if (xz_dist < all_min_dist) { all_min_dist = xz_dist; all_min_i = i; }
            }
        }
        if (all_min_i >= 0) {
            w_p->nearest_enemy_f        = 1;
            w_p->nearest_enemy_xz_dist  = all_min_dist;
            w_p->nearest_enemy_pos.vx   = pos[all_min_i][0];
            w_p->nearest_enemy_pos.vy   = pos[all_min_i][1];
            w_p->nearest_enemy_pos.vz   = pos[all_min_i][2];
            w_p->nearest_enemy_chara_id = ids[all_min_i];
        } else {
            w_p->nearest_enemy_f       = 0;
            w_p->nearest_enemy_xz_dist = VC_ENEMY_DIST_MAX;
        }
    }
}
#undef VC_ENEMY_DIST_MAX

/* vcPreSetDataInVC_WORK (vc_main.c:800-834, 0x80081B6C) — W103-A: the
 * nearest-enemy scan now runs (vcSetNearestEnemyDataInVC_WORK :832) and
 * the road-array build passes its own near_enemy_f argument
 * (vcSetNearRoadAryByCharaPos(..., w_p->nearest_enemy != NULL), :833 —
 * the USE_NO_ENEMY / USE_NEAR_ENEMY road flag read, no longer the
 * constant 0 of the no-NPC PoC)                                            */

static void vc_pre_set_data_in_vc_work(VcWork *w_p, const VcRoadData *vc_road_ary_list) {
    /* the look button (vc_main.c:802-821): OLD_PRS <= PRS, PRS <= the pad —
     * only on a tick with time flowing (g_DeltaTime != 0: paused/menus
     * leave both flags as they were)                                       */
    if (g_vc_delta_time != 0) {
        if (vc_work.flags & VC_PRS_F_VIEW_F) vc_work.flags |= VC_OLD_PRS_F_VIEW_F;
        else                                 vc_work.flags &= ~(uint32_t)VC_OLD_PRS_F_VIEW_F;
        if (g_vc_view_button_held) vc_work.flags |= VC_PRS_F_VIEW_F;
        else                       vc_work.flags &= ~(uint32_t)VC_PRS_F_VIEW_F;
    }
    vc_work.scr_half_ang_wx = vc_s16(vc_ratan2(g_vc_screen_width, vc_work.geom_screen_dist) >> 1);
    vc_work.scr_half_ang_wy = vc_s16(vc_ratan2(g_vc_screen_height, vc_work.geom_screen_dist) >> 1);
    if (vc_work.through_door_activate_init_f) vc_set_through_door_cam_param(&vc_work, VC_TDSC_START);
    vc_set_through_door_cam_param(&vc_work, VC_TDSC_MAIN);
    vc_set_nearest_enemy_data_in_vc_work(w_p);
    vc_set_near_road_ary_by_chara_pos(w_p, vc_road_ary_list, VC_Q12F(20.0f), w_p->nearest_enemy_f);
}

/* vcGetUseWatchAndCamMvParam (vc_main.c:2517-2558, 0x80084A34) */
static void vc_get_use_watch_and_cam_mv_param(const VcWatchMvParam **watch_mv_prm_pp,
                                              const VcCamMvParam **cam_mv_prm_pp,
                                              int32_t self_view_eff_rate, VcWork *w_p) {
    if (w_p->flags & VC_USER_WATCH_F) {
        *watch_mv_prm_pp = &w_p->user_watch_mv_prm;
    } else {
        int32_t add_ang_accel_y;
        vc_watch_mv_prm_st.ang_accel_x = vc_mul_fixed(self_view_watch_mv_prm.ang_accel_x - deflt_watch_mv_prm.ang_accel_x,
                                                      self_view_eff_rate, VC_Q12_SHIFT) + deflt_watch_mv_prm.ang_accel_x;
        vc_watch_mv_prm_st.ang_accel_y = vc_mul_fixed(self_view_watch_mv_prm.ang_accel_y - deflt_watch_mv_prm.ang_accel_y,
                                                      self_view_eff_rate, VC_Q12_SHIFT) + deflt_watch_mv_prm.ang_accel_y;
        vc_watch_mv_prm_st.max_ang_spd_x = vc_s16(deflt_watch_mv_prm.max_ang_spd_x +
            vc_mul_fixed(self_view_watch_mv_prm.max_ang_spd_x - deflt_watch_mv_prm.max_ang_spd_x, self_view_eff_rate, VC_Q12_SHIFT));
        vc_watch_mv_prm_st.max_ang_spd_y = vc_s16(deflt_watch_mv_prm.max_ang_spd_y +
            vc_mul_fixed(self_view_watch_mv_prm.max_ang_spd_y - deflt_watch_mv_prm.max_ang_spd_y, self_view_eff_rate, VC_Q12_SHIFT));
        *watch_mv_prm_pp = &vc_watch_mv_prm_st;
        add_ang_accel_y = vc_q12_mult_precise(w_p->chara_mv_spd, VC_ANGF(360.0f));
        add_ang_accel_y = VC_CLAMP(add_ang_accel_y, VC_ANGF(0.0f), VC_ANGF(720.0f));
        vc_watch_mv_prm_st.ang_accel_y += add_ang_accel_y;
    }
    *cam_mv_prm_pp = (w_p->flags & VC_USER_CAM_F) ? &w_p->user_cam_mv_prm : &cam_mv_prm_user;
}

/* vcAdjustXzInLimAreaUsingMIN_IN_ROAD_DIST (vc_main.c:2225-2255, 0x80084210) */
static void vc_adjust_xz_in_lim_area(int32_t *x_p, int32_t *z_p, const VcLimitArea *lim_p) {
    int32_t min_x = VC_Q4_TO_Q12(lim_p->min_hx) + VC_MIN_IN_ROAD_DIST;
    int32_t max_x = VC_Q4_TO_Q12(lim_p->max_hx) - VC_MIN_IN_ROAD_DIST;
    int32_t min_z = VC_Q4_TO_Q12(lim_p->min_hz) + VC_MIN_IN_ROAD_DIST;
    int32_t max_z = VC_Q4_TO_Q12(lim_p->max_hz) - VC_MIN_IN_ROAD_DIST;
    int32_t x = *x_p, z = *z_p;
    if (max_x < min_x) { min_x = (min_x + max_x) >> 1; max_x = min_x; }
    if (max_z < min_z) { min_z = (min_z + max_z) >> 1; max_z = min_z; }
    x = VC_CLAMP(x, min_x, max_x);
    z = VC_CLAMP(z, min_z, max_z);
    *x_p = x; *z_p = z;
}

/* vcMakeIdealCamPosUseVC_ROAD_DATA (vc_main.c:2098-2223, 0x80083F34) */
static void vc_make_ideal_cam_pos_use_vc_road_data(int32_t ideal_pos[3], VcWork *w_p, int32_t cur_rd_area_size) {
#define VC_ANGLE_DELTA_RANGE VC_ANGF(12.0f)
    int32_t temp_x, temp_z, base_angle, chara_pos_y, delta_angle, cam_pos_y;
    int32_t horizontal_distance_fp, blend_max_dist, blend_min_dist, delta_y_clamped;
    int32_t final_cam_dist, default_cam_dist;
    VcNearRoadData *near_road_data;
    const VcRoadData *road_data;

    base_angle  = w_p->chara_eye_ang_y + VC_ANGF(180.0f);
    delta_angle = vc_angle_normalize(w_p->cam_chara2ideal_ang_y - base_angle);
    if (VC_ABS(w_p->chara_ang_spd_y) > VC_ANGF(20.0f)) {
        delta_angle = VC_CLAMP(delta_angle, -VC_ANGLE_DELTA_RANGE, VC_ANGLE_DELTA_RANGE);
    } else if (delta_angle >= 0) {
        delta_angle = VC_ANGLE_DELTA_RANGE;
    } else {
        delta_angle = -VC_ANGLE_DELTA_RANGE;
    }
    w_p->cam_chara2ideal_ang_y = vc_s16(vc_angle_normalize(delta_angle + base_angle));

    if (cur_rd_area_size == VC_AREA_TINY)       default_cam_dist = VC_Q12F(1.8f);
    else if (cur_rd_area_size == VC_AREA_SMALL) default_cam_dist = VC_Q12F(2.0f);
    else                                        default_cam_dist = VC_Q12F(2.5f);

    near_road_data = &w_p->cur_near_road;
    ideal_pos[0] = w_p->chara_pos.vx + vc_q12_mult(default_cam_dist, vc_sin(w_p->cam_chara2ideal_ang_y));
    ideal_pos[1] = w_p->chara_top_y - VC_Q12F(0.4f);
    ideal_pos[2] = w_p->chara_pos.vz + vc_q12_mult(default_cam_dist, vc_cos(w_p->cam_chara2ideal_ang_y));

    cam_pos_y   = w_p->cam_pos.vy;
    chara_pos_y = w_p->chara_pos.vy;
    temp_x = 0; temp_z = 0;
    delta_y_clamped = cam_pos_y - chara_pos_y;
    if (delta_y_clamped < 0) delta_y_clamped = chara_pos_y - cam_pos_y;
    delta_y_clamped -= VC_Q12F(1.5f);
    if (delta_y_clamped < 0) delta_y_clamped = 0;

    road_data = w_p->cur_near_road.road_p;
    ideal_pos[1] = VC_CLAMP(ideal_pos[1], VC_Q4_TO_Q12(road_data->lim_rd_min_hy), VC_Q4_TO_Q12(road_data->lim_rd_max_hy));
    temp_x = w_p->chara_pos.vx;
    temp_z = w_p->chara_pos.vz;
    vc_adjust_xz_in_lim_area(&temp_x, &temp_z, &near_road_data->rd);
    horizontal_distance_fp = VC_Q12_TO_Q8(vc_ret_3d_length(temp_x - w_p->chara_pos.vx, delta_y_clamped, temp_z - w_p->chara_pos.vz));

    if (cur_rd_area_size == VC_AREA_TINY)          { blend_min_dist = 179 /* Q8(0.7) */; blend_max_dist = 512 /* Q8(2.0) */; }
    else if (cur_rd_area_size < VC_AREA_WIDE)      { blend_min_dist = 179; blend_max_dist = 768 /* Q8(3.0) */; }
    else                                           { blend_min_dist = 512; blend_max_dist = 1280 /* Q8(5.0) */; }

    if (blend_max_dist >= horizontal_distance_fp) {
        if (blend_min_dist < horizontal_distance_fp)
            final_cam_dist = default_cam_dist + (((1638 /* Q8(6.4f) raw = Q12(0.4f) */ - default_cam_dist) * (horizontal_distance_fp - blend_min_dist)) / (blend_max_dist - blend_min_dist));
        else
            final_cam_dist = default_cam_dist;
    } else {
        final_cam_dist = VC_Q12F(0.4f);
    }
    ideal_pos[0] = w_p->chara_pos.vx + vc_mul_fixed(final_cam_dist, vc_sin(w_p->cam_chara2ideal_ang_y), VC_Q12_SHIFT);
    ideal_pos[2] = w_p->chara_pos.vz + vc_mul_fixed(final_cam_dist, vc_cos(w_p->cam_chara2ideal_ang_y), VC_Q12_SHIFT);
    vc_adjust_xz_in_lim_area(&ideal_pos[0], &ideal_pos[2], &near_road_data->rd);
#undef VC_ANGLE_DELTA_RANGE
}

/* vcMakeIdealCamPosForFixAngCam (vc_main.c:1952-2024, 0x80083ADC) */
static void vc_make_ideal_cam_pos_for_fix_ang_cam(int32_t ideal_pos[3], VcWork *w_p) {
    int32_t cam_angle_vec_y = VC_Q12_ANGLE_FROM_Q8(w_p->cur_near_road.road_p->fix_ang_y);
    int32_t dist_x_to_lim_area, dist_z_to_lim_area, offset_dist, chara_to_cam_dist, max_dist_to_lim_area;
    int32_t abs_dist_x_to_lim_area, abs_dist_z_to_lim_area, cam_offset_forward;
    const VcLimitArea *limit_area = &w_p->cur_near_road.road_p->lim_rd;
    (void)limit_area;
    vc_get_xz_sum_dist_from_lim_area(&dist_x_to_lim_area, &dist_z_to_lim_area, w_p->chara_pos.vx, w_p->chara_pos.vz,
                                     VC_Q4_TO_Q12(w_p->cur_near_road.rd.min_hx), VC_Q4_TO_Q12(w_p->cur_near_road.rd.max_hx),
                                     VC_Q4_TO_Q12(w_p->cur_near_road.rd.min_hz), VC_Q4_TO_Q12(w_p->cur_near_road.rd.max_hz), 0);
    abs_dist_x_to_lim_area = VC_ABS(dist_x_to_lim_area);
    abs_dist_z_to_lim_area = VC_ABS(dist_z_to_lim_area);
    dist_x_to_lim_area = abs_dist_x_to_lim_area;
    dist_z_to_lim_area = abs_dist_z_to_lim_area;
    max_dist_to_lim_area = (abs_dist_z_to_lim_area < abs_dist_x_to_lim_area) ? abs_dist_x_to_lim_area : abs_dist_z_to_lim_area;
    offset_dist = (max_dist_to_lim_area >> 1) + VC_Q12F(1.5f);
    chara_to_cam_dist = vc_ret_3d_length(w_p->chara_pos.vx - w_p->cam_pos.vx, 0, w_p->chara_pos.vz - w_p->cam_pos.vz);
    if (chara_to_cam_dist >= VC_Q12F(7.0f))       cam_offset_forward = 0;
    else if (chara_to_cam_dist > VC_Q12F(1.5f))   cam_offset_forward = vc_q12_mult((int32_t)((int64_t)(chara_to_cam_dist - VC_Q12F(7.0f)) * 4096 / VC_Q12F(-5.5f)), VC_Q12F(0.7f));
    else                                          cam_offset_forward = VC_Q12F(0.7f);
    ideal_pos[0] = w_p->chara_pos.vx +
                   vc_q12_mult(cam_offset_forward, vc_sin(w_p->chara_eye_ang_y)) +
                   vc_q12_mult(offset_dist, vc_sin(cam_angle_vec_y + VC_ANGF(180.0f)));
    ideal_pos[2] = w_p->chara_pos.vz +
                   vc_q12_mult(cam_offset_forward, vc_cos(w_p->chara_eye_ang_y)) +
                   vc_q12_mult(offset_dist, vc_cos(cam_angle_vec_y + VC_ANGF(180.0f)));
    ideal_pos[1] = w_p->chara_pos.vy;
    /* the engine clamps with the ROAD's OWN lim_rd — limit_area =
     * &w_p->cur_near_road.road_p->lim_rd (vc_main.c:1971), consumed by
     * vcAdjustXzInLimAreaUsingMIN_IN_ROAD_DIST (:2023 — the pointer IS
     * the clamp bounds, not an unused param). The PoC substitutes the
     * near-road COPY cur_near_road.rd: bit-identical for every road
     * built through vcSetNearRoadAryByCharaPos (the copy is the exact
     * Q4 -> Q12 -> Q4 round trip of lim_rd, ((x<<8)>>8)==x) AND for the
     * null road itself — W182's correction of the old "the one struct
     * where they differ" claim: vcNullNearRoad's rd
     * {Q4(3616),Q4(480),Q4(3616),Q4(480)} = {57856,7680,...} wraps in
     * the s16 q11_4 store (VC_LIMIT_AREA is 4x signed short,
     * view/structs.h:9-15, types.h:17) to {-7680,7680,-7680,7680} ==
     * vcNullRoadArray[0].lim_rd {Q8(-30),Q8(30),Q8(-30),Q8(30)}
     * bit-for-bit — 57856-65536 = -7680. The substitution is exact for
     * EVERY reachable case; the null road's cam_mv_type CHASE keeps
     * the FIX_ANG path unreachable for it regardless.             */
    vc_adjust_xz_in_lim_area(&ideal_pos[0], &ideal_pos[2], &w_p->cur_near_road.rd);
}

/* vcMakeIdealCamPosForThroughDoorCam (vc_main.c:2026-2096, 0x80083D2C) —
 * the rail: on the START tick (through_door_activate_init_f — the tick
 * vcSetFirstCamWork armed) the camera target sits 1.3 m BEHIND the rail
 * start (Harry's door pose) at the rail height grnd_y - 1.95; afterwards it
 * slides FORWARD along the rail angle (toward/past the door) as Harry turns
 * away from it, on the per-map-type constants: ER2/HP/HU (the Nowhere +
 * hospital overlays) 15 deg / 0.85 / 0.6 / 0.7, every other map 45 deg /
 * 0.75 / 0.7 / 0.6 (Map_TypeGet(), world/draw.c:34; the GLB area tag +
 * overlay name resolve it above).                                            */
static void vc_make_ideal_cam_pos_for_through_door_cam(int32_t ideal_pos[3], VcWork *w_p) {
    VcThroughDoorCamParam *through_door_param = &w_p->through_door;
    if (w_p->through_door.active_f) {
        int32_t offset_forward, offset_lateral, offset_scale, angle_threshold = 0;
        int32_t delta_angle_clamped, angle_diff_abs;
        if (w_p->through_door_activate_init_f) {
            offset_forward = VC_Q12F(-1.3f);
            offset_lateral = 0;
        } else {
            switch (g_vc_map_type) {
            case VC_MAP_ER2:
            case VC_MAP_HP:
            case VC_MAP_HU:
                angle_threshold = VC_ANGF(15.0f);
                offset_forward  = VC_Q12F(0.85f);
                offset_lateral  = VC_Q12F(0.6f);
                offset_scale    = VC_Q12F(0.7f);
                break;
            default:
                angle_threshold = VC_ANGF(45.0f);
                offset_forward  = VC_Q12F(0.75f);
                offset_lateral  = VC_Q12F(0.7f);
                offset_scale    = VC_Q12F(0.6f);
                break;
            }
            angle_diff_abs = vc_angle_normalize(w_p->chara_eye_ang_y - through_door_param->rail_ang_y);
            if (angle_diff_abs < 0) angle_diff_abs = -angle_diff_abs;
            if ((angle_diff_abs - angle_threshold) < 0) delta_angle_clamped = 0;
            else delta_angle_clamped = angle_diff_abs - angle_threshold;
            /* FP_MULTIPLY(-offset_lateral, Math_Cos(...), 12) — the 32-bit product form;
             * Q12(2048.0f) = 2048*4096 (integer macro), the quotient and the
             * delta multiply are plain 32-bit ints (vc_main.c:2082-2084)   */
            {
                int32_t k = (2048 * 4096) / (VC_ANGF(180.0f) - angle_threshold);
                int32_t cs_arg = (int32_t)((uint32_t)delta_angle_clamped * (uint32_t)k);
                cs_arg = (cs_arg * 16) >> 16;
                offset_forward = offset_forward + vc_q12_mult(-offset_lateral, vc_cos(cs_arg));
            }
            offset_lateral = vc_q12_mult(-offset_scale, vc_sin(w_p->chara_eye_ang_y - through_door_param->rail_ang_y));
        }
        ideal_pos[0] = through_door_param->rail_sta_pos[0] +
                       vc_q12_mult(offset_forward, vc_sin(through_door_param->rail_ang_y)) +
                       vc_q12_mult(offset_lateral, vc_cos(through_door_param->rail_ang_y));
        ideal_pos[2] = through_door_param->rail_sta_pos[2] +
                       vc_q12_mult(offset_forward, vc_cos(through_door_param->rail_ang_y)) +
                       vc_q12_mult(offset_lateral, -vc_sin(through_door_param->rail_ang_y));
        ideal_pos[1] = through_door_param->rail_sta_pos[1];
    }
}

/* vcMakeIdealCamPosByHeadPos (vc_main.c:1925-1950, 0x800839CC); the PoC
 * models the in-game look mode (config.extraViewMode ON: the only player-
 * activated path); the 4 zone-declared SELF_VIEW roads run the +170 /
 * +0.10 branch — selected by g_vc_extra_view_mode (declared with the pad /
 * config inputs above).                                         */
static void vc_make_ideal_cam_pos_by_head_pos(int32_t ideal_pos[3], VcWork *w_p) {
    int32_t chara2cam_ang_y;
    if (w_p->flags & VC_WARP_WATCH_F) {
        ideal_pos[0] = w_p->chara_pos.vx;
        ideal_pos[1] = w_p->chara_top_y;
        ideal_pos[2] = w_p->chara_pos.vz;
        return;
    }
    if (g_vc_extra_view_mode) {
        chara2cam_ang_y = w_p->chara_eye_ang_y + VC_ANGF(140.0f);
        ideal_pos[1]    = w_p->chara_head_pos.vy + VC_Q12F(0.07f);
    } else {
        chara2cam_ang_y = w_p->chara_eye_ang_y + VC_ANGF(170.0f);
        ideal_pos[1]    = w_p->chara_head_pos.vy + VC_Q12F(0.1f);
    }
    ideal_pos[0] = w_p->chara_head_pos.vx + vc_q12_mult(vc_sin(chara2cam_ang_y), VC_ANGF(64.8f));
    ideal_pos[2] = w_p->chara_head_pos.vz + vc_q12_mult(vc_cos(chara2cam_ang_y), VC_ANGF(64.8f));
}

/* vcRetMaxTgtMvXzLen (vc_main.c:1910-1923, 0x8008395C) */
static int32_t vc_ret_max_tgt_mv_xz_len(VcWork *w_p, const VcCamMvParam *cam_mv_prm_p) {
#define VC_SPEED_XZ_MIN VC_Q12F(2.2f)
    int32_t max_spd_xz = (w_p->chara_mv_spd + VC_Q12F(1.0f)) + VC_ABS(w_p->chara_ang_spd_y * 8);
    max_spd_xz = VC_CLAMP_LOW(max_spd_xz, VC_SPEED_XZ_MIN);
    max_spd_xz = VC_CLAMP_HIGH(cam_mv_prm_p->max_spd_xz, max_spd_xz);
    return vc_mul_fixed(max_spd_xz, g_vc_delta_time, VC_Q12_SHIFT);
#undef VC_SPEED_XZ_MIN
}

/* vcMakeBasicCamTgtMvVec (vc_main.c:2257-2289, 0x800842C0) */
static void vc_make_basic_cam_tgt_mv_vec(int32_t tgt_mv_vec[3], const int32_t ideal_pos[3],
                                         VcWork *w_p, int32_t max_tgt_mv_xz_len) {
    int32_t deltaX = ideal_pos[0] - w_p->cam_tgt_pos.vx;
    int32_t deltaZ = ideal_pos[2] - w_p->cam_tgt_pos.vz;
    int32_t now2ideal_tgt_dist  = vc_ret_3d_length(deltaX, 0, deltaZ);
    int32_t now2ideal_tgt_ang_y = vc_ratan2(deltaX, deltaZ);
    if (now2ideal_tgt_dist < max_tgt_mv_xz_len) {
        tgt_mv_vec[0] = ideal_pos[0] - w_p->cam_tgt_pos.vx;
        tgt_mv_vec[2] = ideal_pos[2] - w_p->cam_tgt_pos.vz;
    } else {
        tgt_mv_vec[0] = vc_q12_mult(max_tgt_mv_xz_len, vc_sin(now2ideal_tgt_ang_y));
        tgt_mv_vec[2] = vc_q12_mult(max_tgt_mv_xz_len, vc_cos(now2ideal_tgt_ang_y));
    }
    if (g_vc_delta_time == 0 && !(vc_work.flags & VC_WARP_CAM_TGT_F)) tgt_mv_vec[1] = 0;
    else                                                                tgt_mv_vec[1] = ideal_pos[1] - w_p->cam_tgt_pos.vy;
}

/* vcAdjTgtMvVecYByCurNearRoad (vc_main.c:2291-2358, 0x800843F4) */
static void vc_adj_tgt_mv_vec_y_by_cur_near_road(int32_t tgt_mv_vec[3], VcWork *w_p) {
    const VcRoadData *cur_rd_p = w_p->cur_near_road.road_p;
    int32_t to_chara_dist = vc_ret_3d_length(w_p->chara_pos.vx - w_p->cam_tgt_pos.vx, 0,
                                             w_p->chara_pos.vz - w_p->cam_tgt_pos.vz);
    int32_t dist = VC_CLAMP(to_chara_dist, VC_Q12F(1.2f), VC_Q12F(7.0f));
    int32_t near_ratio = vc_mul_float_precise(VC_Q12F(7.0f) - dist, 0.1724f, VC_Q12_SHIFT);  /* 706 */
    int32_t max_tgt_y, min_tgt_y, tgt_y;
    near_ratio = VC_CLAMP(near_ratio, 0, VC_Q12F(1.0f));
    switch (w_p->cur_near_road.road_p->mv_y_type) {
    case VC_MV_SETTLE:
        min_tgt_y = vc_mul_fixed(VC_Q4_TO_Q12(cur_rd_p->lim_rd_max_hy), VC_Q12F(1.0f) - near_ratio, VC_Q12_SHIFT) +
                    vc_mul_fixed(VC_Q4_TO_Q12(cur_rd_p->lim_rd_min_hy), near_ratio, VC_Q12_SHIFT);
        max_tgt_y = min_tgt_y;
        break;
    case VC_MV_FIX_ANG:
        min_tgt_y = vc_mul_fixed(VC_Q4_TO_Q12(cur_rd_p->lim_rd_min_hy), VC_Q12F(1.0f) - near_ratio, VC_Q12_SHIFT) +
                    vc_mul_fixed(VC_Q4_TO_Q12(cur_rd_p->lim_rd_max_hy), near_ratio, VC_Q12_SHIFT);
        max_tgt_y = min_tgt_y;
        break;
    case VC_MV_SELF_VIEW:
        min_tgt_y = VC_Q4_TO_Q12(cur_rd_p->lim_rd_min_hy);
        max_tgt_y = VC_Q4_TO_Q12(cur_rd_p->lim_rd_max_hy);
        break;
    default: {
        int32_t abs_ofs_y = (to_chara_dist - VC_Q12F(0.3f)) >> 2;
        if (abs_ofs_y < 0) abs_ofs_y = 0;
        max_tgt_y = (abs_ofs_y + w_p->chara_top_y) - VC_Q12F(0.25f);
        min_tgt_y = (w_p->chara_top_y - abs_ofs_y) - VC_Q12F(0.25f);
        break;
    }
    }
    tgt_y = w_p->cam_tgt_pos.vy + tgt_mv_vec[1];
    tgt_y = VC_CLAMP(tgt_y, min_tgt_y, max_tgt_y);
    tgt_mv_vec[1] = tgt_y - w_p->cam_tgt_pos.vy;
}

/* vcFlipFromCamExclusionArea (vc_main.c:2447-2515, 0x800848B0) */
static int32_t vc_flip_from_cam_exclusion_area(int32_t *flip_ang_y_p, int32_t *old_cam_excl_area_r_p,
                                               const int32_t in_pos[3], const int32_t chara_pos[2],
                                               int32_t chara_eye_ang_y, int32_t cur_rd_area_size) {
    int32_t target_angle_y   = vc_ratan2(in_pos[0] - chara_pos[0], in_pos[2] - chara_pos[1]);
    int32_t relative_angle_y = vc_angle_normalize(target_angle_y - chara_eye_ang_y);
    int32_t abs_relative_angle_y = (relative_angle_y < 0) ? -relative_angle_y : relative_angle_y;
    int32_t base_radius, desired_radius, delta_radius, min_step, distance_to_chara, exclusion_overlap;
    switch (cur_rd_area_size) {
    case VC_AREA_SMALL: base_radius = VC_Q12F(1.0f); break;
    case VC_AREA_TINY:  base_radius = VC_Q12F(0.7f); break;
    case VC_AREA_WIDE:  base_radius = VC_Q12F(1.0f); break;
    default:            base_radius = VC_Q12F(0.7f); break;
    }
    desired_radius = VC_FP_FROM(base_radius * fx_oresen_hokan(excl_r_ary, 9, abs_relative_angle_y, 0, VC_ANGF(180.0f)), VC_Q12_SHIFT);
    if (*old_cam_excl_area_r_p != VC_NO_VALUE) {
        delta_radius = desired_radius - *old_cam_excl_area_r_p;
        min_step     = vc_q12_mult_precise(g_vc_delta_time, VC_ANGF(-180.0f));
        if (delta_radius < min_step) delta_radius = min_step;
        desired_radius = *old_cam_excl_area_r_p + delta_radius;
    }
    *old_cam_excl_area_r_p = desired_radius;
    distance_to_chara = vc_ret_3d_length(in_pos[0] - chara_pos[0], 0, in_pos[2] - chara_pos[1]);
    exclusion_overlap = 0;
    if (distance_to_chara < desired_radius) exclusion_overlap = desired_radius - distance_to_chara;
    *flip_ang_y_p = target_angle_y;
    return exclusion_overlap;
}

/* vcCamTgtMvVecIsFlipedFromCharaFront (vc_main.c:2360-2445, 0x800843F4+) */
static void vc_cam_tgt_mv_vec_is_fliped_from_chara_front(int32_t tgt_mv_vec[3], VcWork *w_p,
                                                         int32_t max_tgt_mv_xz_len, int32_t cur_rd_area_size) {
    int32_t pre_tgt_pos[3] = { tgt_mv_vec[0] + w_p->cam_tgt_pos.vx, 0, tgt_mv_vec[2] + w_p->cam_tgt_pos.vz };
    int32_t chara_xz[2]    = { w_p->chara_pos.vx, w_p->chara_pos.vz };
    int32_t flip_ang_y;
    int32_t flip_dist = vc_flip_from_cam_exclusion_area(&flip_ang_y, &w_p->old_cam_excl_area_r,
                                                        pre_tgt_pos, chara_xz, w_p->chara_eye_ang_y, cur_rd_area_size);
    if (flip_dist > 0) {
        int32_t mv_len = (flip_dist > VC_Q12F(0.5f)) ? VC_Q12F(0.5f) : flip_dist;
        int32_t chk_pos[2];   /* computed and unused (vc_main.c:2389-2391)   */
        chk_pos[0] = pre_tgt_pos[0] + vc_mul_fixed(mv_len, vc_sin(flip_ang_y), VC_Q12_SHIFT);
        chk_pos[1] = pre_tgt_pos[2] + vc_mul_fixed(mv_len, vc_cos(flip_ang_y), VC_Q12_SHIFT);
        (void)chk_pos;
        VcNearRoadData *use_nearest_p;
        /* chk_pos unused (vc_main.c:2389-2391) */
        if (w_p->cur_near_road.road_p->flags & VC_RD_MARGE_ROAD_F) {
            int32_t chk_near_dist = vc_get_nearest_near_road_data(&use_nearest_p, VC_CHK_NEAREST_ROAD_TYPE,
                                                                  w_p->cur_near_road.road_p->rd_type, pre_tgt_pos, w_p, 1);
            if (use_nearest_p == NULL) use_nearest_p = (VcNearRoadData *)&vc_null_near_road;
            else if (chk_near_dist > 0) use_nearest_p = &w_p->cur_near_road;
        } else {
            use_nearest_p = &w_p->cur_near_road;
        }
        {
            int32_t post_tgt_pos[2];
            int32_t min_x = VC_Q4_TO_Q12(use_nearest_p->rd.min_hx) + VC_MIN_IN_ROAD_DIST;
            int32_t max_x = VC_Q4_TO_Q12(use_nearest_p->rd.max_hx) - VC_MIN_IN_ROAD_DIST;
            int32_t min_z = VC_Q4_TO_Q12(use_nearest_p->rd.min_hz) + VC_MIN_IN_ROAD_DIST;
            int32_t max_z = VC_Q4_TO_Q12(use_nearest_p->rd.max_hz) - VC_MIN_IN_ROAD_DIST;
            post_tgt_pos[0] = pre_tgt_pos[0] + vc_q12_mult(flip_dist, vc_sin(flip_ang_y));
            post_tgt_pos[1] = pre_tgt_pos[2] + vc_q12_mult(flip_dist, vc_cos(flip_ang_y));
            if (max_x < min_x) { min_x = vc_div_fast(min_x + max_x, 2); max_x = min_x; }
            if (max_z < min_z) { min_z = vc_div_fast(min_z + max_z, 2); max_z = min_z; }
            post_tgt_pos[0] = VC_CLAMP(post_tgt_pos[0], min_x, max_x);
            post_tgt_pos[1] = VC_CLAMP(post_tgt_pos[1], min_z, max_z);
            tgt_mv_vec[0] = post_tgt_pos[0] - w_p->cam_tgt_pos.vx;
            tgt_mv_vec[2] = post_tgt_pos[1] - w_p->cam_tgt_pos.vz;
            if (max_tgt_mv_xz_len < vc_ret_3d_length(tgt_mv_vec[0], 0, tgt_mv_vec[2])) {
                int32_t ang_y = vc_ratan2(tgt_mv_vec[0], tgt_mv_vec[2]);
                tgt_mv_vec[0] = vc_mul_fixed(max_tgt_mv_xz_len, vc_sin(ang_y), VC_Q12_SHIFT);
                tgt_mv_vec[2] = vc_mul_fixed(max_tgt_mv_xz_len, vc_cos(ang_y), VC_Q12_SHIFT);
            }
        }
    }
}

/* Q12(v) / g_DeltaTime with the engine's MIPS div-by-zero law: when the
 * gate is dt==0 AND VC_WARP_CAM_TGT_F, the console executes a divide by
 * zero; SwanStation models LO = -1 for a non-negative numerator, +1 for a
 * negative one (cpu_recompiler_code_generator.c:1455-1457). The old PoC
 * divided by zero and SIGFPE'd (the cutscene boot on a hold/off-window
 * tick while paused can pass dt 0 with the warp flag armed). */
static int32_t vc_q12_div_dt(int32_t v, int32_t dtQ12) {
    if (dtQ12 != 0)
        return (int32_t)((int64_t)v * 4096 / dtQ12);
    return (v >= 0) ? -1 : 1;   /* MIPS LO on div-by-zero */
}

/* vcAutoRenewalCamTgtPos (vc_main.c:1835-1908, 0x800836E8) */
static void vc_auto_renewal_cam_tgt_pos(VcWork *w_p, int32_t cam_mv_type, const VcCamMvParam *cam_mv_prm_p,
                                        uint32_t cur_rd_flags, int32_t cur_rd_area_size, int32_t far_watch_rate) {
    int32_t tgt_vec[3], ideal_pos[3] = {0, 0, 0};
    int32_t max_tgt_mv_xz_len;
    (void)far_watch_rate;
    switch (cam_mv_type) {
    case VC_MV_SELF_VIEW:    vc_make_ideal_cam_pos_by_head_pos(ideal_pos, w_p); break;
    case VC_MV_FIX_ANG:      vc_make_ideal_cam_pos_for_fix_ang_cam(ideal_pos, w_p); break;
    case VC_MV_THROUGH_DOOR: vc_make_ideal_cam_pos_for_through_door_cam(ideal_pos, w_p); break;
    default:                 vc_make_ideal_cam_pos_use_vc_road_data(ideal_pos, w_p, cur_rd_area_size); break;
    }
    if (vc_work.flags & VC_WARP_CAM_TGT_F) {
        w_p->cam_tgt_pos.vx = ideal_pos[0]; w_p->cam_tgt_pos.vy = ideal_pos[1]; w_p->cam_tgt_pos.vz = ideal_pos[2];
    }
    if (cam_mv_type != VC_MV_SELF_VIEW) {
        max_tgt_mv_xz_len = vc_ret_max_tgt_mv_xz_len(w_p, cam_mv_prm_p);
        vc_make_basic_cam_tgt_mv_vec(tgt_vec, ideal_pos, w_p, max_tgt_mv_xz_len);
        if (cam_mv_type == VC_MV_CHASE && !(cur_rd_flags & VC_RD_NO_FRONT_FLIP_F))
            vc_cam_tgt_mv_vec_is_fliped_from_chara_front(tgt_vec, w_p, max_tgt_mv_xz_len, cur_rd_area_size);
        if (cam_mv_type != VC_MV_THROUGH_DOOR) vc_adj_tgt_mv_vec_y_by_cur_near_road(tgt_vec, w_p);
    } else {
        vc_make_basic_cam_tgt_mv_vec(tgt_vec, ideal_pos, w_p, VC_Q12F(1.0f));
    }
    w_p->cam_tgt_mv_ang_y = vc_s16(vc_ratan2(tgt_vec[0], tgt_vec[2]));
    if (g_vc_delta_time != 0 || (vc_work.flags & VC_WARP_CAM_TGT_F)) {
        w_p->cam_tgt_pos.vx += tgt_vec[0];
        w_p->cam_tgt_pos.vy += tgt_vec[1];
        w_p->cam_tgt_pos.vz += tgt_vec[2];
        w_p->cam_tgt_velo.vx = vc_q12_div_dt(tgt_vec[0], g_vc_delta_time);
        w_p->cam_tgt_velo.vy = vc_q12_div_dt(tgt_vec[1], g_vc_delta_time);
        w_p->cam_tgt_velo.vz = vc_q12_div_dt(tgt_vec[2], g_vc_delta_time);
        w_p->cam_tgt_spd = vc_ret_3d_length(w_p->cam_tgt_velo.vx, 0, w_p->cam_tgt_velo.vz);
        return;
    }
    w_p->cam_tgt_velo.vx = 0;
    w_p->cam_tgt_velo.vz = 0;
    w_p->cam_tgt_spd     = 0;
}

/* vcSetWatchTgtXzPos (vc_main.c:1788-1803, 0x800834A8) */
static void vc_set_watch_tgt_xz_pos(int32_t watch_pos[3], const int32_t center_pos[3], const int32_t cam_pos[3],
                                    int32_t tgt_chara2watch_cir_dist, int32_t tgt_watch_cir_r, int32_t watch_cir_ang_y) {
    int32_t cam2chr_ang = vc_ratan2(center_pos[0] - cam_pos[0], center_pos[2] - cam_pos[2]);
    int32_t chr2watch_x = vc_mul_fixed(tgt_chara2watch_cir_dist, vc_sin(cam2chr_ang), VC_Q12_SHIFT) +
                          vc_mul_fixed(tgt_watch_cir_r, vc_sin(watch_cir_ang_y), VC_Q12_SHIFT);
    int32_t chr2watch_z = vc_mul_fixed(tgt_chara2watch_cir_dist, vc_cos(cam2chr_ang), VC_Q12_SHIFT) +
                          vc_mul_fixed(tgt_watch_cir_r, vc_cos(watch_cir_ang_y), VC_Q12_SHIFT);
    watch_pos[0] = center_pos[0] + chr2watch_x;
    watch_pos[2] = center_pos[2] + chr2watch_z;
}
/* vcSetWatchTgtYParam (vc_main.c:1805-1815) */
static void vc_set_watch_tgt_y_param(int32_t watch_pos[3], VcWork *w_p, int32_t cam_mv_type, int32_t watch_y) {
    watch_pos[1] = (cam_mv_type == VC_MV_SELF_VIEW) ? w_p->chara_center_y : watch_y;
}
/* vcMakeNormalWatchTgtPos (vc_main.c:1418-1488, 0x80082C58) */
static void vc_make_normal_watch_tgt_pos(int32_t watch_tgt_pos[3], int16_t *watch_tgt_ang_z_p, VcWork *w_p,
                                         int32_t cam_mv_type, int32_t cur_rd_area_size) {
    *watch_tgt_ang_z_p = 0;
    if (cam_mv_type == VC_MV_FIX_ANG) {
        VcSVec ang;
        int32_t vec[3];
        ang.vx = vc_s16(vc_angle_normalize(VC_Q12_ANGLE_FROM_Q8(w_p->cur_near_road.road_p->fix_ang_x)));
        ang.vy = vc_s16(vc_angle_normalize(VC_Q12_ANGLE_FROM_Q8(w_p->cur_near_road.road_p->fix_ang_y)));
        ang.vz = 0;
        vw_angle_to_vector(vec, &ang, VC_Q12F(0.25f));
        watch_tgt_pos[0] = VC_Q8_TO_Q12(vec[0]) + w_p->cam_pos.vx;
        watch_tgt_pos[1] = VC_Q8_TO_Q12(vec[1]) + w_p->cam_pos.vy;
        watch_tgt_pos[2] = VC_Q8_TO_Q12(vec[2]) + w_p->cam_pos.vz;
    } else {
        int32_t chara_to_cam_dist = vc_ret_3d_length(w_p->chara_pos.vx - w_p->cam_pos.vx, 0, w_p->chara_pos.vz - w_p->cam_pos.vz);
        int32_t tgt_watch_cir_r, tgt_watch_cir_r_ext, tgt_chara2watch_cir_dist = 0, watch_y;
        if (cur_rd_area_size == VC_AREA_TINY || cur_rd_area_size == VC_AREA_SMALL) {
            tgt_watch_cir_r = VC_Q12F(1.0f); tgt_watch_cir_r_ext = VC_Q12F(3.0f);
        } else {
            tgt_watch_cir_r = VC_Q12F(2.5f); tgt_watch_cir_r_ext = VC_Q12F(5.5f);
        }
        switch (cam_mv_type) {
        case VC_MV_CHASE:
        case VC_MV_THROUGH_DOOR:
            if (chara_to_cam_dist < (tgt_watch_cir_r + tgt_watch_cir_r_ext))
                tgt_chara2watch_cir_dist = (tgt_watch_cir_r + tgt_watch_cir_r_ext) - chara_to_cam_dist;
            break;
        default:
            break;
        }
        watch_y = VC_Q4_TO_Q12(vc_work.cur_near_road.road_p->ofs_watch_hy) + w_p->chara_bottom_y;
        vc_set_watch_tgt_xz_pos(watch_tgt_pos, (const int32_t *)&w_p->chara_pos, (const int32_t *)&w_p->cam_pos,
                                tgt_chara2watch_cir_dist, tgt_watch_cir_r, w_p->chara_eye_ang_y);
        vc_set_watch_tgt_y_param(watch_tgt_pos, w_p, cam_mv_type, watch_y);
    }
}
/* vcMakeFarWatchTgtPos (vc_main.c:1695-1786, 0x800832B4) — W103-A: the
 * enemy branch is now live. The engine (cited verbatim, :1721-1781):
 *   if (w_p->nearest_enemy != NULL) {
 *       sc_p = w_p->nearest_enemy;
 *       dist = w_p->nearest_enemy_xz_dist;
 *       if (dist < Q12(1.7f)) { adj_dist = (dist * Q12(-0.7f)) / Q12(1.7f); }
 *       else                  { adj_dist = Q12(-0.7f); }
 *       dist += adj_dist;
 *       if (dist < use_dist) { use_dist = dist; }
 *       if (use_dist < Q12(0.4f)) { use_dist = Q12(0.4f); }
 *       ofs_y = Q8_TO_Q12(CHARA_FILE_INFOS[sc_p->model.charaId].cameraOffsetY);
 *       switch (CHARA_FILE_INFOS[sc_p->model.charaId].cameraAnchor) {
 *           default: case CameraAnchor_Character:
 *               watch_y = sc_p->position.vy + ofs_y; break;
 *           case CameraAnchor_Floor:
 *               Collision_SurfaceGet(&surface, sc_p->position.vx, sc_p->position.vz);
 *               if (surface.floorType == FloorType_Default) { watch_y = sc_p->position.vy + ofs_y; }
 *               else { watch_y = surface.floorHeight + ofs_y; }
 *               break;
 *           case CameraAnchor_Camera: watch_y = w_p->watch_pos_y + ofs_y; break;
 *       }
 *       lim_y = (w_p->nearest_enemy_xz_dist >> 1) - Q12(0.5f);
 *       if ((w_p->chara_pos.vy + lim_y) < watch_y) { watch_y = w_p->chara_pos.vy + lim_y; }
 *   }
 * The anchor/offset rows are the engine's own CHARA_FILE_INFOS — the
 * FULL 45-row table below (W136-V2: the pre-fix form hardcoded the
 * 5-row switch — ids 1/11/28/34, everything else falling to the None
 * row 0.0/Character — and forced the Character anchor, while the staged
 * corpus (ANM_CHARA_STEMS, sh1_anm.c) spans 39 chara ids: Mumbler 9
 * -0.8, Floatstinger 15 -2.3, MonsterCybil 24 -1.35, Romper 12 FLOOR,
 * Incubus 22 / MonsterIncubator 23 CAMERA — every one of them read
 * 0.0/Character).
 * The Floor anchor runs the engine's own FloorType_Default fallback (the
 * chara's own Y — no collision surface query exists in the vcam runtime;
 * the documented PoC-side analog of the Collision_SurfaceGet branch, now
 * LIVE for the staged Romper 12). The Camera anchor reads
 * w_p->watch_pos_y — the port of VC_WORK.watch_pos_y (structs.h:151; the
 * PoC field sh1_vcam.h:173); its only engine writer is the Incubus boss
 * update (Vc_LookAtPositionYSet, vc_main.c:113-116, called from
 * incubus.c:932 = 0.65 x the boss bone-2 Y), which the PoC does not
 * stage — the field holds its zero init.                               */
/* e_CameraAnchor (include/bodyprog/view/enums.h:109-114) — the anchor
 * law the CHARA_FILE_INFOS rows carry (the `u16 cameraAnchor : 2`
 * bitfield, chara_file_infos.h:17) */
enum {
    VC_CAM_ANCHOR_CHARACTER = 0,   /* CameraAnchor_Character */
    VC_CAM_ANCHOR_FLOOR     = 1,   /* CameraAnchor_Floor     */
    VC_CAM_ANCHOR_CAMERA    = 2    /* CameraAnchor_Camera    */
};
/* W136-V2: the CHARA_FILE_INFOS camera columns, VERBATIM — the two
 * fields this far-watch anchor reads (vc_main.c:1748-1749, the engine's
 * ONLY reader of either): the cameraAnchor + the cameraOffsetY, one row
 * per e_CharaId 0..44 in the table's own order (chara_file_infos.c:8-52;
 * the id enum chara.h:69-125 — None 0 .. Padlock 44, Chara_Count 45; the
 * engine declares CHARA_FILE_INFOS[45], chara_file_infos.h:23). The :N
 * cites below are chara_file_infos.c LINE numbers; the row index IS the
 * chara id. The engine's only non-Character rows: Romper 12 Floor :20,
 * Incubus 22 Camera :30, MonsterIncubator 23 Camera :31. The offsets are
 * the Q8 macro's exact (s32)(x * 256) truncations (fixed_point.h:30-31
 * TO_FIXED, Q8_SHIFT 8): -0.7 -> -179, -0.6 -> -153, -0.5 -> -128,
 * -0.8 -> -204, -0.9 -> -230, -1.35 -> -345, -2.3 -> -588, 0.0 -> 0.  */
typedef struct { int camera_anchor; int32_t camera_offset_y; } VcCharaCamInfo;
static const VcCharaCamInfo vc_chara_cam_infos[45] = {
    /*  0 Chara_None             :8   */ { VC_CAM_ANCHOR_CHARACTER,     0 },  /* Q8( 0.0)  */
    /*  1 Chara_Harry            :9   */ { VC_CAM_ANCHOR_CHARACTER,  -179 },  /* Q8(-0.7)  */
    /*  2 Chara_AirScreamer      :10  */ { VC_CAM_ANCHOR_CHARACTER,  -153 },  /* Q8(-0.6)  */
    /*  3 Chara_NightFlutter     :11  */ { VC_CAM_ANCHOR_CHARACTER,  -153 },  /* Q8(-0.6)  */
    /*  4 Chara_Groaner          :12  */ { VC_CAM_ANCHOR_CHARACTER,  -179 },  /* Q8(-0.7)  */
    /*  5 Chara_Wormhead         :13  */ { VC_CAM_ANCHOR_CHARACTER,  -179 },  /* Q8(-0.7)  */
    /*  6 Chara_LarvalStalker    :14  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /*  7 Chara_Stalker          :15  */ { VC_CAM_ANCHOR_CHARACTER,  -204 },  /* Q8(-0.8)  */
    /*  8 Chara_GreyChild        :16  */ { VC_CAM_ANCHOR_CHARACTER,  -204 },  /* Q8(-0.8)  */
    /*  9 Chara_Mumbler          :17  */ { VC_CAM_ANCHOR_CHARACTER,  -204 },  /* Q8(-0.8)  */
    /* 10 Chara_HangedScratcher  :18  */ { VC_CAM_ANCHOR_CHARACTER,  -153 },  /* Q8(-0.6)  */
    /* 11 Chara_Creeper          :19  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 12 Chara_Romper           :20  */ { VC_CAM_ANCHOR_FLOOR,      -204 },  /* Q8(-0.8)  */
    /* 13 Chara_Chicken          :21  */ { VC_CAM_ANCHOR_CHARACTER,  -230 },  /* Q8(-0.9)  */
    /* 14 Chara_SplitHead        :22  */ { VC_CAM_ANCHOR_CHARACTER,  -179 },  /* Q8(-0.7)  */
    /* 15 Chara_Floatstinger     :23  */ { VC_CAM_ANCHOR_CHARACTER,  -588 },  /* Q8(-2.3)  */
    /* 16 Chara_PuppetNurse      :24  */ { VC_CAM_ANCHOR_CHARACTER,  -230 },  /* Q8(-0.9)  */
    /* 17 Chara_DummyNurse       :25  */ { VC_CAM_ANCHOR_CHARACTER,  -230 },  /* Q8(-0.9)  */
    /* 18 Chara_PuppetDoctor     :26  */ { VC_CAM_ANCHOR_CHARACTER,  -230 },  /* Q8(-0.9)  */
    /* 19 Chara_DummyDoctor      :27  */ { VC_CAM_ANCHOR_CHARACTER,  -230 },  /* Q8(-0.9)  */
    /* 20 Chara_Twinfeeler       :28  */ { VC_CAM_ANCHOR_CHARACTER,  -179 },  /* Q8(-0.7)  */
    /* 21 Chara_Bloodsucker      :29  */ { VC_CAM_ANCHOR_CHARACTER,  -179 },  /* Q8(-0.7)  */
    /* 22 Chara_Incubus          :30  */ { VC_CAM_ANCHOR_CAMERA,       0 },  /* Q8( 0.0)  */
    /* 23 Chara_MonsterIncubator :31  */ { VC_CAM_ANCHOR_CAMERA,       0 },  /* Q8( 0.0)  */
    /* 24 Chara_MonsterCybil     :32  */ { VC_CAM_ANCHOR_CHARACTER,  -345 },  /* Q8(-1.35) */
    /* 25 Chara_LockerDeadBody   :33  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 26 Chara_Cybil            :34  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 27 Chara_EndingCybil      :35  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 28 Chara_Cheryl           :36  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 29 Chara_Cat              :37  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 30 Chara_Dahlia           :38  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 31 Chara_EndingDahlia     :39  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 32 Chara_Lisa             :40  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 33 Chara_BloodyLisa       :41  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 34 Chara_Alessa           :42  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 35 Chara_GhostChildAlessa :43  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 36 Chara_Incubator        :44  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 37 Chara_BloodyIncubator  :45  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 38 Chara_Kaufmann         :46  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 39 Chara_EndingKaufmann   :47  */ { VC_CAM_ANCHOR_CHARACTER,  -128 },  /* Q8(-0.5)  */
    /* 40 Chara_Flauros          :48  */ { VC_CAM_ANCHOR_CHARACTER,     0 },  /* Q8( 0.0)  */
    /* 41 Chara_LittleIncubus    :49  */ { VC_CAM_ANCHOR_CHARACTER,     0 },  /* Q8( 0.0)  */
    /* 42 Chara_GhostDoctor      :50  */ { VC_CAM_ANCHOR_CHARACTER,     0 },  /* Q8( 0.0)  */
    /* 43 Chara_Parasite         :51  */ { VC_CAM_ANCHOR_CHARACTER,     0 },  /* Q8( 0.0)  */
    /* 44 Chara_Padlock          :52  */ { VC_CAM_ANCHOR_CHARACTER,     0 },  /* Q8( 0.0)  */
};
static void vc_make_far_watch_tgt_pos(int32_t watch_tgt_pos[3], VcWork *w_p, int32_t cur_rd_area_size) {
    int32_t use_dist, watch_y;
    if (cur_rd_area_size == VC_AREA_TINY)       use_dist = VC_Q12F(2.8f);
    else if (cur_rd_area_size == VC_AREA_SMALL) use_dist = VC_Q12F(5.5f);
    else                                        use_dist = VC_Q12F(10.0f);
    watch_y = w_p->chara_pos.vy - VC_Q12F(0.8f);
    if (w_p->nearest_enemy_f) {
        int32_t dist = w_p->nearest_enemy_xz_dist;
        int32_t adj_dist, ofs_y, lim_y;
        if (dist < VC_Q12F(1.7f)) adj_dist = (dist * VC_Q12F(-0.7f)) / VC_Q12F(1.7f);
        else                      adj_dist = VC_Q12F(-0.7f);
        dist += adj_dist;
        if (dist < use_dist) use_dist = dist;
        if (use_dist < VC_Q12F(0.4f)) use_dist = VC_Q12F(0.4f);
        /* ofs_y = Q8_TO_Q12(CHARA_FILE_INFOS[id].cameraOffsetY) (vc_main.c:
         * 1748) — the engine indexes the 45-row table by the id with NO
         * bound check; the PoC's id arrives from the staged GLBs' own
         * extras metadata (sh1_anm_row_chara_id: the ANM_CHARA_IDS roster
         * 1..43 / the extras charaIds.rows[] ids / the 0 default), so an
         * out-of-range id (a hand-edited GLB) clamps to the None row —
         * reject-not-crash, the file's own doctrine                     */
        {
            const VcCharaCamInfo *ci =
                &vc_chara_cam_infos[(w_p->nearest_enemy_chara_id >= 0 &&
                                     w_p->nearest_enemy_chara_id < 45)
                                        ? w_p->nearest_enemy_chara_id : 0];
            int32_t ofs_q8 = ci->camera_offset_y;
            /* Q8 -> Q12 (<<4): the negative rows negate around the POSITIVE
             * shift — the W87-E2 doctrine, no negative left shift:
             * Q8(-0.7f)=(s32)(-179.2)=-179 -> -VC_Q8_TO_Q12(179) = -2864,
             * Q8(-0.5f)=-128 -> -2048 — the exact engine values (the
             * macro's own unsigned shift, above, gives the same bits)    */
            ofs_y = (ofs_q8 < 0) ? -VC_Q8_TO_Q12(-ofs_q8) : VC_Q8_TO_Q12(ofs_q8);
            /* switch (CHARA_FILE_INFOS[id].cameraAnchor) (vc_main.c:1749-1774) */
            switch (ci->camera_anchor) {
            default:
            case VC_CAM_ANCHOR_CHARACTER:   /* watch_y = sc_p->position.vy + ofs_y */
                watch_y = w_p->nearest_enemy_pos.vy + ofs_y;
                break;
            case VC_CAM_ANCHOR_FLOOR:
                /* the engine queries Collision_SurfaceGet (vc_main.c:1757)
                 * and falls back to the chara's own Y when
                 * surface.floorType == FloorType_Default (=0, ipd.h:26) —
                 * the vcam runtime has no surface query, so the PoC-side
                 * analog is the engine's own fallback form (the documented
                 * divergence in the header comment; live for Romper 12)   */
                watch_y = w_p->nearest_enemy_pos.vy + ofs_y;
                break;
            case VC_CAM_ANCHOR_CAMERA:      /* watch_y = w_p->watch_pos_y + ofs_y  */
                watch_y = w_p->watch_pos_y + ofs_y;
                break;
            }
        }
        lim_y = (w_p->nearest_enemy_xz_dist >> 1) - VC_Q12F(0.5f);
        if ((w_p->chara_pos.vy + lim_y) < watch_y) watch_y = w_p->chara_pos.vy + lim_y;
    }
    watch_tgt_pos[0] = w_p->chara_pos.vx + vc_q12_mult(use_dist, vc_sin(w_p->chara_eye_ang_y));
    watch_tgt_pos[1] = watch_y;
    watch_tgt_pos[2] = w_p->chara_pos.vz + vc_q12_mult(use_dist, vc_cos(w_p->chara_eye_ang_y));
}
/* vcMixSelfViewEffectToWatchTgtPos (vc_main.c:1490-1693, 0x80082DF8): the
 * effect-rate mix toward the head-look target. With rate 0 (every CHASE /
 * SETTLE / FIX_ANG road — vcRetSelfViewEffectRate returns 0 below
 * VC_MV_SELF_VIEW) every term below scales by the rate, so the rate-0 early
 * return is exact. The rate is NOT 0 on the whole SELF_VIEW..THROUGH_DOOR
 * range: THROUGH_DOOR runs the Q8(5.6) falloff (vc_main.c:668) and the rail
 * camera sits well inside the 0.5-1.2 m band around the head (the settled
 * HP0001 rail: 0.2-0.3 m — max rate 1433; the spring-in transit crosses
 * the whole band), so the rail blends the watch target toward the head-look
 * point every active tick (V46 B6-F2: the old stub pinned the position mix
 * to the literal rate 0 and dropped the y/z terms entirely — a hard no-op
 * for every nonzero rate).
 *
 * W103-B — THE HEAD-BONE LAW. The engine derives cam_ang from the HEAD
 * BONE matrix (vc_main.c:1410 passes &g_SysWork.playerBoneCoords[
 * HarryBone_Head].workm; :1522 `vwMatrixToAngleYXZ(&cam_ang, head_mat)`)
 * and re-shapes it per the anim status in four switches (:1527-1680). The
 * PoC now has that matrix — the ANM skin write's composed bone-2 world
 * (sh1_anm_player_bone_world, the GsGetLws product) — plus the inst's
 * packed anim status (PLAYER_CHARA().model.anim.status's analog). The
 * verbatim chain runs whenever the player ANM inst provides them; without
 * a player inst the two documented bone-less models below stand (the
 * bone-less head has no look angle of its own):
 *   - THROUGH_DOOR: the door anims are per-map (HarryAnim 38+, harry.h:46)
 *     = unlisted, so every switch takes its DEFAULT branch: vz >>= 1 (the
 *     bone-less head has no roll -> 0), vy = PLAYER_CHARA().rotation.vy
 *     (= VC_WORK.chara_eye_ang_y — vcSetSubjChara passes hr_p->rotation.vy
 *     there, vc_util.c:144-147), and vx = Q12_MULT(vertical_angle,
 *     Q12_ANGLE(252)) replaces the head pitch outright (vc_main.c:1663) —
 *     the default path needs no head matrix at all, which is what makes
 *     the verbatim port possible.
 *   - SELF_VIEW: the standing-IDLE centered-head model (the head look ==
 *     the far-watch direction, i.e. `new` == the current watch target —
 *     the position terms are a no-op, documented; the full IDLE-branch
 *     mix lives in the R2 self-view path — r2_idle_yaw_correct + the
 *     headPitch-8deg+vertical/2 chain, sh1_playback_selfview.c, V46-B6). */
static void vc_mix_self_view_effect_to_watch_tgt_pos(int32_t watch_tgt_pos[3], int16_t *watch_tgt_ang_z_p,
                                                     int32_t effect_rate, int32_t cam_mv_type, VcWork *w_p) {
    int32_t delta_x, delta_y, delta_z, dist_to_target, vertical_angle;
    int32_t cam_ang_vx, cam_ang_vy, cam_ang_vz, new_x, new_y, new_z;
    if (effect_rate == 0) return;   /* every term below scales by effect_rate */

    /* ---- W103-B: THE VERBATIM ENGINE CHAIN (vc_main.c:1490-1693) when the
     * player ANM inst provides the head bone matrix + the anim status      */
    {
        int32_t hR[9], hT[3], anim_status;
        if (sh1_anm_player_bone_world(2 /* HarryBone_Head, harry.h:83 */, hR, hT) &&
            sh1_anm_player_anim_status(&anim_status)) {
            VcSVec cam_ang;        /* q3_12 (SVECTOR, the engine's)         */
            int32_t angle_delta_y, abs_angle_delta_y, corrected_angle_y, temp_dir;
            /* vwMatrixToAngleYXZ(&cam_ang, head_mat) (vc_main.c:1522) — the
             * PoC's own verbatim port above, on the bone-2 world rotation   */
            {
                VcMatrix head_mat;
                for (int i = 0; i < 3; i++)
                    for (int j = 0; j < 3; j++)
                        head_mat.m[i][j] = vc_s16(hR[i * 3 + j]);
                head_mat.t[0] = hT[0]; head_mat.t[1] = hT[1]; head_mat.t[2] = hT[2];
                vw_matrix_to_angle_yxz(&cam_ang, &head_mat);
            }
            /* angle_delta_y = Math_AngleNormalize(cam_ang.vy -
             * sys_work->playerWork.player.rotation.vy) (:1523) — the vcam's
             * body-yaw stand-in is chara_eye_ang_y (the documented subject
             * model: vcSetSubjChara receives the same yaw, vc_util.c:144-
             * 147)                                                            */
            angle_delta_y = vc_angle_normalize(cam_ang.vy - w_p->chara_eye_ang_y);

            /* --- switch 1 (:1527-1544): the head ROLL */
            switch (anim_status) {
            case 6: case 7:            /* ANIM_STATUS(RunForward, 0/1)      */
                break;
            case 34: case 35:          /* ANIM_STATUS(LookAround, 0/1)      */
                if (w_p->nearest_enemy_f) cam_ang.vz = 0;
                break;
            default:
                cam_ang.vz >>= 1;
                break;
            }

            /* --- switch 2 (:1546-1618): the head YAW */
            switch (anim_status) {
            case 44: case 45: case 46: case 47:   /* FallForward/FallBackward */
                break;
            default:
                cam_ang.vy = w_p->chara_eye_ang_y;   /* PLAYER rotation (:1555) */
                break;
            case 34: case 35:          /* LookAround */
                if (w_p->nearest_enemy_f) cam_ang.vy = w_p->chara_eye_ang_y;
                else                     cam_ang.vy += VC_ANGF(30.0f);
                break;
            case 52: case 53:          /* Idle — the dead zone + 1/8 slope */
                abs_angle_delta_y = angle_delta_y < 0 ? -angle_delta_y : angle_delta_y;
                if (abs_angle_delta_y > VC_ANGF(4.0f)) {
                    corrected_angle_y = ((abs_angle_delta_y - VC_ANGF(4.0f)) >> 3) + VC_ANGF(4.0f);
                    if (angle_delta_y < 0) corrected_angle_y = -corrected_angle_y;
                } else {
                    corrected_angle_y = angle_delta_y;
                }
                cam_ang.vy = vc_s16(w_p->chara_eye_ang_y + corrected_angle_y);
                break;
            case 4: case 5: case 6: case 7:            /* WalkForward/RunForward */
            case 24: case 25: case 26: case 27:        /* TurnLeft/TurnRight     */
                angle_delta_y >>= 3;
                if (angle_delta_y >= VC_ANGF(-10.0f)) {
                    corrected_angle_y = angle_delta_y;
                    if (corrected_angle_y > VC_ANGF(10.0f)) corrected_angle_y = VC_ANGF(10.0f);
                } else {
                    corrected_angle_y = VC_ANGF(-10.0f);
                }
                cam_ang.vy = vc_s16(w_p->chara_eye_ang_y + corrected_angle_y);
                break;
            }

            /* --- switch 3 (:1620-1658): the head PITCH (pre-correction) */
            switch (anim_status) {
            case 4:                     /* WalkForward (inactive) */
                break;
            case 54: case 55:           /* IdleExhausted -> >>1, FALLS THROUGH to Idle */
                cam_ang.vx >>= 1;
                /* fall through */
            case 52: case 53:           /* Idle */
                cam_ang.vx -= VC_ANGF(8.0f);
                break;
            case 34: case 35:           /* LookAround */
                if (w_p->nearest_enemy_f) cam_ang.vx = VC_ANGF(-7.0f);
                else                      cam_ang.vx -= VC_ANGF(8.0f);
                break;
            case 24: case 25: case 26: case 27:   /* TurnLeft/TurnRight */
                temp_dir = (w_p->chara_eye_ang_y >> 7) & 0xF;
                if (temp_dir == 0 || temp_dir == 5) cam_ang.vx -= VC_ANGF(1.0f);
                cam_ang.vx -= VC_ANGF(6.0f);
                break;
            default:
                break;
            }

            /* the current watch target relative to the camera (:1509-1516) */
            delta_x = watch_tgt_pos[0] - w_p->cam_pos.vx;
            delta_y = watch_tgt_pos[1] - w_p->cam_pos.vy;
            delta_z = watch_tgt_pos[2] - w_p->cam_pos.vz;
            dist_to_target = vc_ret_3d_length(delta_x, delta_y, delta_z);
            vertical_angle = vc_ratan2(-delta_y, vc_ret_3d_length(delta_x, 0, delta_z));
            if (vertical_angle > VC_ANGF(70.0f))  vertical_angle = VC_ANGF(70.0f);
            if (vertical_angle < VC_ANGF(-70.0f)) vertical_angle = VC_ANGF(-70.0f);
            /* `ratan2(delta_x, delta_z)` result unused (:1518) */

            /* --- switch 4 (:1660-1680): the vertical blend */
            switch (anim_status) {
            default:
                cam_ang.vx = vc_q12_mult(vertical_angle, VC_ANGF(252.0f));
                break;
            case 4: case 5: case 6: case 7:            /* Walk/RunForward */
            case 24: case 25: case 26: case 27:        /* TurnLeft/Right   */
            case 34: case 35: case 52: case 53:       /* LookAround/Idle  */
                cam_ang.vx = vc_s16(cam_ang.vx + (vertical_angle >> 1));
                break;
            }

            VC_LIMIT_RANGE(cam_ang.vx, VC_ANGF(-80.0f), VC_ANGF(80.0f));   /* :1682 */

            /* :1684 — the Z roll mix */
            *watch_tgt_ang_z_p = vc_s16(*watch_tgt_ang_z_p +
                vc_mul_fixed(vc_angle_normalize(cam_ang.vz - *watch_tgt_ang_z_p), effect_rate, VC_Q12_SHIFT));

            /* :1686-1688 — `new`: the aim point dist_to_target along
             * (vx, vy) from the camera                                        */
            new_x = w_p->cam_pos.vx + vc_q12_mult(vc_cos(cam_ang.vx), vc_q12_mult(dist_to_target, vc_sin(cam_ang.vy)));
            new_z = w_p->cam_pos.vz + vc_q12_mult(vc_cos(cam_ang.vx), vc_q12_mult(dist_to_target, vc_cos(cam_ang.vy)));
            new_y = w_p->cam_pos.vy - vc_q12_mult(dist_to_target, vc_sin(cam_ang.vx));
            /* :1690-1692 — the rate-scaled approach toward `new`           */
            watch_tgt_pos[0] += vc_mul_fixed(new_x - watch_tgt_pos[0], effect_rate, VC_Q12_SHIFT);
            watch_tgt_pos[1] += vc_mul_fixed(new_y - watch_tgt_pos[1], effect_rate, VC_Q12_SHIFT);
            watch_tgt_pos[2] += vc_mul_fixed(new_z - watch_tgt_pos[2], effect_rate, VC_Q12_SHIFT);
            return;
        }
    }

    /* ---- the bone-less models (documented above; the pre-W103 forms) */
    cam_ang_vz = 0;                     /* head roll 0 (default: >>= 1, vc_main.c:1542) */
    if (cam_mv_type == VC_MV_SELF_VIEW) {
        /* the centered-head model: the position mix is the documented no-op
         * (see the block comment); only the Z roll term runs             */
        *watch_tgt_ang_z_p = vc_s16(*watch_tgt_ang_z_p +
            vc_mul_fixed(vc_angle_normalize(cam_ang_vz - *watch_tgt_ang_z_p), effect_rate, VC_Q12_SHIFT));
        return;
    }
    /* vc_main.c:1509-1516 — the current watch target relative to the camera */
    delta_x = watch_tgt_pos[0] - w_p->cam_pos.vx;
    delta_y = watch_tgt_pos[1] - w_p->cam_pos.vy;
    delta_z = watch_tgt_pos[2] - w_p->cam_pos.vz;
    dist_to_target = vc_ret_3d_length(delta_x, delta_y, delta_z);
    vertical_angle = vc_ratan2(-delta_y, vc_ret_3d_length(delta_x, 0, delta_z));
    if (vertical_angle > VC_ANGF(70.0f))  vertical_angle = VC_ANGF(70.0f);
    if (vertical_angle < VC_ANGF(-70.0f)) vertical_angle = VC_ANGF(-70.0f);
    /* `ratan2(delta_x, delta_z)` result unused (vc_main.c:1518) */
    /* the unlisted-anim default branches (see the block comment above)   */
    cam_ang_vy = w_p->chara_eye_ang_y;  /* PLAYER rotation (vc_main.c:1555)   */
    cam_ang_vx = vc_q12_mult(vertical_angle, VC_ANGF(252.0f));   /* :1663 */
    VC_LIMIT_RANGE(cam_ang_vx, VC_ANGF(-80.0f), VC_ANGF(80.0f)); /* :1682 */
    /* vc_main.c:1684 — the Z roll mix (vz 0 -> relaxes the roll toward 0;
     * the same term the old stub ran)                                     */
    *watch_tgt_ang_z_p = vc_s16(*watch_tgt_ang_z_p +
        vc_mul_fixed(vc_angle_normalize(cam_ang_vz - *watch_tgt_ang_z_p), effect_rate, VC_Q12_SHIFT));
    /* vc_main.c:1686-1688 — `new`: dist_to_target along (vx, vy) from the
     * camera, the head-look aim point                                    */
    new_x = w_p->cam_pos.vx + vc_q12_mult(vc_cos(cam_ang_vx), vc_q12_mult(dist_to_target, vc_sin(cam_ang_vy)));
    new_z = w_p->cam_pos.vz + vc_q12_mult(vc_cos(cam_ang_vx), vc_q12_mult(dist_to_target, vc_cos(cam_ang_vy)));
    new_y = w_p->cam_pos.vy - vc_q12_mult(dist_to_target, vc_sin(cam_ang_vx));
    /* vc_main.c:1690-1692 — the rate-scaled approach toward `new`        */
    watch_tgt_pos[0] += vc_mul_fixed(new_x - watch_tgt_pos[0], effect_rate, VC_Q12_SHIFT);
    watch_tgt_pos[1] += vc_mul_fixed(new_y - watch_tgt_pos[1], effect_rate, VC_Q12_SHIFT);
    watch_tgt_pos[2] += vc_mul_fixed(new_z - watch_tgt_pos[2], effect_rate, VC_Q12_SHIFT);
}
/* The raw s32 divide under the console's own div-by-zero LO law — the
 * same SwanStation law vc_q12_div_dt rides above (cpu_recompiler_code_
 * generator.c:1453-1458: denom 0 -> LO = -1 for a non-negative numerator,
 * +1 for a negative one). W213: the LIM_UP tangent divide's denominator
 * is Math_Cos(max_cam_ang_x), EXACTLY 0 on the ±90°/±270° lattice of the
 * 4096-angle circle (sh_math_cos = kSineTable[(ang & 0xFFF) + 0x400]:
 * cos(±1024) reads table[2048], cos(±3072) reads table[4096] — both 0),
 * and max_cam_ang_x = ratan2(cam_vy + Q12(5), Q12(13)) - ratan2(112, sy)
 * lands there on a dense (cam_vy, sy) integer lattice (e.g. cam_vy ==
 * Q12(-5) && sy == 0 -> exactly -1024; every pair with term1 - term2 ==
 * ±1024/±3072). The engine has NO guard (vc_main.c:1830) — the console
 * executes the divide and reads LO = ±1, so the tangent collapses to ±1
 * and ofs_y = Q4(±1) = ±16. The old host form divided by zero and
 * SIGFPE'd. */
static int32_t vc_div_mips_lo(int32_t numer, int32_t denom) {
    if (denom != 0) return numer / denom;
    return (numer >= 0) ? -1 : 1;   /* MIPS LO on div-by-zero */
}

/* vcAdjustWatchYLimitHighWhenFarView (vc_main.c:1817-1833, 0x800835E0) */
static void vc_adjust_watch_y_limit_high_when_far_view(int32_t *watch_pos, const int32_t *cam_pos, int32_t sy) {
    int32_t max_cam_ang_x = vc_ratan2(cam_pos[1] + VC_Q12F(5.0f), VC_Q12F(13.0f)) -
                            vc_ratan2(g_vc_screen_height / 2, sy);
    int32_t dist = vc_ret_3d_length(watch_pos[0] - cam_pos[0], 0, watch_pos[2] - cam_pos[2]);
    int32_t cam_ang_x = vc_ratan2(-watch_pos[1] + cam_pos[1], dist);
    if (cam_ang_x > max_cam_ang_x) {
        /* W213: the console's mult/mflo dividend (the wrapped s32 product,
         * vc_q12_mult's own idiom without the shift), then the LO-law
         * divide — Q4(quotient) = quotient << 4 like the engine's Q4() */
        int32_t prod = (int32_t)((uint32_t)VC_FP_FROM(dist, 4) *
                                 (uint32_t)vc_sin(max_cam_ang_x));
        int32_t ofs_y = vc_div_mips_lo(prod, vc_cos(max_cam_ang_x)) * 16;  /* Q4(int) */
        watch_pos[1] = cam_pos[1] - ofs_y;
    }
}
/* vcAutoRenewalWatchTgtPosAndAngZ (vc_main.c:1388-1416, 0x80082B10) */
static void vc_auto_renewal_watch_tgt_pos_and_ang_z(VcWork *w_p, int32_t cam_mv_type, int32_t cur_rd_area_size,
                                                    int32_t far_watch_rate, int32_t self_view_eff_rate) {
    int32_t far_watch_pos[3];
    vc_make_far_watch_tgt_pos(far_watch_pos, w_p, cur_rd_area_size);
    if (cam_mv_type != VC_MV_SELF_VIEW) {
        vc_make_normal_watch_tgt_pos((int32_t *)&w_p->watch_tgt_pos, &w_p->watch_tgt_ang_z, w_p, cam_mv_type, cur_rd_area_size);
        if (far_watch_rate != 0) {
            w_p->watch_tgt_pos.vx += vc_q12_mult(far_watch_rate, far_watch_pos[0] - w_p->watch_tgt_pos.vx);
            w_p->watch_tgt_pos.vy += vc_q12_mult(far_watch_rate, far_watch_pos[1] - w_p->watch_tgt_pos.vy);
            w_p->watch_tgt_pos.vz += vc_q12_mult(far_watch_rate, far_watch_pos[2] - w_p->watch_tgt_pos.vz);
        }
    } else {
        w_p->watch_tgt_pos.vx = far_watch_pos[0]; w_p->watch_tgt_pos.vy = far_watch_pos[1]; w_p->watch_tgt_pos.vz = far_watch_pos[2];
    }
    vc_mix_self_view_effect_to_watch_tgt_pos((int32_t *)&w_p->watch_tgt_pos, &w_p->watch_tgt_ang_z,
                                             self_view_eff_rate, cam_mv_type, w_p);
    if (w_p->watch_tgt_pos.vy > w_p->watch_tgt_max_y) w_p->watch_tgt_pos.vy = w_p->watch_tgt_max_y;
}

/* vcRenewalCamData (vc_main.c:2560-2590, 0x80084BD8) — the spring follow */
static void vc_renewal_cam_data(VcWork *w_p, const VcCamMvParam *cam_mv_prm_p) {
    int32_t dec_spd_per_dist_xz, dec_spd_per_dist_y;
    if (w_p->flags & VC_WARP_CAM_F) {
        w_p->cam_mv_ang_y = vc_s16(vc_ratan2(w_p->cam_tgt_pos.vx - w_p->cam_pos.vx, w_p->cam_tgt_pos.vz - w_p->cam_pos.vz));
        w_p->cam_pos = w_p->cam_tgt_pos;
        w_p->cam_velo.vx = w_p->cam_velo.vy = w_p->cam_velo.vz = 0;
        return;
    }
    dec_spd_per_dist_xz = vc_mul_float_precise(cam_mv_prm_p->accel_xz, 0.4f, VC_Q12_SHIFT);
    dec_spd_per_dist_y  = vc_mul_float_precise(cam_mv_prm_p->accel_y,  1.0f, VC_Q12_SHIFT);
    vw_renewal_xz_velocity_to_target_pos(&w_p->cam_velo.vx, &w_p->cam_velo.vz, (const int32_t *)&w_p->cam_pos, (const int32_t *)&w_p->cam_tgt_pos,
                                         VC_Q12F(0.1f), cam_mv_prm_p->accel_xz, cam_mv_prm_p->max_spd_xz,
                                         dec_spd_per_dist_xz, VC_Q12F(12.0f));
    w_p->cam_velo.vy = vw_ret_new_velocity_to_target_val(w_p->cam_velo.vy, w_p->cam_pos.vy, w_p->cam_tgt_pos.vy,
                                                         cam_mv_prm_p->accel_y, cam_mv_prm_p->max_spd_y, dec_spd_per_dist_y);
    w_p->cam_mv_ang_y = vc_s16(vc_ratan2(w_p->cam_velo.vx, w_p->cam_velo.vz));
    w_p->cam_pos.vx += vc_mul_fixed(w_p->cam_velo.vx, g_vc_delta_time, VC_Q12_SHIFT);
    w_p->cam_pos.vy += vc_mul_fixed(w_p->cam_velo.vy, g_vc_delta_time, VC_Q12_SHIFT);
    w_p->cam_pos.vz += vc_mul_fixed(w_p->cam_velo.vz, g_vc_delta_time, VC_Q12_SHIFT);
}

/* vcMakeNewBaseCamAng (vc_main.c:2637-2743, 0x80084EDC) */
static void vc_make_new_base_cam_ang(VcSVec *new_base_ang, int32_t cam_mv_type, VcWork *w_p) {
    static const int32_t ANGLES[7] = {
        VC_ANGF(0.0f), VC_ANGF(15.0f), VC_ANGF(60.0f), VC_ANGF(110.0f), VC_ANGF(110.0f), VC_ANGF(0.0f), VC_ANGF(0.0f)
    };
    int32_t sp18[5];
    int32_t deltaX = VC_Q12_TO_Q8(w_p->watch_tgt_pos.vx - w_p->cam_pos.vx);
    int32_t deltaY = VC_Q12_TO_Q8(w_p->watch_tgt_pos.vy - w_p->cam_pos.vy);
    int32_t deltaZ = VC_Q12_TO_Q8(w_p->watch_tgt_pos.vz - w_p->cam_pos.vz);
    if (w_p->flags & VC_USER_WATCH_F) {
        new_base_ang->vx = 0; new_base_ang->vy = 0; new_base_ang->vz = 0;
    } else if (cam_mv_type != VC_MV_SETTLE) {
        new_base_ang->vx = 0; new_base_ang->vy = 0; new_base_ang->vz = 0;
    } else {
        /* W117: vc_main.c:2684 uses vwRet3DLength(deltaX, Q12(0.0f),
         * deltaZ) — the SHIFT-SCALED magnitude (Math_MagnitudeShiftGet),
         * not the direct 2D form (the sibling call at :2267 is ported
         * with vc_ret_3d_length; this site kept the plain 2D mag). The
         * two agree only below the first shift threshold — Q12(4.0) on
         * the Q12 operand = 64 m in the Q8 domain here. */
        int32_t angle     = vc_ratan2(-deltaY, vc_ret_3d_length(deltaX, VC_Q12F(0.0f), deltaZ));
        int32_t temp_v0   = vc_ratan2(deltaX, deltaZ);
        int32_t temp_v1   = VC_Q12_ANGLE_FROM_Q8(w_p->cur_near_road.road_p->fix_ang_x);
        int32_t temp_a0_2 = VC_Q12_ANGLE_FROM_Q8(w_p->cur_near_road.road_p->fix_ang_y);
        int32_t temp_v1_2 = vc_ang_norm_s(temp_v0 - temp_v1);
        int32_t temp_v0_2 = vc_ang_norm_s(temp_v0 - temp_a0_2);
        int32_t new_base_ang_y;
        if (temp_v1_2 >= 0 && temp_v0_2 <= 0)      new_base_ang_y = temp_v0;
        else if (VC_ABS(temp_v1_2) < VC_ABS(temp_v0_2)) new_base_ang_y = temp_v1;
        else                                        new_base_ang_y = temp_a0_2;
        if (!(w_p->flags & VC_WARP_WATCH_F)) {
            if (w_p->chara_mv_spd != 0 && angle < VC_ANGF(75.0f) && angle > VC_ANGF(-75.0f)) {
                int32_t temp_t0   = vc_ang_norm_s(new_base_ang_y - w_p->base_cam_ang.vy);
                int32_t temp_a0_3 = vc_q12_mult_precise(g_vc_delta_time, VC_ANGF(120.0f));
                int32_t var_v1_2  = VC_CLAMP(temp_t0, -temp_a0_3, temp_a0_3);
                new_base_ang_y = w_p->base_cam_ang.vy + var_v1_2;
            } else {
                new_base_ang_y = w_p->base_cam_ang.vy;
            }
        }
        {
            int32_t new_base_ang_x = angle;
            if (new_base_ang_x < 0) new_base_ang_x = -new_base_ang_x;
            for (int i = 0; i < 5; i++) sp18[i] = ANGLES[i];
            new_base_ang_x = fx_oresen_hokan(sp18, 5, new_base_ang_x, 0, VC_Q12F(0.25f));
            new_base_ang_x = VC_CLAMP(new_base_ang_x, VC_ANGF(0.0f), VC_ANGF(90.0f));
            if (angle < 0) new_base_ang_x = -new_base_ang_x;
            new_base_ang->vx = vc_s16(new_base_ang_x);
            new_base_ang->vy = vc_s16(new_base_ang_y);
            new_base_ang->vz = 0;
        }
    }
}

/* vcRenewalBaseCamAngAndAdjustOfsCamAng (vc_main.c:2745-2762, 0x800851B0) */
static void vc_renewal_base_cam_ang_and_adjust_ofs_cam_ang(VcWork *w_p, const VcSVec *new_base_cam_ang) {
    VcMatrix old_base_mat, new_base_mat, new_base_matT, ofs_mat, adj_ofs_mat;
    ofs_mat = vc_identity_matrix;
    vc_rot_matrix_zxy_neg(&w_p->base_cam_ang, &old_base_mat);
    vc_rot_matrix_zxy_neg(new_base_cam_ang, &new_base_mat);
    vc_transpose_matrix(&new_base_mat, &new_base_matT);
    vc_rot_matrix_zxy_neg(&w_p->ofs_cam_ang, &adj_ofs_mat);
    vc_mul_matrix(&new_base_matT, &old_base_mat, &ofs_mat);
    vc_mul_matrix(&ofs_mat, &adj_ofs_mat, &adj_ofs_mat);
    vw_matrix_to_angle_yxz(&w_p->ofs_cam_ang, &adj_ofs_mat);
    w_p->base_cam_ang = *new_base_cam_ang;
}

/* vcMakeOfsCamTgtAng (vc_main.c:2764-2775, 0x800852C8) */
static void vc_make_ofs_cam_tgt_ang(VcSVec *ofs_tgt_ang, const VcMatrix *base_matT, VcWork *w_p) {
    int32_t offset[3];
    offset[0] = VC_Q12_TO_Q8(w_p->watch_tgt_pos.vx - w_p->cam_pos.vx);
    offset[1] = VC_Q12_TO_Q8(w_p->watch_tgt_pos.vy - w_p->cam_pos.vy);
    offset[2] = VC_Q12_TO_Q8(w_p->watch_tgt_pos.vz - w_p->cam_pos.vz);
    offset[0] = vc_s16(offset[0]); offset[1] = vc_s16(offset[1]); offset[2] = vc_s16(offset[2]);
    vc_apply_matrix_sv(base_matT, offset);
    vw_vector_to_angle(ofs_tgt_ang, offset);
    ofs_tgt_ang->vz = w_p->watch_tgt_ang_z;
}
/* vcMakeOfsCam2CharaBottomAndTopAngByBaseMatT (vc_main.c:2777-2794, 0x80085358) */
static void vc_make_ofs_cam2chara_bottom_and_top_ang(VcSVec *ofs_cam2chara_btm_ang, VcSVec *ofs_cam2chara_top_ang,
                                                     const VcMatrix *base_matT, const int32_t cam_pos[3],
                                                     const int32_t chara_pos[3], int32_t chara_bottom_y, int32_t chara_top_y) {
    int32_t offset[3];
    offset[0] = vc_s16(VC_Q12_TO_Q8(chara_pos[0] - cam_pos[0]));
    offset[1] = vc_s16(VC_Q12_TO_Q8(chara_bottom_y - cam_pos[1]));
    offset[2] = vc_s16(VC_Q12_TO_Q8(chara_pos[2] - cam_pos[2]));
    vc_apply_matrix_sv(base_matT, offset);
    vw_vector_to_angle(ofs_cam2chara_btm_ang, offset);
    offset[0] = vc_s16(VC_Q12_TO_Q8(chara_pos[0] - cam_pos[0]));
    offset[1] = vc_s16(VC_Q12_TO_Q8(chara_top_y - cam_pos[1]));
    offset[2] = vc_s16(VC_Q12_TO_Q8(chara_pos[2] - cam_pos[2]));
    vc_apply_matrix_sv(base_matT, offset);
    vw_vector_to_angle(ofs_cam2chara_top_ang, offset);
}
/* vcAdjCamOfsAngByCharaInScreen (vc_main.c:2796-2844, 0x80085460) */
static void vc_adj_cam_ofs_ang_by_chara_in_screen(VcSVec *cam_ang, const VcSVec *ofs_cam2chara_btm_ang,
                                                  const VcSVec *ofs_cam2chara_top_ang, VcWork *w_p) {
    int32_t adj_cam_ang_x, var_a1, adj_cam_ang_y;
    int32_t watch2chr_bottom_ofs_ang_x = vc_angle_normalize(ofs_cam2chara_btm_ang->vx - cam_ang->vx);
    int32_t watch2chr_top_ofs_ang_x    = vc_angle_normalize(ofs_cam2chara_top_ang->vx - cam_ang->vx);
    int32_t watch2chr_ofs_ang_y        = vc_angle_normalize(ofs_cam2chara_top_ang->vy - cam_ang->vy);
    adj_cam_ang_y = (watch2chr_ofs_ang_y > w_p->scr_half_ang_wx) ? (watch2chr_ofs_ang_y - w_p->scr_half_ang_wx) :
                    ((-w_p->scr_half_ang_wx > watch2chr_ofs_ang_y) ? (w_p->scr_half_ang_wx + watch2chr_ofs_ang_y) : 0);
    var_a1 = (watch2chr_bottom_ofs_ang_x >= -w_p->scr_half_ang_wy) ? 0 : (watch2chr_bottom_ofs_ang_x + w_p->scr_half_ang_wy);
    if (w_p->scr_half_ang_wy < (watch2chr_top_ofs_ang_x - var_a1)) var_a1 = watch2chr_top_ofs_ang_x - w_p->scr_half_ang_wy;
    if (var_a1 < VC_ANGF(-30.0f)) adj_cam_ang_x = VC_ANGF(-30.0f);
    else { adj_cam_ang_x = var_a1; if (var_a1 > VC_ANGF(30.0f)) adj_cam_ang_x = VC_ANGF(30.0f); }
    cam_ang->vy = vc_s16(cam_ang->vy + adj_cam_ang_y);
    cam_ang->vx = vc_s16(adj_cam_ang_x + cam_ang->vx);
}
/* vcAdjCamOfsAngByOfsAngSpd (vc_main.c:2846-2870, 0x8008555C) */
static void vc_adj_cam_ofs_ang_by_ofs_ang_spd(VcSVec *ofs_ang, VcSVec *ofs_ang_spd, const VcSVec *ofs_tgt_ang,
                                              const VcWatchMvParam *prm_p) {
    VcSVec unused;
    int32_t max_spd_dec_per_dist_x = vc_mul_float_precise(prm_p->ang_accel_x, 8.0f, VC_Q12_SHIFT);
    int32_t max_spd_dec_per_dist_y = vc_mul_float_precise(prm_p->ang_accel_y, 3.0f, VC_Q12_SHIFT);
    int32_t max_spd_dec_per_dist_z = vc_mul_float_precise(prm_p->ang_accel_y, 3.3f, VC_Q12_SHIFT);   /* computed, unused (vc_main.c:2858) */
    (void)max_spd_dec_per_dist_z;
    unused.vx = vc_s16(vc_angle_normalize(ofs_tgt_ang->vx - ofs_ang->vx));
    unused.vy = vc_s16(vc_angle_normalize(ofs_tgt_ang->vy - ofs_ang->vy));
    unused.vz = vc_s16(vc_angle_normalize(ofs_tgt_ang->vz - ofs_ang->vz));
    (void)unused;
    ofs_ang_spd->vx = vc_s16(vw_ret_new_ang_spd_to_target_ang(ofs_ang_spd->vx, ofs_ang->vx, ofs_tgt_ang->vx,
                                                              prm_p->ang_accel_x, prm_p->max_ang_spd_x, max_spd_dec_per_dist_x));
    ofs_ang_spd->vy = vc_s16(vw_ret_new_ang_spd_to_target_ang(ofs_ang_spd->vy, ofs_ang->vy, ofs_tgt_ang->vy,
                                                              prm_p->ang_accel_y, prm_p->max_ang_spd_y, max_spd_dec_per_dist_y));
    ofs_ang_spd->vz = vc_s16(vw_ret_new_ang_spd_to_target_ang(ofs_ang_spd->vz, ofs_ang->vz, ofs_tgt_ang->vz,
                                                              VC_Q12F(0.4f), VC_ANGF(144.0f), VC_Q12F(3.0f)));
    ofs_ang->vx = vc_s16(ofs_ang->vx + vc_q12_mult_precise(ofs_ang_spd->vx, g_vc_delta_time));
    ofs_ang->vy = vc_s16(ofs_ang->vy + vc_q12_mult_precise(ofs_ang_spd->vy, g_vc_delta_time));
    ofs_ang->vz = vc_s16(ofs_ang->vz + vc_q12_mult_precise(ofs_ang_spd->vz, g_vc_delta_time));
}
/* vcMakeCamMatAndCamAngByBaseAngAndOfsAng (vc_main.c:2872-2886, 0x800857EC) */
static void vc_make_cam_mat_and_cam_ang(VcSVec *cam_mat_ang, VcMatrix *cam_mat, const VcSVec *base_cam_ang,
                                        const VcSVec *ofs_cam_ang, const int32_t cam_pos[3]) {
    VcMatrix base_mat, ofs_mat;
    cam_mat->t[0] = VC_Q12_TO_Q8(cam_pos[0]);
    cam_mat->t[1] = VC_Q12_TO_Q8(cam_pos[1]);
    cam_mat->t[2] = VC_Q12_TO_Q8(cam_pos[2]);
    vc_rot_matrix_zxy_neg(base_cam_ang, &base_mat);
    vc_rot_matrix_zxy_neg(ofs_cam_ang, &ofs_mat);
    vc_mul_matrix(&base_mat, &ofs_mat, cam_mat);
    vw_matrix_to_angle_yxz(cam_mat_ang, cam_mat);
}
/* vcRenewalCamMatAng (vc_main.c:2592-2635, 0x80084D54) */
static void vc_renewal_cam_mat_ang(VcWork *w_p, const VcWatchMvParam *watch_mv_prm_p, int32_t cam_mv_type,
                                   int visible_chara_f) {
    VcSVec ofs_tgt_ang, new_base_cam_ang, ofs_cam2chara_btm_ang, ofs_cam2chara_top_ang;
    VcMatrix new_base_matT;
    vc_make_new_base_cam_ang(&new_base_cam_ang, cam_mv_type, w_p);
    if (new_base_cam_ang.vx != w_p->base_cam_ang.vx ||
        new_base_cam_ang.vy != w_p->base_cam_ang.vy ||
        new_base_cam_ang.vz != w_p->base_cam_ang.vz)
        vc_renewal_base_cam_ang_and_adjust_ofs_cam_ang(w_p, &new_base_cam_ang);
    vc_rot_matrix_zxy_neg(&w_p->base_cam_ang, &new_base_matT);
    vc_transpose_matrix(&new_base_matT, &new_base_matT);
    vc_make_ofs_cam_tgt_ang(&ofs_tgt_ang, &new_base_matT, w_p);
    if (visible_chara_f) {
        vc_make_ofs_cam2chara_bottom_and_top_ang(&ofs_cam2chara_btm_ang, &ofs_cam2chara_top_ang, &new_base_matT,
                                                 (const int32_t *)&w_p->cam_pos, (const int32_t *)&w_p->chara_pos, w_p->chara_bottom_y, w_p->chara_top_y);
        vc_adj_cam_ofs_ang_by_chara_in_screen(&ofs_tgt_ang, &ofs_cam2chara_btm_ang, &ofs_cam2chara_top_ang, w_p);
    }
    if (w_p->flags & VC_WARP_WATCH_F) {
        w_p->ofs_cam_ang = ofs_tgt_ang;
        w_p->ofs_cam_ang_spd.vx = w_p->ofs_cam_ang_spd.vy = w_p->ofs_cam_ang_spd.vz = 0;
    } else {
        vc_adj_cam_ofs_ang_by_ofs_ang_spd(&w_p->ofs_cam_ang, &w_p->ofs_cam_ang_spd, &ofs_tgt_ang, watch_mv_prm_p);
    }
    vc_make_cam_mat_and_cam_ang(&w_p->cam_mat_ang, &w_p->cam_mat, &new_base_cam_ang, &w_p->ofs_cam_ang, (const int32_t *)&w_p->cam_pos);
}

/* vcCamMatNoise (vc_main.c:2934-2942, 0x80085A7C) — the PoC's verbatim
 * port r2_cam_mat_noise (sh1_playback_selfview.c; FP_RADIAN speeds
 * R2_NS_*); the s16 matrix element store truncates like the engine    */
#define vc_cam_mat_noise(noise_w, spd1, spd2, t) r2_cam_mat_noise((noise_w), (spd1), (spd2), (t))
/* vcSetDataToVwSystem (vc_main.c:2888-2932, 0x80085884) — the PoC has no
 * look-at bone/matrix hooks (updateLookAtPoint has no writer; the
 * updateLookAtMat half IS armed — see W135-A2 below)
 * W135-A2 (D6): updateLookAtMat IS now settable — the 5 bone-camera shots
 * (Vc_SetLookAtMatFromBoneCoord, the walk's rows) arm it + the branch
 * order is the engine's own (:2894-2905): updateLookAtPoint first (the
 * HIDDEN1 item-screen form — the port has no entou compose: the honest
 * tail), then updateLookAtMat (the lookAtMat pushed DIRECTLY, one-shot),
 * then the SELF_VIEW noise, else the cam_mat. */
static void vc_set_data_to_vw_system(VcWork *w_p, int32_t cam_mv_type) {
    VcMatrix noise_cam_mat, noise_mat;
    VcSVec noise_ang;
    if (w_p->updateLookAtMat) {
        /* vc_main.c:2901-2905: vwSetViewInfoDirectMatrix(NULL, &w_p->
         * lookAtMat) — the view IS the bone mat (the one-shot consume) */
        w_p->updateLookAtMat = 0;
        w_p->view_mat = w_p->lookAtMat;
    } else
    if (cam_mv_type == VC_MV_SELF_VIEW) {
        vc_self_view_timer += g_vc_delta_time;
        noise_ang.vx = vc_s16(vc_cam_mat_noise(4, R2_NS1_VX, R2_NS2_VX, vc_self_view_timer));
        noise_ang.vy = vc_s16(vc_cam_mat_noise(2, R2_NS1_VY, R2_NS2_VY, vc_self_view_timer));
        noise_ang.vz = 0;
        vc_rot_matrix_zxy_neg(&noise_ang, &noise_mat);
        noise_mat.m[0][0] = vc_s16(noise_mat.m[0][0] + vc_cam_mat_noise(12, R2_NS_M00, R2_NS_M01, vc_self_view_timer));
        noise_mat.m[0][1] = vc_s16(noise_mat.m[0][1] + vc_cam_mat_noise(12, R2_NS_M02, R2_NS2_VY, vc_self_view_timer));
        noise_mat.m[0][2] = vc_s16(noise_mat.m[0][2] + vc_cam_mat_noise(12, R2_NS_M02, R2_NS2_VX, vc_self_view_timer));
        noise_mat.m[1][0] = vc_s16(noise_mat.m[1][0] + vc_cam_mat_noise(12, R2_NS_M10, R2_NS_M10, vc_self_view_timer));
        noise_mat.m[1][1] = vc_s16(noise_mat.m[1][1] + vc_cam_mat_noise(12, R2_NS_M01, R2_NS1_VY, vc_self_view_timer));
        noise_mat.m[1][2] = vc_s16(noise_mat.m[1][2] + vc_cam_mat_noise(12, R2_NS_M12, R2_NS_M1X, vc_self_view_timer));
        vc_mul_matrix(&w_p->cam_mat, &noise_mat, &noise_cam_mat);
        noise_cam_mat.t[0] = w_p->cam_mat.t[0];
        noise_cam_mat.t[1] = w_p->cam_mat.t[1];
        noise_cam_mat.t[2] = w_p->cam_mat.t[2];
        w_p->view_mat = noise_cam_mat;
    } else {
        w_p->view_mat = w_p->cam_mat;
    }
    /* W171: THE PAN BASIS — this function's vwSetViewInfoDirectMatrix
     * push (vc_main.c:2904 bone / :2926 self-view noise / :2930 cam_mat)
     * is the moment the engine's view coord becomes THIS tick's view
     * matrix; Vc_StereoBalanceGet dots it back via
     * Vw_CoordHierarchyMatrixCompute(vwGetViewCoord(), ...) (vc_util.c:
     * 384-385) + Math_MultiplyMatrix's first-column dot (math.h:137-140).
     * Stage the pushed matrix's first column (Q12 entries) into the
     * audio module so positional fires pan by it. The engine order is
     * preserved: the map-event driver (Sfx_WithFlagsPlay) runs BEFORE
     * vcMoveAndSetCamera->vcExecCamera in the frame (game_sys_states.c:
     * 151 vs the sysstate func above it), so a fire sees LAST tick's
     * staged column — here too (the fires run in the DMS walk, before
     * this tick's exec). Before W171 nothing staged the basis outside
     * the FOGPOC_SFXVIEW test knob, so Vc_StereoBalanceGet's port twin
     * always returned the mono default 0 (vc_util.c:371-374 form) and
     * every positional SFX played centered. */
    sh1_audio_sfx_listener_view((double)w_p->view_mat.m[0][0],
                                (double)w_p->view_mat.m[1][0],
                                (double)w_p->view_mat.m[2][0]);
}

/* vcRetSmoothCamMvF (vc_main.c:398-445, 0x800812CC) */
static int32_t vc_ret_smooth_cam_mv_f(const int32_t *old_pos, const int32_t *now_pos,
                                      const VcSVec *old_ang, const VcSVec *now_ang) {
#define MOVE_DIST_MAX   VC_Q12F(0.0125f)
#define ROT_X_ANGLE_MAX VC_ANGF(20.0f)
#define ROT_Y_ANGLE_MAX VC_ANGF(30.0f)
#define INTRPT_TIME_MIN VC_Q12F(1.0f)
#define INTRPT_TIME_MAX VC_Q12F(4.0f)
    int32_t intrpt = (g_vc_delta_time * 4096) / VC_TIMESTEP_60_FPS;   /* Q12(g_DeltaTime) / TIMESTEP_60_FPS */
    int32_t mv_vec, rot_x, rot_y;
    intrpt = VC_CLAMP(intrpt, INTRPT_TIME_MIN, INTRPT_TIME_MAX);
    mv_vec = vc_ret_3d_length(VC_Q12_TO_Q8(now_pos[0] - old_pos[0]),
                              VC_Q12_TO_Q8(now_pos[1] - old_pos[1]),
                              VC_Q12_TO_Q8(now_pos[2] - old_pos[2]));
    mv_vec = (mv_vec * 4096) / intrpt;                                 /* Q12(mv_vec) / intrpt */
    if (mv_vec > MOVE_DIST_MAX) return VC_MV_CHASE;
    rot_x = (((now_ang->vx - old_ang->vx) >= 0) ? (now_ang->vx - old_ang->vx) : (old_ang->vx - now_ang->vx)) * 4096 / intrpt;
    if (rot_x > ROT_X_ANGLE_MAX) return VC_MV_CHASE;
    rot_y = VC_ABS(vc_angle_normalize(now_ang->vy - old_ang->vy)) * 4096 / intrpt;
    rot_x = ((now_ang->vx - old_ang->vx) >= 0) ? now_ang->vx : old_ang->vx;   /* regalloc line (vc_main.c:435) */
    (void)rot_x;
    rot_y = vc_q12_mult(rot_y, vc_cos(now_ang->vx));
    return (rot_y <= ROT_Y_ANGLE_MAX) ? VC_MV_SETTLE : VC_MV_CHASE;
#undef MOVE_DIST_MAX
#undef ROT_X_ANGLE_MAX
#undef ROT_Y_ANGLE_MAX
#undef INTRPT_TIME_MIN
#undef INTRPT_TIME_MAX
}

/* vcExecCamera (vc_main.c:292-363, 0x80080FBC) — returns the smooth flag */
static int32_t vc_exec_camera(void) {
    VcVec3 sv_old_cam_pos;
    VcSVec sv_old_cam_mat_ang;
    const VcWatchMvParam *watch_mv_prm_p;
    const VcCamMvParam *cam_mv_prm_p;
    int32_t cur_rd_area_size, cur_cam_mv_type, self_view_eff_rate, far_watch_rate, warp_f;
    uint32_t cur_rd_flags;
    sv_old_cam_pos     = vc_work.cam_pos;
    sv_old_cam_mat_ang = vc_work.cam_mat_ang;
    if (!vc_work.view_cam_active_f) return VC_MV_CHASE;
    /* vcSetAllNpcDeadTimer: no NPCs */
    /* SetGeomScreen(vcWork.geom_screen_dist) */
    vc_pre_set_data_in_vc_work(&vc_work, vc_work.vc_road_ary_list);
    warp_f           = vc_set_cur_near_road_in_vc_work(&vc_work);
    cur_rd_flags     = vc_work.cur_near_road.road_p->flags;
    cur_rd_area_size = vc_work.cur_near_road.road_p->area_size_type;
    cur_cam_mv_type  = vc_ret_cur_cam_mv_type(&vc_work);
    /* the look button: CHECK_FLAG(VC_PRS_F_VIEW_F, !extraViewCtrl) (vc_main.c:322) — under the
     * default Normal ctrl scheme the button HELD is the far watch; Reverse inverts it */
    far_watch_rate     = vc_ret_far_watch_rate(VC_CHECK_FLAG(vc_work.flags, VC_PRS_F_VIEW_F, !g_vc_extra_view_ctrl), cur_cam_mv_type, &vc_work);
    self_view_eff_rate = vc_ret_self_view_effect_rate(cur_cam_mv_type, far_watch_rate, &vc_work);
    if (!(vc_work.flags & (VC_USER_CAM_F | VC_USER_WATCH_F)))
        vc_set_flags_by_cam_mv_type(cur_cam_mv_type, far_watch_rate, warp_f);
    if (vc_work.flags & VC_WARP_CAM_TGT_F) vc_work.old_cam_excl_area_r = VC_NO_VALUE;
    vc_get_use_watch_and_cam_mv_param(&watch_mv_prm_p, &cam_mv_prm_p, self_view_eff_rate, &vc_work);
    if (!(vc_work.flags & VC_USER_CAM_F))
        vc_auto_renewal_cam_tgt_pos(&vc_work, cur_cam_mv_type, cam_mv_prm_p, cur_rd_flags, cur_rd_area_size, far_watch_rate);
    vc_renewal_cam_data(&vc_work, cam_mv_prm_p);
    if (!(vc_work.flags & VC_USER_WATCH_F)) {
        vc_auto_renewal_watch_tgt_pos_and_ang_z(&vc_work, cur_cam_mv_type, cur_rd_area_size, far_watch_rate, self_view_eff_rate);
        if ((vc_work.cur_near_road.road_p->flags & VC_RD_LIM_UP_FAR_VIEW_F) &&
            (vc_work.cur_near_road.road_p->cam_mv_type == VC_MV_CHASE || cur_cam_mv_type == VC_MV_SELF_VIEW))
            vc_adjust_watch_y_limit_high_when_far_view((int32_t *)&vc_work.watch_tgt_pos, (const int32_t *)&vc_work.cam_pos, vc_work.geom_screen_dist);
    }
    vc_renewal_cam_mat_ang(&vc_work, watch_mv_prm_p, cur_cam_mv_type, (vc_work.flags & VC_VISIBLE_CHARA_F) != 0);
    vc_set_data_to_vw_system(&vc_work, cur_cam_mv_type);
    vc_work.through_door_activate_init_f = 0;
    vc_work.flags &= ~(uint32_t)(VC_WARP_CAM_F | VC_WARP_WATCH_F | VC_WARP_CAM_TGT_F);
    return vc_ret_smooth_cam_mv_f((const int32_t *)&sv_old_cam_pos, (const int32_t *)&vc_work.cam_pos, &sv_old_cam_mat_ang, &vc_work.cam_mat_ang);
}

/* ====================================================================
 * E. THE PoC RUNTIME GLUE — the opt-in --vcam mode
 * ==================================================================== */
int vc_cam_mv_type_from_name(const char *s) {
    if (!s) return -1;
    if (!strcmp(s, "VC_MV_CHASE"))        return VC_MV_CHASE;
    if (!strcmp(s, "VC_MV_SETTLE"))       return VC_MV_SETTLE;
    if (!strcmp(s, "VC_MV_FIX_ANG"))      return VC_MV_FIX_ANG;
    if (!strcmp(s, "VC_MV_SELF_VIEW"))    return VC_MV_SELF_VIEW;
    if (!strcmp(s, "VC_MV_THROUGH_DOOR")) return VC_MV_THROUGH_DOOR;
    return -1;
}

struct Sh1Vcam {
    int      on;                 /* --vcam                                         */
    int      hasStatic;          /* --vcam-harry X Y Z                             */
    v3       harryGlb, faceGlb;  /* GLB metres                                     */
    int      hasFace;
    int      roadCount;          /* parsed zones (END excluded)                    */
    int      ticks;
    int32_t  smoothF;            /* the last vcExecCamera return (0 chase/1 settle) */
    int32_t  lensFlare;          /* Vc_LensFlareTypeGet() this tick                */
    int32_t  camMvType;          /* the cur road's cam_mv_type this tick           */
    int      roadIdx;            /* cur_near_road's index in the zone table, -1 null */
    int      warpCount;          /* ticks that returned warp_f (diagnostic)         */
    /* Harry's per-tick kinematics for vcSetSubjChara                    */
    int32_t  prevPosQ12[3], prevYaw;
    int      hasPrev;
    int32_t  mvSpd;              /* q19_12 m/s (per-tick displacement / dt)        */
    int32_t  angSpd;             /* q19_12 angle/s ((delta << 12) / dt)            */
    /* W84: the look button (Pad_ButtonHeldBind(view)) — held from tick
     * viewHeldFromTick on (0 = from the boot); 0/1 is the pad state, the
     * engine's own VC_PRS_F_VIEW_F plumbing does the rest              */
    int      viewHeld;           /* --far-watch N (>= 0.5 = held)                  */
    int      viewHeldFromTick;   /* --far-watch-t T -> the tick the button goes down */
    /* W84: the through-door rail (--door-rail): armed at the boot like
     * SysFlag_SetCameraRail -> vcSetCameraUseWarp -> vcSetFirstCamWork;
     * railWalk m/s walks Harry straight on from the door pose            */
    int      doorRail;           /* the boot armed the rail                        */
    int      doorRailWalk;       /* --door-rail-walk V * 1000 (m/s)                */
    v3       doorFwd;            /* the door facing (GLB), for the walk           */
    int32_t  railWalkQ12;       /* W103-C: the walked distance (Q12 m) — the engine's own
                                 * integration (position += moveSpeed * g_DeltaTime per tick,
                                 * player_control.c:6887), replacing the old constant-dt
                                 * ticks*dt form that assumed the 136 steady state    */
    /* W130 — THE SCRIPTED WALK (--vcam-walk V): Harry walks straight on
     * from the boot pose at V m/s WITHOUT arming the through-door rail —
     * the per-tick gate's driver (tools/tests/camera_pertick_gate.py). The
     * integration is the engine's own per-tick position law (position +=
     * moveSpeed * g_DeltaTime, player_control.c:6887 — the same form
     * --door-rail-walk runs), on the same g_DeltaTime vcam_set_step_dt just
     * armed for THIS tick.                                            */
    int      walkMps;            /* --vcam-walk V * 1000 (m/s)                     */
    v3       walkFwd;            /* the walk bearing (GLB, the boot facing)         */
    int32_t  walkQ12;           /* the walked distance (Q12 m) — the same law    */
    /* W130 — THE PER-TICK TRAJECTORY DUMP (--vcam-trace FILE): one line per
     * vcExecCamera tick (the eye/watch/target in the engine's raw q19.12,
     * decomp frame) — the audit surface the per-tick gate asserts against
     * its own decomp-integrated reference.                            */
    FILE    *trace;              /* --vcam-trace FILE (NULL: off)                  */
    int      traceTicks;         /* lines written (== the vcExecCamera tick count)  */
    int32_t  farWatchRate;       /* the last vcRetFarWatchRate (Q12)              */
    int32_t  camMvNow;           /* the last vcRetCurCamMvType (THROUGH_DOOR live) */
    int      railActive;         /* through_door.active_f after the last tick      */
    int32_t  railDist;           /* rail_sta_to_chara_dist (Q12) after the tick   */
    int32_t  railPosQ12[3];      /* the rail start pose (decomp frame, Q12)       */
    int32_t  railAngY;           /* the rail angle (q3_12)                        */
    /* W103-A/B: the audit reads — the nearest-enemy scan hit + the head law's source */
    int      enemyHit;           /* the scan found a chara this tick               */
    int32_t  enemyDist;          /* nearest_enemy_xz_dist (Q12) — for the report  */
    int      headFromBone;       /* 1: chara_head_pos came from the bone-2 world  */
    /* the rendered pose (held between ticks — the live_advance contract) */
    CamPose  pose;
    int      hasPose;
    /* the last tick's audit values (GLB space, metres)                  */
    float    camGlb[3], watchGlb[3];
    char     camMvName[24];
};

static Sh1Vcam g_vcam;

/* W133 (C2): vcChangeProjectionValue (vc_main.c:222-225, 0x80080D5C):
 *     vcWork.geom_screen_dist = scr_y;
 * The cutscene border's no-flag zoom (cutscene_border.c:179-182) calls it
 * every border frame — SCREEN_GEOM_DIST + Q12_MULT(377 - SCREEN_GEOM_DIST,
 * shade): the letterbox fade narrows the projection 224 -> 377 (fov
 * 53.1 -> 33.1 deg).  The next tick's vc_pre_set_data_in_vc_work
 * recomputes scr_half_ang_wx/wy from it (vc_main.c:823-824's own recompute
 * path) and the LIM_UP far-watch adjust reads it (vc_main.c:1817-1833) —
 * the write is the ONLY carrier, exactly the engine's law. */
void sh1_vcam_change_projection_value(int32_t scr_y) {
    vc_work.geom_screen_dist = vc_s16(scr_y);
}

/* ---- W134-A6/D1: THE CUTSCENE PROJECTION CONSUMER ----------------------
 * The engine's vcExecCamera reads the CURRENT projection once per tick:
 *     SetGeomScreen(vcWork.geom_screen_dist);            (vc_main.c:314)
 * vcWork.geom_screen_dist is the ONE carrier the whole tick writes into --
 * the map driver's DMS feed first (vcChangeProjectionValue(Dms_Camera-
 * TargetsGet(...)), map0_s00_2.c:230 -- the 43/43 DMS-driver form), then
 * the border tick's no-flag override (cutscene_border.c:179-182: SCREEN_
 * GEOM_DIST + Q12_MULT(377 - SCREEN_GEOM_DIST, shade) -- the letterbox
 * zoom that DISCARDS the DMS projectionDistance at full shade, fov
 * 53.1 -> 33.1 deg), in that tick order (game_sys_states.c:119 -> :142 ->
 * :151). The PoC writes both (sh1_playback_selfview.c's DMS feed +
 * sh1_raster.c's border tick) but the DEFAULT cutscene render path never
 * read the value back (sh1_dms.c:3370-3372 composed the fov from its own
 * DMS sample; sh1_preview.c:172 carried ovr->fovDeg) -- the border zoom
 * was computed and dead. These readers close that: the cutscene render
 * path now consumes the live projection exactly where the engine's
 * render does.                                                             */
int32_t sh1_vcam_cutscene_projection(void) {
    return vc_work.geom_screen_dist;
}

float sh1_vcam_cutscene_projection_fov(void) {
    /* fovDeg = 2*atan(112/projDist) -- the 224-line NTSC progressive
     * half-height (sh1_dms.c:3370-3372's own conversion; the DMS
     * projectionDistance goes to SetGeomScreen VERBATIM in the engine).
     * projDist <= 0 never occurs in the rip (corpus min 127, AMUSE2) but
     * a stale/zero carrier (the pre-first-tick boot frame) must not go
     * NaN -- the 53.1301 deg NTSC default is the documented fallback.   */
    int32_t proj = vc_work.geom_screen_dist;
    return (proj > 0)
        ? (float)(2.0 * atan(112.0 / (double)proj) * 180.0 / M_PI)
        : 53.1301f;
}

/* the GLB's area tag + overlay name -> Map_TypeGet()'s MAP_INFOS index
 * (map.h:111-125; the ripper's tag is the MAP_INFOS member name minus the
 * "MapType_" — THR/SC/SU/SPR/SPU/RSR/RSU/APU/ER/DR/DRU/HP/HU; "ER" is the
 * shared ER/ER2 grid row (map_info.c:525-526), the MAP7_S0x overlays are the
 * ER2 (Nowhere) ones — their headers say &MAP_INFOS[MapType_ER2]). Unknown
 * tags keep the default branch (every non-ER2/HP/HU map type).              */
void vcam_set_map_type(const char *mapType, const char *overlay) {
    static const char *const kTypes[] = {
        "THR", "SC", "SU", "SPR", "SPU", "RSR", "RSU", "APR", "APU", "ER", "ER2", "DR", "DRU", "HP", "HU"
    };
    int t = -1;
    if (mapType && *mapType) {
        for (int i = 0; i < (int)(sizeof(kTypes) / sizeof(kTypes[0])); i++)
            if (!strcmp(mapType, kTypes[i])) { t = i; break; }
    }
    if (t == VC_MAP_ER && overlay && !strncmp(overlay, "MAP7_", 5)) t = VC_MAP_ER2;
    g_vc_map_type = (t >= 0) ? t : VC_MAP_ER /* not ER2/HP/HU: the default branch */;
}

/* the GLB zones -> the engine's VC_ROAD_DATA table (sh1_scene.c parses the
 * JSON; this converts the decoded metres / degrees back onto the exact
 * engine grids: q11.4 = (s16)(m*16) [the tables ARE Q4 multiples], the
 * height band q27_4:8 = the low byte, fix angles q0_8 = Q8_ANGLE(deg)). */
int vcam_zone_from_json(const float sw[4], const float rd[4], const char *flags,
                        const char *area, const char *rd_type, const char *mv_y_type,
                        const char *cam_mv_type, float max_hy, float min_hy, float ofs_watch_hy,
                        const char *lens_flare, float fix_x, float fix_y, int end,
                        VcRoadData *out) {
    VcRoadData r;
    memset(&r, 0, sizeof(r));
    r.lim_sw.min_hx = (int16_t)lrintf(sw[0] * 16.0f); r.lim_sw.max_hx = (int16_t)lrintf(sw[1] * 16.0f);
    r.lim_sw.min_hz = (int16_t)lrintf(sw[2] * 16.0f); r.lim_sw.max_hz = (int16_t)lrintf(sw[3] * 16.0f);
    r.lim_rd.min_hx = (int16_t)lrintf(rd[0] * 16.0f); r.lim_rd.max_hx = (int16_t)lrintf(rd[1] * 16.0f);
    r.lim_rd.min_hz = (int16_t)lrintf(rd[2] * 16.0f); r.lim_rd.max_hz = (int16_t)lrintf(rd[3] * 16.0f);
    /* the flags string: "|" separated VC_RD_* tokens (the ripper emits one
     * token or the _FS pair)                                       */
    if (flags) {
        char buf[128]; snprintf(buf, sizeof(buf), "%s", flags);
        for (char *tok = strtok(buf, "| \t"); tok; tok = strtok(NULL, "| \t")) {
            if (!strcmp(tok, "VC_RD_END_DATA_F"))        r.flags |= VC_RD_END_DATA_F;
            else if (!strcmp(tok, "VC_RD_WARP_IN_F"))    r.flags |= VC_RD_WARP_IN_F;
            else if (!strcmp(tok, "VC_RD_WARP_OUT_F"))   r.flags |= VC_RD_WARP_OUT_F;
            else if (!strcmp(tok, "VC_RD_WARP_IN_OUT_FS")) r.flags |= VC_RD_WARP_IN_OUT_FS;
            else if (!strcmp(tok, "VC_RD_NO_FRONT_FLIP_F")) r.flags |= VC_RD_NO_FRONT_FLIP_F;
            else if (!strcmp(tok, "VC_RD_LIM_UP_FAR_VIEW_F")) r.flags |= VC_RD_LIM_UP_FAR_VIEW_F;
            else if (!strcmp(tok, "VC_RD_USE_NO_ENEMY_F")) r.flags |= VC_RD_USE_NO_ENEMY_F;
            else if (!strcmp(tok, "VC_RD_USE_NEAR_ENEMY_F")) r.flags |= VC_RD_USE_NEAR_ENEMY_F;
            else if (!strcmp(tok, "VC_RD_MARGE_ROAD_F")) r.flags |= VC_RD_MARGE_ROAD_F;
            else if (!strcmp(tok, "VC_RD_NOFLAG")) { /* nothing */ }
        }
    }
    if (end) r.flags |= VC_RD_END_DATA_F;
    if (!strcmp(area, "VC_AREA_TINY"))         r.area_size_type = VC_AREA_TINY;
    else if (!strcmp(area, "VC_AREA_SMALL"))   r.area_size_type = VC_AREA_SMALL;
    else if (!strcmp(area, "VC_AREA_WIDE"))    r.area_size_type = VC_AREA_WIDE;
    else                                       r.area_size_type = VC_AREA_OUTDOOR;
    if (!strcmp(rd_type, "VC_RD_TYPE_EVENT"))         r.rd_type = VC_RD_TYPE_EVENT;
    else if (!strcmp(rd_type, "VC_RD_TYPE_EFFECT"))   r.rd_type = VC_RD_TYPE_EFFECT;
    else if (!strcmp(rd_type, "VC_RD_TYPE_ROAD_PRIO_LOW"))  r.rd_type = VC_RD_TYPE_ROAD_PRIO_LOW;
    else if (!strcmp(rd_type, "VC_RD_TYPE_ROAD_PRIO_HIGH")) r.rd_type = VC_RD_TYPE_ROAD_PRIO_HIGH;
    else if (!strcmp(rd_type, "VC_RD_TYPE_SV_ONLY"))   r.rd_type = VC_RD_TYPE_SV_ONLY;
    else                                                r.rd_type = VC_RD_TYPE_ROAD;
    r.mv_y_type   = (uint8_t)(vc_cam_mv_type_from_name(mv_y_type) < 0 ? VC_MV_CHASE : vc_cam_mv_type_from_name(mv_y_type));
    r.cam_mv_type = (int8_t)(vc_cam_mv_type_from_name(cam_mv_type) < 0 ? VC_MV_CHASE : vc_cam_mv_type_from_name(cam_mv_type));
    /* q27_4 :8 — the table's Q4 value in the low byte (8 m band)     */
    r.lim_rd_max_hy = (int8_t)(int16_t)lrintf(max_hy * 16.0f);
    r.lim_rd_min_hy = (int8_t)(int16_t)lrintf(min_hy * 16.0f);
    r.ofs_watch_hy  = (int8_t)(int16_t)lrintf(ofs_watch_hy * 16.0f);
    r.lens_flare = 0;
    if (lens_flare) {
        if (!strcmp(lens_flare, "LensFlareType_Custom"))  r.lens_flare = 1;
        else if (!strcmp(lens_flare, "LensFlareType_Preset1")) r.lens_flare = 2;
        else if (!strcmp(lens_flare, "LensFlareType_Preset2")) r.lens_flare = 3;
        else if (!strcmp(lens_flare, "LensFlareType_Preset3")) r.lens_flare = 4;
        else if (!strcmp(lens_flare, "LensFlareType_Preset4")) r.lens_flare = 5;
    }
    /* fix_ang: degrees -> the Q8_ANGLE grid the table stores (0..255) */
    r.fix_ang_x = (int8_t)VC_Q8_ANGLEF(fix_x);
    r.fix_ang_y = (int8_t)VC_Q8_ANGLEF(fix_y);
    *out = r;
    return 1;
}

/* boot the runtime: the zone table + the map-load camera warp
 * (vcSetCameraUseWarp, vc_util.c:33-56: 1.5 m behind Harry at the
 * character's feet height - 1.7, facing Harry's yaw). use_through_door_cam_f
 * is SysFlag_SetCameraRail at that call (vc_util.c:51 — set by the room
 * event's setCameraRail, game_sys_states.c:646-653, cleared right after):
 * vcSetFirstCamWork arms through_door_activate_init_f, and the FIRST tick's
 * vcPreSetDataInVC_WORK runs VC_TDSC_START — the rail start = Harry's door
 * pose, grnd_y - 1.95, rail_ang_y = his heading.                          */
void vcam_boot(Sh1Vcam *V, const VcRoadData *roads, const v3 *harryGlb, const v3 *fwdGlb, int use_through_door_cam_f) {
    memset(V, 0, sizeof(*V));
    V->on = 1;
    g_vc_extra_view_mode = 0;
    g_vc_extra_view_ctrl = 0;
    g_vc_view_button_held = 0;
    vc_self_view_timer = 0;
    vc_init_system(roads);
    vc_start_camera_system();
    /* Harry in the decomp frame (ipd2gltf axis map (x, -y, -z))       */
    int32_t px = VC_Q12F(harryGlb->x), py = VC_Q12F(-harryGlb->y), pz = VC_Q12F(-harryGlb->z);
    int32_t yaw = vc_ratan2(VC_Q12F(fwdGlb->x), VC_Q12F(-fwdGlb->z));
    int32_t cam_pos[3];
    cam_pos[0] = px - vc_q12_mult(vc_sin(yaw), VC_Q12F(1.5f));
    cam_pos[1] = py - VC_Q12F(1.7f);
    cam_pos[2] = pz - vc_q12_mult(vc_cos(yaw), VC_Q12F(1.5f));
    vc_set_first_cam_work(cam_pos, yaw, use_through_door_cam_f);
    V->doorRail = use_through_door_cam_f;
    V->doorFwd = *fwdGlb;
    V->prevPosQ12[0] = px; V->prevPosQ12[1] = py; V->prevPosQ12[2] = pz;
    V->prevYaw = yaw; V->hasPrev = 1;
    V->mvSpd = 0; V->angSpd = 0;
    V->roadIdx = -1;
}

/* one game tick: Harry's pose in GLB metres (feet) + forward; the runtime
 * runs vcSetSubjChara + vcExecCamera and renders the view matrix into a
 * CamPose. Returns the pose (also held in V->pose).                     */
static CamPose vcam_pose_from_matrix(const Sh1Vcam *V) {
    const VcMatrix *M = &vc_work.view_mat;
    CamPose cp;
    memset(&cp, 0, sizeof(cp));
    cp.fovDeg = 53.1301f;              /* SetGeomScreen(224): 2*atan(112/224) */
    /* the engine camera world matrix: columns X (right), Y (DOWN), Z (forward)
     * in the decomp frame; glTF map S = diag(1,-1,-1) (the ripper's (x,-y,-z));
     * the glTF camera model axes: right = S*X, up = -(S*Y), back = -(S*Z) —
     * i.e. right (Xx,-Xy,-Xz), up (-Yx,Yy,Yz), back (-Zx,Zy,Zz). (W84 fix: the
     * W82 port negated the y of right and the x+z of up/back — the z sign of
     * every column — which mirrors the frame (det -1); the Shepperd extract
     * of an improper matrix is meaningless, so every --vcam render aimed off
     * its watch target: at the W69 pose the watch projected to ndc (-5.2,
     * -0.8) instead of (0,0). The eye position was never affected.) The
     * columns are also scaled to UNIT (the PSYQ matrix is Q12: 4096 = 1) —
     * the Shepperd ratios need a unit rotation, not a 4096-scaled one.     */
    double X[3] = { M->m[0][0], M->m[1][0], M->m[2][0] };
    double Y[3] = { M->m[0][1], M->m[1][1], M->m[2][1] };
    double Z[3] = { M->m[0][2], M->m[1][2], M->m[2][2] };
    double col[3][3];
    for (int i = 0; i < 3; i++) {
        col[0][i] = (i == 0 ? X[i] : -X[i]) / 4096.0;   /* right =  S*X  */
        col[1][i] = (i == 0 ? -Y[i] : Y[i]) / 4096.0;   /* up    = -(S*Y) */
        col[2][i] = (i == 0 ? -Z[i] : Z[i]) / 4096.0;   /* back  = -(S*Z) */
    }
    /* rotation matrix with columns right|up|back -> quaternion (the
     * Shepperd extraction of quat_from_basis, sh1_math.c:167-199)         */
    float m00 = (float)col[0][0], m10 = (float)col[0][1], m20 = (float)col[0][2];
    float m01 = (float)col[1][0], m11 = (float)col[1][1], m21 = (float)col[1][2];
    float m02 = (float)col[2][0], m12 = (float)col[2][1], m22 = (float)col[2][2];
    float tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s; q.x = (m21 - m12) / s; q.y = (m02 - m20) / s; q.z = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q.w = (m21 - m12) / s; q.x = 0.25f * s; q.y = (m01 + m10) / s; q.z = (m02 + m20) / s;
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q.w = (m02 - m20) / s; q.x = (m01 + m10) / s; q.y = 0.25f * s; q.z = (m12 + m21) / s;
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q.w = (m10 - m01) / s; q.x = (m02 + m20) / s; q.y = (m12 + m21) / s; q.z = 0.25f * s;
    }
    cp.q = quat_norm(q);
    cp.pos.x = (float)(M->t[0] / 256.0);
    cp.pos.y = (float)(-M->t[1] / 256.0);
    cp.pos.z = (float)(-M->t[2] / 256.0);
    v3 ax, ay, az;
    quat_axes(cp.q, &ax, &ay, &az);
    cp.forward = v3_scale(az, -1.0f);
    cp.ev.hasLookAt = 1;
    cp.ev.lookAt = v3_add(cp.pos, cp.forward);
    cp.ev.fovDeg = cp.fovDeg;
    return cp;
}

CamPose vcam_tick_pose(Sh1Vcam *V, v3 feetGlb, v3 fwdGlb, double stepSec) {
    int32_t px = VC_Q12F(feetGlb.x), py = VC_Q12F(-feetGlb.y), pz = VC_Q12F(-feetGlb.z);
    int32_t yaw = vc_ratan2(VC_Q12F(fwdGlb.x), VC_Q12F(-fwdGlb.z));
    /* W103-C: the engine's own per-frame g_DeltaTime law on this tick's step
     * (vcam_set_step_dt above — the nominal whole tick 1/30 s reads 136, the
     * pre-W103 constant; the stall step reads 273). vcam_tick already armed
     * it for the whole tick; the direct-call form re-arms it identically.  */
    vcam_set_step_dt(stepSec);
    if (!V->hasPrev) {
        V->prevPosQ12[0] = px; V->prevPosQ12[1] = py; V->prevPosQ12[2] = pz;
        V->prevYaw = yaw; V->hasPrev = 1;
    }
    /* the player's moveSpeed is m/s (q19.12 — the position update multiplies
     * it by g_DeltaTime, player_control.c:6887). rotationSpeed.vy: the
     * engine's own writer is INPUT-derived ((D_800C454C << 8) / dt with
     * D_800C454C = speed*dt*turning/64, :2524/:685-695 -- i.e. speed*64,
     * never a measured dyaw); the section-E glue here substitutes the
     * MEASURED dyaw/dt rate (the same input-substitution class as mvSpd)
     * -- a documented glue divergence, not the cited engine law (W232-A)                     */
    {
        int32_t dist = vc_ret_3d_length(px - V->prevPosQ12[0], py - V->prevPosQ12[1], pz - V->prevPosQ12[2]);
        int32_t dyaw = vc_angle_normalize(yaw - V->prevYaw);
        /* the engine gates the camera update on g_DeltaTime != 0
         * (vc_main.c:802); a sub-Q12 boundary step truncates g_vc_delta_time
         * to 0 (the W142-B self-view twin hit the same SIGFPE), so keep the
         * previous rates rather than divide by zero. */
        if (g_vc_delta_time > 0) {
            V->mvSpd = (int32_t)((int64_t)dist * 4096 / g_vc_delta_time);
            V->angSpd = (int32_t)(((int64_t)dyaw * 4096) / g_vc_delta_time);   /* << 12 of a negative dyaw is UB (W87-E2); the multiply is the same Q12 scale */
        }
    }
    /* vcMoveAndSetCamera's normal-play inputs (vc_util.c:131-147): top =
     * feet - 1.7, bottom = feet (ev_cam_rate 0), grnd = the feet (no floor
     * query). W103-B — THE HEAD: the engine's own vcMakeHeroHeadPos
     * (vc_util.c:174-194, 0x8004047C), VERBATIM, when the player ANM inst
     * provides the bone-2 world:
     *   Vw_CoordHierarchyMatrixCompute(&g_SysWork.playerBoneCoords[HarryBone_Head], &neck_lwm);
     *   fpos.vx = Q8(0.0f); fpos.vy = Q8(-0.1f); fpos.vz = Q8(0.0f);
     *   ApplyMatrix(&neck_lwm, &fpos, &vec);
     *   head_pos->vx = Q8_TO_Q12(vec.vx + neck_lwm.t[0]);
     *   head_pos->vy = Q8_TO_Q12(vec.vy + neck_lwm.t[1]) + OFFSET_Y;   // Q12(-0.3)
     *   head_pos->vz = Q8_TO_Q12(vec.vz + neck_lwm.t[2]);
     * (ApplyMatrix = gte_ApplyMatrix: SetRotMatrix + rtv0 — the ROTATION
     * only, the translation added after, gtemac.h:335-339.) The PoC's
     * bone-2 world is the skin write's GsGetLws product (sh1_anm.c) — the
     * same compose. Without a player inst the documented 1.75 m
     * approximation stands (the tools/camera_roads.py head_h) — the
     * standing subject has no bone of its own. NOTE (the one-frame order):
     * the engine's camera reads the locals the PREVIOUS frame's
     * Player_Update wrote (vcMoveAndSetCamera at game_sys_states.c:151
     * precedes Player_Update at :161); the PoC's chara tick (inside
     * playback_step) precedes the vcam tick in the same iteration, so the
     * PoC reads the CURRENT tick's compose — a 1/30 s fresher head, sub-cm
     * at walk speeds, documented here.                                          */
    {
        int32_t pos[3] = { px, py, pz };
        int32_t head[3] = { px, py - VC_Q12F(1.75f), pz };
        int32_t hR[9], hT[3];
        V->headFromBone = 0;
        if (sh1_anm_player_bone_world(2 /* HarryBone_Head, harry.h:83 */, hR, hT)) {
            int32_t fpos[3] = { 0, (int32_t)(-0.1f * 256.0f), 0 };   /* Q8(0, -0.1, 0) */
            int32_t vec[3] = { 0, 0, 0 };
            for (int i = 0; i < 3; i++) {
                int64_t acc = 0;
                for (int j = 0; j < 3; j++)
                    acc += (int64_t)hR[i * 3 + j] * (int64_t)fpos[j];
                vec[i] = (int32_t)(acc >> 12);   /* rtv0: one shift of the summed products */
            }
            head[0] = VC_Q8_TO_Q12(vec[0] + hT[0]);
            head[1] = VC_Q8_TO_Q12(vec[1] + hT[1]) + VC_Q12F(-0.3f);   /* + OFFSET_Y */
            head[2] = VC_Q8_TO_Q12(vec[2] + hT[2]);
            V->headFromBone = 1;
        }
        /* W133 (C2): THE ev_cam_rate LAW (vc_util.c:132-142, verbatim):
         * hero_bottom_y = feet + Q12_MULT(ev_cam_rate, Q12(-0.5)) — the
         * cutscene border's shade (cutscene_border.c:120 vcSetEvCamRate)
         * DROPS the subject's bottom reference by up to 0.5 m while the
         * letterbox darkens (the camera tracks lower through the fade);
         * and the far-watch inhibit: ev_cam_rate > 0 SETS
         * VC_INHIBIT_FAR_WATCH_F, else CLEARS it.  The old port hardcoded
         * "bottom = feet (ev_cam_rate 0)" — the border had no camera
         * effect at all. */
        int32_t evRate = sh1_cutscene_ev_cam_rate();
        int32_t bottomY = py + vc_q12_mult(evRate, VC_Q12F(-0.5f));
        if (evRate > 0) vc_work.flags |= (uint32_t)VC_INHIBIT_FAR_WATCH_F;
        else            vc_work.flags &= ~(uint32_t)VC_INHIBIT_FAR_WATCH_F;
        vc_set_subj_chara(pos, bottomY, py - VC_Q12F(1.7f), py, head, V->mvSpd, yaw, V->angSpd, yaw,
                          VC_ANGF(120.0f), VC_Q12F(11.0f));
    }
    V->prevPosQ12[0] = px; V->prevPosQ12[1] = py; V->prevPosQ12[2] = pz;
    V->prevYaw = yaw;
    /* the pad read the engine does itself in vcPreSetDataInVC_WORK
     * (Pad_ButtonHeldBind(view)): the button goes down on tick
     * viewHeldFromTick (--far-watch-t T) and stays down                     */
    g_vc_view_button_held = (V->viewHeld && V->ticks >= V->viewHeldFromTick) ? 1 : 0;
    V->smoothF   = vc_exec_camera();
    V->lensFlare = Vc_LensFlareTypeGet();
    V->camMvType = vc_work.cur_near_road.road_p->cam_mv_type;
    V->ticks++;
    V->roadIdx = -1;
    for (int i = 0; vc_work.vc_road_ary_list && !(vc_work.vc_road_ary_list[i].flags & VC_RD_END_DATA_F); i++)
        if (&vc_work.vc_road_ary_list[i] == vc_work.cur_near_road.road_p) { V->roadIdx = i; break; }
    /* the W84 audit reads: the live move type (THROUGH_DOOR while the rail
     * runs — it is NOT a road type), the far-watch rate, the rail state  */
    V->camMvNow     = g_vc_last_cam_mv_type;
    V->farWatchRate = g_vc_last_far_watch_rate;
    V->enemyHit     = vc_work.nearest_enemy_f;
    V->enemyDist    = vc_work.nearest_enemy_xz_dist;
    V->railActive   = vc_work.through_door.active_f;
    V->railDist     = vc_work.through_door.rail_sta_to_chara_dist;
    V->railPosQ12[0] = vc_work.through_door.rail_sta_pos[0];
    V->railPosQ12[1] = vc_work.through_door.rail_sta_pos[1];
    V->railPosQ12[2] = vc_work.through_door.rail_sta_pos[2];
    V->railAngY      = vc_work.through_door.rail_ang_y;
    snprintf(V->camMvName, sizeof(V->camMvName), "%s",
             V->camMvType == VC_MV_SETTLE ? "VC_MV_SETTLE" : V->camMvType == VC_MV_FIX_ANG ? "VC_MV_FIX_ANG" :
             V->camMvType == VC_MV_SELF_VIEW ? "VC_MV_SELF_VIEW" : V->camMvType == VC_MV_THROUGH_DOOR ? "VC_MV_THROUGH_DOOR" : "VC_MV_CHASE");
    if (getenv("FOGPOC_VCAMDBG")) {
        const VcMatrix *M = &vc_work.view_mat;
        fprintf(stderr, "[vcamdbg] t=%d dt=%d ang=(%d,%d,%d) base=(%d,%d,%d) ofs=(%d,%d,%d) "
                "campos=(%d,%d,%d) tgt=(%d,%d,%d) watch=(%d,%d,%d)\n"
                "  enemy=%s dist=%d pos=(%d,%d,%d) id=%d head=%s far_rate=%d\n"
                "  M rows: [%d %d %d] [%d %d %d] [%d %d %d] t=[%d %d %d]\n",
                V->ticks, g_vc_delta_time,
                vc_work.cam_mat_ang.vx, vc_work.cam_mat_ang.vy, vc_work.cam_mat_ang.vz,
                vc_work.base_cam_ang.vx, vc_work.base_cam_ang.vy, vc_work.base_cam_ang.vz,
                vc_work.ofs_cam_ang.vx, vc_work.ofs_cam_ang.vy, vc_work.ofs_cam_ang.vz,
                vc_work.cam_pos.vx, vc_work.cam_pos.vy, vc_work.cam_pos.vz,
                vc_work.cam_tgt_pos.vx, vc_work.cam_tgt_pos.vy, vc_work.cam_tgt_pos.vz,
                vc_work.watch_tgt_pos.vx, vc_work.watch_tgt_pos.vy, vc_work.watch_tgt_pos.vz,
                vc_work.nearest_enemy_f ? "on" : "off",
                vc_work.nearest_enemy_xz_dist,
                vc_work.nearest_enemy_pos.vx, vc_work.nearest_enemy_pos.vy, vc_work.nearest_enemy_pos.vz,
                vc_work.nearest_enemy_chara_id,
                V->headFromBone ? "bone" : "approx",
                g_vc_last_far_watch_rate,
                M->m[0][0], M->m[0][1], M->m[0][2], M->m[1][0], M->m[1][1], M->m[1][2],
                M->m[2][0], M->m[2][1], M->m[2][2], M->t[0], M->t[1], M->t[2]);
    }
    V->pose = vcam_pose_from_matrix(V);
    V->hasPose = 1;
    V->camGlb[0] = V->pose.pos.x; V->camGlb[1] = V->pose.pos.y; V->camGlb[2] = V->pose.pos.z;
    /* the watch target (the look-at) in GLB space for the audits       */
    V->watchGlb[0] = (float)(vc_work.watch_tgt_pos.vx / 4096.0);
    V->watchGlb[1] = (float)(-vc_work.watch_tgt_pos.vy / 4096.0);
    V->watchGlb[2] = (float)(-vc_work.watch_tgt_pos.vz / 4096.0);
    /* W130 — the per-tick trace line (the raw q19.12 the engine state
     * carries, BEFORE any GLB/float conversion): the eye (cam_pos), the
     * watch (watch_tgt_pos), the spring destination (cam_tgt_pos) + the
     * road/live move type, so tools/tests/camera_pertick_gate.py can assert
     * the trajectory against its own decomp-integrated reference at the
     * Q12 lattice, not a rounded print.                                   */
    if (V->trace) {
        fprintf(V->trace,
                "t=%d dt=%d road=%d mv=%d eye=%d,%d,%d watch=%d,%d,%d tgt=%d,%d,%d\n",
                V->ticks, g_vc_delta_time, V->roadIdx, (int)g_vc_last_cam_mv_type,
                vc_work.cam_pos.vx, vc_work.cam_pos.vy, vc_work.cam_pos.vz,
                vc_work.watch_tgt_pos.vx, vc_work.watch_tgt_pos.vy, vc_work.watch_tgt_pos.vz,
                vc_work.cam_tgt_pos.vx, vc_work.cam_tgt_pos.vy, vc_work.cam_tgt_pos.vz);
        V->traceTicks++;
        fflush(V->trace);
    }
    return V->pose;
}

/* resolve this tick's Harry from the mode: the static --vcam-harry spot
 * or the camdat track pose (the walk path; facing = the track's look).
 * stepSec = this tick's step on the frame grid (the engine's per-frame
 * g_DeltaTime source — vcam_set_step_dt; the callers pass the playback
 * step they themselves advanced on: the nominal 1/30 whole tick, or the
 * 2-tick stall frame live_advance runs)                                */
CamPose vcam_tick(Sh1Vcam *V, const CamTrack *track, double t, double stepSec) {
    v3 feet, fwd;
    /* W103-C: the engine's g_DeltaTime law FIRST — the frame's dt is
     * computed at the MainLoop top and every consumer of the frame (the
     * camera at :151, the player position += moveSpeed * g_DeltaTime in
     * Player_Update at :161) reads the SAME value (game_main.c:292)    */
    vcam_set_step_dt(stepSec);
    if (V->hasStatic) {
        feet = V->harryGlb;
        if (V->hasFace) {
            v3 d = v3_sub(V->faceGlb, V->harryGlb); d.y = 0.0f;
            fwd = v3_norm(d);
        } else {
            fwd = (v3){0.0f, 0.0f, -1.0f};
        }
        /* --door-rail-walk V: Harry walks straight on from the door pose at
         * V m/s on the engine's own clock — W103-C: the per-tick integration
         * position += moveSpeed * g_DeltaTime (player_control.c:6887), the
         * same g_DeltaTime vcam_set_step_dt just armed for THIS tick (the old
         * ticks*dt form re-applied the last dt to every past tick — a
         * constant-dt assumption), so the rail's distance / yaw fall-offs
         * and its 2.3 m END run live                                       */
        if (V->doorRail && V->doorRailWalk > 0) {
            int32_t spdQ12 = (int32_t)(((int64_t)V->doorRailWalk * 4096) / 1000);
            V->railWalkQ12 += vc_mul_fixed(spdQ12, g_vc_delta_time, VC_Q12_SHIFT);
            float s = (float)(V->railWalkQ12 / 4096.0);
            feet = v3_add(feet, v3_scale(V->doorFwd, s));
            fwd = V->doorFwd;
        }
        /* W130 — the SCRIPTED WALK (--vcam-walk V): the same engine
         * per-tick position integration, WITHOUT the through-door rail —
         * Harry walks on from the boot spot at V m/s along the boot facing
         * (the per-tick gate's scripted walk: the spring/lag road
         * transients + the watch circle law ride the moving subject).     */
        if (V->walkMps > 0) {
            int32_t spdQ12 = (int32_t)(((int64_t)V->walkMps * 4096) / 1000);
            V->walkQ12 += vc_mul_fixed(spdQ12, g_vc_delta_time, VC_Q12_SHIFT);
            float s = (float)(V->walkQ12 / 4096.0);
            feet = v3_add(feet, v3_scale(V->walkFwd, s));
            fwd = V->walkFwd;
        }
    } else {
        TrackEv ev = camtrack_eval(track, t);
        feet = ev.pos;
        if (ev.hasLookAt) {
            v3 d = v3_sub(ev.lookAt, ev.pos); d.y = 0.0f;
            fwd = v3_len(d) > 1e-9f ? v3_norm(d) : (v3){0.0f, 0.0f, -1.0f};
        } else {
            double y = ev.yaw * CAM_DEG;
            /* V45 F1: the camdat yawDeg convention is three.js Euler
             * 'YXZ' forward = (-sin(y), 0, -cos(y)) — the editor authors
             * yawDeg=atan2(-dx,-dz) (camtrack.html) and sh1_camdat.c's
             * W72 derivation uses the same negated-x form. The old
             * +sin(y) fwd was X-mirrored: yawDeg=90 booted facing +X
             * where every authoring surface demands -X. */
            fwd = (v3){(float)-sin(y), 0.0f, (float)-cos(y)};   /* three.js YXZ yaw */
        }
    }
    return vcam_tick_pose(V, feet, fwd, stepSec);
}

Sh1Vcam *vcam_global(void) { return &g_vcam; }

int vcam_lens_flare(Sh1Vcam *V) { return V ? V->lensFlare : 0; }

/* W102 A2 — the shLensFlareDraw chase-kill read (lens_flare.c:199-203):
 * `if (vcRetCamMvSmoothF() == VC_MV_CHASE) { now = 0; center = false; }`
 * — while the camera is IN MOTION this frame (vcRetSmoothCamMvF,
 * vc_main.c:398-445: the per-tick position jump > Q12(0.0125) of the Q8
 * length / a >20/30-deg rotation snap; e.g. the FIRST road-camera tick's
 * ~1.4 m settle jump, zone-cut warps, door rails) the engine zeroes the
 * eased rate AND the center visibility. Modeled in --vcam — the one mode
 * that runs the engine's own road cameras; the authored-camera playback
 * (the W94-E zone tier) has no engine road camera to read, so the kill
 * stays N/A there exactly as the pre-W102 note documented. */
int vcam_flare_chase_kill(void) {
    return (g_vcam.on && g_vcam.smoothF == VC_MV_CHASE) ? 1 : 0;
}

/* ====================================================================
 * W94-E — THE ZONE-DRIVEN LENS FLARE READ for the DEFAULT playback
 * (the W93 queue item 3 / W93-I: the unconsumed per-zone flare —
 * extras.SH1X.cameras zone records -> env.lensFlareType on zone change)
 *
 * THE DECOMP CHAIN (all verbatim, all already ported above):
 *   VC_ROAD_DATA.lens_flare            (structs.h:61, the 4-bit
 *                                       e_LensFlareType field)
 *   vcSetNearRoadAryByCharaPos         (vc_main.c:965-1046) — the near
 *                                       array: chara ± Q12(20) m vs the
 *                                       zone's lim_sw OR lim_rd
 *   vcSetCurNearRoadInVC_WORK          (vc_main.c:1066-1185) — the
 *                                       priority + hysteresis arbitration
 *                                       (the game's zone-change rules)
 *   Vc_LensFlareTypeGet                (vc_main.c:108-111) —
 *                                       `return vcWork.cur_near_road.
 *                                       road_p->lens_flare;`
 *   func_8003F4DC                      (effects.c:493-571) — the type
 *                                       feeds the light direction preset
 *                                       (Preset1..4 = the fixed (pitch,
 *                                       yaw) table) / Custom = the bone
 *                                       light / Default = weight 0; only
 *                                       lightMode==Directional consumes
 *                                       the zone type (arg3 != 2 forces
 *                                       Custom — the Spot/flashlight case).
 *
 * The --vcam runtime already runs this chain on its OWN workspace for
 * Harry (V->lensFlare, sh1_vcam.c:2079). The DEFAULT playback has no
 * vcam: its subject is the authored camera, and the flare stayed at the
 * boot ladder's value. This read runs the SAME three steps on a SCRATCH
 * workspace at the subject position — the global vc_work (--vcam) and
 * the cutscene runtime are untouched. The scratch persists across calls
 * so the cur-road hysteresis behaves exactly like the game's vcWork.
 * ==================================================================== */
static VcWork g_zone_work;
static int    g_zone_work_valid = 0;
static int32_t g_zone_prev_q12[3];
static int     g_zone_has_prev = 0;

/* W94-E: the per-tick zone resolve at a subject position (GLB metres,
 * y-up) -> the e_LensFlareType 0..5 of the zone the game's own scan
 * picks. No covering zone -> the null road's Custom (screen/data.c:29 —
 * the game's own fallback record), exactly like Vc_LensFlareTypeGet
 * after an empty near array (vcGetBestNewCurNearRoad vc_main.c:1301-
 * 1308). The engine boots one scene per process (no model switch), so
 * the scratch needs no reset — it is armed once and persists.          */
int vcam_zone_flare_follow(const VcRoadData *roads, v3 posGlb) {
    if (!roads) return 0;
    if (!g_zone_work_valid) {
        memset(&g_zone_work, 0, sizeof(g_zone_work));
        /* vcInitVCSystem (vc_main.c:67-88) on the scratch: the null road
         * until the first arbitration picks one                            */
        g_zone_work.vc_road_ary_list  = roads;
        Vc_CurNearRoadSet(&g_zone_work, &vc_null_near_road);
        g_zone_work.old_cam_excl_area_r = VC_NO_VALUE;
        g_zone_work.watch_tgt_max_y     = VC_Q12F(30.0f);
        g_zone_work_valid = 1;
    }
    g_zone_work.vc_road_ary_list = roads;   /* the scan reads it below */
    /* the subject in the decomp frame (the ipd2gltf axis map (x, -y, -z)) */
    int32_t px = VC_Q12F(posGlb.x), py = VC_Q12F(-posGlb.y), pz = VC_Q12F(-posGlb.z);
    /* the move heading (vcSetSubjChara's chara_mv_ang_y input, vc_main.c:286
     * — the hysteresis's "moving along the old road" term: ofs_ang_y,
     * vc_main.c:1150-1158). The game receives the player's heading every
     * tick; standing still keeps the last one, so the heading only updates
     * when the subject actually moves (> 1 cm), mirroring the player state.
     * W232-A: px/pz are ALREADY the engine frame (pz = VC_Q12F(-posGlb.z)
     * — the ipd2gltf map applied above), so the engine heading of the
     * motion is ratan2(dx, dz): the engine yaw of a vector is
     * ratan2(x, z) at every section-C/D heading site (:332 vw velocity,
     * :436 vwVectorToAngle, :1527/:1571 target vectors). The old
     * ratan2(dx, -dz) re-applied the glTF-side -z map (the form the r2
     * twin (sh1_playback_selfview.c:1440) and vcam_boot (:2635/:2712) use
     * on glTF-FRAME deltas) to engine-frame deltas, storing the z-mirror
     * 2048-h of the true heading. Latent-only: the sole consumer (the
     * ofs_ang_y fold, :795-798) is mirror-invariant for both road axes —
     * verified exhaustively, f(h) == f(2048-h) for all 4096 headings at
     * rd = VC_ANGF(0)/VC_ANGF(90) — the same W194 invariance the r2
     * twin's note at :3066-3071 documents; renders byte-identical.       */
    if (!g_zone_has_prev) {
        g_zone_prev_q12[0] = px; g_zone_prev_q12[1] = py; g_zone_prev_q12[2] = pz;
        g_zone_has_prev = 1;
    } else {
        int32_t dx = px - g_zone_prev_q12[0], dz = pz - g_zone_prev_q12[2];
        /* > 1 cm of per-call motion (Q12 squared; int64 — the product of
         * two large Q12 deltas can overflow int32)                      */
        if ((int64_t)dx * dx + (int64_t)dz * dz >
            (int64_t)VC_Q12F(0.01f) * (int64_t)VC_Q12F(0.01f)) {
            g_zone_work.chara_mv_ang_y = vc_s16(vc_ratan2(dx, dz));
            g_zone_prev_q12[0] = px; g_zone_prev_q12[1] = py; g_zone_prev_q12[2] = pz;
        }
    }
    g_zone_work.chara_pos.vx = px;
    g_zone_work.chara_pos.vy = py;
    g_zone_work.chara_pos.vz = pz;
    /* vcPreSetDataInVC_WORK's road half (vc_main.c:800-834, the call at :833):
     * the near-array scan at Q12(20) m, near_enemy_f = w_p->nearest_enemy !=
     * NULL — the no-enemy form (no NPCs in the PoC -> 0)                     */
    vc_set_near_road_ary_by_chara_pos(&g_zone_work, roads, VC_Q12F(20.0f), 0);
    /* vcExecCamera's road half (vc_main.c:292-363): the cur-road
     * arbitration — the priority + hysteresis rules, verbatim           */
    (void)vc_set_cur_near_road_in_vc_work(&g_zone_work);
    /* Vc_LensFlareTypeGet (vc_main.c:108-111) */
    return g_zone_work.cur_near_road.road_p->lens_flare;
}

/* W194 (P2-1): the R2/self-view path's per-tick cur-road resolve — the
 * engine resolves the near road from the character position EVERY
 * vcExecCamera tick (vcPreSetDataInVC_WORK's road half, the call at
 * vc_main.c:833, then vcSetCurNearRoadInVC_WORK at :317) and the
 * SELF_VIEW watch pipeline gates its LIM_UP far-view clamp on the
 * resolved road's flags (vc_main.c:348-352). The r2 runtime
 * (sh1_playback_selfview.c) sits EARLIER in the unity TU than this
 * file's statics, so the resolve runs here on the CALLER-OWNED work:
 * the hysteresis (cur_near_road) persists in the caller's R2View and
 * travels with its copies, exactly like the game's one vcWork carries
 * it across ticks. The chain is the same verbatim pair the flare
 * follow runs (vc_set_near_road_ary_by_chara_pos at Q12(20) m with
 * near_enemy_f 0 — no NPCs in the r2 model — then the full
 * vc_set_cur_near_road_in_vc_work arbitration). The movement heading
 * input (chara_mv_ang_y, the old-road "moving along it" term at
 * vc_main.c:1150-1158) is supplied by the caller in ENGINE q3_12 (the
 * r2 file's own >1 cm motion gate, the player-state law the flare
 * follow mirrors); the alignment-angle consumer folds the angle
 * mirror-invariantly, so the hysteresis verdict is insensitive to the
 * heading's z-reflection form (verified: f(180-a) == f(a) and f(-x) ==
 * f(x) under the vc_main.c:1159-1162 fold for both road axes). */
void sh1_vcam_r2_road_resolve(VcWork *w, const VcRoadData *roads,
                              const v3 *posGlb, int32_t mv_ang_y_q12) {
    if (!w || !roads || !posGlb) return;
    if (w->vc_road_ary_list != roads) {
        /* the first call for this state (a fresh/memset work, or a roads
         * swap): vcInitVCSystem's null-road start (vc_main.c:67-88) — the
         * same scratch init vcam_zone_flare_follow performs */
        memset(w, 0, sizeof(*w));
        w->vc_road_ary_list  = roads;
        Vc_CurNearRoadSet(w, &vc_null_near_road);
        w->old_cam_excl_area_r = VC_NO_VALUE;
        w->watch_tgt_max_y     = VC_Q12F(30.0f);
    }
    /* the subject in the decomp frame (the ipd2gltf axis map (x, -y, -z)) */
    w->chara_pos.vx = VC_Q12F(posGlb->x);
    w->chara_pos.vy = VC_Q12F(-posGlb->y);
    w->chara_pos.vz = VC_Q12F(-posGlb->z);
    w->chara_mv_ang_y = vc_s16(mv_ang_y_q12);
    vc_set_near_road_ary_by_chara_pos(w, roads, VC_Q12F(20.0f), 0);
    (void)vc_set_cur_near_road_in_vc_work(w);
}

/* the held pose between game ticks (sh1_preview.c playback_current_pose /
 * live_current_pose): re-issue the last tick's camera — the engine renders
 * nothing between ticks (a game frame displays for 2 VBlank periods)   */
int vcam_held(Sh1Vcam *V, CamPose *cp) {
    if (!V || !V->on || !V->hasPose) return 0;
    *cp = V->pose;
    return 1;
}

/* W130 — the per-tick trajectory dump (--vcam-trace FILE). The header
 * carries the exact law citation (the decomp file/lines the gate's
 * reference transcribes); every subsequent line is ONE vcExecCamera tick:
 * the raw q19.12 eye (vcWork.cam_pos) / watch (vcWork.watch_tgt_pos) /
 * spring destination (vcWork.cam_tgt_pos), the dt the tick ran on, the
 * selected road's index and the live move type. The write happens at the
 * END of the tick (after vcSetDataToVwSystem — vcExecCamera's last
 * sub-step), so every line is a COMPLETE engine tick, exactly the
 * MainLoop cadence the decomp runs (game_main.c:127-312 MainLoop ->
 * GameState_InGame_Update game_sys_states.c:71 -> vcMoveAndSetCamera
 * :151 -> vcExecCamera vc_util.c:149; g_IntervalVBlanks = 2 in-game,
 * game_sys_states.c:90 — the 30 Hz dump tick).                          */
int vcam_trace_open(Sh1Vcam *V, const char *path) {
    if (V->trace) fclose(V->trace);
    V->trace = NULL;
    V->traceTicks = 0;
    if (!path || !*path) return 0;
    FILE *f = fopen(path, "w");
    if (!f) {
        LOG_ERR("--vcam-trace: cannot open %s for writing\n", path);
        return 0;
    }
    V->trace = f;
    fprintf(f, "# sh1 vcam per-tick trace: one line per vcExecCamera tick (the game's own cadence\n");
    fprintf(f, "# MainLoop game_main.c:127-312 -> GameState_InGame_Update game_sys_states.c:71\n");
    fprintf(f, "# -> vcMoveAndSetCamera game_sys_states.c:151 -> vcExecCamera vc_util.c:149,\n");
    fprintf(f, "# g_IntervalVBlanks=2 game_sys_states.c:90 — the 30 Hz dump tick, dt=136 Q12)\n");
    fprintf(f, "# t,dt,road,mv,eye(q12 x,y,z),watch(q12),tgt(q12) — decomp frame (y down)\n");
    return 1;
}

void vcam_trace_close(Sh1Vcam *V) {
    if (V->trace) fclose(V->trace);
    V->trace = NULL;
}

void vcam_report(const Sh1Vcam *V, FILE *out) {
    /* look4 = cam + 4 m * forward: the camera's final AIM (base . ofs, the
     * character-in-screen bias included) in the same 4 m look-at convention
     * tools/camera_roads.py emits for its settled `watch`              */
    float lx = V->camGlb[0] + 4.0f * V->pose.forward.x;
    float ly = V->camGlb[1] + 4.0f * V->pose.forward.y;
    float lz = V->camGlb[2] + 4.0f * V->pose.forward.z;
    /* W87-E2: cam_tgt = the camera TARGET position (cam_tgt_pos, the
     * spring's destination) in GLB metres — the convergence oracle. The
     * camera itself rests inside the spring's own stopping radius
     * (tgt_r = Q12(0.1) in vwRenewalXZVelocityToTargetPos, vc_main.c:2580:
     * the to_tgt_dist cap hits 0 within 0.1 m of the target), so the
     * settled camera (tools/camera_roads.py) is the TARGET's fixed point
     * and cam_pos can legitimately sit up to ~0.11 m short of it (the
     * DR01FE zone-11 chase: tgt 45.1016 vs cam 45.2031, exactly the dead
     * zone + the Q12 velocity truncation).                                          */
    fprintf(out, "vcam: ticks=%d smooth=%s road=%d cam_mv=%s flare=%d cam=(%.4f,%.4f,%.4f) "
                 "look4=(%.4f,%.4f,%.4f) watch_tgt=(%.4f,%.4f,%.4f) cam_tgt=(%.4f,%.4f,%.4f) fov=53.1301",
            V->ticks, V->smoothF == VC_MV_SETTLE ? "settle" : "chase", V->roadIdx, V->camMvName,
            V->lensFlare, V->camGlb[0], V->camGlb[1], V->camGlb[2],
            lx, ly, lz, V->watchGlb[0], V->watchGlb[1], V->watchGlb[2],
            (float)(vc_work.cam_tgt_pos.vx / 4096.0),
            (float)(-vc_work.cam_tgt_pos.vy / 4096.0),
            (float)(-vc_work.cam_tgt_pos.vz / 4096.0));
    /* W84: the live move type (the rail is not a road type), the far-watch
     * rate and the through-door rail state (GLB metres for the rail pose)   */
    fprintf(out, " mv_now=%s far_watch=%.3f rail=%s",
            V->camMvNow == VC_MV_THROUGH_DOOR ? "THROUGH_DOOR" : V->camMvNow == VC_MV_SELF_VIEW ? "SELF_VIEW" :
            V->camMvNow == VC_MV_FIX_ANG ? "FIX_ANG" : V->camMvNow == VC_MV_SETTLE ? "SETTLE" : "CHASE",
            V->farWatchRate / 4096.0, V->railActive ? "on" : "off");
    if (V->doorRail || V->railActive)
        fprintf(out, "(sta=(%.4f,%.4f,%.4f) ang=%.2fdeg dist=%.3f)",
                V->railPosQ12[0] / 4096.0, -V->railPosQ12[1] / 4096.0, -V->railPosQ12[2] / 4096.0,
                V->railAngY * 360.0 / 4096.0, V->railDist / 4096.0);
    /* W103: the nearest-enemy scan + the head law's source — the far-watch
     * enemy branch's audit reads (the demo proof: the enemy dist + the
     * watch shift); head=bone marks the vcMakeHeroHeadPos bone-2 path    */
    fprintf(out, " enemy=%s dist=%.3f head=%s",
            V->enemyHit ? "on" : "off", V->enemyDist / 4096.0,
            V->headFromBone ? "bone" : "approx");
    fprintf(out, "\n");
}

/* W103-A: --far-chara X,Y,Z (GLB metres, y-up — the same frame every other
 * GLB input uses) registers ONE synthetic scan candidate for the nearest-
 * enemy law: the debug proof of the far-watch enemy branch without a
 * spawned chara GLB. The chara id is Chara_None (the CHARA_FILE_INFOS[0]
 * row: offset 0.0 / the Character anchor).                                   */
void vcam_set_far_chara(float x, float y, float z) {
    g_vc_far_chara_set = 1;
    g_vc_far_chara_q12[0] = VC_Q12F(x);
    g_vc_far_chara_q12[1] = VC_Q12F(-y);   /* GLB y-up -> the engine y-down */
    g_vc_far_chara_q12[2] = VC_Q12F(-z);
}

/* ====================================================================
 * W90b — THE CUTSCENE DYNAMICS TICK (--cutscene-dynamics)
 *
 * THE ENGINE'S CUTSCENE CAMERA PATH (the map drivers' own wiring, e.g.
 * map0_s00_2.c:229-232, map3_s00_2.c:457-461, map7_s01_2.c:388-393):
 *   Dms_CharacterTransformGet(&HERO...)                     the actor TRS
 *   vcChangeProjectionValue(Dms_CameraTargetsGet(&posT, &lookT, ...))  fov
 *   vcUserCamTarget(&posT, NULL, true);   the camera target, warp = true
 *   vcUserWatchTarget(&lookT, NULL, true); the watch target, warp = true
 * then vcExecCamera (via the game tick) runs. With warp=true EVERY tick
 * (the drivers' form) VC_WARP_CAM_F|VC_WARP_WATCH_F are re-armed per tick
 * (they were one-shot: vcExecCamera clears them at its END, vc_main.c:360)
 * and the camera HARD-GLUES to the DMS targets — the velocity system never
 * runs (vcRenewalCamData's warp branch). That is the DEFAULT --cutscene
 * behavior (sh1_dms_player_apply, the W80 path).
 *
 * W134-A6/D3 — THE WARP LAW CORRECTION: the engine re-arms warp=true
 * EVERY tick at ALL 43 DMS-driver sites (the A5 census: 42 literal `true`
 * + 1 variable; the ~19 `warp=false` Event_CameraPosSet sites are the
 * engine's *scripted-blend* family — deliberate camera MOVES with custom
 * accel/max-speed, NOT DMS shots). The old comment here documented "WARP
 * ON THE FIRST TICK ONLY" as the drivers' form — that was the W90b
 * approximation (a boot snap + the cam_mv_prm_user {10, 3, 6, 2} /
 * deflt_watch_mv_prm {1.2, 2.2, 0.22, 0.7} spring ride afterwards): a
 * moving DMS shot LAGGED the track. The dynamics tick now re-arms warp
 * every tick like the drivers do — the mode is the engine's exact
 * per-tick law (position = DMS target, angle = the lookAt direction,
 * roll 0), run through the real vcExecCamera fixed-point machinery.
 * W155 (audit steps 1+2): the per-tick law is now routed through
 * sh1_dms_camera_targets (the W151-A1 feed-gate form) so the warp flag
 * itself is PER SOURCE — the DMS-feed tick's hard-glue (warp > 0), the
 * camSet row's own warp_cam_f (the scripted-blend GLIDE, warp == 0 —
 * semCamWarp, the 31 census sites' family, events_util.c:645/:712), or
 * the hold (warp < 0, neither source wrote this tick — see the tick's
 * own doc below).
 * ==================================================================== */

/** vcUserCamTarget (vc_main.c:200-220, 0x80080CBC) — VERBATIM (the NULL
 *  params install cam_mv_prm_user; the flag pair is the engine's own). */
void vcam_user_cam_target(const int32_t posQ12[3], const VcCamMvParam *prm, int warp)
{
    vc_work.flags = (vc_work.flags & ~(uint32_t)(VC_USER_CAM_F | VC_WARP_CAM_F)) | VC_USER_CAM_F;
    if (warp) vc_work.flags |= VC_WARP_CAM_F;
    vc_work.cam_tgt_pos.vx = posQ12[0];
    vc_work.cam_tgt_pos.vy = posQ12[1];
    vc_work.cam_tgt_pos.vz = posQ12[2];
    vc_work.user_cam_mv_prm = prm ? *prm : cam_mv_prm_user;
}

/** vcUserWatchTarget (vc_main.c:178-198, 0x80080C2C) — VERBATIM (the NULL
 *  params install deflt_watch_mv_prm; watch_tgt_ang_z is reset like the
 *  engine resets it). */
void vcam_user_watch_target(const int32_t posQ12[3], const VcWatchMvParam *prm, int warp)
{
    vc_work.flags = (vc_work.flags & ~(uint32_t)(VC_USER_WATCH_F | VC_VISIBLE_CHARA_F)) | VC_USER_WATCH_F;
    if (warp) vc_work.flags |= VC_WARP_WATCH_F;
    vc_work.watch_tgt_pos.vx = posQ12[0];
    vc_work.watch_tgt_pos.vy = posQ12[1];
    vc_work.watch_tgt_pos.vz = posQ12[2];
    vc_work.watch_tgt_ang_z = 0;
    vc_work.user_watch_mv_prm = prm ? *prm : deflt_watch_mv_prm;
}

/* the cutscene runtime state (boot-once; NULL roads = the engine's fallback
 * camera paths — the roads never matter under VC_USER_CAM_F) */
static int g_cutDynBooted = 0;

/** Boot the cutscene camera runtime: the map-load warp form
 *  (vcSetFirstCamWork at the DMS start pose — the drivers' case-0
 *  Fs_QueueStartRead/Dms_HeaderFixOffsets step then the first
 *  vcUserCamTarget(warp) tick snaps everything). */
void vcam_cutscene_boot(const int32_t camPosQ12[3])
{
    vc_init_system(NULL);
    vc_start_camera_system();
    vc_set_first_cam_work(camPosQ12, 0, 0);
    g_cutDynBooted = 1;
}

/** One cutscene tick: set the camera + watch targets (W134-A6/D3: on the
 *  DMS-FEED ticks warp=true — the drivers' own 43/43 form; VC_WARP_CAM_F|
 *  VC_WARP_WATCH_F are one-shot per vcExecCamera (cleared at its END,
 *  vc_main.c:360) and the setters re-arm them each tick), run
 *  vcExecCamera, and return the view as a CamPose. The fovDeg stays the
 *  fixed 53.1301 (the hard-coded value in vcam_pose_from_matrix) — the
 *  caller overrides it from the LIVE projection (vc_work.geom_screen_
 *  dist — the DMS lerp's write + the border's no-flag zoom override,
 *  W134-A6/D1), exactly where the engine's SetGeomScreen reads it
 *  (vc_main.c:314).
 *  W103-C: dtSec routes the tick's delta through the engine's own
 *  g_DeltaTime law (vcam_set_step_dt — MainLoop's Q12_MULT(vCount, 1063)
 *  with the 1052-hblank cap, game_main.c:287-293); the caller passes the
 *  SAME step it advanced the DMS timer on (the nominal 1/30 whole tick,
 *  the stall frame on the live path — both read the engine's value).
 *  W155 (audit step 2) — THE WARP LAW, PER SOURCE (the caller now routes
 *  through sh1_dms_camera_targets, so the flag mirrors the engine's own
 *  writer per tick):
 *    warp > 0 — the DMS-feed tick's hard-glue (the 43/43 drivers' form:
 *      vcUserCamTarget/vcUserWatchTarget re-arm VC_WARP_CAM_F|
 *      VC_WARP_WATCH_F every tick, so vcRenewalCamData's warp branch
 *      (vc_main.c:2565-2573) teleports position+velocity to the target);
 *    warp == 0 — THE GLIDE (the scripted-blend family: Event_Camera-
 *      PositionSet/LookAtSet with warp=false, events_util.c:582-713 —
 *      the ONE-SHOT write arms the user targets and VC_WARP_* stays
 *      CLEAR, so vcRenewalCamData's non-warp branch (vc_main.c:2575-2589:
 *      vwRenewalXZVelocityToTargetPos + vwRetNewVelocityToTargetVal,
 *      accel/max-spd through cam_mv_prm_user {10,3,6,2} /
 *      deflt_watch_mv_prm {1.2,2.2,0.22,0.7} — the NULL prm below
 *      installs exactly those, events_util.c:605-642's zero-param
 *      fallback) springs the camera to the latched target over the
 *      following ticks);
 *    warp < 0 — THE HOLD (neither source owns this tick — the off-window
 *      before any row, or a no-feed fnGroup with no camSet row): NO
 *      target write runs (the engine's §A5:4 hold law — the user targets
 *      stay armed in vcWork, nothing moves them), only vcExecCamera,
 *      which keeps the standing spring converging on the latched state. */
int vcam_cutscene_tick(const int32_t camTgtQ12[3], const int32_t watchTgtQ12[3],
                       double dtSec, int warp, CamPose *outPose)
{
    if (!g_cutDynBooted) return 0;
    vcam_set_step_dt(dtSec);
    if (warp >= 0) {
        vcam_user_cam_target(camTgtQ12, NULL, warp);
        vcam_user_watch_target(watchTgtQ12, NULL, warp);
    }
    vc_exec_camera();
    *outPose = vcam_pose_from_matrix(NULL);
    return 1;
}

int vcam_cutscene_booted(void) { return g_cutDynBooted; }

/* ==================================================================== */
/* W135-A2 (A5 D6): THE BONE-CAMERA SHOTS — Vc_SetLookAtMatFromBoneCoord  */
/* (vc_main.c:149-162, 0x80080B58) VERBATIM:                             */
/*   vcWork.updateLookAtMat = true;                                      */
/*   Vw_CoordHierarchyMatrixCompute(boneCoord, &vcWork.lookAtMat);        */
/*   Math_RotMatrixZxyNeg(rotOffset, &rotMat);                           */
/*   MulMatrix(&vcWork.lookAtMat, &rotMat);                              */
/*   vcWork.lookAtMat.t[i] = Q12_TO_Q8(camPos->v[i]);                    */
/* — the head bone's WORLD matrix (the same GsGetLws product the PoC's   */
/* sh1_anm_player_bone_world(2,...) computes — bone 2 = HarryBone_Head,  */
/* harry.h:83) carries the ROTATION; the translation is REPLACED by the */
/* pinned scripted position. The rotOffset is SVECTOR3_Zero at all 5     */
/* sites (UFO1-5, map1_s03.c:1532 / map4_s05.c:420 / map5_s01.c:889 /    */
/* map6_s01_2.c:791 / map6_s02_2.c:494) — the identity multiply (the     */
/* ported MulMatrix with the identity rotMat is the exact no-op the      */
/* engine's s16 store discipline makes it). The engine's own            */
/* vcSetDataToVwSystem updateLookAtMat branch (vc_main.c:2901-2905) then */
/* pushes the lookAtMat DIRECTLY (one-shot — the whole base/ofs cam     */
/* path is bypassed for that tick: the DMS targets still write but the  */
/* VIEW is the bone mat).                                                */
/* Reading the bone at the walk's tick = the engine's own one-frame-old  */
/* law: the driver (A) runs BEFORE Player_Update (D) in the game tick    */
/* (game_sys_states.c:110-161) — the bone coords the case body reads     */
/* were composed on the PREVIOUS frame; the PoC's playback runs the      */
/* walk before sh1_chara_tick in the same iteration (the same order).    */
/* ==================================================================== */
int sh1_vcam_bone_camera_pose(const int32_t camPosQ12[3], CamPose *out)
{
    int32_t R[9], t[3];
    if (!sh1_anm_player_bone_world(2 /* HarryBone_Head, harry.h:83 */,
                                    R, t))
        return 0;
    /* the arm + the hierarchy matrix (the Q12 rotation, s16-stored like
     * the PSYQ MATRIX the engine's compose writes into) */
    vc_work.updateLookAtMat = 1;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            vc_work.lookAtMat.m[i][j] = vc_s16(R[i * 3 + j]);
    /* Math_RotMatrixZxyNeg(&SVECTOR3_Zero) = the identity; the MulMatrix
     * through the identity is the exact no-op — kept in the verbatim
     * form so a future non-zero rotOffset site ports the same way */
    {
        VcMatrix rotMat, tmp;
        memset(&rotMat, 0, sizeof(rotMat));
        rotMat.m[0][0] = rotMat.m[1][1] = rotMat.m[2][2] = 4096;
        rotMat.t[0] = rotMat.t[1] = rotMat.t[2] = 0;
        tmp = vc_work.lookAtMat;
        vc_mul_matrix(&tmp, &rotMat, &vc_work.lookAtMat);
    }
    /* the translation REPLACED by the pinned position (Q12_TO_Q8: >>4,
     * fixed_point.h:399) */
    vc_work.lookAtMat.t[0] = camPosQ12[0] >> 4;
    vc_work.lookAtMat.t[1] = camPosQ12[1] >> 4;
    vc_work.lookAtMat.t[2] = camPosQ12[2] >> 4;
    /* vcSetDataToVwSystem's updateLookAtMat branch — the one-shot
     * direct-matrix push (vc_main.c:2901-2905), then the pose extract
     * (the same matrix->CamPose the dynamics path reads) */
    vc_set_data_to_vw_system(&vc_work, VC_MV_CHASE);
    if (out)
        *out = vcam_pose_from_matrix(NULL);
    return 1;
}

/** vcReturnPreAutoCamWork (vc_main.c:259-270, 0x80080ED0) — VERBATIM.
 *  The cutscene EXIT law every driver's default step runs (the warp
 *  form, e.g. map0_s00_2.c:218, map5_s01.c:1028; the non-warp variant
 *  map7_s03_3.c:4387 hands over smoothly):
 *      if (warp_f) {
 *          vcWork.flags |= VC_WARP_CAM_F | VC_WARP_WATCH_F | VC_WARP_CAM_TGT_F;
 *      }
 *      vcWork.flags         &= ~(VC_USER_CAM_F | VC_USER_WATCH_F);
 *      vcWork.geom_screen_dist = SCREEN_GEOM_DIST;      // the projection resets
 *  The auto camera's next tick warps to the map road camera's ideal
 *  position (a SNAP back, not a blend). */
void vcam_return_pre_auto_cam_work(int warp_f)
{
    if (warp_f) {
        vc_work.flags |= VC_WARP_CAM_F | VC_WARP_WATCH_F | VC_WARP_CAM_TGT_F;
    }
    vc_work.flags &= (uint32_t)~(VC_USER_CAM_F | VC_USER_WATCH_F);
    vc_work.geom_screen_dist = vc_s16(VC_SCREEN_GEOM_DIST);
}

/* W134-A6/D7: the exit/restore stack. The engine's cutscene end is
 * vcReturnPreAutoCamWork(true) (the drivers' default-step form): the user
 * flags clear, the warp flags re-arm (the auto camera SNAPS to the map
 * road camera's ideal position on the first post-cutscene tick), and the
 * projection resets to SCREEN_GEOM_DIST (224) — the border zoom's low
 * end. The old form only dropped the booted flag: no warp re-arm, no
 * projection reset (a session continuing past the cutscene kept the
 * last DMS/border projection). The disarm (sh1_main.c live_cutscene_
 * disarm) calls this; the pre-arm camera pose the disarm already restores
 * is the PoC-side half of the same handoff. */
void vcam_cutscene_end(void)
{
    vcam_return_pre_auto_cam_work(1);   /* the drivers' warp form */
    g_cutDynBooted = 0;
}
