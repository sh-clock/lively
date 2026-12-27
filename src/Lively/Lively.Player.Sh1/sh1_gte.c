/* ==================================================================== */
/* SH1 GTE — THE FIXED-POINT VERTEX TRANSFORM (RTPS)                    */
/*                                                                      */
/* The console's own per-vertex perspective transform, ported VERBATIM */
/* from swanstation's GTE core (GPL-3). W185 note: the current tree's   */
/* file is src/core/gte.c — the C port of the upstream gte.cpp; every   */
/* gte.cpp:NNN cite below carries the UPSTREAM line numbers (the W185   */
/* audit re-verified every claim against the corresponding gte.c body   */
/* and its differential harness — 40,438,531 cases, 0 mismatches; the   */
/* full gte.cpp->gte.c mapping table is the W185 gte report §6).        */
/* Everything here   */
/* is value-faithful: the GTE FLAG register is diagnostic only (it      */
/* feeds nothing the game reads on this path — the decomp NEVER calls   */
/* gte_stflg), so the saturation and overflow FLAG writes are cited    */
/* where they occur but not carried.                                    */
/* Public seam + the register-input Q-format findings: sh1_gte.h.       */
/*                                                                      */
/* R2 AUDIT (R2_Agent_c2_GteFixedPoint): this TU was re-diffed against */
/* the ACTUAL swanstation gte.cpp — the real function bodies cut from  */
/* the emulator source and compiled natively as a linked C++ oracle    */
/* (no transcription) — across the four fixed-point laws: the UNR      */
/* reciprocal saturation (gte.cpp:414-460), the s16 IR window         */
/* [-0x8000,0x7FFF] (the matrix compose law, :93-126 + :23-24), the   */
/* SAR 12/SAR 16 shift law (floor toward -inf on negatives — NOT       */
/* truncation toward zero; gte.cpp:88 `value >>= shift` + :698         */
/* `Sx >> 16`), and the saturation windows PushSXY [-1024,1023] /     */
/* PushSZ+SetOTZ [0,0xFFFF] (:353-380/:382-399/:337-351). 589,824 UNR */
/* cases + 400,000 randomized RTPS register sets + every targeted     */
/* corner: 0 mismatches — the TU is behaviorally identical to         */
/* swanstation on every law; only the shift-law WORDING below was     */
/* tightened (the old "TRUNCATION" comment was imprecise: the C >>    */
/* floors toward -inf, it does not truncate toward zero).              */
/*                                                                      */
/* The engine already carries a verbatim UNRDivide for the color paths   */
/* (sh1_env.c:301-343, gte_unr_divide + GTE_UNR_TABLE); this TU keeps  */
/* its own static copy so the transform seam is self-contained for the  */
/* twin syncs (wallpaper + lively compile this same TU) and independent */
/* of the unity-include order — the price is ~300 bytes of duplicated   */
/* .rodata.                                                             */
/* ==================================================================== */
#include "sh1_gte.h"

/* ---- UNRDivide (swanstation gte.cpp:414-460) ----------------------- */

/* The 257-entry UNR reciprocal seed table — gte.cpp:430-448 verbatim  */
/* (the last entry is the "(d-7FC0h)/80h"=100h overflow slot).          */
static const uint8_t SH1_GTE_UNR_TABLE[257] = {
    0xFF, 0xFD, 0xFB, 0xF9, 0xF7, 0xF5, 0xF3, 0xF1, 0xEF, 0xEE, 0xEC, 0xEA, 0xE8, 0xE6, 0xE4, 0xE3,
    0xE1, 0xDF, 0xDD, 0xDC, 0xDA, 0xD8, 0xD6, 0xD5, 0xD3, 0xD1, 0xD0, 0xCE, 0xCD, 0xCB, 0xC9, 0xC8,
    0xC6, 0xC5, 0xC3, 0xC1, 0xC0, 0xBE, 0xBD, 0xBB, 0xBA, 0xB8, 0xB7, 0xB5, 0xB4, 0xB2, 0xB1, 0xB0,
    0xAE, 0xAD, 0xAB, 0xAA, 0xA9, 0xA7, 0xA6, 0xA4, 0xA3, 0xA2, 0xA0, 0x9F, 0x9E, 0x9C, 0x9B, 0x9A,
    0x99, 0x97, 0x96, 0x95, 0x94, 0x92, 0x91, 0x90, 0x8F, 0x8D, 0x8C, 0x8B, 0x8A, 0x89, 0x87, 0x86,
    0x85, 0x84, 0x83, 0x82, 0x81, 0x7F, 0x7E, 0x7D, 0x7C, 0x7B, 0x7A, 0x79, 0x78, 0x77, 0x75, 0x74,
    0x73, 0x72, 0x71, 0x70, 0x6F, 0x6E, 0x6D, 0x6C, 0x6B, 0x6A, 0x69, 0x68, 0x67, 0x66, 0x65, 0x64,
    0x63, 0x62, 0x61, 0x60, 0x5F, 0x5E, 0x5D, 0x5D, 0x5C, 0x5B, 0x5A, 0x59, 0x58, 0x57, 0x56, 0x55,
    0x54, 0x53, 0x53, 0x52, 0x51, 0x50, 0x4F, 0x4E, 0x4D, 0x4D, 0x4C, 0x4B, 0x4A, 0x49, 0x48, 0x48,
    0x47, 0x46, 0x45, 0x44, 0x43, 0x43, 0x42, 0x41, 0x40, 0x3F, 0x3F, 0x3E, 0x3D, 0x3C, 0x3C, 0x3B,
    0x3A, 0x39, 0x39, 0x38, 0x37, 0x36, 0x36, 0x35, 0x34, 0x33, 0x33, 0x32, 0x31, 0x31, 0x30, 0x2F,
    0x2E, 0x2E, 0x2D, 0x2C, 0x2C, 0x2B, 0x2A, 0x2A, 0x29, 0x28, 0x28, 0x27, 0x26, 0x26, 0x25, 0x24,
    0x24, 0x23, 0x22, 0x22, 0x21, 0x20, 0x20, 0x1F, 0x1E, 0x1E, 0x1D, 0x1D, 0x1C, 0x1B, 0x1B, 0x1A,
    0x19, 0x19, 0x18, 0x18, 0x17, 0x16, 0x16, 0x15, 0x15, 0x14, 0x14, 0x13, 0x12, 0x12, 0x11, 0x11,
    0x10, 0x0F, 0x0F, 0x0E, 0x0E, 0x0D, 0x0D, 0x0C, 0x0C, 0x0B, 0x0A, 0x0A, 0x09, 0x09, 0x08, 0x08,
    0x07, 0x07, 0x06, 0x06, 0x05, 0x05, 0x04, 0x04, 0x03, 0x03, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00,
    0x00
};

/* CountLeadingZeros of a 16-bit value — the UNR normalization shift      */
/* source: gte.cpp:422 casts rhs to uint16_t and calls the templated      */
/* CountLeadingZeros (common/bitutils.h:11-28), whose uint16_t           */
/* specialization is the plain 16-bit CLZ (the "& 15" of the non-Windows  */
/* path folds the 32-bit builtin back down to 16 bits). Same helper as   */
/* sh1_env.c:319-326 (clz16).                                            */
static unsigned sh1_gte_clz16(unsigned v)
{
    v &= 0xFFFFu;
    if (v == 0) return 16;
    unsigned n = 0;
    while (!(v & 0x8000u)) { v <<= 1; n++; }
    return n;
}

/* UNRDivide(lhs, rhs) — the unsigned reciprocal division, gte.cpp:414-460  */
/* verbatim: the rhs*2 <= lhs divide-overflow saturation to 0x1FFFF (the    */
/* famous PS1 depth warp), the CLZ normalization, the 1.44-iteration seed   */
/* + Newton refinement, and the final min(0x1FFFF) (needed for cases like    */
/* FE3Fh/7F20h, F015h/780Bh — which produce 20000h and saturate WITHOUT      */
/* setting the overflow FLAG: gte.cpp:457-458).                              */
static uint32_t sh1_gte_unr_divide(uint32_t lhs, uint32_t rhs)
{
    if (rhs * 2u <= lhs)                 /* gte.cpp:416-420 (FLAG-only, :418) */
        return 0x1FFFFu;

    const uint32_t shift = (rhs == 0u) ? 16u : sh1_gte_clz16(rhs);   /* :422 */
    lhs <<= shift;                       /* :423                           */
    rhs <<= shift;                       /* :424                           */

    const uint32_t divisor = rhs | 0x8000u;                              /* :450 */
    const int32_t  x = (int32_t)(0x101u + (uint32_t)SH1_GTE_UNR_TABLE[((divisor & 0x7FFFu) + 0x40u) >> 7]); /* :451 */
    const int32_t  d = ((int32_t)divisor * -x + 0x80) >> 8;              /* :452 */
    const uint32_t recip = (uint32_t)(((int64_t)x * (0x20000 + d) + 0x80) >> 8);  /* :453 */

    const uint32_t result = (uint32_t)(((uint64_t)lhs * (uint64_t)recip + 0x8000u) >> 16);  /* :455 */

    return result < 0x1FFFFu ? result : 0x1FFFFu;   /* :459 min(0x1FFFF) */
}

/* ---- the RTPS helpers (swanstation gte.cpp) ------------------------ */

/* SignExtendMACResult<1..3> — gte.cpp:71-80: sign-extend the low 44 bits */
/* of the 64-bit product sum to int64 (the MAC1..3 width; MAC0 is the   */
/* low 31 bits — gte.cpp:78's shift 33, :75's own note).                  */
/* The left shift is done in unsigned space (the C++ <20 UB note, :76-77)  */
/* — kept exactly, it is well-defined in C99 for uint64_t too.             */
static int64_t sh1_gte_sext44(int64_t v)
{
    return (int64_t)((uint64_t)v << 20) >> 20;
}

/* One RTPS dot product row — gte.cpp:634-637 (the dot3 macro):            */
/*   sext44(sext44((TR[i]<<12) + RT[i][0]*V[0]) + RT[i][1]*V[1]) + RT[i][2]*V[2] */
/* The 44-bit wrap bites AFTER the T-term + first product and again after   */
/* the second product; the THIRD product is added UNwrapped (its overflow   */
/* only raises the FLAG in CheckMACOverflow<1..3>, gte.cpp:42-69 — value-   */
/* faithful to keep). (TR << 12) on a possibly-negative value is written   */
/* as *4096 — bit-identical and defined in C99 (the same convention as     */
/* sh1_env.c:382).                                                          */
static int64_t sh1_gte_dot3(const int16_t rt_row[3], int32_t tr,
                            int32_t vx, int32_t vy, int32_t vz)
{
    const int64_t a = sh1_gte_sext44((int64_t)tr * 4096 + (int64_t)rt_row[0] * vx);
    const int64_t b = sh1_gte_sext44(a + (int64_t)rt_row[1] * vy);
    return b + (int64_t)rt_row[2] * vz;
}

/* TruncateAndSetIR<1..3> — gte.cpp:93-126: IR = clamp(value, lm ? 0 :     */
/* -0x8000, 0x7FFF); lm gates ONLY the floor (the ceiling is always the    */
/* signed 0x7FFF). The ir*_saturated FLAG writes (:102-121) are            */
/* diagnostic only.                                                        */
static int32_t sh1_gte_ir_clamp(int32_t v, int lm)
{
    const int32_t lo = lm ? 0 : -(int32_t)0x8000;
    if (v < lo)   return lo;
    if (v > 0x7FFF) return 0x7FFF;
    return v;
}

/* PushSZ — gte.cpp:382-399: SZ3 = clamp(value, 0, 0xFFFF). (The SZ0..2   */
/* FIFO shift :395-397 only moves the depth history; gte_stsz3 reads back    */
/* SZ1..SZ3 (swc2 $17/$18/$19, inline_c.h:1048-1054) — for the RTPT trio  */
/* those ARE the three consecutive per-vertex outputs, so this value is     */
/* what the game's read-back returns.)                                      */
static uint32_t sh1_gte_push_sz(int32_t v)
{
    if (v < 0)      return 0;
    if (v > 0xFFFF) return 0xFFFF;
    return (uint32_t)v;
}

/* PushSXY, one component — gte.cpp:353-380: SXY2 = clamp(value, -1024,   */
/* 1023). (The SXY0/SXY1 FIFO shift :377-378 only moves the history; the  */
/* wiring consumer keeps the three consecutive outputs itself, which IS  */
/* the FIFO the game's gte_stsxy3c reads back.)                           */
static int32_t sh1_gte_push_sxy(int32_t v)
{
    if (v < -1024) return -1024;
    if (v > 1023)  return 1023;
    return v;
}

/* ---- RTPS — the perspective transform, gte.cpp:632-776 -------------- */

void sh1_gte_rtps(int16_t vx, int16_t vy, int16_t vz,
                  const int16_t RT[3][3], const int32_t TR[3],
                  uint16_t H, int32_t ofx, int32_t ofy,
                  int lm, int sf,
                  int16_t out_xy[2], uint16_t *sz_out)
{
    const int shift = sf ? 12 : 0;       /* GTE_INSTRUCTION_SHIFT, gte_types.h:150 */

    /* IR1/IR2/IR3 = MAC1/MAC2/MAC3 = (TR*1000h + RT·V) SAR (sf*12) —      */
    /* gte.cpp:634-647: the three 64-bit dot rows, then                     */
    /* TruncateAndSetMAC<1..3>(x/y/z, shift) (:645-647 + :83-91):           */
    /*   MAC = (int32)(row >> shift)  — arithmetic shift, s32 truncation    */
    /* (CheckMACOverflow :42-69 is FLAG-only), then                          */
    /* TruncateAndSetIR<1..2>(MAC1/MAC2, lm) (:648-649 + :93-126).           */
    const int64_t x = sh1_gte_dot3(RT[0], TR[0], vx, vy, vz);
    const int64_t y = sh1_gte_dot3(RT[1], TR[1], vx, vy, vz);
    const int64_t z = sh1_gte_dot3(RT[2], TR[2], vx, vy, vz);
    const int32_t mac1 = (int32_t)(x >> shift);
    const int32_t mac2 = (int32_t)(y >> shift);
    const int32_t ir1 = sh1_gte_ir_clamp(mac1, lm);
    const int32_t ir2 = sh1_gte_ir_clamp(mac2, lm);

    /* IR3 — gte.cpp:654-655: the hardware first writes IR3 =              */
    /* clamp((int32)(z >> 12), the lm=0-FORCED window) (the sf=0 quirk     */
    /* note :651-653: FLAG.22 keys off z>>12, not off the shifted MAC),     */
    /* then OVERWRITES IR3 = clamp(MAC3, the instruction's lm window).      */
    /* IR3 does not feed Sx/Sy/SZ3 (they read IR1/IR2/SZ3) and no output    */
    /* of this seam carries it, so both register writes are cited here      */
    /* rather than computed (MAC3 likewise: z>>shift feeds only IR3).       */

    /* SZ3 = MAC3 SAR ((1-sf)*12) — gte.cpp:658-659 + PushSZ :382-399:      */
    /* the PRE-shift z, always >>12, s32-truncated, clamped to [0,0xFFFF].  */
    /* This is the depth the game feeds its fog ramp                         */
    /* (bodyprog_80056D8C.c:565-567).                                       */
    const uint32_t sz3 =
        sh1_gte_push_sz((int32_t)(z >> 12));

    /* MAC0/1 = ((H*20000h/SZ3)+1)/2 — the UNR reciprocal divide,           */
    /* gte.cpp:661-663: result = UNRDivide(H, SZ3) (H zext on use,          */
    /* gte.cpp WriteRegister case 58 :267).                                  */
    const int64_t result = (int64_t)sh1_gte_unr_divide((uint32_t)H, sz3);

    /* Sx = result*IR1 + OFX;  Sy = result*IR2 + OFY — gte.cpp:695 and the   */
    /* default path :687-692. (The aspect-ratio switch :666-693 is a         */
    /* swanstation HOST display feature — 16:9/19:9/20:9/Custom rescale the */
    /* x axis in the emulator's output; the console hardware always runs the */
    /* 1:1 product. CheckMACOverflow<0> :696-697 is FLAG-only.)             */
    const int64_t sx = result * (int64_t)ir1 + (int64_t)ofx;
    const int64_t sy = result * (int64_t)ir2 + (int64_t)ofy;

    /* SX2 = MAC0 SAR 10000h; SY2 = MAC1 SAR 10000h — gte.cpp:698 +         */
    /* PushSXY :353-380: the >>16 on int64 is an ARITHMETIC shift — FLOOR   */
    /* toward -inf on negatives, NOT truncation toward zero (the R2       */
    /* discriminators: -17920 >> 16 = -1 vs trunc 0; -655355 >> 16 = -10   */
    /* vs trunc -9; no +0x8000 rounding — the v7 note), then the            */
    /* [-1024,1023] clamp per component. (swanstation's PGXP block :700-767  */
    /* is a host-side enhancement, not console behavior; the `last` depth-cue   */
    /* tail :769-775 computes IR0 from DQA/DQB — the game's fog feeds off SZ3   */
    /* instead, and this seam does not carry DQA/DQB/IR0.)                   */
    out_xy[0] = (int16_t)sh1_gte_push_sxy((int32_t)(sx >> 16));
    out_xy[1] = (int16_t)sh1_gte_push_sxy((int32_t)(sy >> 16));

    *sz_out = (uint16_t)sz3;
}
