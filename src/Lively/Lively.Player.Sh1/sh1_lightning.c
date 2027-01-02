/* ========================================================================== */
/* sh1_lightning.c — THE map7_s03 FINALE LIGHTNING/STATIC FAMILY (W134-A5)    */
/*                                                                            */
/* THE OWNER'S BUG this closes: "the majority of the end of the [LAST5]        */
/* cutscene doesn't play (where god is supposed to be born and lightning      */
/* effects)" — docs/cutscene_map/A6_presentation_fx.md §6.2's missing list    */
/* E14/E15/E16/E20-E25/E36/E37: map7_s03's OWN lightning state machine, the   */
/* 16x6 POLY_G4 bolt mesh renderer, the strike spawners + the RNG gate, the   */
/* static-on-Harry 400-slot sprites, the ground-static grid, the D_800ED274   */
/* choreography and the epilogue's D_800F4820/dolly static family — a THIRD    */
/* FX system the port had zero representation of (§6.3 root cause 3).        */
/*                                                                            */
/* EVERY function below is ported VERBATIM from silent-hill-decomp            */
/* src/maps/map7_s03/map7_s03_3.c (the line cites sit on each body); the     */
/* fixed-point kernels reproduce include/bodyprog/math/fixed_point.h's        */
/* macros exactly (FP_MULTIPLY = (a*b)>>shift; FP_MULTIPLY_PRECISE = the     */
/* 64-bit form; FP_FROM = >>shift; Q12_ANGLE(deg) = Q12(deg/360);             */
/* Q12_ANGLE_NORM_U = &4095; Q12_TO_Q8 = >>4; Q8_TO_Q12 = <<4);              */
/* Math_Sin/Math_Cos = the engine's RAW g_SineTable lookups (sh_sine_table.h  */
/* — extracted from libkmath.s; no interpolation).                            */
/*                                                                            */
/* THE RODATA LAW: every table below was cut from sh1_assets/VIN/             */
/* MAP7_S03.BIN at the W120-A1 overlay law offset (VA - 0x800C9578) — the      */
/* law tools/dump_map_tables.py established; validated HERE byte-exact        */
/* against the decomp's own dumped const arrays D_800CC320[8] (BIN 0x2DA8,    */
/* 480 bytes) and D_800CC5C8[1] (BIN 0x3050, 60 bytes): both match the C      */
/* byte-for-byte, so the base law holds through the whole overlay image.      */
/* Each table's BIN offset is cited at its declaration.                       */
/*                                                                            */
/* THE RENDER SEAM (v2): the QUAD path rides the port's OWN fx-pass       */
/* pipeline — fx_blit_gouraud_tri (sh1_lens_flare.c:428-528, the lens      */
/* flare/water-ring gouraud blitter: the W94-A top-left coverage, the      */
/* W130 1024x512 per-triangle oversize DROP, the W88-h dither LUT, the     */
/* ABR-1 additive min(31,B5+F5) + ABR-2 subtractive laws) — so the fog_poc */
/* unity build #includes this file AFTER sh1_raster.c (Frame,              */
/* fx_tri_covers_px, quantize8) and sh1_lens_flare.c (fx_blit_gouraud_tri).*/
/* The SPRITE path keeps the family-owned 4bpp sampler (the snow/rain/fire  */
/* precedent — sh1_render.c's snow_blit_flake/rain_blit_streak/fire_blit_   */
/* tri each own their sheet sampler): the ELAST POLY_FT4s are per-texel-STP */
/* semi-transparent (the hardware rule: STP=1 blends ABR-1, STP=0 draws   */
/* opaque, 0x0000 punches through), a law the shared sprite blitter does   */
/* not carry — but its coverage test + the prim-grey dither modulate now   */
/* call the port's own fx_tri_covers_px/quantize8 kernels. The fx-pass      */
/* pixel mapping (FX_TO_PX/FX_TO_PY, sh1_fx_pass.c:212-213: X * fb->w/320  */
/* int scale + center, Y * fb->h/224.0f float scaleYQ + center) converts   */
/* the GTE's center-relative engine px. The world->screen projection is    */
/* the port's gte_rtps_world law (sh1_render.c:421-470 — the 64m anchor    */
/* split + the TR dot feed) on src/sh1_gte.c's sh1_gte_rtps (the RTPS      */
/* instruction port = the engine's own Vw_TransformAndProjectPoint,        */
/* vw_calc.c:196-231).                                                      */
/*                                                                            */
/* DOCUMENTED OPEN ITEMS (not in this pass's scope — see the report): the     */
/* interference bank's own tick chain (func_800D7D08 -> D7BF4/D7CB4/D75D0/    */
/* D7AD0/D77E4 — the 20-pixel faller bank func_800D5EC0 + the 49x49 noise    */
/* grid func_800D625C behind D_800F4820's gate), and the strike bolts'         */
/* tpage-53/clut-67 texture sheet (the UV/tpage/clut law is documented   */
/* at the bolt draw's own note, NOT ported — the pool bolts paint with   */
/* the engine's own 0xC0C0C0 grey + 0x80808/frame decay law; the sheet   */
/* lives in VRAM this port does not carry). The bolt damage              */
/* branch (func_800DBD94's field_4E8/DBCA4 block) is structurally dead in      */
/* the finale (the grid arms field_44=1/field_48=2, func_800DD7D0) — not      */
/* ported.                                                                     */
/* ========================================================================== */
#include "sh1_lightning.h"
#include "sh1_anm.h"     /* W219: the inst-list/bone-world API the sim
                          * advance consumes (sh1_anm.h:63-64) — the
                          * unity TU previously leaked the declarations
                          * through sh1_anm.c's earlier include; the
                          * standalone harness compile (tools/tests/
                          * w198_ln_dolly_order_gate.py) builds THIS file
                          * alone and needs the header */
#include "sh_sine_table.h"
#include "elast_tim_data.h"
#include "sh1_gte.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

/* ========================================================================== */
/* 1. THE FIXED-POINT + MATH KERNELS (fixed_point.h, verbatim macro laws)     */
/* ========================================================================== */
#define LN_Q12_SHIFT 12
#define LN_Q12_ONE   4096

#define LN_MIN(a, b) ((a) < (b) ? (a) : (b))
#define LN_MAX(a, b) ((a) > (b) ? (a) : (b))
#define LN_ABS(x) ((x) < 0 ? -(x) : (x))
#define LN_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* FP_MULTIPLY (fixed_point.h:85): (a*b)>>shift on the 32-bit C product. */
#define LN_Q12_MULT(a, b) ((int32_t)(((int32_t)(a) * (int32_t)(b)) >> LN_Q12_SHIFT))
/* FP_MULTIPLY_PRECISE (fixed_point.h:95): the 64-bit-intermediate form. */
#define LN_Q12_MULT_PRECISE(a, b) \
    ((int32_t)(((int64_t)(a) * (int64_t)(b)) >> LN_Q12_SHIFT))
#define LN_Q12_MULT_FLOAT(a, f) LN_Q12_MULT(a, (int32_t)((f) * 4096.0f))
#define LN_Q12_MULT_FLOAT_PRECISE(a, f) \
    LN_Q12_MULT_PRECISE(a, (int32_t)((f) * 4096.0f))
/* Q12_DIV (fixed_point.h:125-126 FP_DIVIDE / :224-225): ((a) << 12) / b
 * — the 32-bit shift-divide law, wrap included (the PS1 int wraps for
 * |a| >= 2^19; the reachable bolt deltas stay below it). */
#define LN_Q12_DIV(a, b) ((int32_t)((uint32_t)(a) << LN_Q12_SHIFT) / (b))
#define LN_Q12(x) ((int32_t)((x) * 4096.0f))
#define LN_Q8(x) ((int32_t)((x) * 256.0f))
#define LN_Q12_TO_Q8(x) ((x) >> 4)     /* fixed_point.h:399 */
#define LN_Q8_TO_Q12(x) ((x) << 4)    /* fixed_point.h:359  */
#define LN_Q12_ANGLE(deg) ((int32_t)(((deg) / 360.0f) * 4096.0f))
#define LN_Q12_ANGLE_NORM_U(a) ((a) & 4095)          /* fixed_point.h:497 */
#define LN_Q12_ANGLE_NORM_S(a) (((int32_t)((uint32_t)(a) << 20)) >> 20) /* :490 */
#define LN_SHRT_MAX 0x7FFF

/* Math_Sin / Math_Cos (libkmath): the RAW g_SineTable lookups, no interp. */
static int32_t ln_sin(int32_t angle) { return kSineTable[angle & 0xFFF]; }
static int32_t ln_cos(int32_t angle) { return kSineTable[(angle & 0xFFF) + 0x400]; }

/* Math_AngleNormalizeSigned (fixed_point.h:490-496) — the signed Q3.12 wrap
 * to [-2048, 2047]; the bolt ribbon's turn-delta law (DBD94:3303). */
static int32_t ln_angle_norm_s(int32_t a) { return LN_Q12_ANGLE_NORM_S(a); }

/* SquareRoot12 — the Q12 square root (libkmath): isqrt with one Newton
 * refinement so the truncation matches the integer sqrt exactly. */
static int32_t ln_sqrt12(int32_t x) {
    if (x <= 0) return 0;
    uint64_t v = (uint64_t)x << LN_Q12_SHIFT;
    uint64_t r = (uint64_t)sqrt((double)v);
    if (r == 0) return 0;
    uint64_t s = (r + v / r) / 2;
    if (s > 0x7FFFFFFFULL) s = 0x7FFFFFFFULL;
    return (int32_t)s;
}

/* ratan2(y, x) — the engine's Q3.12 arctangent (libkmath.s, [-2048, 2047]).
 * The decomp's table-driven libkmath form is unreconstructed; this carries
 * the same range/units on atan2. */
static int32_t ln_ratan2(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    double a = atan2((double)y, (double)x);
    return LN_Q12_ANGLE_NORM_S((int32_t)(a * (4096.0 / 6.283185307179586)));
}

/* vwRetNewVelocityToTargetVal (vw_calc.c:128-172) — VERBATIM (the damped
 * approach law every lightning beam endpoint runs each frame). */
static int32_t ln_vel_to_target(int32_t now_spd, int32_t mv_pos,
                                int32_t tgt_pos, int32_t accel,
                                int32_t total_max_spd,
                                int32_t dec_val_lim_spd, int32_t dt_q12) {
    int32_t pos_diff = tgt_pos - mv_pos;
    int32_t new_spd, abs_pos_diff, spd_lim, result_spd;

    if (pos_diff >= 0) {
        new_spd = LN_Q12_MULT(accel, dt_q12) + now_spd;
    } else {
        new_spd = now_spd - LN_Q12_MULT(accel, dt_q12);
    }
    new_spd = LN_CLAMP(new_spd, -total_max_spd, total_max_spd);
    abs_pos_diff = (pos_diff < 0) ? -pos_diff : pos_diff;
    spd_lim = LN_Q12_MULT(dec_val_lim_spd, abs_pos_diff);

    if (pos_diff >= 0) {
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

/* vwOresenHokan (vw_calc.c:878-913) — VERBATIM piecewise interpolation. */
static int32_t ln_oresen(const int32_t *y_ary, int32_t y_suu, int32_t input_x,
                         int32_t min_x, int32_t max_x) {
    int32_t amari, kukan_w, kukan_no;
    if (input_x >= max_x) return y_ary[y_suu - 1];
    if (input_x < min_x) return y_ary[0];
    kukan_w = (max_x - min_x) / (y_suu - 1);
    amari = (input_x - min_x) % kukan_w;
    kukan_no = (input_x - min_x) / kukan_w;
    if (kukan_no >= (y_suu - 1)) return y_ary[y_suu - 1];
    if (kukan_no < 0) return y_ary[0];
    return ((y_ary[kukan_no] * (kukan_w - amari)) +
            (y_ary[kukan_no + 1] * amari)) / kukan_w;
}

/* Math_DistanceCheck (map7_s03_3.c:3510-3534) — VERBATIM. */
static int ln_distance_check(const int32_t from[3], const int32_t to[3],
                             int32_t dist_max) {
    int32_t dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    dx = LN_Q12_MULT(dx, dx);
    dy = LN_Q12_MULT(dy, dy);
    dz = LN_Q12_MULT(dz, dz);
    return dist_max < ln_sqrt12(dx + dz + dy);
}

/* ========================================================================== */
/* 2. THE RNG LAWS                                                             */
/* ========================================================================== */
/* Rng_Rand32/Rng_Rand16/Rng_GenerateInt (src/main/rng.c:5-18 + rng.h:62-91).
 * The port already carries this law as sh_rng_next (sh1_render.c:2388-2394,
 * "the GLOBAL engine RNG (main/rng.c verbatim; Rand16 = >>17)") — but it
 * is a STATIC kernel of the renderer TU and carries no Rng_SetSeed seam
 * (func_800DA774's terminator/count laws WRITE Rng_SetSeed(0),
 * map7_s03_3.c:2535/:2556), so the module keeps its own seed handle over
 * the SAME verbatim law — the engine's one global RNG, reproduced here
 * 1:1 (seed 0, Rand32 = s*1664525+1013904223, Rand16 = >>17) EXCEPT the
 * documented open items' own draws: a faller's landing consumes 5
 * alloc-gated draws (func_800D997C x5, :2298-2301, one per spark that
 * finds a free slot — func_800D905C's pool gate) + 1 terminator-gated
 * draw (func_800D982C:2309, the walk's D_800EC3EC return), and the
 * landed flicker's terminator riser draws through func_800D9AA0 — the
 * splash/riser families themselves are un-ported, so those draws are
 * not consumed and the stream can walk away from the engine's on a
 * landing/terminator (see the open-item ledger at ln_world_one). */
static uint32_t g_lnRngSeed = 0;    /* g_RngSeed — the engine's global RNG */

static uint32_t ln_rng32(void) {
    uint32_t nextSeed = g_lnRngSeed;
    nextSeed = (nextSeed * 1664525) + 1013904223;
    g_lnRngSeed = nextSeed;
    return nextSeed;
}
static int32_t ln_rng16(void) { return (int32_t)(ln_rng32() >> 17); }
static int32_t ln_rng_gen(int32_t low, int32_t high) { /* Rng_GenerateInt */
    return (int32_t)(((uint32_t)ln_rng16() % (uint32_t)(high - low + 1)) + low);
}

/* func_800E28F4 (map7_s03_3.c:5061-5070) — THE STRIKE-GATE LCG, VERBATIM:
 *     s1 = ((s32)(s2 * 0x7169AC35) >> 3) ^ 0xA547B39E;   (arithmetic >>)
 *     s2 = ((u32)(s1 * 0x892D719C) >> 3) ^ 0xC65A4B97;   (logical >>)
 *     return s1 & SHRT_MAX.
 * The same LCG family the port already carries for TV noise (sh1_tvnoise.c's
 * sh_tv_lcg). Initial state D_800ED73C = 0, D_800ED740 = 500000 — the
 * .data image at BIN 0x241C4/0x241C8 (extracted, not guessed).           */
static int32_t g_lnStrikeS1 = 0;       /* D_800ED73C */
static int32_t g_lnStrikeS2 = 500000; /* D_800ED740 */

static int32_t ln_strike_rng(int32_t dt_q12) {
    if (dt_q12 != 0) {
        uint32_t p = (uint32_t)g_lnStrikeS2 * 0x7169AC35u;
        g_lnStrikeS1 = (int32_t)(((int32_t)p >> 3) ^ (int32_t)0xA547B39E);
        uint32_t q = (uint32_t)g_lnStrikeS1 * 0x892D719Cu;
        g_lnStrikeS2 = (int32_t)((q >> 3) ^ 0xC65A4B97u);
    }
    return g_lnStrikeS1 & LN_SHRT_MAX;
}

/* ========================================================================== */
/* 3. THE EXTRACTED RODATA (VIN/MAP7_S03.BIN — offsets = VA - 0x800C9578)      */
/* ========================================================================== */
/* THE CHOREOGRAPHY TABLE D_800ED274 (VA 0x800ED274, size 0x4C8 —
 * sym.map7_s03.txt:183): 18 entries of s_func_800E1FE0 (68 bytes = s32 flag
 * + two 32-byte s_800F4B40_1C descriptors; include/maps/map7/map7_s03.h:
 * 252-314). The descriptors' VECTOR3 pointers reference the anchors below —
 * carried as anchor indices (the engine's own indirection law). Cut from
 * BIN 0x23CFC; every int is the extracted value.                            */

enum {
    LN_A_BA3C8 = 0,  /* 0x800BA3C8 — g_SysWork+0x408 (inside NPC_CHARA(2)'s
                        attack data at +0xAC): a LIVE main-program address BELOW
                        the overlay load base 0x800C9578 — NOT in MAP7_S03.BIN,
                        not reconstructed in the decomp, no main-EXE image in
                        the workspace. Carried as the .bss boot value (0,0,0)
                        (g_SysWork is .bss — the honest initial state); the
                        rows that anchor there are rows 0/1's segA/segB's
                        vec_8, whose beams streak off-map exactly as the
                        shipped game's runtime behavior. */
    LN_A_ED238,      /* 0x800ED238 (BIN 0x23CC0) */
    LN_A_ED244,      /* 0x800ED244 (BIN 0x23CCC) — the fixed god anchor */
    LN_A_ED250,      /* 0x800ED250 (BIN 0x23CD8) */
    LN_A_ED25C,      /* 0x800ED25C (BIN 0x23CE4) */
    LN_A_ED268,      /* 0x800ED268 (BIN 0x23CF0) */
    LN_A_F4B30,      /* 0x800F4B30 — .bss: the live lightning position
                        (the god's bone, refreshed by the states 7/8) */
    LN_ANCHOR_COUNT
};
static const int32_t g_lnAnchors[LN_A_F4B30][3] = {   /* VERBATIM BIN */
    { 0, 0, 0 },                  /* 0x800BA3C8 — see the enum note above */
    { 572211, 0, -408780 },   /* 0x800ED238: (139.7, 0, -99.7998) */
    { 572211, 0, -406323 },   /* 0x800ED244: (139.7, 0, -99.2) */
    { 571801, 0, -408780 },   /* 0x800ED250: (139.5999, 0, -99.7998) */
    { 572416, 0, -408780 },   /* 0x800ED25C: (139.75, 0, -99.7998) */
    { 572211, 0, -410009 },   /* 0x800ED268: (139.7, 0, -100.0999) */
};
static int32_t g_lnLivePos[3] = { 572211, 0, -406323 };
/* ^ D_800F4B30's runtime slot (.bss): the states 7/8 write it from the
 * god's bone each frame (map7_s03_3.c:4688-4690/4700-4702); initial value
 * = the god anchor's own (see ln_refresh_live_pos). */

/* the anchors' VAs (the table's own pointer values — the tests print
 * them for the BIN cross-check). */
static const uint32_t g_lnAnchorVA[LN_ANCHOR_COUNT] = {
    0x800BA3C8, 0x800ED238, 0x800ED244, 0x800ED250,
    0x800ED25C, 0x800ED268, 0x800F4B30,
};

typedef struct {   /* s_800F4B40_1C (map7_s03.h:252-265) — 32 bytes */
    int32_t anchor0;     /* VECTOR3* vec_0 (as the anchor index) */
    int32_t field_4;     /* q19_12 — endpoint-0 y-offset */
    int32_t anchor8;     /* VECTOR3* vec_8 (as the anchor index) */
    int32_t field_C;     /* q19_12 — endpoint-1 y-offset */
    int16_t pos_10;      /* the draw gate + life progress (Q12 of 0..~1.8) */
    int16_t field_12;    /* the brightness scale (func_800E2968's arg10) */
    int16_t field_14;    /* the brightness cap (func_800E2968's arg11) */
    int16_t field_16;    /* the damping rate (func_800E2444's arg0) */
    int16_t total_max_spd_18;
    int16_t field_1A;    /* endpoint-1 lerp max speed (E22AC arg9) */
    int16_t field_1C;    /* endpoint-0 lerp max speed (E20A4's chase arg) */
    int16_t field_1E;
} LnSeg;

typedef struct {   /* s_func_800E1FE0 — 68 bytes */
    int32_t flag;        /* field_0: != 0 = load the row's descriptors */
    LnSeg   seg[2];      /* field_4[2] */
} LnRow;

/* D_800ED274[18] — VERBATIM from BIN 0x23CFC. */
static const LnRow g_lnTable[18] = {
    /* [0] — the idle row (state 0's load; both segs pos_10 = 0: no draw) */
    { 1, { { LN_A_BA3C8, -1433, LN_A_BA3C8, -1433, 0, 1228, 255, 1638, 0, 0, 0, 1 },
           { LN_A_ED244, -4096, LN_A_BA3C8, -1433, 0, 1228, 200, 1638, 0, 0, 0, 1 } } },
    /* [1] — state 1: the birth flash #1 (func_800E4714 case 19, :5995) */
    { 0, { { LN_A_BA3C8, -1433, LN_A_BA3C8, -4096, 6480, 5734, 255, 1638, 912, 1024, 819, 1 },
           { LN_A_ED244, -4096, LN_A_BA3C8, -2048, 1188, 4096, 170, 1638, 992, 1024, 819, 1 } } },
    /* [2] — state 2: the birth flash #2 (case 22 t>230, :6017) */
    { 0, { { LN_A_ED238, -1433, LN_A_ED238, -6963, 6480, 5734, 255, 1638, 960, 819, 819, 1 },
           { LN_A_ED244, -4096, LN_A_ED238, -2048, 1296, 2048, 170, 1638, 960, 819, 819, 1 } } },
    /* [3]/[4] — state 3: the chained pair ([3] then 0.6 s -> [4], :4653-4669) */
    { 0, { { LN_A_ED238, -1433, LN_A_ED238, -6963, 7344, 8192, 255, 7372, 9600, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 1188, 0, 170, 6144, 2880, 2048, 2048, 1 } } },
    { 0, { { LN_A_ED238, -2867, LN_A_ED238, -4096, 2720, 4505, 150, 1638, 4800, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 1080, 0, 170, 1638, 2880, 2048, 2048, 1 } } },
    /* [5]/[6] — states 5/6 */
    { 0, { { LN_A_ED238, -2867, LN_A_ED238, -4915, 3520, 4915, 180, 1638, 11200, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 1080, 0, 170, 1638, 2880, 2048, 2048, 1 } } },
    { 1, { { LN_A_ED238, -2867, LN_A_ED238, -4915, 3520, 4915, 180, 1638, 11200, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 1080, 0, 170, 1638, 2880, 2048, 2048, 1 } } },
    /* [7]/[8] — states 7/8: the DEATH STRIKES (anchor = the live god bone) */
    { 1, { { LN_A_F4B30, 1228, LN_A_F4B30, 0, 2720, 4505, 150, 1638, 4800, 2048, 2048, 1 },
           { LN_A_F4B30, -1228, LN_A_F4B30, 0, 1080, 0, 170, 1638, 2880, 2048, 2048, 1 } } },
    { 0, { { LN_A_F4B30, 1228, LN_A_F4B30, 0, 1440, 0, 90, 1146, 480, 2048, 2048, 1 },
           { LN_A_F4B30, 1228, LN_A_F4B30, 409, 1080, 0, 170, 1638, 2880, 2048, 2048, 1 } } },
    /* [9] — state 9 */
    { 0, { { LN_A_ED238, -3686, LN_A_ED238, -4096, 1120, 0, 100, 1638, 560, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 1080, 0, 170, 1638, 2880, 2048, 2048, 1 } } },
    /* [10]/[11]/[12] — states 10/11/12 (state 10 = the D_800ED250 strikes) */
    { 1, { { LN_A_ED268, -2457, LN_A_ED268, -2457, 640, 0, 210, 2867, 0, 0, 0, 1 },
           { LN_A_ED268, -1638, LN_A_ED268, -2457, 4800, 0, 100, 1638, 2880, 2048, 2048, 1 } } },
    { 0, { { LN_A_ED268, -1638, LN_A_ED268, -4096, 4320, 6144, 255, 6144, 4800, 12288, 12288, 1 },
           { LN_A_ED268, -3276, LN_A_ED268, -3276, 0, 4096, 100, 8192, 9600, 12288, 2048, 1 } } },
    { 0, { { LN_A_ED268, -1638, LN_A_ED268, -4096, 5120, 6144, 255, 6144, 320, 12288, 12288, 1 },
           { LN_A_ED268, -3276, LN_A_ED268, -3276, 0, 4096, 100, 8192, 9600, 12288, 2048, 1 } } },
    /* [13]-[17] — state 13 (the 4-row walk)/14/15 */
    { 0, { { LN_A_ED25C, -1228, LN_A_ED25C, -819, 1920, 4505, 210, 6144, 4800, 28672, 28672, 1 },
           { LN_A_ED25C, -3276, LN_A_ED25C, -3276, 0, 0, 100, 1638, 4800, 28672, 28672, 1 } } },
    { 0, { { LN_A_ED25C, 409, LN_A_ED25C, -1433, 1440, 5324, 180, 1638, 4800, 2048, 2048, 1 },
           { LN_A_ED25C, -3276, LN_A_ED25C, -3276, 0, 0, 100, 1638, 3200, 2048, 2048, 1 } } },
    { 0, { { LN_A_ED25C, 409, LN_A_ED25C, -1433, 1760, 4915, 180, 1638, 4800, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 0, 0, 120, 1638, 3200, 2048, 2048, 1 } } },
    { 0, { { LN_A_ED25C, -819, LN_A_ED25C, -1433, 3680, 4915, 220, 1638, 480, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 0, 0, 100, 1638, 3200, 2048, 2048, 1 } } },
    { 0, { { LN_A_ED25C, -819, LN_A_ED25C, -1433, 1440, 0, 100, 1228, 7200, 2048, 2048, 1 },
           { LN_A_ED244, -3276, LN_A_ED238, -3276, 0, 0, 100, 1228, 8000, 2048, 2048, 1 } } },
};

/* D_800ED744[9] (BIN 0x241CC) — the brightness envelope func_800E2968's
 * vwOresenHokan walks (:4912): 5324..0 Q12 (1.2998 -> 0). VERBATIM. */
static const int32_t g_lnEnvelope[9] = { 5324, 3686, 3072, 2129, 1515, 860, 532, 204, 0 };

/* D_800EC770[5] (BIN 0x231F8) — the impact-flash sfx table func_800DBAE8
 * gates on: {sfxId, vol, field_4 (the base cooldown), field_6 (the live
 * cooldown — == field_4 in the .data image)}. VERBATIM (u16 fields). */
static const struct { uint16_t sfxId, vol; int16_t f4, f6; } g_lnFlash[5] = {
    { 0x690, 255, 4096, 4096 }, { 0x691, 255, 2048, 2048 },
    { 0x692, 255, 6144, 6144 }, { 0x693, 255, 2048, 2048 },
    { 0x692,  50, 4096, 4096 },
};
static int32_t g_lnFlashTimer[5];     /* D_800F3D98[5] — the elapsed timers */
/* the live field_6 values — seeded ONCE at process boot with the .data
 * image (D_800EC770[i].field_6 == field_4 in the image: 4096/2048/6144/
 * 2048/4096). The engine's field_6 is .data whose ONLY writer is the
 * fire itself (func_800DBAE8:3136) — it is NEVER restored, so
 * sh1_lightning_reset() deliberately does not touch this array (the W139
 * never-restore law: a grown cooldown survives every reset exactly like
 * the engine's .data). The old zero boot made the FIRST fire check
 * after an arm pass on the port (0 < Q12(1.0)) where the engine's does
 * not (4096 < 4096 — the state-4/state-10 arm ticks preset the timers
 * to Q12(1.0) via func_800DBABC, map7_s03_3.c:4810-4820/:4846-4865, then
 * strike on the SAME tick through func_800DD738's func_800DBAE8 call):
 * one early impact flash + one extra ln_rng16() draw, desynchronizing
 * the module's ONE global RNG stream from the engine's from the first
 * strike (every later node pick / spawn ring / flash spread). */
static int32_t g_lnFlashCool[5] = { 4096, 2048, 6144, 2048, 4096 };

/* D_800EC798[7] (BIN 0x23220) — the sky-target VECTOR3s the bolt path
 * builder's cases 2/16 read (func_800DC6DC:3614/:3787 — the OTHER
 * spawner families' sky targets; dead for the finale's mode-7 bolts,
 * carried verbatim for the family's table set). */
__attribute__((unused)) static const int32_t g_lnSkyVec[7][3] = {
    { 568524, -11059, -400998 }, { 572211, -13926, -398131 },
    { 569753, -16384, -397721 }, { 572620, -16384, -397721 },
    { 574259, -13926, -398131 }, { 575488, -11059, -400998 },
    { 572211, -15564, -401408 },
};

/* THE STATIC SPRITE DESCRIPTORS — the s_800F3D48_0 node arrays
 * D_800EC680 (BIN 0x23108, 9 nodes) + D_800EC6EC (BIN 0x23174, 9 nodes)
 * with the s_800F3D48_0_0 descriptors at 0x800EC2FC (BIN 0x22D84) /
 * 0x800EC37C (BIN 0x22E04). The engine's 16-entry flattened view
 * (&D_800EC680[Rng_Rand16()/Q12(1.0f)] — func_800DB288:2888; the Rand16
 * range 0..0x7FFF / 4096 = 0..7, so only set A's nodes 0..7 are ever
 * picked there) walks the two contiguous arrays as ONE 12-byte-strided
 * region. VERBATIM. */
typedef struct {   /* s_800F3D48_0_0 — 16 bytes (8 x s16) */
    int16_t u, v, w, h, tpage, clut, uExt, vExt;
} LnTexDesc;
static const LnTexDesc g_lnTex[16] = {
    /* set A — tpage 0x37 (ELAST), clut 5 (the clutX=80 row): */
    {   0,   0, 64, 96, 0x37, 0x05, 32, 96 },
    {  64,   0, 64, 96, 0x37, 0x05, 32, 96 },
    { 128,   0, 64, 96, 0x37, 0x05, 32, 96 },
    { 192,   0, 63, 96, 0x37, 0x05, 32, 96 },
    {   0,  96, 64, 96, 0x37, 0x05, 32, 96 },
    {  64,  96, 64, 96, 0x37, 0x05, 32, 96 },
    { 128,  96, 64, 96, 0x37, 0x05, 32, 96 },
    { 192,  96, 63, 96, 0x37, 0x05, 32, 96 },
    /* set B — tpage 0x38 (ELAST2), clut 6 (the clutX=96 row): */
    {   0,   0, 32, 96, 0x38, 0x06, 16, 96 },
    {  32,   0, 32, 96, 0x38, 0x06, 16, 96 },
    {  64,   0, 32, 96, 0x38, 0x06, 16, 96 },
    {  96,   0, 32, 96, 0x38, 0x06, 16, 96 },
    { 128,   0, 32, 96, 0x38, 0x06, 16, 96 },
    { 160,   0, 32, 96, 0x38, 0x06, 16, 96 },
    { 192,   0, 32, 96, 0x38, 0x06, 16, 96 },
    { 224,   0, 31, 96, 0x38, 0x06, 16, 96 },
};
/* the node arrays: {countdown, descriptor index (into g_lnTex), mode}. The
 * A[8]/B[8] loop nodes' next_4 points at the array head (BIN-verbatim). */
typedef struct { int32_t countdown; int32_t descIdx; int32_t mode; } LnNode;
static const LnNode g_lnNodesA[9] = {
    { 0, 0, 0 }, { 0, 1, 0 }, { 0, 2, 0 }, { 0, 3, 0 },
    { 0, 4, 0 }, { 0, 5, 0 }, { 0, 6, 0 }, { 0, 7, 0 },
    { 0, 0, 1 },
};
static const LnNode g_lnNodesB[9] = {
    { 0, 8, 0 }, { 0, 9, 0 }, { 0, 10, 0 }, { 0, 11, 0 },
    { 0, 12, 0 }, { 0, 13, 0 }, { 0, 14, 0 }, { 0, 15, 0 },
    { 0, 8, 1 },
};

/* THE EPILOGUE DOLLY TABLE — D_800ED8B0[13] (BIN 0x24338): rows 6-11
 * point at D_800CC5C8 (the decomp's own dumped const array, verified
 * byte-exact at BIN 0x3050); every other row is NULL. D_800ED8AC = -1
 * (BIN 0x24334). VERBATIM. */
typedef struct {   /* s_800ED7E0_ptr — 60 bytes (map7_s03.h:52-67) */
    int32_t pos[3];    /* field_0 (VECTOR3, Q12) */
    int32_t field_C, field_10, field_14, field_18;
    int32_t field_1C, field_20;
    int32_t field_24, field_28;
    int32_t field_2C, field_30, field_34;
    int32_t flags_38;
} LnDollyRow;
static const LnDollyRow g_lnDollyRow = {  /* D_800CC5C8[1] — VERBATIM
 * (BIN 0x3050; field_18 = 0 — the engine's own const's 4th scalar) */
    { LN_Q12(139.7f), LN_Q12(-8.0f), LN_Q12(-104.6f) },
    LN_Q12(2.0f), LN_Q12(10.0f), 0, 0,
    LN_Q12(0.5f), LN_Q12(1.0f), 0, 0, 0, 0, LN_Q12(0.01f), 0,
};
static const LnDollyRow *const g_lnDolly[13] = {  /* D_800ED8B0[13] */
    NULL, NULL, NULL, NULL, NULL, NULL,
    &g_lnDollyRow, &g_lnDollyRow, &g_lnDollyRow, &g_lnDollyRow,
    &g_lnDollyRow, &g_lnDollyRow, NULL,
};
static int32_t g_lnDollyPrev = -1;    /* D_800ED8AC */

/* ========================================================================== */
/* 4. THE RUNTIME STATE (the .bss law — state, not data)                      */
/* ========================================================================== */
/* the live beam form: the engine's s_800F4B40_1C fields + the live endpoint
 * positions (the field_B8[8] slots' contents) + the live y-offsets. */
typedef struct {
    int32_t pos[2][3];   /* the live endpoints 0/1 (the field_B8 slots) */
    int32_t yOff[2];     /* field_4/field_C — the live y-offsets */
    int16_t pos_10, field_12, field_14, field_16;
    int16_t total_max_spd_18, field_1A, field_1C, field_1E;
} LnBeam;

typedef struct {   /* s_800F4B40 (0x418, map7_s03.h:283-301) — live state */
    int32_t state;         /* field_0: -1 off / 0..15 */
    int32_t substate;      /* field_4 */
    int32_t timer;         /* timer (Q12 s) */
    int32_t field_C;       /* field_C: the per-state counter */
    int32_t timer_10;      /* timer_10 (Q12 s) */
    uint8_t colors[3];     /* field_18 = {250, 200, 150} (func_800E16FC) */
    LnBeam  beam[2];       /* field_1C[2] — the two live beams */
    const LnSeg *target[2];/* field_5C/field_60 — the row's descriptors */
    LnBeam  chaser[2];     /* field_64[2] — the lerp-from snapshots */
    int16_t velPos[2];     /* field_A4[i].now_spd_0 */
    int16_t velE0[2][2];  /* field_A4[i].field_8/.field_6 (endpoint 0) */
    int16_t velE1[2][2];  /* field_A4[i].field_4/.field_2 (endpoint 1) */
} LnState;
static LnState g_ln;

/* the ground-static grid (s_D_800F48A8, map7_s03.h:147-162) */
static struct {
    int32_t positionX, positionZ;    /* the 64-unit snapped cell */
    int32_t field_44, field_48;
} g_lnGrid;

/* the bolt pool (s_800F3DAC[30], 0x4F8 each — the fields the finale uses) */
typedef struct {
    int32_t active;          /* field_0 */
    int32_t pathState;       /* field_10 (the func_800DC6DC state) */
    int32_t timer, timer_C;  /* timer / timer_C (Q12 s) */
    int32_t field_14;        /* the per-step angle clamp (Q12_ANGLE) */
    int32_t field_18;        /* the chain length */
    int32_t field_1C;        /* the reveal head */
    int32_t field_20;        /* the draw tail */
    int32_t field_4E4;       /* the spawn mode (7 = the lightning bolt) */
    int32_t field_4E0;       /* the walk counter */
    int32_t rotationZ;       /* rotationZ_4D8: the step length + the
                                cross-section angle (Q12_ANGLE units) */
    int32_t segPos[29][3];   /* mat_118[i].t — the CELL-relative Q8 xyz */
    int32_t rot[29][3][3];   /* mat_118[i].m — the Q12 orientation (DB6D0) */
    int32_t bright[29];      /* field_28[i] — the 0xC0C0C0 grey decay */
    int32_t angles[29];      /* field_A0[i] — the accumulated angles */
} LnBolt;
static LnBolt g_lnBolts[30];

/* the static-on-Harry pool (s_func_800DAD54[400] at FS_BUFFER_28).
 * The leading {node, countdown, isB} triple is the LnWalk layout — the
 * slot IS the walk state (the engine's field_0 ptr + field_4 countdown). */
typedef struct {
    const LnNode *node;      /* field_0 — the descriptor node walk */
    int32_t countdown;      /* field_4 */
    int32_t isB;            /* the node array side (the flattened pick) */
    int32_t scale;          /* field_8 — the size scale (Q12) */
    int32_t pos[3];          /* field_C — the bone offset (Q12) */
    int32_t grey;             /* field_1C */
    int32_t boneIdx;         /* field_24 */
    int32_t active;          /* field_28 */
} LnStatic;
static LnStatic g_lnStatic[400];

/* the 80-slot epilogue static system (s_800F3D48[80] at FS_BUFFER_27).
 * The leading {node, countdown, isB} triple is the LnWalk layout. */
typedef struct {
    const LnNode *node;      /* ptr_0 */
    int32_t countdown;      /* field_4.field_0 */
    int32_t isB;            /* the node array side */
    int32_t active;          /* field_4.field_4 */
    int32_t pending;         /* field_4.field_6 */
    int32_t fallSpd;         /* field_4.field_8 */
    int32_t timer;           /* field_4.field_10 */
    int32_t sizeScale;       /* field_4.field_14 */
    int32_t substate;        /* field_4.field_C (the D9DF8/D9C20 case) */
    int32_t pos[3];          /* field_4.field_18 (Q12, anchor-relative) */
    int32_t vel[3];          /* field_4.field_28 */
    int32_t field_38;        /* the spiral angle (func_800DA420) */
    int32_t grey;            /* field_4.field_3C */
    int32_t greyDecay;       /* field_4.field_40 */
    int32_t updateMode;      /* field_4.field_44: 0 = D9DF8, 1 = D9C20 */
    int32_t drawMode;        /* field_4.field_48: -1 none, 0 = D8D90, 1 = D8954 */
} LnWorld;
static LnWorld g_lnWorld[80];

/* the gates (the .bss law): D_800F4828 (the ground-static overlay) and
 * D_800F4820 (the epilogue static family). The func_800E9874 sub-gates
 * D_800F4830/D_800F4838 (the noise-grid/TV families' gates :8239-8251)
 * gate the open-item families — NOTE (W139): D_800F4838 == 0 also gates
 * func_800D5E78 (the ported epilogue flash, run here ungated along the
 * E7380 finale path where 4838 stays 0), and D_800F3D8C/D_800F3D90
 * (set at :7356) swap D917C's update/draw forms — not modeled; no
 * storage this pass. */
/* W231 (the D_800F4838 determination, the LAST4 window): the gate's
 * ONLY writers are func_800E787C (:7302/:7455 = 1, :7420/:7518 = 0) and
 * func_800E86BC (:7703 = 1, :7741 = 0) — the ENDAB/ENDBB drivers the
 * map's event [10] runs (map_events.c:87-95, requiredFlag 580) — plus
 * the map boot (:8177 = 0, Map_WorldObjectsInit). LAST4 (func_800E62CC)
 * NEVER writes it, and its map event [8] (requiredFlag 578, completes
 * with 579 — map_events.c:69-76) runs BEFORE event [10] in the chain
 * (579 -> the [9] FMV -> 580 -> [10]), so during the whole LAST4 walk
 * D_800F4838 == 0 — the port's UNGATED ln_interference_tick is the
 * engine's own `if (D_800F4838 == 0) func_800D5E78()` for the E62CC
 * window (both ENDAB/ENDBB leave it back at 0 by their later steps
 * before any later walk could observe a 1). */
static int32_t g_lnOverlayStatic;    /* D_800F4828 */
static int32_t g_lnEpilogueStatic;   /* D_800F4820 */
static int32_t g_lnEpilogueStep;      /* the E7380 driver step (the D_800ED8B0 row idx) */
static int32_t g_lnStaticOn;         /* the DB288 arm (the driver's call) */
/* W231: THE DOLLY FEED GATE — the E62CC/E7380 split of the ONE
 * D_800F4820 family. The per-frame FX hook func_800E9874 (:8233-8252)
 * runs the interference family (D5E78) + the noise grid (D7D08) + the
 * 80-slot static pool (D917C) for EVERY driver that arms D_800F4820,
 * but the D_800ED8B0[step] dolly walk is func_800E7380's OWN fn tail
 * (:7196-7220 — the ONLY D_800ED8B0 walker in the whole map overlay;
 * func_800E8D20's tail walks the OTHER table D_800ED984, :7848), so it
 * runs ONLY while E7380 (LAST5 fn1) is the dispatched fn. func_800E62CC
 * (LAST4) arms the same flag at its case 11 (:6718) with NO dolly
 * feed: interference + static pool render, NO dolly rows. 1 = the
 * E7380 tail feed is live (ONLY sh1_lightning_epilogue — the E7380
 * surface — sets it); 0 = armed-but-unfed (the E62CC arm-only path,
 * the reset, the clear). */
static int32_t g_lnDollyFeedOn;      /* the E7380 tail-feed live gate */

/* the 6-slot interference timers (D_800F2418[6] + D_800EB008/D_800EB00C —
 * func_800D5D48/D5E78's state, VERBATIM) */
static int32_t g_lnInterference[6];
static int32_t g_lnInterA, g_lnInterB;   /* D_800EB008 / D_800EB00C */

/* the stats probe (non-engine surface) */
static int32_t g_lnQuads, g_lnBeamQuads, g_lnBoltQuads, g_lnSprites;
static int32_t g_lnStrikes, g_lnFlashes;

/* the D_800F3D58 anchor (both static families' world anchor) */
static const int32_t g_lnStaticAnchor[3] = { LN_Q12(64.0f), 0, LN_Q12(-64.0f) };

/* the tick locals */
static Sh1LightningCtx *g_lnCtx;
static int32_t g_lnDt;               /* g_DeltaTime (Q12) */

/* ========================================================================== */
/* 5. THE PAINT KERNELS (the port's blit/quad pipeline — sh1_raster.c +      */
/* sh1_lens_flare.c; the fog_poc.c unity TU includes both BEFORE this file)  */
/* ========================================================================== */
/* the per-tick Frame handle (filled from the ctx in sh1_lightning_tick) —
 * the paint target the port's blitters take. */
static Frame g_lnFb;

/* the fx-pass pixel mapping (sh1_fx_pass.c:211-213): X rides the INTEGER
 * scale fb->w/320 (FX_TO_PX), Y the float scaleYQ fb->h/224 (FX_TO_PY,
 * the V43 E-14-3 vertical factor) — both + the center. */
static int g_lnScaleX = 1;
static float g_lnScaleYQ = 1.0f;
#define LN_TO_PX(v) ((int)((v) * g_lnScaleX) + (g_lnCtx->w / 2))
#define LN_TO_PY(v) ((int)((v) * g_lnScaleYQ) + (g_lnCtx->h / 2))

/* THE G4 BLIT — DELEGATED to the port's own gouraud blitter
 * fx_blit_gouraud_tri (sh1_lens_flare.c:428-528): the engine's bolt quads
 * are POLY_G4 setSemiTrans(1) + the DR_MODE ABR bits ((arg4&3)<<5 = 1 =
 * additive) — the blitter's semi=1 law (ABR-1 min(31,B5+F5) + 5->8
 * replication) / semi=2 (ABR-2 B5-F5). The quad splits into the GPU's own
 * two triangles (v0,v1,v2)+(v2,v1,v3) — the swanstation quad split
 * (gpu_sw_backend.cpp:36-38) fx_blit_sprite_quad's coverage runs — so the
 * shared v1-v2 diagonal is owned by the W94-A top-left rule exactly once.
 * The engine's beams (func_800E2C28: setSemiTrans + DR_MODE ABR bits = 1)
 * and the strike bolts (tpage 53 -> ABR (53>>5)&3 = 1) both ride ABR-1. */
static void ln_blit_g4(int x0, int y0, const int c0[3], int x1, int y1,
                       const int c1[3], int x2, int y2, const int c2[3],
                       int x3, int y3, const int c3[3], int semiAbr) {
    if (!g_lnCtx || !g_lnCtx->rgb) return;
    fx_blit_gouraud_tri(&g_lnFb,
                        LN_TO_PX(x0), LN_TO_PY(y0), c0,
                        LN_TO_PX(x1), LN_TO_PY(y1), c1,
                        LN_TO_PX(x2), LN_TO_PY(y2), c2, semiAbr,
                        g_lnCtx->ps1, g_lnCtx->dither);
    fx_blit_gouraud_tri(&g_lnFb,
                        LN_TO_PX(x2), LN_TO_PY(y2), c2,
                        LN_TO_PX(x1), LN_TO_PY(y1), c1,
                        LN_TO_PX(x3), LN_TO_PY(y3), c3, semiAbr,
                        g_lnCtx->ps1, g_lnCtx->dither);
    g_lnQuads++;                     /* the probe: quads blitted this tick */
}

/* THE SPRITE BLIT — the POLY_FT4 static-sprite law (func_800DADE0:2733-2826
 * / func_800D8954:1613-1706, the twin draws): the 4bpp nibble + clut
 * sample, the 0x0000 hole, the STP-gated ABR-1 additive blend, and the
 * prim grey multiply ((t5 * prim) >> 7, capped 31 — the fire blit's exact
 * form, sh1_render.c fire_blit_tri; on the ps1 path through the port's
 * own quantize8 dither LUT — fx_blit_sprite_quad's W88-h law,
 * sh1_lens_flare.c:379-390). The coverage test is the port's own
 * fx_tri_covers_px (sh1_raster.c:320-339, the W94-A top-left rule); the
 * UV window: setUV4's (u,v)..(u+w, v+h); the sheet is 256x256 texels
 * (128 bytes/row, 4bpp). */
static void ln_blit_sprite(int x0, int y0, int x1, int y1, int x2, int y2,
                           int x3, int y3, const LnTexDesc *desc,
                           int primGrey, int sheet) {
    Sh1LightningCtx *fb = g_lnCtx;
    if (!fb || !fb->rgb) return;
    const unsigned char (*idxPlane)[128] =
        (const unsigned char (*)[128])(sheet == 0 ? (const void *)g_elastIdx
                                                   : (const void *)g_elast2Idx);
    const unsigned short *clut = (sheet == 0) ? g_elastClut0 : g_elast2Clut0;
    int X[4], Y[4];
    int xs[4] = { x0, x1, x2, x3 }, ys[4] = { y0, y1, y2, y3 };
    for (int i = 0; i < 4; i++) { X[i] = LN_TO_PX(xs[i]); Y[i] = LN_TO_PY(ys[i]); }
    int minX = X[0], maxX = X[0], minY = Y[0], maxY = Y[0];
    for (int i = 1; i < 4; i++) {
        if (X[i] < minX) minX = X[i];
        if (X[i] > maxX) maxX = X[i];
        if (Y[i] < minY) minY = Y[i];
        if (Y[i] > maxY) maxY = Y[i];
    }
    if (maxX < 0 || minX >= fb->w || maxY < 0 || minY >= fb->h) return;
    if (minX < 0) minX = 0;
    if (minY < 0) minY = 0;
    if (maxX >= fb->w) maxX = fb->w - 1;
    if (maxY >= fb->h) maxY = fb->h - 1;
    const int u0 = desc->u, v0 = desc->v;
    const int u1 = u0 + desc->w, v1 = v0 + desc->h;
    double ax = (double)(X[1] - X[0]), ay = (double)(Y[1] - Y[0]);
    double bx = (double)(X[2] - X[0]), by = (double)(Y[2] - Y[0]);
    double det = ax * by - bx * ay;
    if (det == 0) return;    /* zero-area: the GPU paints nothing */
    for (int yy = minY; yy <= maxY; yy++)
        for (int xx = minX; xx <= maxX; xx++) {
            if (!fx_tri_covers_px(xx, yy, X[0], Y[0], X[1], Y[1], X[2], Y[2]) &&
                !fx_tri_covers_px(xx, yy, X[2], Y[2], X[1], Y[1], X[3], Y[3]))
                continue;
            /* the parallelogram coords (a, b): u along V0->V1, v along
             * V0->V2 (the affine UV solve, the V42 A-2 law) */
            double a = ((double)xx - X[0]) * by - bx * ((double)yy - Y[0]);
            double b = ax * ((double)yy - Y[0]) - ((double)xx - X[0]) * ay;
            double fa = a / det, fb2 = b / det;
            /* W117/W125-R1: the GPU's texel read is floor(u_plane + 0.5)
             * (the DDA's +2048 init bias, gpu_sw_backend.cpp:491-492);
             * the old plain floor sampled one texel lower on every pixel
             * whose plane value had frac >= 0.5 (the static sprite's
             * 64-texel sheet: 5 of 11 columns off at 5 m). The window is
             * the engine's inclusive [u0,u1] (setUV4, map7_s03_3.c:2807). */
            int u = u0 + (int)((double)(u1 - u0) * fa + 0.5);
            int v = v0 + (int)((double)(v1 - v0) * fb2 + 0.5);
            if (u < u0 || u > u1 || v < v0 || v > v1) continue;
            unsigned char byte = idxPlane[v][u >> 1];
            int nib = (u & 1) ? (byte >> 4) : (byte & 0xF);
            uint16_t entry = clut[nib];
            if (entry == 0x0000) continue;    /* the transparent texel */
            int t5r = entry & 31, t5g = (entry >> 5) & 31, t5b = (entry >> 10) & 31;
            uint8_t *p = g_lnFb.rgb + ((size_t)yy * g_lnFb.w + xx) * 3;
            int fr, fg, fbb;
            if (fb->ps1) {   /* the W88-h dither modulate (fx_blit_sprite_quad) */
                fr  = quantize8((t5r * primGrey) >> 4, fb->dither, xx, yy) >> 3;
                fg  = quantize8((t5g * primGrey) >> 4, fb->dither, xx, yy) >> 3;
                fbb = quantize8((t5b * primGrey) >> 4, fb->dither, xx, yy) >> 3;
            } else {        /* the plain form ((T5*prim)>>7 — fire_blit_tri) */
                fr = (t5r * primGrey) >> 7;
                fg = (t5g * primGrey) >> 7;
                fbb = (t5b * primGrey) >> 7;
                if (fr > 31) fr = 31;
                if (fg > 31) fg = 31;
                if (fbb > 31) fbb = 31;
            }
            if (entry & 0x8000) {   /* STP set: the ABR-1 additive blend */
                int r = (p[0] >> 3) + fr, g = (p[1] >> 3) + fg, b = (p[2] >> 3) + fbb;
                if (r > 31) r = 31;
                if (g > 31) g = 31;
                if (b > 31) b = 31;
                p[0] = (uint8_t)((r << 3) | (r >> 2));
                p[1] = (uint8_t)((g << 3) | (g >> 2));
                p[2] = (uint8_t)((b << 3) | (b >> 2));
            } else {                /* STP clear: opaque (the PSX rule) */
                p[0] = (uint8_t)((fr << 3) | (fr >> 2));
                p[1] = (uint8_t)((fg << 3) | (fg >> 2));
                p[2] = (uint8_t)((fbb << 3) | (fbb >> 2));
            }
            g_lnSprites++;
        }
}

/* THE PROJECTION — the port's gte_rtps_world law (sh1_render.c:421-470):
 * the ENGINE-AXES feed (pQ8 = (x, -y, -z) Q8 — the port's established
 * world-axes conversion, sh1_render.c:427-430), the per-axis 64m anchor
 * split, TR_i = dot(R_i, A - cam) >> 12, then the RTPS instruction
 * (sh1_gte.c — the engine's Vw_TransformAndProjectPoint,
 * vw_calc.c:196-231). Outputs CENTER-RELATIVE engine px (SXY2) + the Q8
 * depth (SZ3). Returns 0 when the GTE's divide-overflow FLAG (bit 17)
 * fires — UNRDivide(H, SZ3) sets it when SZ3*2 <= H (gte.cpp:416-420,
 * lhs=H, rhs=SZ3) — the engine's near-plane cull, read through the
 * projection helpers' flag output (func_800DBA08:3097-3106 gates BOTH
 * endpoints on it; func_800DADE0:2764-2768 and func_800D8954:1645-1649
 * gate the flat sprites on 0x20000; func_800D8D90:1794's quad gate is
 * 0x60000 — the bit-18 half is SZ saturation, depth >= 256 m,
 * unreachable in-room). The ctx's rt/camQ8 are the
 * renderer's ShGteView fields (gte_build_view's form: camQ8 =
 * (x, -y, -z)*256 of the world camera) — the fx pass fills them from
 * the live view. */
static int ln_project(const int32_t worldQ12[3], int32_t *sx, int32_t *sy,
                      int32_t *sz) {
    Sh1LightningCtx *c = g_lnCtx;
    if (!c) return 0;
    int32_t pQ8[3], aQ8[3];
    int16_t v[3];
    /* W219 (render-freeze #2, the visible half): THE FRAME LAW — the
     * GTE view (gte_build_view, sh1_render.c) IS the ENGINE frame:
     * camQ8 = (x, -y_port, -z_port) maps the port's GLTF camera back
     * onto the ENGINE Y-down/Z-backward grid (the port world = the
     * engine frame with (y, z) negated), and the mesh path feeds
     * ENGINE-frame Q8 verts through the SAME view raw
     * (gte_compose_view's tmQ8-anchor-minus-camQ8, sh1_render.c:
     * 295-301 — the actors render correctly through it). This module's
     * points are ALL the ENGINE frame (the D_800CC5C8 row pos, the
     * D_800F3D58 (64,0,-64) anchor, the beam chase endpoints, the
     * hero bone worlds) — they feed the GTE RAW. The old (y, z)
     * negation mirrored every family point into the wrong half-space:
     * the LAST5 god-birth entries ((135, 0, -105) engine) landed at
     * GTE z = +105 against the camera's -102 — 207 m BEHIND the camera
     * — every ln_project returned 0 (the UNRDivide overflow gate, sz3
     * = 0) and the whole epilogue static family drew NOTHING while its
     * pool was full (worldActive = 38-39, quads = 0, spr = 0). The
     * engine's own law: Vw_CoordToWorldAndViewMatrices' world-to-view
     * (vw_calc.c:415-417 — worldMat.t -= VwCrdVwMat.t) consumes the
     * positions as authored, no axis flip at the feed. */
    pQ8[0] = LN_Q12_TO_Q8(worldQ12[0]);
    pQ8[1] = LN_Q12_TO_Q8(worldQ12[1]);
    pQ8[2] = LN_Q12_TO_Q8(worldQ12[2]);
    for (int i = 0; i < 3; i++) {
        aQ8[i] = pQ8[i] & ~16383;
        v[i] = (int16_t)(pQ8[i] - aQ8[i]);
    }
    int32_t TR[3];
    for (int i = 0; i < 3; i++) {
        int64_t dot = (int64_t)c->rt[i][0] * (aQ8[0] - c->camQ8[0]) +
                      (int64_t)c->rt[i][1] * (aQ8[1] - c->camQ8[1]) +
                      (int64_t)c->rt[i][2] * (aQ8[2] - c->camQ8[2]);
        TR[i] = (int32_t)(dot >> 12);
    }
    int16_t outXY[2];
    uint16_t sz3;
    sh1_gte_rtps(v[0], v[1], v[2], c->rt, TR, (uint16_t)c->viewH, 0, 0, 0, 1,
                 outXY, &sz3);
    *sx = outXY[0];
    *sy = outXY[1];
    *sz = (int32_t)sz3;
    /* the bit-17 law above: UNRDivide(H, SZ3) overflow ⟺ SZ3*2 <= H
     * (u32 compare — sz3 is the PUSHED u16, H the u16 viewH; sz3=0
     * fires it too, subsuming the old `sz3 != 0` gate) */
    return !((unsigned)sz3 * 2u <= (unsigned)c->viewH);
}

/* the ctx's actor reads: the engine's NPC_CHARA(4).position (the god),
 * NPC_CHARA(1).position (Dahlia) and the god's bone (the states 7/8). */
static const int32_t *ln_god_pos(void) {
    if (g_lnCtx && g_lnCtx->godPos && (g_lnCtx->godPos[0][0] | g_lnCtx->godPos[0][1] |
                                        g_lnCtx->godPos[0][2]))
        return g_lnCtx->godPos[0];
    return g_lnAnchors[LN_A_ED244];    /* D_800ED244 — the fixed god anchor */
}
static const int32_t *ln_dahlia_pos(void) {
    if (g_lnCtx && g_lnCtx->dahliaPos && (g_lnCtx->dahliaPos[0][0] |
                                           g_lnCtx->dahliaPos[0][1] |
                                           g_lnCtx->dahliaPos[0][2]))
        return g_lnCtx->dahliaPos[0];
    return g_lnAnchors[LN_A_ED244];
}
/* the states 7/8's D_800F4B30 refresh (map7_s03_3.c:4688-4690/4700-4702):
 * the god's bone world position, Q8 -> Q12 (the Q8_TO_Q12 of the engine's
 * workm.t read). */
static void ln_refresh_live_pos(void) {
    const int32_t *p = NULL;
    if (g_lnCtx && g_lnCtx->godBonePos && (g_lnCtx->godBonePos[0][0] |
                                            g_lnCtx->godBonePos[0][1] |
                                            g_lnCtx->godBonePos[0][2]))
        p = g_lnCtx->godBonePos[0];
    if (!p) p = ln_god_pos();
    g_lnLivePos[0] = p[0];
    g_lnLivePos[1] = p[1];
    g_lnLivePos[2] = p[2];
}
static const int32_t *ln_anchor(int32_t idx) {
    if (idx == LN_A_F4B30) return g_lnLivePos;
    return g_lnAnchors[idx];
}

/* ========================================================================== */
/* 6. THE NODE WALK — func_800D88E8 (map7_s03_3.c:1578-1612), VERBATIM.        */
/* The walk position: (array A/B, node index 0..8). The engine's &curPtr[1]   */
/* advance runs inside ONE array (the two 9-node arrays are contiguous in     */
/* .data); the mode-1 loop node's two-step form re-reads the HEAD and then    */
/* advances to &head[1] — the engine's own quirk (map7_s03_3.c:1589-1595).    */
/* ========================================================================== */
typedef struct { const LnNode *node; int32_t countdown; int isB; } LnWalk;

static const LnTexDesc *ln_node_walk(LnWalk *w, int32_t dt_q12) {
    const LnNode *node = w->node;
    const LnNode *head;
    const LnTexDesc *next;
    int32_t field8Value = node->mode;

    if (field8Value == 1) {
        /* the loop node: curPtr = curPtr->next_4 (the array head); the
         * returned descriptor is the HEAD's next_4 (its descriptor). */
        head = w->isB ? &g_lnNodesB[0] : &g_lnNodesA[0];
        next = &g_lnTex[head->descIdx];
        node = head;    /* the engine's curPtr reassignment */
    } else {
        head = w->isB ? &g_lnNodesB[0] : &g_lnNodesA[0];
        next = &g_lnTex[node->descIdx];
    }
    if (w->countdown <= 0) {
        if (field8Value != 2 && dt_q12 != 0) {
            /* ptr_0 = &curPtr[1]; countdown = curPtr[1].field_0 */
            w->node = node + 1;
            w->countdown = (node + 1)->countdown;
            /* the array rollover: the loop node (index 8) is the last —
             * advancing from index 7 lands ON it; advancing FROM it lands
             * on &head[1] (the engine's own next_4 chain) which node+1
             * already encodes when node was reassigned to the head. */
            if (w->node > (w->isB ? &g_lnNodesB[8] : &g_lnNodesA[8]))
                w->node = (w->isB ? &g_lnNodesB[0] : &g_lnNodesA[0]) + 1;
        }
    } else {
        w->countdown--;
    }
    return next;
}

/* the 16-entry region pick: &D_800EC680[rand] with rand = Rng_Rand16()/Q12(1) */
static LnWalk ln_walk_pick(int32_t rand) {
    LnWalk w;
    w.isB = rand >= 9;
    w.node = w.isB ? &g_lnNodesB[rand - 9] : &g_lnNodesA[rand];
    w.countdown = w.node->countdown;
    return w;
}

/* ========================================================================== */
/* 7. THE BEAMS — the choreography consumption + the 16x6 bolt mesh renderer  */
/* ========================================================================== */
/* func_800E17B8 (map7_s03_3.c:4423-4442) — the descriptor copy: the scalar
 * fields are copied, the endpoint CONTENTS come from the source's anchors.
 * (The engine's pointer-preserving struct copy becomes the direct copy of
 * the live endpoints into the destination's own storage.) */
static void ln_beam_from_seg(LnBeam *dest, const LnSeg *src) {
    const int32_t *a0 = ln_anchor(src->anchor0);
    const int32_t *a8 = ln_anchor(src->anchor8);
    dest->pos[0][0] = a0[0]; dest->pos[0][1] = a0[1]; dest->pos[0][2] = a0[2];
    dest->pos[1][0] = a8[0]; dest->pos[1][1] = a8[1]; dest->pos[1][2] = a8[2];
    dest->yOff[0] = src->field_4;
    dest->yOff[1] = src->field_C;
    dest->pos_10 = src->pos_10;
    dest->field_12 = src->field_12;
    dest->field_14 = src->field_14;
    dest->field_16 = src->field_16;
    dest->total_max_spd_18 = src->total_max_spd_18;
    dest->field_1A = src->field_1A;
    dest->field_1C = src->field_1C;
    dest->field_1E = src->field_1E;
}
static void ln_beam_copy(LnBeam *dest, const LnBeam *src) {
    *dest = *src;
}

/* func_800E1FE0 (map7_s03_3.c:4884-4905) — the ROW LOAD, VERBATIM:
 * bzero both velocity states; field_5C/field_60 = the row's descriptors;
 * flag != 0 -> the beams AND the chasers load the row's descriptors;
 * flag == 0 -> only the chasers snapshot the CURRENT beams. */
static void ln_load_row(const LnRow *row) {
    memset(g_ln.velPos, 0, sizeof(g_ln.velPos));
    memset(g_ln.velE0, 0, sizeof(g_ln.velE0));
    memset(g_ln.velE1, 0, sizeof(g_ln.velE1));
    g_ln.target[0] = &row->seg[0];
    g_ln.target[1] = &row->seg[1];
    if (row->flag != 0) {
        ln_beam_from_seg(&g_ln.beam[0], &row->seg[0]);
        ln_beam_from_seg(&g_ln.beam[1], &row->seg[1]);
        ln_beam_from_seg(&g_ln.chaser[0], &row->seg[0]);
        ln_beam_from_seg(&g_ln.chaser[1], &row->seg[1]);
    } else {
        ln_beam_copy(&g_ln.chaser[0], &g_ln.beam[0]);
        ln_beam_copy(&g_ln.chaser[1], &g_ln.beam[1]);
    }
}

/* func_800E2444 (map7_s03_3.c:4946-4968) — the damping approach, VERBATIM
 * (including the engine's own result-vs-target shape). */
static int32_t ln_damp_approach(int32_t dampingRate, int32_t current,
                                int32_t target, int32_t dt_q12) {
    int32_t delta = current - target;
    int32_t step = LN_Q12_MULT_PRECISE(dampingRate, dt_q12);
    if (step < delta) return current - step;
    {
        int32_t result = current + step;
        if (delta >= -step) result = target;
        return result;
    }
}

/* func_800E22AC (map7_s03_3.c:4935-4939 body at 4934) — the endpoint
 * velocity-limited lerp, VERBATIM: mv_pos -> 1 at rate Q12(2) capped by
 * total_max_spd; the endpoint + y-offset lerp from the CHASER to the
 * TARGET. */
static void ln_endpoint_chase(int32_t outPos[3], int32_t *outY,
                              int16_t *mv_pos, int16_t *now_spd,
                              const int32_t tgtPos[3], int32_t tgtY,
                              const int32_t chaserPos[3], int32_t chaserY,
                              int16_t total_max_spd, int32_t dt_q12) {
    *now_spd = (int16_t)ln_vel_to_target(*now_spd, *mv_pos, LN_Q12(1.0f),
                                         LN_Q12(2.0f), total_max_spd,
                                         LN_Q12(10.0f), dt_q12);
    *mv_pos = (int16_t)(*mv_pos + LN_Q12_MULT_PRECISE(*now_spd, dt_q12));
    *outY = chaserY + LN_Q12_MULT(*mv_pos, (tgtY - chaserY));
    for (int i = 0; i < 3; i++)
        outPos[i] = chaserPos[i] + LN_Q12_MULT(*mv_pos, (tgtPos[i] - chaserPos[i]));
}

/* func_800E20A4 (map7_s03_3.c:4906-4933) — the beam update, VERBATIM.
 * (The engine never reaches a state whose sub-switch loads no row without
 * a prior row load — the boot ticks state 0 (row 0) first; the port's
 * standalone guard keeps a NULL target from faulting if a driver arms
 * state 4/5 directly after reset.) */
static void ln_beam_update(int bi) {
    LnBeam *beam = &g_ln.beam[bi];
    const LnSeg *tgt = g_ln.target[bi];
    const LnBeam *chaser = &g_ln.chaser[bi];
    int32_t dt = g_lnDt;
    if (tgt == NULL) return;
    int32_t var_v1 = LN_ABS((tgt->field_14 - chaser->field_14) / 15) + 1;

    beam->field_1E = tgt->field_1E;
    beam->field_12 = (int16_t)ln_damp_approach(tgt->field_16, beam->field_12,
                                                tgt->field_12, dt);
    if (beam->field_14 > tgt->field_14 + var_v1)
        beam->field_14 = (int16_t)(beam->field_14 - var_v1);
    else if (beam->field_14 < tgt->field_14 - var_v1)
        beam->field_14 = (int16_t)(beam->field_14 + var_v1);
    else
        beam->field_14 = tgt->field_14;

    g_ln.velPos[bi] = (int16_t)ln_vel_to_target(
        g_ln.velPos[bi], beam->pos_10, tgt->pos_10, LN_Q12(0.586f),
        tgt->total_max_spd_18, LN_Q12(1.9532f), dt);
    beam->pos_10 = (int16_t)(beam->pos_10 + LN_Q12_MULT_PRECISE(g_ln.velPos[bi], dt));

    ln_endpoint_chase(beam->pos[0], &beam->yOff[0], &g_ln.velE0[bi][0],
                       &g_ln.velE0[bi][1], ln_anchor(tgt->anchor0),
                       tgt->field_4, chaser->pos[0], chaser->yOff[0],
                       tgt->field_1C, dt);
    ln_endpoint_chase(beam->pos[1], &beam->yOff[1], &g_ln.velE1[bi][0],
                       &g_ln.velE1[bi][1], ln_anchor(tgt->anchor8),
                       tgt->field_C, chaser->pos[1], chaser->yOff[1],
                       tgt->field_1A, dt);
}

/* func_800E2968 (map7_s03_3.c:5072-5139) — THE 16x6 BOLT MESH, VERBATIM:
 * the grid of 16 columns x 6 rows between the two projected endpoints; the
 * per-row brightness walks vwOresenHokan over D_800ED744 (the envelope);
 * the color = min(Q12_MULT(arg10, Q12_MULT(color, env)), arg11); the
 * columns ring the center line at angle (j/15)*(angle1-angle0) (the full
 * 360-degree helical twist), radius interpolated 0 -> width. The engine
 * writes the flat arg0[(colCount * i) + j] grid (s_800F4B40_118[6][16]) —
 * the port's grid[i][j] indexing. */
static void ln_build_mesh(int16_t grid[6][16][2], uint8_t gridCol[6][16][3],
                          const int32_t sp0[2], const int32_t sp1[2],
                          int32_t arg5, int32_t arg6, int32_t angle0,
                          int32_t angle1, const uint8_t color[3],
                          int32_t arg10, uint8_t arg11) {
    const int colCount = 16, rowCount = 6;
    for (int i = 0; i < rowCount; i++) {
        int32_t temp_lo = LN_Q12(i) / (rowCount - 1);
        int32_t temp_v0 = ln_oresen(g_lnEnvelope, 9, temp_lo, 0, LN_Q12(1.0f));
        int32_t temp_s5 = sp0[0] + LN_Q12_MULT(temp_lo, (sp1[0] - sp0[0]));
        int32_t temp_s4 = sp0[1] + LN_Q12_MULT(temp_lo, (sp1[1] - sp0[1]));
        int32_t temp_s3 = arg5 + LN_Q12_MULT(temp_lo, (arg6 - arg5));
        uint8_t col[3];
        for (int ch = 0; ch < 3; ch++) {
            int32_t colorComp = LN_Q12_MULT(arg10, LN_Q12_MULT(color[ch], temp_v0));
            /* the decomp's arg11 is u8 (map7_s03_3.c:5073) — the
             * brightness cap is field_14 & 0xFF, not the raw s16. */
            col[ch] = (uint8_t)(colorComp < arg11 ? colorComp : arg11);
        }
        for (int j = 0; j < colCount; j++) {
            int32_t angle2 = angle0;
            /* FP_FROM((Q12(j)/(colCount-1)) * (angle1 - angle0), 12) */
            angle2 += ((LN_Q12(j) / (colCount - 1)) * (angle1 - angle0)) >> LN_Q12_SHIFT;
            grid[i][j][0] = (int16_t)(temp_s5 + LN_Q12_MULT(temp_s3, ln_cos(angle2)));
            grid[i][j][1] = (int16_t)(temp_s4 + LN_Q12_MULT(temp_s3, ln_sin(angle2)));
            gridCol[i][j][0] = col[0];
            gridCol[i][j][1] = col[1];
            gridCol[i][j][2] = col[2];
        }
    }
}

/* func_800E2C28 (map7_s03_3.c:5141-5183) — the mesh's POLY_G4 emit,
 * VERBATIM law: the (row,col) quads with the 4-corner colors,
 * setSemiTrans(1), the DR_MODE's ABR bits ((arg4&3)<<5 = 1 = additive),
 * at OT depth 1 (the front slot — the port paints at the fx-pass
 * position, the same layering). */
static int ln_draw_mesh(int16_t grid[6][16][2], uint8_t gridCol[6][16][3]) {
    int painted = 0;
    for (int row = 0; row < 5; row++)
        for (int col = 0; col < 15; col++) {
            const int16_t *cd = &grid[row][col][0];
            const uint8_t *cc = &gridCol[row][col][0];
            int x0 = cd[0], y0 = cd[1];
            int x1 = (cd + 2)[0], y1 = (cd + 2)[1];
            int x2 = grid[row + 1][col][0], y2 = grid[row + 1][col][1];
            int x3 = grid[row + 1][col + 1][0], y3 = grid[row + 1][col + 1][1];
            const int c0[3] = { cc[0], cc[1], cc[2] };
            const int c1[3] = { (cc + 3)[0], (cc + 3)[1], (cc + 3)[2] };
            const int c2[3] = { gridCol[row + 1][col][0], gridCol[row + 1][col][1], gridCol[row + 1][col][2] };
            const int c3[3] = { gridCol[row + 1][col + 1][0], gridCol[row + 1][col + 1][1], gridCol[row + 1][col + 1][2] };
            ln_blit_g4(x0, y0, c0, x1, y1, c1, x2, y2, c2, x3, y3, c3, 1);
            painted++;
        }
    return painted;
}

/* func_800E24A0 (map7_s03_3.c:4970-5006) — THE BEAM DRAW, VERBATIM:
 * the draw gate (pos_10 != 0 && field_12 != 0 && field_14 != 0); both
 * endpoints projected (pos0.vy carries the live y-offset);
 * projDepth = the endpoint-0 depth * 4; the width = flat Q8(16) or the
 * perspective Q8(16384)/MAX(projDepth, Q8(1.5)) when field_1E != 0;
 * arg6 = Math_MulFixed(Q12_TO_Q8(pos_10), var_a1, Q12_SHIFT). */
static void ln_beam_draw(int bi) {
    LnBeam *beam = &g_ln.beam[bi];
    if (beam->pos_10 == 0 || beam->field_12 == 0 || beam->field_14 == 0) return;
    int32_t w0[3] = { beam->pos[0][0], beam->pos[0][1] + beam->yOff[0], beam->pos[0][2] };
    int32_t w1[3] = { beam->pos[1][0], beam->pos[1][1] + beam->yOff[1], beam->pos[1][2] };
    int32_t sx0, sy0, sz0, sx1, sy1, sz1;
    /* the engine projects BOTH endpoints and NEVER gates on the flags
     * (func_800E24A0:4983-4985 checks only the draw gate; the sz3=0
     * behind-camera case rides the GTE's no-near-clip stretch — the
     * screen coords saturate, the beam spans the screen edge, exactly
     * the shipped behavior for the BA3C8-anchored rows) */
    ln_project(w0, &sx0, &sy0, &sz0);
    ln_project(w1, &sx1, &sy1, &sz1);
    /* (SZ3>>2)*4 — the engine's func_800E24A0:4992 multiplies
     * Vw_TransformAndProjectPoint's return by 4, and that return is
     * SZ3>>2 (vw_calc.c:234-236 `mfc2 $v0, $19; sra $v0, $v0, 2`);
     * ln_project's *sz is the RAW SZ3 register (sh1_gte.h), so the >>2
     * lands the Q6 return before the *4 (the same law the codebase
     * already carries at lens_flare.c:640 and map4_s03.c:1292's *4) */
    int32_t projDepth = (sz0 >> 2) * 4;
    int32_t var_a1 = LN_Q8(16.0f);
    if (beam->field_1E != 0) {
        int32_t mx = projDepth > LN_Q8(1.5f) ? projDepth : LN_Q8(1.5f);
        var_a1 = LN_Q8(16384.0f) / mx;
    }
    /* Math_MulFixed(Q12_TO_Q8(pos_10), var_a1, Q12_SHIFT) */
    int32_t width = (LN_Q12_TO_Q8((int32_t)beam->pos_10) * var_a1) >> LN_Q12_SHIFT;
    int16_t grid[6][16][2];
    uint8_t gridCol[6][16][3];
    static const uint8_t colors[3] = { 250, 200, 150 };   /* field_18 */
    int32_t sp0[2] = { sx0, sy0 }, sp1[2] = { sx1, sy1 };
    ln_build_mesh(grid, gridCol, sp0, sp1, 0, width, LN_Q12(0.0f),
                  LN_Q12(1.0f), colors, beam->field_12,
                  (uint8_t)beam->field_14);
    g_lnBeamQuads += ln_draw_mesh(grid, gridCol);
}

/* ========================================================================== */
/* 8. THE BOLT POOL — the strike geometry family (func_800DCDDC/DC6DC/DB6D0)   */
/* ========================================================================== */
/* func_800DB6D0 (map7_s03_3.c:2924-3088) — the segment orientation builder,
 * VERBATIM (the ratan2 heading/pitch chases with the angle clamps, the
 * two rotation composes; vwGetViewAngle's dead read noted by the decomp).
 * The 3x3 matrices are Q12. */
static void ln_mul3(int32_t out[3][3], const int32_t a[3][3], const int32_t b[3][3]) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            int32_t s = 0;
            for (int k = 0; k < 3; k++)
                s += LN_Q12_MULT_PRECISE(a[i][k], b[k][j]);
            out[i][j] = s;
        }
}
static void ln_bolt_matrix(int32_t out[3][3], const int32_t rot0[3], const int32_t rot1[3],
                           const int32_t prev[3][3], int32_t arg4) {
    int32_t var_s4, var_s5, sp68, sp6C, sp64, var_fp, var_s1, dist, angle0, angle2;
    int32_t sp10[3][3], sp30[3][3], tmp[3][3];
    int32_t angle1 = arg4;

    if (prev) {
        var_s4 = -prev[2][0];  var_s5 = prev[0][0];
        sp68   = -prev[1][2];  sp6C   = prev[1][1];
    } else {
        var_s4 = 0; var_s5 = LN_Q12_ONE; sp68 = 0; sp6C = LN_Q12_ONE;
    }
    int32_t var_s1d = rot1[0] - rot0[0];      /* dx */
    int32_t temp_s6 = rot1[1] - rot0[1];     /* dy */
    int32_t angle0d = rot1[2] - rot0[2];     /* dz */
    int32_t temp_a3 = LN_Q12_MULT(var_s1d, var_s1d);
    int32_t temp_a0 = LN_Q12_MULT(angle0d, angle0d);
    int32_t sp5C = LN_Q12_MULT(temp_s6, temp_s6);
    int32_t temp_s2 = ln_sqrt12(temp_a3 + temp_a0);   /* the horizontal run */
    if (temp_s2 != 0) {
        sp64   = LN_Q12_DIV(var_s1d, temp_s2);   /* DB6D0:2977 */
        var_fp = LN_Q12_DIV(angle0d, temp_s2);  /* DB6D0:2978 */
    } else {
        sp64 = var_s4; var_fp = var_s5;
    }
    if (prev) {
        angle0 = ln_ratan2(var_s4, var_s5);
        angle2 = ln_ratan2(sp64, var_fp) - angle0;
        angle2 = LN_Q12_ANGLE_NORM_S(angle2);
        if (angle1 < LN_ABS(angle2)) {
            if (angle2 <= 0) angle0 = angle0 - angle1;
            else             angle0 = angle0 + angle1;
            sp64 = ln_sin(angle0); var_fp = ln_cos(angle0);
        }
    }
    dist = ln_sqrt12(sp5C + temp_a3 + temp_a0);
    if (dist != 0) {
        var_s4 = -LN_Q12_DIV(temp_s6, dist);    /* DB6D0:3012 (-FP_TO/div) */
        var_s1 = LN_Q12_DIV(temp_s2, dist);    /* DB6D0:3013 */
    } else {
        var_s4 = sp68; var_s1 = sp6C;
    }
    angle1 = angle1 / 2;
    if (prev) {
        angle0 = ln_ratan2(sp68, sp6C);
        angle2 = ln_ratan2(var_s4, var_s1) - angle0;
        angle2 = LN_Q12_ANGLE_NORM_S(angle2);
        if (angle1 < LN_ABS(angle2)) {
            if (angle2 <= 0) angle0 = angle0 - angle1;
            else             angle0 = angle0 + angle1;
            var_s4 = ln_sin(angle0); var_s1 = ln_cos(angle0);
        }
    }
    /* the compose (the engine's sp30 * sp10; the leading identity multiply
     * and vwGetViewAngle's dead read are the engine's own no-ops) */
    sp30[0][0] = var_fp; sp30[0][1] = 0;      sp30[0][2] = sp64;
    sp30[1][0] = 0;      sp30[1][1] = LN_Q12_ONE; sp30[1][2] = 0;
    sp30[2][0] = -sp64; sp30[2][1] = 0;      sp30[2][2] = var_fp;
    sp10[0][0] = LN_Q12_ONE; sp10[0][1] = 0;  sp10[0][2] = 0;
    sp10[1][0] = 0;          sp10[1][1] = var_s1; sp10[1][2] = -var_s4;
    sp10[2][0] = 0;          sp10[2][1] = var_s4; sp10[2][2] = var_s1;
    ln_mul3(tmp, sp30, sp10);
    memcpy(out, tmp, sizeof(tmp));
}

/* func_800DC6DC (map7_s03_3.c:3539-3832) — the bolt path state machine.
 * For the finale's mode-7 bolts (func_800DD738's field_4E4 = 7) the walk
 * is: the init (field_10 == 0 -> 18) + case 18 (the "still farther than
 * rotationZ/2 from the target" check). The other cases (2..17, 19) belong
 * to the other spawner families (DD0EC/DD240/DD260/DD2C8/DD32C) — dead
 * here. VERBATIM for the live path. */
static int ln_bolt_path_state(int32_t cur[3], int32_t tgt[3], LnBolt *bolt) {
    if (bolt->pathState == 0) {
        switch (bolt->field_4E4) {
            case 7: bolt->pathState = 18; break;
            default: bolt->pathState++; break;   /* the engine's default: ++ */
        }
    }
    /* case 18 (map7_s03_3.c:3805-3813): */
    if (!ln_distance_check(cur, tgt, bolt->rotationZ / 2)) {
        bolt->field_4E0 = 0;
        return 0;
    }
    bolt->field_4E0++;
    if (bolt->field_4E0 == 0) return ln_bolt_path_state(cur, tgt, bolt);
    return 1;
}

/* func_800DCDDC (map7_s03_3.c:3841-3906) — the chain builder, VERBATIM:
 * the walk builds up to 29 segments from pos0 toward pos1; each step gets
 * the orientation matrix (DB6D0 with the angle clamp field_14), the
 * cell-relative Q8 translation (func_800DCD94), the rotationZ advance of
 * the current point, the 0xC0C0C0 initial grey and the accumulated angle
 * (Rng_GenerateInt(-0x400, 0x400-1)). */
static void ln_bolt_build(LnBolt *bolt, const int32_t pos0[3], const int32_t pos1[3]) {
    int32_t cur[3], tgt[3];
    int32_t randSum = 0;
    memcpy(cur, pos0, sizeof(cur));
    memcpy(tgt, pos1, sizeof(tgt));
    int i = 0;
    for (i = 0; i < 29; i++) {
        int32_t rot[3][3];
        int cond = ln_bolt_path_state(cur, tgt, bolt);
        if (i == 0) ln_bolt_matrix(rot, cur, tgt, NULL, 0);
        else        ln_bolt_matrix(rot, cur, tgt, bolt->rot[i - 1], bolt->field_14);
        /* func_800DCD94: mat->t = Q12_TO_Q8(pos - cellPos) */
        bolt->segPos[i][0] = LN_Q12_TO_Q8(cur[0] - g_lnGrid.positionX);
        bolt->segPos[i][1] = LN_Q12_TO_Q8(cur[1]);
        bolt->segPos[i][2] = LN_Q12_TO_Q8(cur[2] - g_lnGrid.positionZ);
        memcpy(bolt->rot[i], rot, sizeof(rot));
        /* the rotationZ advance: ApplyRotMatrix((0, 0, rotZ)) through the
         * segment orientation, added to the current point */
        int32_t step[3];
        for (int k = 0; k < 3; k++)
            step[k] = LN_Q12_MULT(rot[k][2], bolt->rotationZ);
        cur[0] += step[0]; cur[1] += step[1]; cur[2] += step[2];
        bolt->bright[i] = 0x00C0C0C0;
        int32_t rand = ln_rng_gen(-0x400, 0x400 - 1);
        randSum += rand;
        bolt->angles[i] = randSum;
        if (cond == 0) break;
    }
    bolt->field_18 = i;
}

/* func_800DD090 (map7_s03_3.c:3957-3986) — the free-slot alloc, VERBATIM. */
static LnBolt *ln_bolt_alloc(void) {
    for (int i = 0; i < 30; i++) {
        LnBolt *p = &g_lnBolts[i];
        if (p->active != 0) continue;
        p->active = 1;
        p->pathState = 0;
        p->field_1C = 0;
        p->field_4E0 = 0;
        return p;
    }
    return NULL;
}

/* func_800DBABC (map7_s03_3.c:3115-3125) — the flash timers' reset ONLY
 * (D_800F3D98[i] = Q12(1.0)). W139: the engine NEVER restores the live
 * cooldowns D_800EC770[i].field_6 — .data mutated only by func_800DBAE8
 * (:3127-3140, each fire grows it by base + Rand16()/((SHRT_MAX/
 * (base>>3))+1)); the old port's re-read from the table snapped a grown
 * cooldown back to base at every re-arm (func_800DD8CC -> DD044 ->
 * DBABC), changing the next flash's cadence vs the engine. The cold-boot
 * .data image carries field_6 == field_4 (the table), so the reset only
 * diverges after a fire — exactly the live class. */
static void ln_flash_reset(void) {
    for (int i = 4; i >= 0; i--) {
        g_lnFlashTimer[i] = LN_Q12(1.0f);
    }
}

/* func_800DBBA0 (map7_s03_3.c:3143-3153) — the timers += dt, VERBATIM. */
static void ln_flash_tick(void) {
    for (int i = 0; i < 5; i++) g_lnFlashTimer[i] += g_lnDt;
}

/* func_800DBAE8 (map7_s03_3.c:3127-3140) — the impact-flash gate,
 * VERBATIM (the cooldown law + the RNG spread). The engine's
 * Sfx_WithFlagsPlay(D_800EC770[idx].sfxId, ...) is the AUDIO HOOK for the
 * dms walk (the port's audio layer binds it) — counted here. */
static void ln_flash_fire(const int32_t pos[3], int idx) {
    (void)pos;
    int32_t temp_s0 = g_lnFlashCool[idx];
    if (temp_s0 < g_lnFlashTimer[idx]) {
        temp_s0 = g_lnFlash[idx].f4;
        g_lnFlashCool[idx] = temp_s0 +
            (ln_rng16() / ((LN_SHRT_MAX / (temp_s0 >> 3)) + 1));
        g_lnFlashTimer[idx] = 0;
        g_lnFlashes++;
    }
}

/* func_800DD738 (map7_s03_3.c:4215-4239) — THE STRIKE SPAWNER, VERBATIM:
 * field_4E4 = 7, rotationZ/timers, field_14 = Q12_ANGLE(45), the geometry
 * build, and the impact flash at the sky point (variant 0 if rotZ >
 * Q12_ANGLE(108), else 4). */
static void ln_strike_spawn(const int32_t pos0[3], const int32_t pos1[3],
                            int32_t rotZ, int32_t timer) {
    LnBolt *p = ln_bolt_alloc();
    if (!p) return;
    p->field_4E4 = 7;
    p->rotationZ = rotZ;
    p->timer_C = timer;
    p->timer = timer;
    p->field_14 = LN_Q12_ANGLE(45.0f);
    ln_bolt_build(p, pos0, pos1);
    if (rotZ > LN_Q12_ANGLE(108.0f)) ln_flash_fire(pos0, 0);
    else                              ln_flash_fire(pos0, 4);
    g_lnStrikes++;
}

/* func_800DC3EC (map7_s03_3.c:3419-3448) — the reveal law, VERBATIM:
 * the draw tail grows 0 -> valMax over the first half-life; the head
 * retracts valMax -> 0 over the second. */
static void ln_bolt_reveal(LnBolt *b) {
    int32_t valMax = b->field_18;
    int32_t field20Val = ((b->timer_C - b->timer) * 30) / (b->timer_C / 2);
    if (field20Val >= valMax) field20Val = valMax;
    b->field_20 = field20Val;
    if (b->timer < (b->timer_C / 2)) {
        int32_t field1CVal = (((b->timer_C / 2) - b->timer) * 30) / (b->timer_C / 2);
        if (field1CVal >= valMax) field1CVal = valMax;
        if (field1CVal < 0) field1CVal = 0;
        b->field_1C = field1CVal;
    }
}

/* func_800DBD94 (map7_s03_3.c:3225-3417) — THE BOLT DRAW, VERBATIM law:
 * the cross-section pair per segment (sin/cos of the accumulated angle at
 * dist = 0.9*rotationZ, the +90-degree perpendicular), the consecutive
 * pairs' ribbon quads with the engine's own >= 90-degree turn swap
 * (Math_AngleNormalizeSigned(angle2 - var_a0), :3303-3310 — the previous
 * pair's two screen points swap when the bolt's direction turns a quarter
 * turn, keeping the ribbon quad convex), the grey decay 0x80808/frame
 * applied BEFORE the quad's color store (:3400-3405 — the engine decays
 * then draws the decayed grey), the zero-grey skip (:3382-3385), the
 * depth-gated pair chain (either depth 0 -> skip the quad, keep the pair
 * as the next prev — :3367-3370).
 * The engine's tpage-53/clut-67 texture + the OT bucket ((d1+d2)/2 >> 1)
 * are cited in the module header — the port paints the ribbon as ABR-1
 * semi gouraud grey at the fx-pass position (the engine's POLY_FT4
 * setSemiTrans + tpage 53's ABR bits = 1). The damage branch
 * (field_4E8/func_800DBCA4) is structurally dead in the finale (the grid
 * arms field_44 = 1 / field_48 = 2) — not ported. */
static void ln_bolt_draw(LnBolt *b) {
    if (b->field_1C >= b->field_20) return;
    int32_t dist = LN_Q12_MULT_PRECISE(b->rotationZ, LN_Q12(0.9f));
    int32_t cellWorld[3] = { g_lnGrid.positionX, 0, g_lnGrid.positionZ };
    /* the first pair (the pre-loop block at i = field_1C) */
    int32_t prevA[2] = { 0, 0 }, prevB[2] = { 0, 0 };
    int32_t prevDepth = 0;
    int havePrev = 0;
    int32_t prevAngle = b->angles[b->field_1C];
    int i = b->field_1C;
    for (; i < b->field_20; i++) {
        int32_t angle2 = b->angles[i];
        int32_t angle0 = angle2 + LN_Q12_ANGLE(90.0f);
        int32_t c0[3], c1[3];
        /* the local cross-section pair, Q8 (the engine's SVECTORs) */
        c0[0] = LN_Q12_TO_Q8(LN_Q12_MULT_PRECISE(ln_sin(angle2), dist));
        c0[1] = LN_Q12_TO_Q8(LN_Q12_MULT_PRECISE(ln_cos(angle2), dist));
        c0[2] = 0;
        c1[0] = LN_Q12_TO_Q8(LN_Q12_MULT_PRECISE(ln_sin(angle0), dist));
        c1[1] = LN_Q12_TO_Q8(LN_Q12_MULT_PRECISE(ln_cos(angle0), dist));
        c1[2] = 0;
        /* project both corners through the segment's world frame:
         * world = cell + Q8_TO_Q12(segPos) + R * Q8_TO_Q12(local) */
        int32_t segWorld[3] = { cellWorld[0] + LN_Q8_TO_Q12(b->segPos[i][0]),
                                LN_Q8_TO_Q12(b->segPos[i][1]),
                                cellWorld[2] + LN_Q8_TO_Q12(b->segPos[i][2]) };
        int32_t wA[3], wB[3];
        for (int k = 0; k < 3; k++) {
            int32_t oA = LN_Q12_MULT(b->rot[i][k][0], LN_Q8_TO_Q12(c0[0])) +
                         LN_Q12_MULT(b->rot[i][k][1], LN_Q8_TO_Q12(c0[1])) +
                         LN_Q12_MULT(b->rot[i][k][2], LN_Q8_TO_Q12(c0[2]));
            int32_t oB = LN_Q12_MULT(b->rot[i][k][0], LN_Q8_TO_Q12(c1[0])) +
                         LN_Q12_MULT(b->rot[i][k][1], LN_Q8_TO_Q12(c1[1])) +
                         LN_Q12_MULT(b->rot[i][k][2], LN_Q8_TO_Q12(c1[2]));
            wA[k] = segWorld[k] + oA;
            wB[k] = segWorld[k] + oB;
        }
        int32_t ax, ay, az, bx, by, bz;
        int okA = ln_project(wA, &ax, &ay, &az);
        int okB = ln_project(wB, &bx, &by, &bz);
        if (havePrev) {
            /* the turn swap (:3303-3310): the previous pair's points swap
             * when the bolt turns >= 90 degrees between segments */
            int32_t dAng = ln_angle_norm_s(angle2 - prevAngle);
            int swap = !(LN_ABS(dAng) < LN_Q12_ANGLE(90.0f));
            int32_t sx0 = swap ? prevB[0] : prevA[0], sy0 = swap ? prevB[1] : prevA[1];
            int32_t sx1 = swap ? prevA[0] : prevB[0], sy1 = swap ? prevA[1] : prevB[1];
            if (okA && okB && prevDepth != 0 && b->bright[i] != 0) {
                if (g_lnDt != 0) b->bright[i] -= 0x80808;    /* :3400-3403 */
                int g = (b->bright[i] >> 16) & 0xFF;         /* the r0 store */
                const int col[3] = { g, g, g };
                ln_blit_g4(sx0, sy0, col, sx1, sy1, col, ax, ay, col, bx, by, col, 1);
                g_lnBoltQuads++;
            }
        }
        prevA[0] = ax; prevA[1] = ay;
        prevB[0] = bx; prevB[1] = by;
        prevDepth = (okA && okB) ? 1 : 0;
        prevAngle = angle2;
        havePrev = 1;
    }
}

/* func_800DC544 (map7_s03_3.c:3473-3510) — the pool walk, VERBATIM:
 * the reveal, the draw, the timer decay; the free on expiry. (The
 * field_4F0 callback + DD4CC free-callback forms only serve the other
 * spawner families — dead for mode 7. D_800F3DB4's damage cadence is
 * finale-dead.) */
static void ln_bolt_pool_walk(void) {
    for (int i = 0; i < 30; i++) {
        LnBolt *p = &g_lnBolts[i];
        if (p->active == 0) continue;
        if (p->timer > 0 || p->field_1C != p->field_18) {
            ln_bolt_reveal(p);
            ln_bolt_draw(p);
            p->timer -= g_lnDt;
        } else {
            p->active = 0;
        }
    }
    ln_flash_tick();
}

/* func_800DCFF8 (map7_s03_3.c:3925-3940) — the pool reset (the engine's
 * buffer-swap form: 30 slots field_0 = 0 + func_800DBABC). The engine
 * keeps three buffers (FS_BUFFER_35/30/1 via DCF94/DCFF8/DD044); the
 * finale arms TWO of them (DCFF8 via state 4's FS_BUFFER_30 and DD044
 * via state 10's FS_BUFFER_1) — carried as the single pool, the net
 * behavior of both arms on one 30-slot pool. */
static void ln_bolt_pool_reset(void) {
    for (int i = 0; i < 30; i++) g_lnBolts[i].active = 0;
    ln_flash_reset();
}

/* ========================================================================== */
/* 9. THE STRIKE SPAWNERS — func_800E2664/E27D0 (map7_s03_3.c:5008-5058)      */
/* ========================================================================== */
/* the section-order forward set (the state machine calls into the later
 * families) */
static void ln_ground_arm(const int32_t pos[3], int variant);
static void ln_bolt_pool_walk(void);

/* func_800E2664 (:5008-5031) — the LAST5 conversation strike spawner,
 * VERBATIM: the RNG gate (arg1 > Q12_ANGLE_NORM_U(strike_rng())), the sky
 * ring point at radius arg0 around THE GOD (NPC_CHARA(4)), the random sky
 * y in [-arg0, arg0) - 1 m, the belly target ring (+0.4 m), the 54-degree
 * tilt, the 1 s bolt life. */
static void ln_strike_conv(int32_t arg0, int32_t arg1) {
    if (!(arg1 > LN_Q12_ANGLE_NORM_U(ln_strike_rng(g_lnDt)))) return;

    const int32_t *srcPos = ln_god_pos();
    int32_t angle = LN_Q12_ANGLE_NORM_U(ln_strike_rng(g_lnDt));
    int32_t pos0[3], pos1[3];
    pos0[0] = srcPos[0] + LN_Q12_MULT(ln_sin(angle), arg0);
    pos0[2] = srcPos[2] + LN_Q12_MULT(ln_cos(angle), arg0);
    pos0[1] = ((ln_strike_rng(g_lnDt) % (arg0 * 2)) - arg0) - LN_Q12(1.0f);

    pos1[0] = srcPos[0];
    pos1[1] = srcPos[1] - LN_Q12(1.1f);
    pos1[2] = srcPos[2];
    pos1[0] += LN_Q12_MULT_FLOAT(ln_sin(angle), 0.4f);
    pos1[2] += LN_Q12_MULT_FLOAT(ln_cos(angle), 0.4f);

    ln_strike_spawn(pos0, pos1, LN_Q12_ANGLE(54.0f), LN_Q12(1.0f));
}

/* func_800E27D0 (:5033-5058) — the god-barrage strike spawner, VERBATIM:
 * the forced form (arg2 != 0: the Dahlia-anchored bolt at
 * NPC_CHARA(1) - (0.5, 1.2, 0)) and the RNG-gated form 0 (the god-anchored
 * sky ring at radius arg0, the sky y in [-(arg0/2), arg0/2) - arg0/4), the
 * 180-degree tilt, the 0.5 s bolt life. The target (arg pos) is the
 * caller's anchor (the god's belly / D_800ED250 - 3.81 m). */
static void ln_strike_god(int32_t arg0, int32_t arg1, int32_t arg2,
                          const int32_t pos[3]) {
    if (!(arg2 != 0 || arg1 > LN_Q12_ANGLE_NORM_U(ln_strike_rng(g_lnDt))))
        return;

    int32_t angle = LN_Q12_ANGLE_NORM_U(ln_strike_rng(g_lnDt));
    int32_t pos0[3];
    if (arg2 != 0) {
        const int32_t *srcPos = ln_dahlia_pos();
        pos0[0] = srcPos[0] - LN_Q12(0.5f);
        pos0[1] = srcPos[1] - LN_Q12(1.2f);
        pos0[2] = srcPos[2];
    } else {
        const int32_t *srcPos = ln_god_pos();
        pos0[0] = srcPos[0] + LN_Q12_MULT(ln_sin(angle), arg0);
        pos0[2] = srcPos[2] + LN_Q12_MULT(ln_cos(angle), arg0);
        pos0[1] = (ln_strike_rng(g_lnDt) % (arg0 >> 1)) - (arg0 >> 2);
    }

    ln_strike_spawn(pos, pos0, LN_Q12_ANGLE(180.0f), LN_Q12(0.5f));
}

/* ========================================================================== */
/* 10. THE STATE MACHINE — func_800E1854 (map7_s03_3.c:4621-4882)              */
/* ========================================================================== */
/* The full state walk, VERBATIM: the choreography row loads (states
 * 0..15 — each row via func_800E1FE0), the states 7/8's D_800F4B30 bone
 * refresh, the per-frame sub-switch (cases 4/5/10: the strike spawners +
 * the ground-static overlay), the two beam updates + draws (E20A4/E24A0),
 * and the timer increments. The state-13 walk keeps the engine's own
 * case-2 -> case-3 fallthrough (the decomp's "@bug Missed break" —
 * map7_s03_3.c:4769-4778 — carried verbatim: after the 3.0 s wait the
 * same tick runs case 3's 0.1 s check against the just-zeroed timer). */
static void ln_state_machine(void) {
    int32_t sp10[3], sp20[3];

    switch (g_ln.state) {
        case -1:                                    /* NO_VALUE */
            return;

        case 0:
            ln_load_row(&g_lnTable[0]);
            break;

        case 1:
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[1]);
            }
            break;

        case 2:
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[2]);
            }
            break;

        case 3:
            switch (g_ln.substate) {
                case 0:
                    ln_load_row(&g_lnTable[3]);
                    g_ln.substate++;
                    break;
                case 1:
                    if (g_ln.timer > LN_Q12(0.6f)) {
                        g_ln.substate = 2;
                        ln_load_row(&g_lnTable[4]);
                        g_ln.timer = 0;
                    }
                    break;
            }
            break;

        case 5:
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[5]);
            }
            break;

        case 6:
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[6]);
            }
            break;

        case 7:
            ln_refresh_live_pos();          /* D_800F4B30 = the god bone (:4688) */
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[7]);
            }
            break;

        case 8:
            ln_refresh_live_pos();          /* :4700 */
            if (g_ln.substate == 0 && g_ln.timer > LN_Q12(0.5f)) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[8]);
            }
            break;

        case 9:
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[9]);
            }
            break;

        case 11:
            if (g_ln.substate == 0) {
                g_ln.substate = 1;
                ln_load_row(&g_lnTable[10]);
            }
            break;

        case 12:
            switch (g_ln.substate) {
                case 0:
                    g_ln.substate = 1;
                    ln_load_row(&g_lnTable[11]);
                    break;
                case 1:
                    if (g_ln.timer > LN_Q12(3.5f)) {
                        g_ln.substate = 2;
                        ln_load_row(&g_lnTable[12]);
                        g_ln.timer = 0;
                    }
                    break;
            }
            break;

        case 13:
            switch (g_ln.substate) {
                case 0:
                    ln_load_row(&g_lnTable[13]);
                    g_ln.substate++;
                    break;
                case 1:
                    if (g_ln.timer > LN_Q12(2.0f)) {
                        ln_load_row(&g_lnTable[14]);
                        g_ln.timer = 0;
                        g_ln.substate++;
                    }
                    break;
                case 2:
                    if (g_ln.timer > LN_Q12(3.0f)) {
                        g_ln.timer = 0;
                        g_ln.substate++;
                    }
                    /* @bug the engine's missed break (map7_s03_3.c:4769):
                     * falls into case 3 on the SAME tick. */
                    /* fallthrough */
                case 3:
                    if (g_ln.timer > LN_Q12(0.1f)) {
                        ln_load_row(&g_lnTable[15]);
                        g_ln.timer = 0;
                        g_ln.substate++;
                    }
                    break;
                case 4:
                    if (g_ln.timer > LN_Q12(0.25f)) {
                        ln_load_row(&g_lnTable[14]);
                        g_ln.timer = 0;
                        g_ln.substate--;    /* back to 3: the 14/15 loop */
                    }
                    break;
            }
            break;

        case 14:
            if (g_ln.substate == 0 && g_ln.timer > LN_Q12(4.0f)) {
                ln_load_row(&g_lnTable[16]);
                g_ln.substate++;
            }
            break;

        case 15:
            if (g_ln.substate == 0) {
                ln_load_row(&g_lnTable[17]);
                g_ln.substate++;
            }
            break;
    }

    switch (g_ln.state) {
        case 4:
            if (g_ln.field_C == 0) {
                g_ln.field_C = 1;
                ln_ground_arm(g_lnAnchors[LN_A_ED244], 0);   /* DD7D0(:4241) */
            }
            {
                /* the time ramp (:4814-4820): var_v0 = 0 below t=11 s,
                 * else MIN(timer_10 - 11 s, 6 s) / 6 — the engine's RAW
                 * integer / 6 on the Q12 seconds (0..4096 at full ramp;
                 * the A6 doc's "245..254.5" note mis-read this — the gate
                 * probability ramps 245/4096 -> 1473/4096, i.e. 6%->36%). */
                int32_t var_v0;
                if (g_ln.timer_10 < LN_Q12(11.0f))
                    var_v0 = 0;
                else
                    var_v0 = LN_MIN(g_ln.timer_10 - LN_Q12(11.0f), LN_Q12(6.0f)) / 6;
                ln_strike_conv(LN_Q12(1.8f), LN_Q12_MULT_FLOAT(var_v0, 0.3f) + 245);
            }
            ln_bolt_pool_walk();                    /* DD868 (:4263) */
            break;

        case 5:
            if (g_ln.timer_10 < LN_Q12(2.0f)) {
                const int32_t *srcPos = ln_god_pos();
                sp10[0] = srcPos[0]; sp10[1] = srcPos[1]; sp10[2] = srcPos[2];
                sp10[1] -= LN_Q12(1.1f);            /* the god's belly */

                g_ln.field_C++;
                if (g_ln.field_C % 2) {
                    ln_strike_god(LN_Q12(4.0f), LN_Q12(0.4f), 1, sp10);
                }
                ln_strike_god(LN_Q12(3.5f), LN_Q12(1.0f), 0, sp10);
                ln_strike_god(LN_Q12(3.5f), LN_Q12(0.5f), 0, sp10);
                ln_bolt_pool_walk();                /* DD868 */
            }
            break;

        case 10:
            if (g_ln.field_C == 0) {
                ln_ground_arm(g_lnAnchors[LN_A_ED244], 1);   /* DD8CC(:4278) */
                g_ln.field_C++;
            }
            if (g_ln.timer_10 < LN_Q12(2.0f)) {
                sp20[0] = g_lnAnchors[LN_A_ED250][0];
                sp20[1] = g_lnAnchors[LN_A_ED250][1] - LN_Q12(3.81f);
                sp20[2] = g_lnAnchors[LN_A_ED250][2];

                g_ln.field_C++;
                if (g_ln.field_C % 2) {
                    ln_strike_god(LN_Q12(3.5f), LN_Q12(0.5f), 1, sp20);
                    ln_strike_god(LN_Q12(3.5f), LN_Q12(0.5f), 1, sp20);
                }
                ln_strike_god(LN_Q12(3.0f), LN_Q12(1.0f), 0, sp20);
                ln_strike_god(LN_Q12(3.0f), LN_Q12(0.5f), 0, sp20);
                ln_bolt_pool_walk();                /* DD868 */
            }
            break;
    }

    ln_beam_update(0);
    ln_beam_update(1);
    ln_beam_draw(0);
    ln_beam_draw(1);

    g_ln.timer += g_lnDt;
    g_ln.timer_10 += g_lnDt;
}

/* ========================================================================== */
/* 11. THE STATIC-ON-HARRY FAMILY — func_800DAD54/DAD90/DB288/DB154/DADE0     */
/* (map7_s03_3.c:2695-2897)                                                     */
/* ========================================================================== */
/* func_800DAD54 (:2695-2712) — the 400-slot free + the D_800F3D58 anchor
 * write (64, 0, -64), VERBATIM. */
static void ln_static_clear(void) {
    for (int i = 0; i < 400; i++) g_lnStatic[i].active = 0;
}

/* func_800DAD90 (:2714-2731) — the free-slot alloc, VERBATIM. */
static LnStatic *ln_static_alloc(void) {
    for (int i = 0; i < 400; i++) {
        LnStatic *p = &g_lnStatic[i];
        if (p->active != 0) continue;
        p->countdown = 0;               /* field_4 = 0 */
        p->active = 1;
        return p;
    }
    return NULL;
}

/* func_800DB288 (:2874-2897) — the arm: 17 sprites on Harry's bones 1..17,
 * VERBATIM: a random texture node (Rng_Rand16()/Q12(1) = 0..7 — set A),
 * the size scale (Rng_Rand16()/16 + Q12(0.5) = [0.5, 1.0)), grey 0x60,
 * the bone index. */
static void ln_static_arm(void) {
    for (int i = 1; i < 18; i++) {
        LnStatic *p = ln_static_alloc();
        if (p == NULL) continue;

        int32_t rand = ln_rng16() / LN_Q12_ONE;
        LnWalk w = ln_walk_pick(rand);
        p->node = w.node;
        p->isB = w.isB;
        p->countdown = 0;               /* DAD90's field_4 = 0 */

        rand = ln_rng16() / 16;
        p->scale = rand + LN_Q12(0.5f);
        p->grey = 0x60;
        p->boneIdx = i;
    }
}

/* func_800DADE0 (:2733-2826) — the sprite draw, VERBATIM corner law:
 * the center projection (the anchor + the bone offset), the perspective
 * extents ((desc->w * H / 4) / depth * scale), the pull-back from the
 * descriptor's field_C/field_E half-extents, the engine's own screen clip
 * (x0 < -offsetX-160 || x0 > 160 || y0 < -offsetY-160 || y0 > 112), the
 * semi-transparent POLY_FT4 with the grey * 0x10101. */
static void ln_static_draw_slot(LnStatic *p) {
    int32_t world[3] = {
        g_lnStaticAnchor[0] + p->pos[0],
        g_lnStaticAnchor[1] + p->pos[1],
        g_lnStaticAnchor[2] + p->pos[2],
    };
    /* the node walk FIRST — the engine walks EVERY active slot in
     * func_800DB154's argument evaluation (func_800DADE0(curPtr,
     * (s_800F3D48_0_0*)func_800D88E8(curPtr)), map7_s03_3.c:2869) and
     * only THEN gates the draw on the projection (DADE0's
     * flags & (1 << 17) return, :2764-2768): an offscreen/behind
     * sprite still advances its texture cycle every tick; the old
     * port returned before the walk, freezing any gated sprite's
     * cycle (see ln_world_draw_rot's identical note). */
    const LnTexDesc *desc =
        ln_node_walk((LnWalk *)&p->node, g_lnDt);
    int32_t sx, sy, sz;
    if (!ln_project(world, &sx, &sy, &sz)) return;

    int32_t temp_v0 = g_lnCtx ? g_lnCtx->viewH : 224;   /* ReadGeomScreen */

    /* temp_s1 = RotTransPers's return = SZ3>>2 (smp_02.o `mfc2 $2, $19;
     * sra $2, $2, 2`; the law the codebase carries at lens_flare.c:640) —
     * ln_project's *sz is the RAW SZ3, so the divisor takes the >>2
     * (func_800DADE0:2777-2782 `((offsetX * temp_v0) / 4) / temp_s1`) */
    int32_t otz = sz >> 2;
    int32_t offsetX = ((desc->w * temp_v0) / 4) / otz;
    int32_t offsetY = ((desc->h * temp_v0) / 4) / otz;
    int32_t pullX = ((desc->uExt / 4) * temp_v0) / otz;
    int32_t pullY = ((desc->vExt / 4) * temp_v0) / otz;

    offsetX = LN_Q12_MULT_PRECISE(offsetX, p->scale);
    offsetY = LN_Q12_MULT_PRECISE(offsetY, p->scale);
    int32_t temp = LN_Q12_MULT_PRECISE(pullX, p->scale);
    int32_t temp2 = LN_Q12_MULT_PRECISE(pullY, p->scale);

    int32_t x0 = sx - temp;
    int32_t y0 = sy - temp2;
    if (x0 < (-offsetX - 160) || x0 > 160 ||
        y0 < (-offsetY - 160) || y0 > 112) {
        return;
    }

    ln_blit_sprite(x0, y0, x0 + offsetX, y0, x0, y0 + offsetY,
                   x0 + offsetX, y0 + offsetY, desc, p->grey,
                   desc->tpage == 0x38 ? 1 : 0);
}

/* func_800DB154 (:2828-2872) — the per-frame walk, VERBATIM law: the bone
 * offsets (Vw_CoordHierarchyMatrixCompute per bone 1..17 - the anchor),
 * the per-slot field_C refresh from the CURRENT bone offset, the draw.
 * The engine's caller is func_800E70F0's steps 5-7 (:7072-7075 — the LAST5 driver —
 * the port consolidates the walk into the tick whenever the family is
 * armed by sh1_lightning_static_on). */
static void ln_static_walk(void) {
    if (!g_lnStaticOn) return;

    int32_t boneOff[18][3];
    for (int i = 0; i < 18; i++) {
        if (g_lnCtx && g_lnCtx->heroBones) {
            boneOff[i][0] = g_lnCtx->heroBones[i][0] - g_lnStaticAnchor[0];
            boneOff[i][1] = g_lnCtx->heroBones[i][1] - g_lnStaticAnchor[1];
            boneOff[i][2] = g_lnCtx->heroBones[i][2] - g_lnStaticAnchor[2];
        } else {
            /* NULL ctx bones: the engine's un-posed form (all offsets 0 —
             * the anchor's own cell) */
            boneOff[i][0] = boneOff[i][1] = boneOff[i][2] = 0;
        }
    }

    for (int i = 0; i < 400; i++) {
        LnStatic *p = &g_lnStatic[i];
        if (p->active == 0) continue;
        if (p->boneIdx < 1 || p->boneIdx > 17) continue;
        p->pos[0] = boneOff[p->boneIdx][0];
        p->pos[1] = boneOff[p->boneIdx][1];
        p->pos[2] = boneOff[p->boneIdx][2];
        ln_static_draw_slot(p);
    }
}

/* ========================================================================== */
/* 12. THE GROUND-STATIC GRID — func_800DD7D0/DD868/DD8CC (map7_s03_3.c:      */
/* 4241-4297)                                                                   */
/* ========================================================================== */
/* func_800DD7D0 (:4241-4261, variant DD8CC :4278-4297) — the arm, VERBATIM:
 * the 64-unit grid snap around the anchor, field_44 = 1 / field_48 = 2
 * (the damage-branch arming — finale-dead), the bolt pool reset
 * (func_800DCFF8 for DD7D0 / func_800DD044 for DD8CC — the port's single
 * pool). The engine also stores PLAYER_CHARA().position into
 * playerPosition_30 — only the DBCA4 damage branch reads it (finale-dead,
 * not ported). */
static void ln_ground_arm(const int32_t pos[3], int variant) {
    int32_t gridX = (pos[0] / LN_Q12(64.0f)) * LN_Q12(64.0f);
    int32_t gridZ = (pos[2] / LN_Q12(64.0f)) * LN_Q12(64.0f);
    g_lnGrid.positionX = gridX;
    g_lnGrid.positionZ = gridZ;
    g_lnGrid.field_44 = 1;
    g_lnGrid.field_48 = 2;
    (void)variant;
    ln_bolt_pool_reset();
}

/* func_800DD868 (:4263-4275) — the per-frame overlay, VERBATIM: the
 * world-screen matrix at the grid cell (the port's bolts carry the cell in
 * their world construction) + func_800DC544 (the bolt pool walk: the
 * reveal + the draw + the timer decay + the flash timers). */
static void ln_ground_overlay(void) {
    ln_bolt_pool_walk();
}

/* ========================================================================== */
/* 13. THE EPILOGUE STATIC/DOLLY FAMILY — D_800F4820 + D_800ED8B0               */
/* (func_800E9874 :8233-8252, func_800E7380's tail :7196-7220, the            */
/* D5D48/D5E78/D917C/DA774/DA550 chain)                                        */
/* ========================================================================== */
/* func_800D5D48 (:60-99) — the interference arm, VERBATIM: the 6 timers'
 * spread counters (D_800EB008/D_800EB00C — Rng_Rand16()/21 + Q12(0.8) and
 * /41 + Q12(0.4)), a slot armed to 2 s when fewer than 2 are active. */
static int ln_interference_arm(void) {
    int32_t *ptr1 = NULL;
    int32_t var_s0 = 0;
    for (int i = 0; i < 6; i++) {
        int32_t *p = &g_lnInterference[i];
        if (*p <= 0) {
            ptr1 = p;
        } else if (g_lnInterA < *p) {
            var_s0 += 2;
            g_lnInterA = ln_rng16() / 21 + LN_Q12(0.8f);
        } else if (g_lnInterB < *p) {
            var_s0++;
            g_lnInterB = ln_rng16() / 41 + LN_Q12(0.4f);
        }
    }
    if (var_s0 < 2 && ptr1 != NULL) {
        *ptr1 = LN_Q12(2.0f);
        return 1;
    }
    return 0;
}

/* func_800D5E78 (:101-116) — the 6-slot decay tick, VERBATIM. */
static void ln_interference_tick(void) {
    for (int i = 0; i < 6; i++) {
        if (g_lnInterference[i] > 0) g_lnInterference[i] -= g_lnDt;
    }
}

/* func_800D905C (:1827-1854) — the 80-slot world-pool alloc, VERBATIM:
 * the alloc zeroes field_6 (the pending arm), field_C (the substate),
 * field_8 (the fall speed), field_40 (the grey decay), field_E and
 * field_0 (the node countdown) — field_10 (the timer) is NOT zeroed
 * (the engine's own stale-timer-on-reuse law, carried verbatim). */
static LnWorld *ln_world_alloc(void) {
    for (int i = 0; i < 80; i++) {
        LnWorld *w = &g_lnWorld[i];
        if (w->active != 0 || w->pending != 0) continue;
        w->pending = 1;               /* field_6 = 1 (the arm) */
        w->substate = 0;              /* field_C = 0 */
        w->fallSpd = 0;                /* field_8 = 0 */
        w->greyDecay = 0;             /* field_40 = 0 */
        w->countdown = 0;            /* field_0 = 0 */
        return w;
    }
    return NULL;
}

/* func_800DA08C (:2338-2367) — the ring-area computation, VERBATIM (the
 * engine's own 0x6486 constant — the decomp's "Unsure what 0x6486 is
 * meant to be" note kept). */
static int32_t ln_area(int32_t arg0, int32_t arg1, int32_t arg2) {
    int32_t scaledArg0, scaledArg1;
    switch (arg2) {
        case 0:
            if (arg1 < arg0) {
                int32_t t = arg0; arg0 = arg1; arg1 = t;
            }
            scaledArg0 = LN_Q12_MULT_PRECISE(LN_Q12_MULT_PRECISE(arg0, arg0), 0x6486);
            scaledArg1 = LN_Q12_MULT_PRECISE(LN_Q12_MULT_PRECISE(arg1, arg1), 0x6486);
            return scaledArg1 - scaledArg0;
        case 1:
            return LN_Q12_MULT_PRECISE(arg0, arg1);
        default:
            return 0;
    }
}

/* func_800DA178 (:2369-2392) — the count timer, VERBATIM. */
static int32_t ln_count_timer(int32_t arg0, int32_t arg1, int32_t arg2,
                              int32_t arg3, int32_t arg4) {
    if (arg2 < arg1) {
        int32_t t = arg1; arg1 = arg2; arg2 = t;
    }
    int32_t temp_t0 = arg2 - arg1;
    arg0 = LN_Q12_MULT_PRECISE(arg0, arg3);
    if (arg4 != 0 && temp_t0 != 0)
        arg0 = LN_Q12_MULT_PRECISE(arg0, temp_t0);
    else
        arg0 = LN_Q12_MULT_PRECISE(arg0, g_lnDt);
    return arg0;
}

/* func_800DA4EC (:2461-2475) — the ranged random, VERBATIM (the
 * range == 0 case — the D_800CC5C8 row's own field_14/field_18 pair —
 * is a DIVISION BY ZERO on the engine's R3000A: the MIPS spec leaves
 * HI/LO UNPREDICTABLE with no trap, so the shipped game runs on garbage;
 * the port's benign form returns min unchanged, documented). */
static int32_t ln_rand_range(int32_t min, int32_t max) {
    int32_t range;
    if (max < min) {
        range = min; min = max; max = range;
    }
    range = max - min;
    /* W211-C: the decomp draws UNCONDITIONALLY (map7_s03_3.c:2473 —
     * min += Rng_Rand16() / ((0x7FFF/range)+1). range==0 is a divide by
     * zero on the R3000A: LO = -1 for a non-negative numerator
     * (swanstation divide_constants, cpu_recompiler_code_generator.c:1455-1457); the
     * old port returned min WITHOUT the draw, shifting every later RNG
     * consumer (the D_800CC5C8 row's field_14/field_18 pair is the live
     * range-0 case). The draw must happen; the result is min-1. */
    if (range == 0) {
        (void)ln_rng16();
        return min - 1;               /* the R3000A div-0 LO law */
    }
    min += ln_rng16() / ((LN_SHRT_MAX / range) + 1);
    return min;
}

/* func_800DA420 (:2442-2454) — the spiral velocity, VERBATIM. */
static int32_t ln_spiral_vel(int32_t out[3]) {
    int32_t posX = LN_Q12_MULT_PRECISE(ln_sin(LN_Q12_ANGLE(15.0f)), LN_Q12(5.0f));
    int32_t posY = LN_Q12_MULT_PRECISE(ln_cos(LN_Q12_ANGLE(15.0f)), LN_Q12(5.0f));
    out[0] = posX;
    out[1] = posY;
    out[2] = 0;
    return LN_Q12_ANGLE(15.0f);
}

/* func_800DA4B4 (:2456-2459) — the engine's own dead-literal quirk,
 * VERBATIM: vx += (vx * vy) / vy == vx += vx. */
static void ln_quirk_add(int32_t arg0[3], const int32_t arg1[3]) {
    arg0[0] += (arg1[0] * arg0[1]) / arg1[1];
}

/* func_800DA1F4 case 0 (:2394-2440) — the spawn ring, VERBATIM: the
 * ring radius between arg2 and arg3 (the 8-step rand ladder), the initial
 * grey var_fp = (Q12(10) - temp_a0) / 320, the anchor-relative position. */
static int32_t ln_spawn_ring(const int32_t arg0[3], int32_t arg1[3],
                             int32_t arg2, int32_t arg3) {
    int32_t var_fp = 0x80;
    const int32_t *ptr = g_lnStaticAnchor;

    int32_t temp_s0 = (arg3 - arg2) >> 3;
    int32_t temp_a0 = ln_rng16() / ((LN_SHRT_MAX / temp_s0) + 1);
    temp_a0 = temp_a0 * 8;
    int32_t dist = arg2 + temp_a0;
    var_fp = (LN_Q12(10.0f) - temp_a0) / 320;

    int32_t randAngle = ln_rng16();
    int32_t sinAngle = LN_Q12_MULT_PRECISE(ln_sin(randAngle), dist);
    int32_t cosAngle = LN_Q12_MULT_PRECISE(ln_cos(randAngle), dist);

    arg1[0] = (sinAngle + arg0[0]) - ptr[0];
    arg1[1] = arg0[1] - ptr[1];
    arg1[2] = (cosAngle + arg0[2]) - ptr[2];
    return var_fp;
}

/* func_800DA550 (:2477-2524) — the dolly row spawn, VERBATIM for the
 * case the D_800CC5C8 row drives (field_28 = 0: the ELAST2 faller with
 * the spiral velocity, the D9DF8 update, the D8D90 rotating draw) + the
 * case-1 flicker form (the D_800CC63C-family rows: the node pick, the
 * D9C20 update, the D8954 draw). */
static void ln_dolly_spawn(const LnDollyRow *row) {
    LnWorld *w = ln_world_alloc();
    if (w == NULL) return;

    w->grey = ln_spawn_ring(row->pos, w->pos, row->field_C, row->field_10);
    w->sizeScale = ln_rand_range(row->field_1C, row->field_20);
    int32_t temp_s4 = ln_rand_range(row->field_14, row->field_18);

    switch (row->field_28) {
        case 0:
            w->fallSpd = row->field_2C;
            w->greyDecay = row->field_30;
            w->field_38 = ln_spiral_vel(w->vel);
            ln_quirk_add(w->pos, w->vel);
            w->isB = 1;                     /* ptr_0 = &D_800EC6EC */
            w->node = &g_lnNodesB[0];
            w->updateMode = 0;              /* field_44 = func_800D9DF8 */
            w->drawMode = 0;                /* field_48 = func_800D8D90 */
            w->pos[0] += LN_Q12_MULT_PRECISE(w->vel[0], temp_s4);
            w->pos[1] += LN_Q12_MULT_PRECISE(w->vel[1], temp_s4);
            break;

        case 1:
            w->sizeScale *= 2;              /* field_14 *= 2 */
            w->fallSpd = row->field_2C;
            w->greyDecay = row->field_30;
            {
                int32_t rand = ln_rng16() / LN_Q12_ONE;
                LnWalk pick = ln_walk_pick(rand);
                w->node = pick.node;
                w->isB = pick.isB;
            }
            w->updateMode = 1;              /* field_44 = func_800D9C20 */
            w->drawMode = 1;                /* field_48 = func_800D8954 */
            w->timer = temp_s4;             /* field_10 = temp_s4 */
            break;
    }
}

/* func_800DA774 (:2526-2563) — the dolly row consumption, VERBATIM: the
 * count from the area*timer law, the fractional Rng gate, the > 50
 * Rng_SetSeed(0), the field_28 == 99 terminator row (Rng_SetSeed(0) + the
 * pool clear — func_800DA04C). */
static void ln_dolly_row(const LnDollyRow *row, const char *table,
                         const char *cite) {
    if (row->field_28 == 99) {
        g_lnRngSeed = 0;                    /* Rng_SetSeed(0) */
        for (int i = 0; i < 80; i++) {     /* func_800DA04C */
            g_lnWorld[i].active = 0;
            g_lnWorld[i].pending = 0;
        }
        return;
    }

    int32_t var_s0 = ln_count_timer(
        ln_area(row->field_C, row->field_10, row->field_24),
        row->field_14, row->field_18, row->field_34, row->flags_38 & (1 << 1));

    int32_t count = var_s0 >> LN_Q12_SHIFT;    /* FP_FROM(x, 12) */
    var_s0 %= LN_Q12_ONE;
    int32_t temp_v0 = ln_rng16() % LN_Q12_ONE;
    if (var_s0 > temp_v0) count++;

    if (count > 50) g_lnRngSeed = 0;           /* Rng_SetSeed(0) */

    /* W148: the E2E evidence line — the row's own spawn verdict (the
     * engine's per-tick god-fx walk; count 0 ticks are the engine's own
     * RNG-rejected ticks). W233: the table/cite label — the E7380 tail's
     * D_800ED8B0 walk (:7209) vs the E62CC storm's D_800ED7E0 walk (:6996). */
    if (count > 0 && getenv("FOGPOC_CUTTRACE"))
        fprintf(stderr, "[cuttrace] the %s row walks: %d god-fx "
                "static patch spawn(s) (func_800DA774, map7_s03_3.c:"
                "%s)\n", table, count, cite);

    for (int i = 0; i < count; i++) ln_dolly_spawn(row);
}

/* the E7380 tail walk (:7196-7220), VERBATIM: the D_800ED8B0[step] row
 * chain (the do-while flags_38 & 1 chain), the flags_38 & 2 once-per-step
 * gate (D_800ED8AC), the D_800ED8AC update. W231: the FEED GATE — the
 * walk is func_800E7380's OWN fn tail, NOT the E9874 hook's: an arm
 * without the feed (the E62CC case-11 path, sh1_lightning_epilogue_arm)
 * must walk NO rows. */
static void ln_dolly_walk(void) {
    if (!g_lnEpilogueStatic || !g_lnDollyFeedOn) return;
    if (g_lnEpilogueStep < 0 || g_lnEpilogueStep >= 13) {
        g_lnDollyPrev = g_lnEpilogueStep;
        return;                          /* NULL rows: the engine's walk skips */
    }
    const LnDollyRow *ptr = g_lnDolly[g_lnEpilogueStep];
    if (ptr != NULL) {
        int32_t flags;
        do {
            if (!(ptr->flags_38 & 2) || g_lnEpilogueStep != g_lnDollyPrev) {
                ln_dolly_row(ptr, "D_800ED8B0", "7209");
            }
            flags = ptr->flags_38;
            ptr++;
        } while (flags & (1 << 0));
    }
    g_lnDollyPrev = g_lnEpilogueStep;
}

/* func_800D9114 (:1867-1876) — the always-on decay, VERBATIM: the vz fall
 * and the grey decay (MAX(0)). */
static void ln_world_decay(LnWorld *w) {
    w->pos[2] += LN_Q12_MULT_PRECISE(w->fallSpd, g_lnDt);
    if (g_lnDt != 0) {
        w->grey -= w->greyDecay;
        if (w->grey < 0) w->grey = 0;
    }
}

/* func_800D8D90's corner law (:1738-1825): the four rotated corners
 * (the field_38 spin through the engine's D8CD4 compose), each projected.
 * The engine's D8CD4 sets the sprite rotation to {0, viewY, -rotZ} (the
 * camera-facing billboard + the spin) — the port composes the corner
 * offsets as Rz(-rotZ) in the sprite's local plane, then rotates through
 * the view matrix's transpose (rt^T * spun = the screen-plane spin — the
 * same billboard net), then projects the four world corners. */
static void ln_world_draw_rot(LnWorld *w) {
    /* the node walk FIRST (the engine's D917C order: the update's
     * D88E8 returns the descriptor, THEN field_48 draws with it) — the
     * corners take the DESCRIPTOR's w/h (arg1->field_4/field_6), not a
     * hard-coded patch size */
    LnWalk walk = { w->node, w->countdown, w->isB };
    const LnTexDesc *desc = ln_node_walk(&walk, g_lnDt);
    w->node = walk.node; w->countdown = walk.countdown;

    int32_t c = ln_cos(w->field_38), s = ln_sin(w->field_38);
    /* the engine's corner SVECTORs are Q8 world (256 = 1 m): temp_t1 =
     * Q12_MULT_PRECISE(arg1->field_4, field_14) lands as a Q8 magnitude
     * (D8D90:1774-1788) — the port's world frame is Q12, so <<4. */
    const int32_t t1 = LN_Q8_TO_Q12(LN_Q12_MULT_PRECISE(desc->w, w->sizeScale));
    const int32_t a2 = LN_Q8_TO_Q12(LN_Q12_MULT_PRECISE(desc->h, w->sizeScale));
    int32_t world[3] = {
        g_lnStaticAnchor[0] + w->pos[0],
        g_lnStaticAnchor[1] + w->pos[1],
        g_lnStaticAnchor[2] + w->pos[2],
    };
    /* the 4 corners: (-t1,-a2), (t1,-a2), (-t1,a2), (t1,a2) spun by the
     * rotZ and billboarded through the view rotation transpose */
    static const int32_t loc[4][2] = { {-1, -1}, {1, -1}, {-1, 1}, {1, 1} };
    int32_t corners[4][2];
    for (int k = 0; k < 4; k++) {
        int32_t lx = loc[k][0] * t1, ly = loc[k][1] * a2;
        /* Rz(-field_38): [c s; -s c] on (lx, ly) — the spin */
        int32_t rx = LN_Q12_MULT(c, lx) + LN_Q12_MULT(s, ly);
        int32_t ry = -LN_Q12_MULT(s, lx) + LN_Q12_MULT(c, ly);
        /* the billboard: view-space offset -> world via rt^T */
        int32_t wx = world[0], wy = world[1], wz = world[2];
        if (g_lnCtx) {
            wx += LN_Q12_MULT(g_lnCtx->rt[0][0], rx) +
                  LN_Q12_MULT(g_lnCtx->rt[1][0], ry);
            wy += LN_Q12_MULT(g_lnCtx->rt[0][1], rx) +
                  LN_Q12_MULT(g_lnCtx->rt[1][1], ry);
            wz += LN_Q12_MULT(g_lnCtx->rt[0][2], rx) +
                  LN_Q12_MULT(g_lnCtx->rt[1][2], ry);
        } else {
            wx += rx; wy += ry;
        }
        int32_t sx, sy, sz;
        if (!ln_project((int32_t[]){wx, wy, wz}, &sx, &sy, &sz)) return;
        corners[k][0] = sx;
        corners[k][1] = sy;
    }
    int g = w->grey;
    ln_blit_sprite(corners[0][0], corners[0][1], corners[1][0], corners[1][1],
                   corners[2][0], corners[2][1], corners[3][0], corners[3][1],
                   desc, g, desc->tpage == 0x38 ? 1 : 0);
}

/* func_800D8954's corner law (:1613-1706 — DADE0's twin): the centered
 * sprite with the perspective extents and the grey = field_3C. */
static void ln_world_draw_flat(LnWorld *w) {
    int32_t world[3] = {
        g_lnStaticAnchor[0] + w->pos[0],
        g_lnStaticAnchor[1] + w->pos[1],
        g_lnStaticAnchor[2] + w->pos[2],
    };
    /* the node walk FIRST (the engine's D917C order — the update's
     * D88E8 return, D9C20 case 1/case 2 at map7_s03_3.c:2219/:2238,
     * precedes the draw; the draw's own projection gate (:1644-1648)
     * then skips only the PAINT — see ln_world_draw_rot's identical
     * note): a gated-off sprite still advances its texture cycle. */
    LnWalk walk = { w->node, w->countdown, w->isB };
    const LnTexDesc *desc = ln_node_walk(&walk, g_lnDt);
    w->node = walk.node; w->countdown = walk.countdown;

    int32_t sx, sy, sz;
    if (!ln_project(world, &sx, &sy, &sz)) return;

    int32_t temp_v0 = g_lnCtx ? g_lnCtx->viewH : 224;
    /* temp_s1 = RotTransPers's return = SZ3>>2 (func_800D8954:1666-1671,
     * DADE0's twin) — ln_project's *sz is the RAW SZ3, >>2 lands the Q6 */
    int32_t otz = sz >> 2;
    int32_t offsetX = ((desc->w * temp_v0) / 4) / otz;
    int32_t offsetY = ((desc->h * temp_v0) / 4) / otz;
    int32_t pullX = ((desc->uExt / 4) * temp_v0) / otz;
    int32_t pullY = ((desc->vExt / 4) * temp_v0) / otz;
    offsetX = LN_Q12_MULT_PRECISE(offsetX, w->sizeScale);
    offsetY = LN_Q12_MULT_PRECISE(offsetY, w->sizeScale);
    int32_t x0 = sx - LN_Q12_MULT_PRECISE(pullX, w->sizeScale);
    int32_t y0 = sy - LN_Q12_MULT_PRECISE(pullY, w->sizeScale);
    if (x0 < (-offsetX - 160) || x0 > 160 ||
        y0 < (-offsetY - 160) || y0 > 112) {
        return;
    }
    ln_blit_sprite(x0, y0, x0 + offsetX, y0, x0, y0 + offsetY,
                   x0 + offsetX, y0 + offsetY, desc, w->grey,
                   desc->tpage == 0x38 ? 1 : 0);
}

/* func_800D917C (:1878-1943) + the D9DF8/D9C20 sub-walkers — the 80-slot
 * pool walk, VERBATIM for the live laws: the case-0 faller (the velocity
 * fall, the vy > 5 m kill, the floor landing — the port models the flat
 * floor y=0 for the engine's Collision_SurfaceGet, documented), the
 * landed case-1 flicker (the D9C20 sub-walk: the grey *0.9 decay in case
 * 2, the 0.7 s timer resets, the node pick), the D9114 decay, the draws.
 * The 5-spark landing splash (func_800D997C x5, D9DF8:2298-2301) and the
 * noise-grid paint (func_800D7D08 behind the D_800F4838 gate) are the
 * documented open items — with the ticks' own sub-spawn family: the
 * faller's terminator riser (func_800D982C, gated at D9DF8:2307-2310 on
 * the D88E8 walk's D_800EC3EC return), the landed flicker's terminator
 * riser (func_800D9AA0, gated at D9C20:2220-2223 on the D_800EC34C
 * return) and the 1/32768 upward riser (func_800D9B90, D9C20:2225-2228 —
 * the tick's Rng_Rand16() consumption IS ported, the spawn it gates is
 * not). */
/* one slot's pass: the update sub-walk (D9DF8/D9C20), the D9114 decay
 * (loop 1 only — the engine's promotion loop has no D9114 call), the
 * timer tail, the draw. Shared by D917C's two loops. */
static void ln_world_one(LnWorld *w, int decay) {
    /* W167/F1: the update's return descriptor (D9DF8's ret) — NULL only
     * on the case-1 re-arm tick; D917C's draw gate (:1898) is
     * ptr1 != NULL && field_48 != NULL, never a field_4 re-check */
    int retNull = 0;
    if (w->updateMode == 0) {
        /* func_800D9DF8 (:2252-2323): case 0 the fall, case 1 the
         * post-landing re-arm (field_C = 0, timer 5 s, field_44 =
         * D9C20, the size doubling). */
        if (w->substate == 0) {
            w->pos[0] += LN_Q12_MULT_PRECISE(w->vel[0], g_lnDt);
            w->pos[1] += LN_Q12_MULT_PRECISE(w->vel[1], g_lnDt);
            w->pos[2] += LN_Q12_MULT_PRECISE(w->vel[2], g_lnDt);
            if (w->pos[1] > LN_Q12(5.0f)) {
                w->active = 0;
                w->pending = 0;
                /* W167/F1: no early return — the engine's kill tick
                 * still walks the node (D9DF8:2305) and D917C still
                 * draws the last sprite + runs the D9114 decay (the
                 * draw gate never re-checks field_4); the slot is
                 * skipped only from the NEXT tick */
            } else if (0 < w->pos[1]) {
                /* the floor landing (Collision_SurfaceGet -> the flat
                 * y=0 model): vy = floor, field_48 = NULL (the draw
                 * kill — D9C20's case 0 restores it next tick), the 5 s
                 * timer, substate 1 */
                w->pos[1] = 0;
                w->drawMode = -1;         /* field_48 = NULL */
                w->timer = LN_Q12(5.0f);
                w->substate++;            /* 0 -> 1 */
                /* the 5-spark splash (func_800D997C x5,
                 * :2298-2301) — the documented open item (its 5 RNG
                 * draws are part of the open item — see the header's
                 * stream caveat) */
            }
        } else {
            /* D9DF8 case 1 (:2313-2318) — the re-arm: ret stays NULL
             * (:2261) — no D88E8 walk this tick, so D917C's ptr1 ==
             * NULL gate skips BOTH the draw and the node walk (the
             * only ret == NULL tick) */
            w->substate = 0;
            w->timer = LN_Q12(5.0f);
            w->updateMode = 1;            /* field_44 = func_800D9C20 */
            w->sizeScale *= 2;            /* field_14 *= 2 */
            retNull = 1;
        }
    } else {
        /* func_800D9C20 (:2192-2250) */
        switch (w->substate) {
            case 0:
                {
                    int32_t rand = ln_rng16() / LN_Q12_ONE;
                    LnWalk pick = ln_walk_pick(rand);
                    w->node = pick.node;
                    w->isB = pick.isB;
                }
                w->drawMode = 1;          /* field_48 = func_800D8954 */
                if (ln_interference_arm()) {
                    /* Sfx_WithFlagsPlay(Sfx_Unk1692, ...) — the audio
                     * hook for the dms walk (the port's audio layer) */
                }
                w->substate++;
                /* fall through */
            case 1:
                /* W139: the engine consumes ONE Rng_Rand16() per landed
                 * flicker per tick here (func_800D9C20 case 1,
                 * map7_s03_3.c:2225-2228 `if (Rng_Rand16() == 0)
                 * func_800D9B90(arg0);`) — the global stream's own law,
                 * consumed regardless of the 1/32768 draw. The old port
                 * consumed none, desynchronizing the module's one global
                 * RNG stream (which this file reproduces 1:1) from the
                 * engine's on the first landed-flicker tick — every
                 * later family draw (strike gates, spawn rings, node
                 * picks, flash spreads) walked a different stream. The
                 * D9B90 riser sub-spawn itself (p = 1/32768/tick) and
                 * the terminator-gated D9AA0 riser (:2220-2223, the
                 * D88E8 walk's D_800EC34C return) remain the documented
                 * open items below. */
                (void)ln_rng16();
                if (w->timer < 0) {
                    w->timer = LN_Q12(0.7f);
                    w->substate++;
                }
                break;
            case 2:
                w->grey = LN_Q12_MULT_PRECISE(w->grey, LN_Q12(0.9f));
                if (w->timer < 0) {
                    w->active = 0;
                    w->pending = 0;
                }
                break;
        }
    }

    w->timer -= g_lnDt;             /* the update's own tail (D9C20:2248) */

    /* W167/F1: D917C:1898's gate carried verbatim — ptr1 != NULL (the
     * re-arm's ret) && field_48 != NULL (drawMode); the engine never
     * re-checks field_4, so the kill ticks (D9DF8 case 0's vy > 5,
     * D9C20 case 2's timer kill) still draw + walk their last sprite */
    if (!retNull) {
        if (w->drawMode == 0)      ln_world_draw_rot(w);
        else if (w->drawMode == 1) ln_world_draw_flat(w);
        else {
            /* drawMode == -1 (the landed hold, field_48 = NULL): the engine's
             * UPDATE still walks the node chain each tick (D9DF8's D88E8 at
             * :2305-2310) — the sprite stays invisible but its texture cycle
             * keeps moving; the port runs the same walk so the re-shown
             * sprite's cycle position matches the engine's. */
            LnWalk hold = { w->node, w->countdown, w->isB };
            (void)ln_node_walk(&hold, g_lnDt);
            w->node = hold.node; w->countdown = hold.countdown;
        }
    }
    /* W167/order: D9114 runs AFTER the draw (D917C:1910 follows the
     * :1898-1901 draw call) and unconditionally per loop-1 slot — the
     * re-arm tick (ret == NULL, no draw) still decays. The old position
     * (before the draw) painted every sprite one greyDecay step darker
     * than the engine. */
    if (decay) ln_world_decay(w);   /* func_800D9114 — loop 1 only */
}

/* func_800D917C (:1878-1943) — the 80-slot pool walk, VERBATIM shape:
 * the FIRST loop walks the active slots (the update sub-walk + the D9114
 * decay + the draw), the SECOND (:1921-1941) promotes the pending slots
 * (field_6 != 0 -> field_4 = 1, field_6 = 0) running one update+draw on
 * the promotion tick. */
static void ln_world_walk(void) {
    for (int i = 0; i < 80; i++) {
        if (g_lnWorld[i].active == 0) continue;
        ln_world_one(&g_lnWorld[i], 1);
    }
    for (int i = 0; i < 80; i++) {
        LnWorld *w = &g_lnWorld[i];
        if (w->pending == 0) continue;
        w->active = 1;                    /* field_4 = 1, field_6 = 0 */
        w->pending = 0;
        ln_world_one(w, 0);               /* no D9114 decay on the promo */
    }
}

/* ========================================================================== */
/* 15. THE GOD-BIRTH STORM — func_800E62CC's OWN D_800F4820 TAIL (W227/W233)  */
/* ========================================================================== */
/* THE OWNER'S #1 NAMED ISSUE this closes: "the majority of the end of the     */
/* cutscene doesn't play (where god is supposed to be born and lightning       */
/* effects)" — the E62CC (LAST4) storm: the D_800ED7E0[step] row walk (row7's  */
/* per-tick faller spray over the whole storm + the one-shot reset/burst rows  */
/* at steps 34/39/41), the D7D74 weather-machine seeder + its 200-speck        */
/* D71B0 spawn law, the D7D08 CA noise grid (the full-screen static) and the   */
/* D_800F4830 screen bolts (the D82AC radial burst + the D8454 32-spoke ray    */
/* star) — the whole tail map7_s03_3.c:6935-7006 plus the func_800E9874        */
/* draw-phase families it drives (:8233-8252). EVERY function below is         */
/* VERBATIM from the decomp (the cite on each body); every table is            */
/* byte-extracted from VIN/MAP7_S03.BIN at the W120-A1 overlay law offset      */
/* (VA - 0x800C9578) and byte-verified by tools/tests/lightning_table_check.py.*/
/*                                                                            */
/* THE W227 EXTRACTION CORRECTIONS carried here (both noted in the PR):        */
/*  - THE BOLT GATE is func_800D822C's RETURN — the SCALE                       */
/*    (ReadGeomScreen()*200)/(otz+1), :1389-1406 — vs 100 (func_800D87D4        */
/*    :1540), NOT the raw otz; the same scale is the burst/ray size arg         */
/*    (D82AC arg3 / D8454 arg s: px radii, Q12M(scale, 5000) etc.).            */
/*  - the storm rows' density field_34 is 40 = Q12(0.01f) exactly (the W227    */
/*    note's "41" is a misread; the BIN word is 40).                           */
/*  - D_800EC018 is VECTOR[3] — the 16-BYTE stride (the 4th word of each is    */
/*    the pad 0); the anchors are ABSOLUTE world Q12 (func_800D7BF4 applies    */
/*    GsWSMATRIX directly, :1199-1222 — no origin add). At (10, ~0, -4.4) m    */
/*    etc. they sit ~130 m from the ritual-room camera cluster; the gate       */
/*    passes there (scale ~5) but the projection lands off-frame, so the       */
/*    bolts paint nothing visible — the ENGINE's own behavior at this data     */
/*    (the visible storm is the noise grid + the row spray).                   */
/* The noise grid is the SHARED D_800F4820 family: func_800E9874 runs          */
/* func_800D7D08 for the E7380 arm too (:8239-8243), but the seeder that       */
/* fills it is E62CC-only — the LAST5 grid stays empty (all cells 0 -> every   */
/* quad skips on the LUT[0] sentinel), the engine's own law.                   */

/* ---- 15.1 THE EXTRACTED STORM TABLES (BIN offsets = VA - 0x800C9578) ---- */

/* THE STORM ROW BLOCK — D_800CC320[8] (BIN 0x2DA8, 8 x 60 bytes): the row    */
/* set the D_800ED7E0 walk consumes. VERBATIM words (the decomp's own const   */
/* dump map7_s03_3.c:6590-6599 matches byte-for-byte); field_34 = 40 =        */
/* Q12(0.01f). flags_38: bit0 = the chain CONTINUE (walk ptr++), bit1 = the   */
/* first-frame-only gate (vs the D_800EDA0C prev latch). field_28 = 99 = the  */
/* DA774 terminator/reset row (Rng_SetSeed(0) + the 80-slot pool clear).      */
static const LnDollyRow g_lnStormRow[8] = {
    /* row 0 — the type-99 reset (flags 2: first-frame, chain end) -> step 41 */
    { { 0, 0, 0 }, 0, 0, 0, 0, 0, 0, 0, 99, 0, 0, 0, 2 },
    /* row 1 — the type-99 reset (flags 3: first-frame, CONTINUES to row 2) -> step 39 */
    { { 0, 0, 0 }, 0, 0, 0, 0, 0, 0, 0, 99, 0, 0, 0, 3 },
    /* row 2 — the (134.7, 0, -104.6) burst: ring 2..6 m, sizes 0..4, type 1 */
    { { 551731, 0, -428441 }, 8192, 24576, 0, 16384, 2048, 4096, 0, 1, 0, 0, 40, 2 },
    /* row 3 — the (144.7, -10, -104.6) per-tick rate row -> steps 35-37 */
    { { 592691, -40960, -428441 }, 8192, 40960, 0, 0, 2048, 4096, 0, 0, 0, 0, 40, 0 },
    /* row 4 — the type-99 reset (flags 3: first-frame, CONTINUES to row 5) -> step 34 */
    { { 0, 0, 0 }, 0, 0, 0, 0, 0, 0, 0, 99, 0, 0, 0, 3 },
    /* row 5 — the (144.7, -10, -104.6) burst (flags 3: first-frame, CONTINUES to row 6) */
    { { 592691, -40960, -428441 }, 8192, 40960, 0, 8192, 2048, 4096, 0, 0, 0, 0, 40, 3 },
    /* row 6 — the (144.7, 0, -104.6) burst (flags 2: first-frame, chain end) */
    { { 592691, 0, -428441 }, 8192, 24576, 0, 16384, 2048, 4096, 0, 1, 0, 0, 40, 2 },
    /* row 7 — the (139.7, -10, -99.6) per-tick faller spray -> steps 12-33 */
    { { 572211, -40960, -407961 }, 8192, 40960, 0, 0, 2048, 4096, 0, 0, 0, 0, 40, 0 },
};

/* THE ROW-POINTER TABLE — D_800ED7E0[43] (BIN 0x24268; 0x24268 + 43*4 =
 * 0x24314 = D_800ED88C, sym.map). Non-NULL entries VERBATIM: [12..33] =
 * 0x800CC4C4 (row 7), [34] = 0x800CC410 (row 4), [35..37] = 0x800CC3D4
 * (row 3), [39] = 0x800CC35C (row 1), [41] = 0x800CC320 (row 0); every
 * other slot NULL. 43 entries cover the machine's whole step range (the
 * default clause exits past 41; [42] is the last read). */
static const LnDollyRow *const g_lnStormPtr[43] = {
    NULL, NULL, NULL, NULL, NULL, NULL,         /* [0..5]   */
    NULL, NULL, NULL, NULL, NULL, NULL,         /* [6..11]  */
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7], &g_lnStormRow[7], &g_lnStormRow[7],
    &g_lnStormRow[7],                           /* [12..33] — row 7, the per-tick spray */
    &g_lnStormRow[4],                           /* [34] — the reset + row5/6 burst */
    &g_lnStormRow[3], &g_lnStormRow[3], &g_lnStormRow[3],   /* [35..37] */
    NULL,                                       /* [38] */
    &g_lnStormRow[1],                           /* [39] — the reset + row 2 burst */
    NULL,                                       /* [40] */
    &g_lnStormRow[0],                           /* [41] — the final reset */
    NULL,                                       /* [42] */
};

/* THE SPECK SPHERE RADIUS — D_800EB810 (BIN 0x22298) = 4096 = Q12(1.0 m). */
#define LN_SPECK_RADIUS 4096

/* THE CA CELL -> POLY_G4 WORD LUT — D_800EB814[256] (BIN 0x2229C..0x2269C).
 * VERBATIM words: [0] = 0x3A000000 (the draw's skip sentinel == func_800D77E4's
 * running `col`), [255] = 0x3A00BBFF (r=255, g=187, b=0 — the bright static
 * is amber, fading to black through the ramp). */
static const uint32_t g_lnCaLut[256] = {
    0x3A000000, 0x3A000001, 0x3A000002, 0x3A000104, 0x3A000105, 0x3A000107,
    0x3A000208, 0x3A00020A, 0x3A00030B, 0x3A00030D, 0x3A01030E, 0x3A010410,
    0x3A010411, 0x3A010513, 0x3A010514, 0x3A010516, 0x3A010617, 0x3A010619,
    0x3A01071A, 0x3A01071C, 0x3A02071D, 0x3A02081F, 0x3A020820, 0x3A020922,
    0x3A020923, 0x3A020924, 0x3A020A26, 0x3A020A27, 0x3A020B29, 0x3A030B2A,
    0x3A030B2C, 0x3A030C2D, 0x3A030C2F, 0x3A030D30, 0x3A030D32, 0x3A030D33,
    0x3A030E35, 0x3A030E36, 0x3A030F38, 0x3A040F39, 0x3A040F3B, 0x3A04103C,
    0x3A04103E, 0x3A04113F, 0x3A041141, 0x3A041142, 0x3A041244, 0x3A041245,
    0x3A051347, 0x3A051447, 0x3A051548, 0x3A051648, 0x3A051749, 0x3A051849,
    0x3A05194A, 0x3A051A4A, 0x3A051B4B, 0x3A051C4B, 0x3A051E4C, 0x3A051F4C,
    0x3A05204D, 0x3A05214E, 0x3A05224E, 0x3A05234F, 0x3A04244F, 0x3A042550,
    0x3A042650, 0x3A042751, 0x3A042951, 0x3A042A52, 0x3A042B52, 0x3A042C53,
    0x3A042D54, 0x3A042E54, 0x3A042F55, 0x3A043055, 0x3A043156, 0x3A043356,
    0x3A043457, 0x3A043557, 0x3A033658, 0x3A033758, 0x3A033859, 0x3A033959,
    0x3A033A5A, 0x3A033B5B, 0x3A033C5B, 0x3A033E5C, 0x3A033F5C, 0x3A03405D,
    0x3A03415D, 0x3A03425E, 0x3A03435E, 0x3A03445F, 0x3A03455F, 0x3A034660,
    0x3A024861, 0x3A024861, 0x3A024962, 0x3A024A63, 0x3A024A64, 0x3A024B65,
    0x3A024C66, 0x3A024D67, 0x3A024D68, 0x3A024E69, 0x3A024F6A, 0x3A024F6B,
    0x3A02506C, 0x3A02516D, 0x3A02526E, 0x3A02526F, 0x3A025370, 0x3A025471,
    0x3A025572, 0x3A025573, 0x3A025674, 0x3A025775, 0x3A025776, 0x3A025877,
    0x3A025978, 0x3A025A79, 0x3A025A7A, 0x3A025B7B, 0x3A025C7C, 0x3A025C7D,
    0x3A025D7E, 0x3A025E7F, 0x3A025F80, 0x3A025F81, 0x3A026082, 0x3A026183,
    0x3A026284, 0x3A026285, 0x3A026386, 0x3A026487, 0x3A026488, 0x3A026589,
    0x3A02668A, 0x3A02678B, 0x3A02678C, 0x3A02688D, 0x3A02698E, 0x3A02698F,
    0x3A026A90, 0x3A026B91, 0x3A026C92, 0x3A026C93, 0x3A026D94, 0x3A026E95,
    0x3A026F96, 0x3A026F97, 0x3A027098, 0x3A027199, 0x3A02719A, 0x3A02729B,
    0x3A02739C, 0x3A02749D, 0x3A02749E, 0x3A02759F, 0x3A0276A0, 0x3A0277A1,
    0x3A0277A2, 0x3A0278A3, 0x3A0279A4, 0x3A0279A5, 0x3A027AA6, 0x3A027BA7,
    0x3A027CA8, 0x3A027CA9, 0x3A027DAA, 0x3A027EAB, 0x3A027EAC, 0x3A027FAD,
    0x3A0280AE, 0x3A0281AF, 0x3A0181B0, 0x3A0182B1, 0x3A0183B2, 0x3A0184B3,
    0x3A0184B4, 0x3A0185B5, 0x3A0186B6, 0x3A0186B7, 0x3A0187B8, 0x3A0188B9,
    0x3A0189BA, 0x3A0189BB, 0x3A018ABC, 0x3A018BBD, 0x3A018BBE, 0x3A018CBF,
    0x3A018DC0, 0x3A018EC1, 0x3A018EC2, 0x3A018FC3, 0x3A0190C4, 0x3A0191C5,
    0x3A0191C6, 0x3A0192C7, 0x3A0193C8, 0x3A0193C9, 0x3A0194CA, 0x3A0195CB,
    0x3A0196CC, 0x3A0196CD, 0x3A0197CE, 0x3A0198CF, 0x3A0199D0, 0x3A0199D1,
    0x3A019AD2, 0x3A019BD3, 0x3A019BD4, 0x3A019CD5, 0x3A019DD6, 0x3A019ED7,
    0x3A019ED8, 0x3A019FD9, 0x3A01A0DA, 0x3A01A0DB, 0x3A01A1DC, 0x3A01A2DD,
    0x3A01A3DE, 0x3A01A3DF, 0x3A01A4E0, 0x3A01A5E1, 0x3A01A6E2, 0x3A01A6E3,
    0x3A01A7E4, 0x3A01A8E5, 0x3A01A8E6, 0x3A01A9E7, 0x3A01AAE8, 0x3A01ABE9,
    0x3A01ABEA, 0x3A01ACEB, 0x3A01ADEC, 0x3A01ADED, 0x3A01AEEE, 0x3A01AFEF,
    0x3A01B0F0, 0x3A01B0F1, 0x3A01B1F2, 0x3A01B2F3, 0x3A01B3F4, 0x3A01B3F5,
    0x3A01B4F6, 0x3A01B5F7, 0x3A01B5F8, 0x3A01B6F9, 0x3A01B7FA, 0x3A01B8FB,
    0x3A01B8FC, 0x3A01B9FD, 0x3A01BAFE, 0x3A00BBFF,
};

/* THE RAY SEGMENT LUT — D_800EBC18[256] (BIN 0x226A0..0x22AA0, abuts the
 * anchors). VERBATIM: [255] = 0x3AD1EDFF (r=255, g=237, b=209 — the warm
 * white ray core). D_800EBC14 (BIN 0x2269C) = 0 = the spin's .data image. */
static const uint32_t g_lnRayLut[256] = {
    0x3A000000, 0x3A010000, 0x3A020001, 0x3A030001, 0x3A040102, 0x3A050102,
    0x3A060103, 0x3A070103, 0x3A080204, 0x3A090204, 0x3A0A0205, 0x3A0B0205,
    0x3A0C0306, 0x3A0D0307, 0x3A0E0307, 0x3A0F0408, 0x3A100408, 0x3A110409,
    0x3A120409, 0x3A13050A, 0x3A14050A, 0x3A15050B, 0x3A16050B, 0x3A17060C,
    0x3A18060C, 0x3A19060D, 0x3A1A070E, 0x3A1B070E, 0x3A1C070F, 0x3A1D070F,
    0x3A1E0810, 0x3A1F0810, 0x3A200811, 0x3A210811, 0x3A220912, 0x3A230912,
    0x3A240913, 0x3A250913, 0x3A260A14, 0x3A270A15, 0x3A280A15, 0x3A290B16,
    0x3A2A0B16, 0x3A2B0B17, 0x3A2C0B17, 0x3A2D0C18, 0x3A2E0C18, 0x3A2F0C19,
    0x3A300C19, 0x3A310D1A, 0x3A320D1A, 0x3A330D1B, 0x3A340E1C, 0x3A350E1C,
    0x3A360E1D, 0x3A370E1D, 0x3A380F1E, 0x3A390F1E, 0x3A3A0F1F, 0x3A3B0F1F,
    0x3A3C1020, 0x3A3D1020, 0x3A3E1021, 0x3A401122, 0x3A401122, 0x3A411223,
    0x3A411324, 0x3A421425, 0x3A431526, 0x3A431627, 0x3A441728, 0x3A441829,
    0x3A45192A, 0x3A461A2B, 0x3A461B2C, 0x3A471C2D, 0x3A471D2D, 0x3A481E2E,
    0x3A491F2F, 0x3A492030, 0x3A4A2131, 0x3A4A2232, 0x3A4B2333, 0x3A4C2434,
    0x3A4C2535, 0x3A4D2636, 0x3A4D2737, 0x3A4E2838, 0x3A4F2838, 0x3A4F2939,
    0x3A502A3A, 0x3A502B3B, 0x3A512C3C, 0x3A522D3D, 0x3A522E3E, 0x3A532F3F,
    0x3A533040, 0x3A543141, 0x3A553242, 0x3A553343, 0x3A563443, 0x3A563544,
    0x3A573645, 0x3A583746, 0x3A583847, 0x3A593948, 0x3A593A49, 0x3A5A3B4A,
    0x3A5B3C4B, 0x3A5B3D4C, 0x3A5C3E4D, 0x3A5D3F4E, 0x3A5D3F4E, 0x3A5E404F,
    0x3A5E4150, 0x3A5F4251, 0x3A604352, 0x3A604453, 0x3A614554, 0x3A614655,
    0x3A624756, 0x3A634857, 0x3A634958, 0x3A644A59, 0x3A644B59, 0x3A654C5A,
    0x3A664D5B, 0x3A664E5C, 0x3A674F5D, 0x3A67505E, 0x3A68515F, 0x3A695260,
    0x3A695361, 0x3A6A5462, 0x3A6A5563, 0x3A6B5664, 0x3A6C5664, 0x3A6C5765,
    0x3A6D5866, 0x3A6D5967, 0x3A6E5A68, 0x3A6F5B69, 0x3A6F5C6A, 0x3A705D6B,
    0x3A705E6C, 0x3A715F6D, 0x3A72606E, 0x3A72616F, 0x3A73626F, 0x3A736370,
    0x3A746471, 0x3A756572, 0x3A756673, 0x3A766774, 0x3A766875, 0x3A776976,
    0x3A786A77, 0x3A786B78, 0x3A796C79, 0x3A7A6D7A, 0x3A7A6E7B, 0x3A7B6F7C,
    0x3A7C717E, 0x3A7D727F, 0x3A7E7380, 0x3A7F7582, 0x3A807683, 0x3A817785,
    0x3A827986, 0x3A837A87, 0x3A837B89, 0x3A847D8A, 0x3A857E8C, 0x3A867F8D,
    0x3A87818E, 0x3A888290, 0x3A898391, 0x3A8A8592, 0x3A8B8694, 0x3A8C8795,
    0x3A8D8997, 0x3A8D8A98, 0x3A8E8B99, 0x3A8F8D9B, 0x3A908E9C, 0x3A918F9E,
    0x3A92919F, 0x3A9392A0, 0x3A9493A2, 0x3A9595A3, 0x3A9696A4, 0x3A9797A6,
    0x3A9799A7, 0x3A989AA9, 0x3A999BAA, 0x3A9A9DAB, 0x3A9B9EAD, 0x3A9C9FAE,
    0x3A9DA1B0, 0x3A9EA2B1, 0x3A9FA3B2, 0x3AA0A5B4, 0x3AA0A6B5, 0x3AA1A7B6,
    0x3AA2A9B8, 0x3AA3AAB9, 0x3AA4ABBB, 0x3AA5ADBC, 0x3AA6AEBD, 0x3AA7AFBF,
    0x3AA8B1C0, 0x3AA9B2C2, 0x3AAAB3C3, 0x3AAAB5C4, 0x3AABB6C6, 0x3AACB7C7,
    0x3AADB9C8, 0x3AAEBACA, 0x3AAFBBCB, 0x3AB0BDCD, 0x3AB1BECE, 0x3AB2BFCF,
    0x3AB3C1D1, 0x3AB4C2D2, 0x3AB4C3D4, 0x3AB5C5D5, 0x3AB6C6D6, 0x3AB7C7D8,
    0x3AB8C9D9, 0x3AB9CADA, 0x3ABACBDC, 0x3ABBCDDD, 0x3ABCCEDF, 0x3ABDCFE0,
    0x3ABDD1E1, 0x3ABED2E3, 0x3ABFD3E4, 0x3AC0D5E6, 0x3AC1D6E7, 0x3AC2D7E8,
    0x3AC3D9EA, 0x3AC4DAEB, 0x3AC5DBEC, 0x3AC6DDEE, 0x3AC7DEEF, 0x3AC7DFF1,
    0x3AC8E1F2, 0x3AC9E2F3, 0x3ACAE3F5, 0x3ACBE5F6, 0x3ACCE6F8, 0x3ACDE7F9,
    0x3ACEE9FA, 0x3ACFEAFC, 0x3AD0EBFD, 0x3AD1EDFF,
};

/* THE BOLT ANCHORS — D_800EC018[3] (BIN 0x22AA0): VECTOR[3], the 16-byte
 * stride (the 4th word of each = the pad 0, not part of the position).
 * Static .data, never written. VERBATIM Q12. */
static const int32_t g_lnBoltAnchor[3][3] = {
    { 40960,   -256, -17920 },   /* (10,    -0.0625, -4.375)  m */
    { 35840,   -256, -14080 },   /* (8.75,  -0.0625, -3.4375) m */
    { 25600,   -307, -25600 },   /* (6.25,  -0.0749, -6.25)   m */
};

/* ---- 15.2 THE NOISE-GRID STATE (FS_BUFFER_25 — s_func_800D71B0) ---------- */

typedef struct {   /* s_func_800D71B0_498 (map7_s03.h:216-226) — the live fields */
    int32_t pos[3];    /* field_0 — the spawn point, CENTER-RELATIVE Q12 */
    int32_t vel[3];    /* field_10 — Q12 m/s */
    int32_t alive;     /* field_20 */
    int32_t bright;    /* field_28 — 0xFFF at the spawn */
    int32_t life;      /* field_30 — Q12(1.0) at the spawn */
    int32_t delay;     /* field_34 — 0 at the spawn; live when < 0 */
} LnSpeck;

/* The engine's zero rings field_34[41] / field_45E[41] (the 41-byte rows the
 * CA decay's tab[j-41] / tab[j+41] edge reads hit, map7_s03.h:233-241) are
 * modeled as the i==0 / i==24 zero guards in ln_ca_decay: func_800D7B78
 * zeroes them and nothing ever writes them again (the decay loop covers
 * rows 0..24 only) — the same net law. */
static struct {
    int32_t centerQ8[3];       /* field_4 — the D7E50 center (Q12_TO_Q8) */
    int32_t rotY;              /* field_494 — 0 (D7E50's write; never re-armed) */
    int32_t depthOt;           /* field_490 — func_800D7CB4()+0x140 (the OT parity — no OT in the port) */
    uint8_t cells[41 * 25];    /* field_5D — the CA grid */
    LnSpeck speck[200];        /* field_498[200] */
} g_lnNoise;

/* ---- 15.3 THE STORM GATES (the .bss/.data law) --------------------------- */
/* D_800F4820 itself is the module's g_lnEpilogueStatic (the shared family
 * gate, section 13); the storm state below is the E62CC tail's own half,
 * fed per tick by sh1_lightning_storm (the sh1_dms.c walk feed). */
static int32_t g_lnStormOn;      /* the tail gate (the fed on) */
static int32_t g_lnStormStep;    /* g_SysWork.sysStateSteps[0] (the fed step) */
static int32_t g_lnStormTimer;   /* g_Cutscene_Timer, Q12 playback frames (fed) */
static int32_t g_lnStormPrev;    /* D_800EDA0C — the first-frame latch (.bss 0) */
static int32_t g_lnStormWeather; /* D_800F4824 — the weather machine state */
static int32_t g_lnBoltMode;     /* D_800F4830 — 0 off / 1 anchor 0 / 2 anchor 1 */
static int32_t g_lnBoltSpin;     /* D_800EBC14 — .data 0; += 4 per D82AC call */
static int32_t g_lnThunderVol;   /* D_800F2430 — .bss 0; D7B78 -> 0xFF, the tail -> 32 */
static int32_t g_lnNoisePause;   /* D_800F2434 — .bss 0; the writers D7CEC/D7CF8
                                  * (:1235-1243) never run on the E62CC path */

/* ---- 15.4 THE NOISE-GRID LAWS (D7B78/D71B0/D7D74/D74F4/D75D0/D7AD0/       */
/* D77E4/D7D08/D7E50) -------------------------------------------------------- */

/* func_800D7B78 (:1177-1197) — the clear, VERBATIM: the cells (+ the zero
 * rings) zeroed, all 200 specks dead, the thunder vol 0xFF (D71A4). */
static void ln_noise_clear(void) {
    memset(g_lnNoise.cells, 0, sizeof(g_lnNoise.cells));
    for (int i = 0; i < 200; i++) g_lnNoise.speck[i].alive = 0;
    g_lnThunderVol = 0xFF;               /* func_800D71A4(0xFF) (:839) */
}

/* func_800D7E50 (:1288-1302) — the grid init, VERBATIM law: the 0xA7 whole-
 * struct memset + func_800D7B78 (the net zeros — the 0xA7 garbage is never
 * read: D7B78 kills the specks, D7D08 refreshes field_490 before any
 * draw), field_494 = 0, the center = Q12_TO_Q8(pos). */
static void ln_noise_init(const int32_t *posQ12) {
    ln_noise_clear();
    g_lnNoise.rotY = 0;
    g_lnNoise.centerQ8[0] = LN_Q12_TO_Q8(posQ12[0]);
    g_lnNoise.centerQ8[1] = LN_Q12_TO_Q8(posQ12[1]);
    g_lnNoise.centerQ8[2] = LN_Q12_TO_Q8(posQ12[2]);
}

/* func_800D71B0 (:842-910) — THE SPECK SPAWNER, VERBATIM: the free-slot scan
 * capped at arg1, the sphere point (cosA*sin(r2), sinA, cosA*cos(r2)) *
 * D_800EB810, bright 0xFFF, vel = (pos-seed)*4 + sphere2*Q12(0.6), delay 0,
 * life Q12(1.0), alive — SIX Rng_Rand16 draws per speck (draws 5/6 dead but
 * consumed; the delay write sits BETWEEN them — the stream law). */
static void ln_specks_add(const int32_t pos[3], int max) {
    LnSpeck *ptr = g_lnNoise.speck;
    int j = 0;
    for (int i = 0; i < 200; i++, ptr++) {
        int32_t sinAngle, cosAngle, temp_v0_4, temp_v0_6, randAngle;
        if (ptr->alive != 0) continue;
        if (j >= max) break;
        j++;

        randAngle = ln_rng16();
        sinAngle = ln_sin(randAngle);
        cosAngle = ln_cos(randAngle);
        randAngle = ln_rng16();
        temp_v0_4 = LN_Q12_MULT_PRECISE(cosAngle, ln_sin(randAngle));
        temp_v0_6 = LN_Q12_MULT_PRECISE(cosAngle, ln_cos(randAngle));

        ptr->pos[0] = pos[0] + LN_Q12_MULT_PRECISE(temp_v0_4, LN_SPECK_RADIUS);
        ptr->pos[1] = pos[1] + LN_Q12_MULT_PRECISE(sinAngle, LN_SPECK_RADIUS);
        ptr->pos[2] = pos[2] + LN_Q12_MULT_PRECISE(temp_v0_6, LN_SPECK_RADIUS);
        ptr->bright = 0xFFF;

        randAngle = ln_rng16();
        sinAngle = ln_sin(randAngle);
        cosAngle = ln_cos(randAngle);
        randAngle = ln_rng16();
        temp_v0_4 = LN_Q12_MULT_PRECISE(ln_sin(randAngle), cosAngle);
        temp_v0_6 = LN_Q12_MULT_PRECISE(ln_cos(randAngle), cosAngle);

        ptr->vel[0] = ((ptr->pos[0] - pos[0]) * 4) +
                      LN_Q12_MULT_PRECISE(temp_v0_4, LN_Q12(0.6f));
        ptr->vel[1] = ((ptr->pos[1] - pos[1]) * 4) +
                      LN_Q12_MULT_PRECISE(sinAngle, LN_Q12(0.6f));
        ptr->vel[2] = ((ptr->pos[2] - pos[2]) * 4) +
                      LN_Q12_MULT_PRECISE(temp_v0_6, LN_Q12(0.6f));

        (void)ln_rng16();               /* the 5th draw — dead, consumed */
        ptr->delay = 0;
        (void)ln_rng16();               /* the 6th draw — dead, consumed */
        ptr->life = LN_Q12(1.0f);
        ptr->alive = 1;
    }
}

/* func_800D7D74 (:1260-1286) — THE SEEDER, VERBATIM: the D_800F2434 pause
 * gate, the sky point (rand-0x3FFF, (rand>>2)+0x4801, rand*2-0x7FFF) Q12
 * CENTER-RELATIVE, the func_800D5D48 interference arm (ln_interference_arm
 * — the module's own verbatim port, section 13; its RNG draws are the
 * law), the Sfx_Unk1694 play at vol D_800F2430 (the AUDIO-LAYER ambient —
 * the port's audio table carries the 1694-flutter; the module stores the
 * vol + consumes the arm's draws), then up to 30 specks. */
static void ln_speck_seed(void) {
    int32_t pos[3];
    if (g_lnNoisePause != 0) return;
    pos[0] = ln_rng16() - 0x3FFF;
    pos[1] = (ln_rng16() >> 2) + 0x4801;
    pos[2] = ln_rng16() * 2 - 0x7FFF;
    if (ln_interference_arm()) {
        /* Sfx_WithFlagsPlay(Sfx_Unk1694, pos + center*0x10, vol) — the
         * audio layer's; the CUTTRACE line is the module's evidence surface */
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] the storm seeder fires: the thunder "
                    "ambient Sfx_Unk1694 vol %d (func_800D7D74, "
                    "map7_s03_3.c:1281)\n", g_lnThunderVol);
    }
    ln_specks_add(pos, 0x1E);
}

/* func_800D74F4 (:912-942) — THE STAMP, VERBATIM: col = (x+164), row =
 * (y+100), the +-4-then-/8 rounding, the bounds 0<col<41 / 0<row<25, the
 * cell = min(val>>4, 0xFF). x/y are the projection's CENTER-RELATIVE
 * engine px. */
static void ln_stamp(int32_t x, int32_t y, int32_t val) {
    int32_t col = x + 164;
    int32_t row = y + 100;
    col += (col > 0) ? 4 : -4;
    col /= 8;
    row += (row > 0) ? 4 : -4;
    row /= 8;
    if (col > 0 && col < 41 && row > 0 && row < 25) {
        int32_t v = val >> 4;
        g_lnNoise.cells[col + (41 * row)] =
            (uint8_t)(v < 0x100 ? v : 0xFF);
    }
}

/* func_800D75D0 (:944-989) — THE SPECK UPDATE, VERBATIM: the delay tick, the
 * project+stamp BEFORE the move, the vel*dt move, the bright decay
 * dt*0x1000 clamp 0, the life decay (dead < 0). THE PROJECTION LAW: the
 * engine projects through func_800D7BF4's center-relative matrix (rot =
 * view*rotY(0), trans = R*centerQ8 + t), so the projected point is the
 * world point (center + speck.pos) — the port composes it directly:
 * world Q12 = (centerQ8 << 4) + speck.pos. The engine gates on NO flag
 * here (RotTransPers's outputs feed the stamp raw). */
static void ln_speck_update(void) {
    for (int i = 0; i < 200; i++) {
        LnSpeck *p = &g_lnNoise.speck[i];
        if (p->alive == 0) continue;
        if (p->delay < 0) {
            int32_t sx = 0, sy = 0, sz = 0;
            int32_t world[3] = {
                (g_lnNoise.centerQ8[0] << 4) + p->pos[0],
                (g_lnNoise.centerQ8[1] << 4) + p->pos[1],
                (g_lnNoise.centerQ8[2] << 4) + p->pos[2],
            };
            ln_project(world, &sx, &sy, &sz);
            ln_stamp(sx, sy, p->bright);
            p->pos[0] += LN_Q12_MULT_PRECISE(p->vel[0], g_lnDt);
            p->pos[1] += LN_Q12_MULT_PRECISE(p->vel[1], g_lnDt);
            p->pos[2] += LN_Q12_MULT_PRECISE(p->vel[2], g_lnDt);
            p->bright -= LN_Q12_MULT_PRECISE(g_lnDt, 0x1000);
            if (p->bright < 0) p->bright = 0;   /* MAX(bright, 0) */
            p->life -= g_lnDt;
            if (p->life < 0) p->alive = 0;
        } else {
            p->delay -= g_lnDt;
        }
    }
}

/* func_800D7AD0 (:1125-1175) — THE CA DECAY, VERBATIM: the IN-PLACE row
 * sweep (rows 0..24, cols 0..40) — above (row i-1) and left are the NEW
 * values, right and below (row i+1) the OLD; the j==0 / j==40 branches
 * RESET val to 0 (the j==40 one DISCARDS the above+left sum — the engine's
 * own quirk, carried); the zero rings at i==0 / i==24; val>>=2; val-=1;
 * clamp > 0. */
static void ln_ca_decay(void) {
    uint8_t *cells = g_lnNoise.cells;
    for (int i = 0; i < 25; i++) {
        uint8_t *tab = &cells[i * 41];
        for (int j = 0; j < 41; j++) {
            int32_t val;
            val = (i == 0) ? 0 : tab[j - 41];   /* row above — NEW (the field_34 ring at i==0) */
            if (j == 0) {
                val = 0;
            } else {
                val += tab[j - 1];              /* left — NEW */
            }
            if (j == 40) {
                val = 0;                        /* discards above+left (the quirk) */
            } else {
                val = val + tab[j + 1];         /* right — OLD */
            }
            val += (i == 24) ? 0 : tab[j + 41]; /* row below — OLD (the field_45E ring at i==24) */
            val >>= 2;
            val -= 1;
            if (val <= 0) tab[j] = 0;
            else           tab[j] = (uint8_t)val;
        }
    }
}

/* func_800D77E4 (:1000-1123) — THE GRID DRAW, VERBATIM: the fixed -164/-100
 * window (CENTER-RELATIVE engine px — the full 320x200 frame), i=1..24,
 * j=1..40, the 4-corner LUT walk, the skip when all four == 0x3A000000
 * (LUT[0] == the running sentinel), the (j+i)&1 corner-order swap,
 * setPolyG4 + setSemiTrans(1) in BOTH arms (the decomp's own identical-
 * arms hack :1100-1108) = the port's ln_blit_g4 semi=1 (ABR-1; the
 * SetDrawMode(0,1,42,NULL) tail's tpage 42 -> ABR (42>>5)&3 = 1 — the same
 * law). The per-row ot -= 10 walk = the paint ORDER (no OT in the port —
 * the quads paint in the emission order). Colors = the LUT word's low 3
 * bytes {r, g, b}. */
static void ln_noise_draw(void) {
    const int32_t x = -0xA4, y = -0x64;
    const uint32_t sentinel = 0x3A000000;    /* == g_lnCaLut[0] */
    for (int i = 1; i < 25; i++) {
        uint32_t col1 = g_lnCaLut[g_lnNoise.cells[(i - 1) * 41 + 0]];
        uint32_t col3 = g_lnCaLut[g_lnNoise.cells[i * 41 + 0]];
        for (int j = 1; j < 41; j++) {
            uint32_t col0 = col1, col2 = col3;
            col1 = g_lnCaLut[g_lnNoise.cells[(i - 1) * 41 + j]];
            col3 = g_lnCaLut[g_lnNoise.cells[i * 41 + j]];
            if (col0 == sentinel && col1 == sentinel &&
                col2 == sentinel && col3 == sentinel)
                continue;
            int c0[3] = { (int)(col0 & 0xFF), (int)((col0 >> 8) & 0xFF),
                          (int)((col0 >> 16) & 0xFF) };
            int c1[3] = { (int)(col1 & 0xFF), (int)((col1 >> 8) & 0xFF),
                          (int)((col1 >> 16) & 0xFF) };
            int c2[3] = { (int)(col2 & 0xFF), (int)((col2 >> 8) & 0xFF),
                          (int)((col2 >> 16) & 0xFF) };
            int c3[3] = { (int)(col3 & 0xFF), (int)((col3 >> 8) & 0xFF),
                          (int)((col3 >> 16) & 0xFF) };
            int px = x + j * 8, py = y + i * 8;
            if ((j + i) & 1) {
                ln_blit_g4(px, py, c0, px + 8, py, c1,
                           px, py + 8, c2, px + 8, py + 8, c3, 1);
            } else {
                ln_blit_g4(px + 8, py, c1, px, py, c0,
                           px + 8, py + 8, c3, px, py + 8, c2, 1);
            }
        }
    }
}

/* func_800D7D08 (:1245-1258) — THE DRIVE, VERBATIM order: the D7BF4 center
 * matrix (rot = view * rotY(field_494 = 0) — the port composes center+pos at
 * the projection, the derived law), field_490 = D7CB4() + 0x140 (the
 * center's own projection — OT-bucket parity only, kept for the law), the
 * D_800F2434-gated D75D0, then D7AD0, then D77E4. */
static void ln_noise_drive(void) {
    int32_t sx = 0, sy = 0, sz = 0;
    int32_t centerWorld[3] = {
        g_lnNoise.centerQ8[0] << 4,    /* Q8 -> Q12 (the engine's Q8 feed) */
        g_lnNoise.centerQ8[1] << 4,
        g_lnNoise.centerQ8[2] << 4,
    };
    (void)g_lnNoise.rotY;              /* field_494 = 0 — the matrix's rotY */
    ln_project(centerWorld, &sx, &sy, &sz);
    g_lnNoise.depthOt = (sz >> 2) + 0x140;   /* func_800D7CB4's return + 0x140 */
    if (g_lnNoisePause == 0) ln_speck_update();   /* func_800D75D0 */
    ln_ca_decay();                    /* func_800D7AD0 */
    ln_noise_draw();                  /* func_800D77E4 */
}

/* ---- 15.5 THE SCREEN BOLTS (D8858/D87D4/D822C/D82AC/D8454/D7F2C) --------- */

/* func_800D7F2C (:1324-1387) — THE FAN, VERBATIM: sp14 = Q12(1)/n/2 (the
 * half-angle step), the blades' alternating radii dist1/dist0, the last
 * blade closing at the start angle, r0 = r2 = r3 = 0 with r1 = the color
 * word (the CENTER vertex carries the color), semi 1. The dists are RAW px
 * radii; the screen coords are CENTER-RELATIVE engine px. */
static void ln_bolt_fan(int n, int32_t angle, int32_t dist0, int32_t dist1,
                        int32_t x1, int32_t y1, uint32_t colorWord) {
    int32_t sp14 = LN_Q12_ONE / n;
    sp14 = sp14 / 2;
    int32_t angle0 = angle;
    int c0[3] = { 0, 0, 0 };
    int c1[3] = { (int)(colorWord & 0xFF), (int)((colorWord >> 8) & 0xFF),
                  (int)((colorWord >> 16) & 0xFF) };
    for (int i = 0; i < n; i++) {
        int32_t x0 = LN_Q12_MULT_PRECISE(ln_sin(angle0), dist1);
        int32_t y0 = LN_Q12_MULT_PRECISE(ln_cos(angle0), dist1);
        angle0 += sp14;
        int32_t x2 = LN_Q12_MULT_PRECISE(ln_sin(angle0), dist0);
        int32_t y2 = LN_Q12_MULT_PRECISE(ln_cos(angle0), dist0);
        angle0 += sp14;
        if (i == (n - 1)) angle0 = angle;
        x0 += x1;  x2 += x1;  y0 += y1;  y2 += y1;
        int32_t x3 = LN_Q12_MULT_PRECISE(ln_sin(angle0), dist1) + x1;
        int32_t y3 = LN_Q12_MULT_PRECISE(ln_cos(angle0), dist1) + y1;
        ln_blit_g4(x0, y0, c0, x1, y1, c1, x2, y2, c0, x3, y3, c0, 1);
    }
}

/* func_800D82AC (:1408-1424) — THE BURST, VERBATIM: the 16-blade star at the
 * live spin, the 12-blade star at 0, the spin += 4 (per CALL — the steps
 * 33-39 double-paint advances it +8/tick), then the 4-blade cross flare at
 * -512. The dists = Q12M(scale, K) px radii. */
static void ln_bolt_burst(int32_t x, int32_t y, int32_t scale) {
    int32_t val1 = LN_Q12_MULT_PRECISE(scale, 3000);
    int32_t val2 = LN_Q12_MULT_PRECISE(scale, 5000);
    ln_bolt_fan(16, g_lnBoltSpin, val2, val1, x, y, 0x141414);
    ln_bolt_fan(12, 0, val2, val1, x, y, 0x141414);
    g_lnBoltSpin += 4;                        /* D_800EBC14 += 4 (:1419) */
    ln_bolt_fan(4, -512, LN_Q12_MULT_PRECISE(scale, 15000),
                LN_Q12_MULT_PRECISE(scale, 1500), x, y, 0x102020);
}

/* func_800D8454 (:1431-1517) — THE 32-SPOKE RAY STAR, VERBATIM: x/y in Q12
 * px, s = Q12M(scale, Q12(1.5)); the per-spoke w0 = (sin*s)/8 RAW 32-bit
 * product; 8 segments per spoke; the quad v0=(x0,y0) LUT[var_s1>>12],
 * v1=(x0+w0, y0+h0) LUT[(var_s1 - Q12(25))>>12], v2/v3 the next spoke's
 * pair; var_s1 walks Q12(200) down by Q12(25)/segment (the indices 200,
 * 175, ... 25, 0 — never negative); the blit takes x>>12; semi 1. */
static void ln_bolt_rays(int32_t x, int32_t y, int32_t s) {
    const int32_t sp34 = LN_Q12(25.0f);
    int32_t angle = 0;
    int temp = 8;
    x = LN_Q12(x);
    y = LN_Q12(y);
    s = LN_Q12_MULT_PRECISE(s, LN_Q12(1.5f));
    for (int i = 0; i < 32; i++) {
        int32_t w0 = ln_sin(angle), h0 = ln_cos(angle);
        angle = angle + LN_Q12_ANGLE(11.25f);
        int32_t w1 = ln_sin(angle), h1 = ln_cos(angle);
        w0 = (w0 * s) / temp;    /* the RAW 32-bit product (:1469) */
        h0 = (h0 * s) / temp;
        w1 = (w1 * s) / temp;
        h1 = (h1 * s) / temp;
        int32_t var_s1 = LN_Q12(200.0f);
        int32_t x0 = x, y0 = y, x1 = x, y1 = y;
        for (int j = 0; j < temp; j++) {
            uint32_t cw0 = g_lnRayLut[var_s1 >> 12];
            uint32_t cw1 = g_lnRayLut[(var_s1 - sp34) >> 12];
            int c0[3] = { (int)(cw0 & 0xFF), (int)((cw0 >> 8) & 0xFF),
                          (int)((cw0 >> 16) & 0xFF) };
            int c1[3] = { (int)(cw1 & 0xFF), (int)((cw1 >> 8) & 0xFF),
                          (int)((cw1 >> 16) & 0xFF) };
            ln_blit_g4(x0 >> LN_Q12_SHIFT, y0 >> LN_Q12_SHIFT, c0,
                       (x0 + w0) >> LN_Q12_SHIFT, (y0 + h0) >> LN_Q12_SHIFT, c1,
                       x1 >> LN_Q12_SHIFT, y1 >> LN_Q12_SHIFT, c0,
                       (x1 + w1) >> LN_Q12_SHIFT, (y1 + h1) >> LN_Q12_SHIFT, c1, 1);
            x0 += w0;  x1 += w1;
            y0 += h0;  y1 += h1;
            var_s1 -= sp34;
        }
    }
}

/* func_800D8858 + func_800D87D4 + func_800D822C (:1530-1562/:1389-1406) —
 * THE SCREEN BOLT, VERBATIM: mode < 3; the anchor -> the world->view
 * transform (func_800D7BF4 applies GsWSMATRIX — the port projects the
 * anchor's world Q12 raw, the module's W219 frame law); depth = the
 * RotTransPers RETURN = SZ3>>2 (the established otz law); scale =
 * (ReadGeomScreen()*200)/(depth+1) — D822C's return; THE GATE: scale <= 100
 * (the W227 note's "otz <= 100" reading is corrected here — the decomp
 * assigns D822C's RETURN, the scale, and the SAME scale is the burst/ray
 * size arg). The engine gates on NO projection flag (the raw SZ3 wrap for
 * behind-camera anchors feeds through exactly as the GTE leaves it). */
static void ln_bolt_screen(int mode) {
    int32_t sx = 0, sy = 0, sz = 0;
    if (mode >= 3) return;
    ln_project(g_lnBoltAnchor[mode], &sx, &sy, &sz);
    int32_t depth = sz >> 2;                      /* RotTransPers's return */
    int32_t scale = (g_lnCtx ? g_lnCtx->viewH : 224) * 200 / (depth + 1);
    if (scale <= 100) {
        if (getenv("FOGPOC_CUTTRACE"))
            fprintf(stderr, "[cuttrace] the D_800F4830 bolt paints: anchor %d "
                    "otz=%d scale=%d screen=(%d,%d) (func_800D8858, "
                    "map7_s03_3.c:6976/:8250)\n", mode, depth, scale, sx, sy);
        ln_bolt_burst(sx, sy, scale);             /* func_800D82AC */
        ln_bolt_rays(sx, sy, scale);              /* func_800D8454 */
        /* func_800D8738(ot, 1) — the DR_MODE ABR-1 tail == ln_blit_g4's
         * semi=1 (the same ABR law the noise draw documents) */
    }
}

/* ---- 15.6 THE TAIL — func_800E62CC's storm block (:6935-7006), VERBATIM -- */
/* The weather machine (D_800F4824): case 0 watches the cutscene timer for
 * Q12(700) (playback frame 700 = wall t 70 s — mid step 26); case 1 seeds
 * at !(rand & 0x70) (1/8 per tick) and, once the step reaches 34, sets the
 * thunder vol 32 (func_800D71A4) and advances; case 2 seeds at
 * !(rand & 0xF8) (1/32 per tick). The bolt gate: steps 30..39 — < 33 ->
 * mode 1, else mode 2 + the DIRECT func_800D8858(1) paint (:6976 — the
 * steps 33-39 DOUBLE-paint: this one + func_800E9874's D_800F4830-1 pass,
 * spin +8/tick); else mode 0. The row walk: D_800ED7E0[step], the
 * flags bit0 chain, the flags bit1 first-frame gate vs D_800EDA0C;
 * D_800EDA0C = step at the end ALWAYS (NULL rows included). */
static void ln_storm_tail(void) {
    switch (g_lnStormWeather) {
        case 0:
            if (g_lnStormTimer > LN_Q12(700.0f)) g_lnStormWeather = 1;
            break;
        case 1:
            if (!(ln_rng16() & 0x70)) ln_speck_seed();
            if (g_lnStormStep >= 34) {
                g_lnThunderVol = 32;      /* func_800D71A4(32) (:839) */
                g_lnStormWeather++;
            }
            break;
        case 2:
            if (!(ln_rng16() & 0xF8)) ln_speck_seed();
            break;
    }

    if (g_lnStormStep >= 30 && g_lnStormStep < 40) {
        if (g_lnStormStep < 33) {
            g_lnBoltMode = 1;
        } else {
            g_lnBoltMode = 2;
            ln_bolt_screen(1);            /* the DIRECT :6976 paint */
        }
    } else {
        g_lnBoltMode = 0;
    }

    if (g_lnStormStep >= 0 && g_lnStormStep < 43) {
        const LnDollyRow *ptr = g_lnStormPtr[g_lnStormStep];
        if (ptr != NULL) {
            int32_t flags;
            do {
                if (!(ptr->flags_38 & 2) || g_lnStormStep != g_lnStormPrev) {
                    ln_dolly_row(ptr, "D_800ED7E0", "6996");
                }
                flags = ptr->flags_38;
                ptr++;
            } while (flags & (1 << 0));
        }
    }
    g_lnStormPrev = g_lnStormStep;
}

/* ---- 15.7 THE STORM PUBLIC API (the driver-facing surface, W227/W233) ---- */

/* sh1_lightning_storm — the E62CC walk's per-tick storm feed (the sh1_dms.c
 * mirror of the LAST5 epilogue feed): the state store the tail consumes.
 * on-edge (0 -> 1): D_800F4824 = 0 — func_800E62CC's case-11 arm write
 * (map7_s03_3.c:6719). The step/timer are the walk's live values; the feed
 * is a pure store (double-calls on falls-ticks are harmless — the tail runs
 * once per lightning tick). KNOWN ONE-TICK SKEW (documented in the PR): the
 * walk's feed sits before its stepInc block, so the arm tick stores step 11
 * (row[11] = NULL) where the engine's same-tick tail walks row[12] — one
 * spray tick of grace. The stand-down is the walk END's
 * sh1_lightning_reset (the engine never clears D_800F4820 inside E62CC —
 * the W220 law) + the next LAST4 boot's case-0 clear (the act-4 hook). */
void sh1_lightning_storm(int on, int step, int32_t timerQ12) {
    if (on && !g_lnStormOn) g_lnStormWeather = 0;   /* D_800F4824 = 0 (:6719) */
    g_lnStormOn = (on != 0);
    g_lnStormStep = step;
    g_lnStormTimer = timerQ12;
}

/* sh1_lightning_storm_grid_init — func_800E62CC's case-9 pair
 * (:6695-6696): func_800D7E50(&NPC_CHARA(2).position) + func_800D947C.
 * posQ12 NULL -> the D_800ED244 god-anchor fallback (the port's inst list
 * has no NPC slot; the dispatch case resolves Chara_Incubus (id 22) when
 * staged — the PR's honest list). */
void sh1_lightning_storm_grid_init(const int32_t *posQ12) {
    ln_noise_init(posQ12 ? posQ12 : g_lnAnchors[LN_A_ED244]);
    for (int i = 0; i < 80; i++) {     /* func_800D947C's pool clear */
        g_lnWorld[i].active = 0;
        g_lnWorld[i].pending = 0;
    }
}

/* sh1_lightning_storm_grid_clear — func_800D7ED0 (:6879, the case-36
 * Cybil-alive call) = func_800D7B78 alone. */
void sh1_lightning_storm_grid_clear(void) {
    ln_noise_clear();
}

/* sh1_lightning_rng_seed — Rng_SetSeed's module surface (the engine's ONE
 * global RNG — the module's g_lnRngSeed, section 2). func_800E62CC's case 0
 * (:6626) and func_800DA774's own terminator/count reseed laws write it. */
void sh1_lightning_rng_seed(uint32_t seed) {
    g_lnRngSeed = seed;
}


/* ========================================================================== */
/* 14. THE PUBLIC API (the driver-facing surface; the mission contract)        */
/* ========================================================================== */
/* sh1_lightning_state_set — func_800E1788 (map7_s03_3.c:4411-4421), VERBATIM:
 * the re-arm only on a state CHANGE (all five progress fields reset). The
 * finale's call sites: func_800E4714 case 19 (:5995, state 1) and case 22
 * (:6017/:6033, states 2/3 at t>230/t>285), func_800E70F0 case 0 (:7022,
 * state 4) and case 4 (:7045-7047, state 5), func_800E7380 case 0 (:7107,
 * state 7) and case 5 (:7141, state 8) — plus the states 9-15 arm sites
 * the port's state machine also implements (:6336/:6549/:6658/:6668/
 * :6691/:6729/:6751). */
void sh1_lightning_state_set(int state) {
    if (state != g_ln.state) {
        g_ln.state = state;
        g_ln.substate = 0;
        g_ln.timer = 0;
        g_ln.field_C = 0;
        g_ln.timer_10 = 0;
    }
}

/* sh1_lightning_static_on — the static-on-Harry family's driver surface:
 * func_800E70F0 case 4's arm block (:7045-7047 — func_800E1788(5) +
 * func_800DAD54 + func_800DB288) and the steps 5-7 walk (func_800DB154,
 * :7072-7075). W139: on=1 clears FIRST then arms — the engine's own
 * order (DAD54 zeroes all 400 slots and re-writes the (64,0,-64) world
 * anchor BEFORE DB288 arms the 17 bone sprites); the old port armed
 * without the clear, so a re-arm while slots were live accumulated up
 * to 34 active sprites where the engine restarts from 17. on=0: the
 * clear alone (the family's shutdown path). */
void sh1_lightning_static_on(int on) {
    g_lnStaticOn = (on != 0);
    if (on) { ln_static_clear(); ln_static_arm(); }
    else    ln_static_clear();
}

/* sh1_lightning_ground_static — the ground-static grid's driver surface:
 * func_800E4714 case 25's arm (:6060-6062 — func_800DD7D0(&NPC_CHARA(1).
 * position) + D_800F4828 = 1) + the driver tail's per-frame gate
 * (:6105-6108 — if (D_800F4828 != 0) func_800DD868()). on=1 performs the
 * FULL arm: the 64-unit grid snap at the Dahlia position (the ctx's live
 * NPC_CHARA(1) position; NULL ctx = the D_800ED244 anchor fallback) + the
 * bolt-pool reset (func_800DCFF8) + the D_800F4828 gate; on=0 clears the
 * gate (the D_800F4828 = 0 the next E4714 boot writes, :5847). */
void sh1_lightning_ground_static(int on) {
    g_lnOverlayStatic = (on != 0) ? 1 : 0;     /* D_800F4828 (the .bss gate) */
    if (on) ln_ground_arm(ln_dahlia_pos(), 0); /* func_800DD7D0 (:4241) */
}

/* sh1_lightning_epilogue — the E37 family's driver surface: func_800E7380
 * case 5's arm (:7134-7139 — func_800D7E50 + func_800D947C + D_800F4824
 * = 0 + D_800F4820 = 1) and the tail's D_800ED8B0[step] walk
 * (:7196-7220). step = the driver's g_SysWork.sysStateSteps[0] (the row
 * index; the D_800ED8B0 rows 6-11 carry the overlay). */
void sh1_lightning_epilogue(int on, int step) {
    /* W167/F3: the arm-site pool re-init — func_800D947C (the E7380
     * case-5 arm, map7_s03_3.c:7136; body :1982-2008: all 80 slots'
     * field_4/field_6 = 0 + the (64, 0, -64) anchor — the port's const
     * — + D_800F3D8C = 0, unmodeled): a re-arm must not resume fallers
     * frozen by a gate-down. The engine's arm runs once per case-5
     * entry (the step machine moves off 5 the same tick); the port's
     * driver re-calls this every tick for the E7380 tail feed (W148),
     * so the clear rides the 0 -> 1 transition of the gate.
     * W233: func_800D7E50 (&PLAYER_CHARA().position, :7135) inits the SAME
     * noise-grid family (FS_BUFFER_25 -> func_800D7D08) — PORTED (section
     * 15). The port's ctx has no player slot; the honest fallback is the
     * D_800ED244 anchor (Harry stands at the altar for the whole
     * epilogue; the center is the seeder's only consumer and the E62CC-
     * only weather machine never runs here, so the LAST5 grid stays empty
     * exactly as the engine's does — the PR's honest list). */
    if (on && !g_lnEpilogueStatic) {
        for (int i = 0; i < 80; i++) {     /* func_800D947C's pool clear */
            g_lnWorld[i].active = 0;
            g_lnWorld[i].pending = 0;
        }
        ln_noise_init(g_lnAnchors[LN_A_ED244]);   /* func_800D7E50 (:7135) */
    }
    g_lnEpilogueStatic = (on != 0) ? 1 : 0;   /* D_800F4820 */
    g_lnEpilogueStep = step;
    /* W231: the E7380 tail-feed gate — the D_800ED8B0 dolly walk is
     * func_800E7380's OWN fn tail (:7196-7220), live only while THIS
     * surface's driver (LAST5 fn1) is the dispatched fn. Every call
     * here is the E7380 path (the case-5 arm row + the per-tick tail
     * feed), so the feed follows the arm. */
    g_lnDollyFeedOn = (on != 0) ? 1 : 0;
}

/* sh1_lightning_epilogue_arm — the E62CC (LAST4) arm-only surface, W231:
 * func_800E62CC's case-11 arm block (map7_s03_3.c:6716-6720 —
 * SysWork_StateStepIncrement(0); D_800F4820 = 1 (:6718); D_800F4824 = 0
 * (:6719); Savegame_EventFlagSet(EventFlag_593) (:6720), then the fall
 * into case 12 the same tick) and its case-0 clear (:6624 —
 * D_800F4820 = 0, before the increment to 1). The E62CC path arms the
 * SAME D_800F4820 the E7380 case-5 arm (:7138-7139) does — the
 * per-frame FX hook func_800E9874 (:8233-8252) runs the interference
 * family (func_800D5E78, the D_800F4838 == 0 sub-gate — 0 throughout
 * the LAST4 window, see the gates block above) + the noise grid
 * (func_800D7D08, the open item)
 * + the 80-slot static pool (func_800D917C) for BOTH arms — but the
 * D_800ED8B0 dolly rows are func_800E7380's OWN tail (:7196-7220,
 * the ONLY walker), so the E62CC arm carries NO dolly feed: the feed
 * gate stays 0 (an arm without the feed renders interference + static
 * pool, NO dolly rows — exactly the E62CC path). The 0 -> 1 pool
 * re-init is the same func_800D947C clear the E7380 arm-site law
 * (W167/F3) rides. */
void sh1_lightning_epilogue_arm(int on) {
    if (on && !g_lnEpilogueStatic) {
        for (int i = 0; i < 80; i++) {     /* func_800D947C's pool clear */
            g_lnWorld[i].active = 0;
            g_lnWorld[i].pending = 0;
        }
    }
    g_lnEpilogueStatic = (on != 0) ? 1 : 0;   /* D_800F4820 */
    g_lnDollyFeedOn = 0;                      /* NO E7380 tail feed */
}

/* sh1_lightning_reset — func_800E16FC (map7_s03_3.c:4390-4410), VERBATIM
 * (field_0 = NO_VALUE, timer 0, the {250, 200, 150} colors, the beam
 * storage wiring — the port's LnBeam carries its own storage so the
 * engine's field_1C[].vec_0 = &field_B8[k] pointer wiring is structural)
 * + the module's own pools (the map boot's func_800D947C/DAD54 clears). */
/* W134-W2b: the walk's frame hooks — the driver walk stores its tick dt
 * (the engine's fx family runs on the game clock, func_800E9874's frame
 * tick); the render bridge consumes it. active() is the render site's
 * fast-path gate (the family is map7_s03-only — every other room's render
 * pays one branch). */
static double g_lnFrameDt = 1.0 / 30.0;   /* the last walk tick's dt */

void sh1_lightning_set_dt(double dt) {
    if (dt > 0.0) g_lnFrameDt = dt;
}

int sh1_lightning_active(void) {
    return (g_ln.state > 0) | g_lnStaticOn | g_lnOverlayStatic |
           g_lnEpilogueStatic | g_lnStormOn;   /* W233: the storm gate */
}

void sh1_lightning_reset(void) {
    g_ln.state = -1;                    /* NO_VALUE */
    g_ln.substate = 0;
    g_ln.timer = 0;
    g_ln.field_C = 0;
    g_ln.timer_10 = 0;
    g_ln.colors[0] = 250;
    g_ln.colors[1] = 200;
    g_ln.colors[2] = 150;
    memset(&g_ln.beam, 0, sizeof(g_ln.beam));
    memset(&g_ln.chaser, 0, sizeof(g_ln.chaser));
    /* the engine's boot law: state 0's first FX-hook tick loads row 0
     * (field_5C/field_60 = &D_800ED274[0].field_4[0..1]) — the reset
     * wires the same row so a driver may arm state 4/5 directly */
    g_ln.target[0] = &g_lnTable[0].seg[0];
    g_ln.target[1] = &g_lnTable[0].seg[1];
    memset(g_ln.velPos, 0, sizeof(g_ln.velPos));
    memset(g_ln.velE0, 0, sizeof(g_ln.velE0));
    memset(g_ln.velE1, 0, sizeof(g_ln.velE1));

    g_lnLivePos[0] = g_lnAnchors[LN_A_ED244][0];
    g_lnLivePos[1] = g_lnAnchors[LN_A_ED244][1];
    g_lnLivePos[2] = g_lnAnchors[LN_A_ED244][2];

    sh1_lightning_state_set(0);        /* func_800E1788(0) — the idle row */

    ln_bolt_pool_reset();              /* the map boot's pool clears */
    ln_static_clear();                 /* func_800DAD54 */
    for (int i = 0; i < 80; i++) {     /* func_800D947C's pool clear */
        g_lnWorld[i].active = 0;
        g_lnWorld[i].pending = 0;
    }
    memset(g_lnInterference, 0, sizeof(g_lnInterference));
    g_lnInterA = g_lnInterB = 0;
    g_lnOverlayStatic = 0;             /* D_800F4828 = 0 */
    g_lnEpilogueStatic = 0;            /* D_800F4820 = 0 */
    g_lnEpilogueStep = 0;
    g_lnDollyFeedOn = 0;               /* W231: the E7380 tail-feed gate */
    g_lnStaticOn = 0;
    g_lnDollyPrev = -1;                /* D_800ED8AC = -1 (BIN 0x24334) */
    /* W233: the storm state — the fresh-process .bss/.data image (the
     * boot values: D_800EDA0C .bss 0, D_800EBC14 .data 0, D_800F2430
     * .bss 0). The engine never clears these inside a walk (the W220
     * survive law); the reset is the port's scene-load/boot model. */
    g_lnStormOn = 0;
    g_lnStormStep = 0;
    g_lnStormTimer = 0;
    g_lnStormPrev = 0;                 /* D_800EDA0C */
    g_lnStormWeather = 0;              /* D_800F4824 */
    g_lnBoltMode = 0;                  /* D_800F4830 */
    g_lnBoltSpin = 0;                  /* D_800EBC14 */
    g_lnThunderVol = 0;                /* D_800F2430 */
    g_lnNoisePause = 0;                /* D_800F2434 */
    /* the FS_BUFFER_25 fresh-boot image: the cells + the specks zeroed.
     * NOT ln_noise_clear() — func_800D7B78's own D71A4(0xFF) thunder-vol
     * write is the CLEAR's law (the case-9/case-36 hooks), not the boot's;
     * the .bss D_800F2430 boots 0 (the same never-restore distinction as
     * the flash cooldowns, W139). */
    memset(g_lnNoise.cells, 0, sizeof(g_lnNoise.cells));
    for (int i = 0; i < 200; i++) g_lnNoise.speck[i].alive = 0;
    g_lnQuads = g_lnBeamQuads = g_lnBoltQuads = g_lnSprites = 0;
    g_lnStrikes = g_lnFlashes = 0;
    g_lnGrid.positionX = g_lnGrid.positionZ = 0;
    g_lnGrid.field_44 = g_lnGrid.field_48 = 0;
}

/* sh1_lightning_tick — the per-frame FX hook, func_800E9874
 * (map7_s03_3.c:8233-8252) + the drivers' per-frame family calls
 * consolidated: the state machine (func_800E1854 — unconditional, the
 * cases 4/5/10 carry their own DD868 pool walks), the E4714 driver tail's
 * D_800F4828 gate (:6105-6108 — the ground-static overlay when armed),
 * the E70F0 steps 5-7 static walk (func_800DB154) and the E9874's
 * D_800F4820 block (D5E78 + D917C + the E7380 tail's dolly walk).
 * func_800D7D08 (the 20-pixel faller bank + the 49x49 noise grid behind
 * the D_800F4838 gate) is the documented open item. */
void sh1_lightning_tick(float dt, void *renderctx) {
    /* W134-W2b: the render bridge passes dt=0 — the family runs on the
     * WALK's stored game clock (sh1_lightning_set_dt); the module's own
     * direct callers keep their explicit dt */
    if (dt <= 0.0f) dt = (float)g_lnFrameDt;
    g_lnCtx = (Sh1LightningCtx *)renderctx;
    g_lnDt = (int32_t)(dt * 4096.0f + 0.5f);    /* g_DeltaTime (Q12 s) */

    /* the paint handle: the ctx's raster fields become the port's Frame
     * for the delegated blitters (fx_blit_gouraud_tri et al). */
    if (g_lnCtx && g_lnCtx->rgb) {
        g_lnFb.w = g_lnCtx->w;
        g_lnFb.h = g_lnCtx->h;
        g_lnFb.rgb = g_lnCtx->rgb;
        g_lnFb.z = NULL;                 /* the blitters never read z */
        g_lnScaleX = g_lnCtx->w / 320 > 0 ? g_lnCtx->w / 320 : 1;
        g_lnScaleYQ = (float)g_lnCtx->h / 224.0f;
    } else {
        g_lnFb.rgb = NULL;
    }

    g_lnQuads = g_lnBeamQuads = g_lnBoltQuads = g_lnSprites = 0;

    ln_state_machine();                           /* func_800E1854 */

    if (g_lnOverlayStatic) {                      /* the E4714 tail gate */
        ln_ground_overlay();                      /* func_800DD868 */
    }

    ln_static_walk();                             /* func_800DB154 */

    if (g_lnEpilogueStatic) {                     /* func_800E9874's block */
        /* W233: THE E62CC STORM TAIL — func_800E62CC's own body tail
         * (:6935-7006: the weather machine + the bolt gate with its
         * DIRECT D8858(1) double-paint + the D_800ED7E0 row walk) runs in
         * the UPDATE phase, BEFORE the draw-phase families below — the
         * engine's own frame order (game_sys_states.c:119 the map-event
         * fn, then :153-156 func_800E9874). Gated on the fed storm gate
         * (the E7380 arm path never feeds it). */
        if (g_lnStormOn) ln_storm_tail();
        ln_interference_tick();                   /* func_800D5E78 */
        /* W233: func_800D7D08 — THE NOISE-GRID DRIVE, now ported (section
         * 15). The E9874 law runs it for EVERY D_800F4820 arm behind the
         * D_800F4838 == 0 sub-gate (:8239-8243 — 0 throughout both the
         * LAST4 and LAST5 windows, the W231 determination); the E7380 arm
         * inits the same grid (func_800D7E50, sh1_lightning_epilogue) but
         * its seeder never runs, so the LAST5 grid stays empty and every
         * quad skips on the LUT[0] sentinel — the engine's own law (the
         * old "open item" comment lived here). */
        ln_noise_drive();                         /* func_800D7D08 */
        /* W198/F1 — the ENGINE FRAME ORDER: the E7380 dolly tail runs
         * BEFORE D917C, not after. The map-event state fn dispatch
         * (game_sys_states.c:119 -> SysState_EventCallback_Update:813
         * mapEventFuncs -> func_800E3D18:5612 -> func_800E7380, whose
         * tail :7196-7220 arms the pendings via DA774 -> DA550 ->
         * D905C's field_6 = 1) runs BEFORE func_44 (game_sys_states.c:
         * 153-156 -> func_800E9874:8245 -> func_800D917C, whose second
         * loop :1921-1941 promotes exactly those same-frame pendings,
         * field_44/field_48 update+draw included) — arm, promote and
         * first draw all land in ONE engine frame. The old order (the
         * world walk first) promoted every epilogue dolly spawn one
         * tick late. */
        ln_dolly_walk();                          /* the E7380 tail (:119) */
        ln_world_walk();                          /* func_800D917C (:155) */
        /* W233: THE BOLT PAINT — func_800E9874's D_800F4830 gate
         * (:8248-8251: if (D_800F4830 > 0) func_800D8858(D_800F4830-1)).
         * g_lnBoltMode is the storm tail's own write (E62CC only) — 0
         * everywhere else. At steps 33-39 this paints the bolt the SECOND
         * time (the tail's DIRECT :6976 call was the first — the
         * double-paint quirk, spin +8/tick). */
        if (g_lnBoltMode > 0) ln_bolt_screen(g_lnBoltMode - 1);
    }
}

/* sh1_lightning_tick_sim — the deterministic fast-forward's per-tick
 * family advance. THE ENGINE LAW (the W219 render-freeze #2 root cause):
 * the per-frame FX hook func_800E9874 (map7_s03_3.c:8233-8252) runs on
 * EVERY game frame — the update phase's map-event fns (the DMS walk +
 * the E7380 tail's D_800ED8B0 row feed) run FIRST (game_sys_states.c:
 * 119 -> SysState_EventCallback_Update), the family's hook + the world
 * list draw (func_800D917C) in the same frame's draw phase (:153-156)
 * — but the shot paths fast-forward the playback session WITHOUT
 * rendering the intermediate frames (sh1_main.c's shots loop:
 * `while (tSim < shots[i].t)` runs playback_step per whole tick and
 * calls render_frame only at the shot boundary), and the family's ONLY
 * tick site was the render bridge — so in shot mode the epilogue static
 * family advanced exactly ONCE per run (at the shot frame) instead of
 * once per tick: the D_800ED8B0 dolly rows (rows 6-11, D_800CC5C8)
 * never walked between shots, the 80-slot world list stayed empty
 * (worldActive=0, quads=0 — the measured freeze) and every post-END
 * frame was byte-identical. The live/benchmark paths render EVERY game
 * frame (the bridge ticks once per frame — the engine's own fused
 * frame) and need no change; THIS entry is the fast-forward's advance:
 * the same fused tick, the ctx built per tick from the LIVE state (the
 * inst list's god/dahlia rows + Harry's bone worlds — the bridge's own
 * sources, sh1_water.c:6110-6136) painting into the module's scratch
 * raster (the intermediate frames' paints are discarded — the family
 * consumes no RNG in any paint path, so the scratch does not perturb
 * the deterministic sequence; the boundary tick's advance+paint stays
 * the render bridge's call, driven by the walk's stored clock
 * sh1_lightning_set_dt — sh1_dms.c:11498). */
void sh1_lightning_tick_sim(float dt) {
    static unsigned char scratch[320 * 224 * 3];   /* the NTSC frame */
    static int32_t pos[8][3];                      /* the inst list's Q12 worlds */
    static int32_t hero[18][3];                    /* HarryBone_Count == 18 */
    Sh1LightningCtx c;
    int ids[8];
    int n = sh1_chara_inst_list(8, pos, ids);
    const int (*god)[3] = NULL, (*dah)[3] = NULL;
    for (int i = 0; i < n; i++) {
        /* e_CharaId (chara.h:98-117): Incubator=36 / MonsterIncubator=23
         * (the god) and EndingDahlia=31 — the bridge's own resolution
         * law (sh1_water.c:6120-6126) */
        if (!god && (ids[i] == 36 || ids[i] == 23)) god = &pos[i];
        if (!dah && ids[i] == 31) dah = &pos[i];
    }
    int32_t heroR[9], heroT[3];
    for (int b = 0; b < 18; b++)
        if (sh1_anm_player_bone_world(b, heroR, heroT))
            memcpy(hero[b], heroT, sizeof(heroT));
    memset(&c, 0, sizeof(c));
    c.rgb = scratch; c.w = 320; c.h = 224; c.viewH = 224;
    c.godPos = god; c.dahliaPos = dah;
    c.heroBones = (const int (*)[3])hero;
    sh1_lightning_tick(dt, &c);
}

/* the stats probe (the non-engine surface the tests + the report use). */
int sh1_lightning_stats(int which) {
    switch (which) {
        case SH1_LN_STAT_QUADS:         return g_lnQuads;
        case SH1_LN_STAT_BEAM_QUADS:     return g_lnBeamQuads;
        case SH1_LN_STAT_BOLT_QUADS:     return g_lnBoltQuads;
        case SH1_LN_STAT_STATIC_SPRITES: return g_lnSprites;
        case SH1_LN_STAT_STRIKES:        return g_lnStrikes;
        case SH1_LN_STAT_FLASHES:        return g_lnFlashes;
        case SH1_LN_STAT_STATE:          return g_ln.state;
        case SH1_LN_STAT_BOLTS_ACTIVE: {
            int n = 0;
            for (int i = 0; i < 30; i++) n += (g_lnBolts[i].active != 0);
            return n;
        }
        default: return 0;
    }
}
