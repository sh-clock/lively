/* ==================================================================== */
/* v36 NOTE (W87-F doc fix): the v31 "BLOCKED" banner below is HISTORY */
/* — the screen-quad paint HAS shipped since v36. The corner tables     */
/* D_800DB7D4 / D_800DB7E4[3][3] / the 16-entry TIM-slot window table    */
/* D_800DB874 were decoded VERBATIM from the compiled overlay            */
/* VIN/MAP4_S03.BIN (load base g_OvlDynamic = 0x800C9578) — emitted as   */
/* _TV_PAINT_SCREENS/_TV_PAINT_STYLES + the SH1X.tvPaint block          */
/* (tools/ipd2gltf.py:485-514, _tv_paint_extras :768). The paint itself */
/* is sh_tvpaint_collect (src/sh1_water.c — func_800D88C8: the GTE       */
/* corner projections, the cross-wired corner pairs func_800D761C, the */
/* 188/164/(pad&0xB) flicker, the LCG UV windows) sampling TV1/2/3.TIM  */
/* through src/tv_tim_data.h (tools/extract_tv_tim.py regenerates it    */
/* byte-identical — W87-F verified). THIS file owns the LCG + the       */
/* master/channel state machine.                                        */
/* ==================================================================== */
/* VERBATIM port of the LCG (func_800D7394:406-415), the master/channel */
/* state machine (func_800D7808:562-596 over D_800E0698.field_0), the   */
/* per-state sub-walks (func_800D78F4:616-695 state 1, func_800D7AE0:   */
/* 697-830 state 2, func_800D7F1C:832-962 state 3) and the duration/UV  */
/* helpers (func_800D81FC/8230/826C/8354/84C0/85E4/8620/87AC/8874:     */
/* 964-1251), for the ALL-TEN-SCREEN master/channel machine + the      */
/* tracked screen's quad paint — the REF_NEAR near screen              */
/* (field_8[9], the D_800DB7D4-bound 3x3-subdivided one,                */
/* func_800D7548:473).                                                  */
/*                                                                      */
/* v31 HISTORY (superseded by the v36 VIN decode above, kept for the  */
/* record): the SCREEN QUAD PAINT was initially data-blocked —          */
/* func_800D88C8's tables are EXTERN-ONLY in the decomp repo          */
/* (include/maps/map4/map4_s03.h:149-170 — symbol addresses only,     */
/* contents NOT dumped). The state machine below still ticks exactly,  */
/* advancing tvChannel/tvTimer/tvSub with the engine's duration math,    */
/* and tvSlot cycles the TIM-slot index (the TV1/2/3.TIM slot->TIM      */
/* binding itself is part of the blocked D_800DB874 data). The engine   */
/* interleaves 10 screens (each painting 3 LCG draws per frame,        */
/* func_800D88C8:1285-1287, re-lined); this port draws the tracked    */
/* 3 paint-mirror LCG advances per tick so the single-screen sequence  */
/* stays engine-shaped.                                                 */
/* ==================================================================== */

/* func_800D7394 — the TV noise LCG, VERBATIM (map4_s03.c:406-415):
 * s1 = ((s32)(s2 * 0x7169AC35) >> 3) ^ 0xA547B39E;      (arithmetic >>)
 * s2 = ((u32)(s1 * 0x892D719C) >> 3) ^ 0xC65A4B97;    (logical >>)
 * returns (u16)s1 & SHRT_MAX (0x7FFF). The multipliers/XORs come
 * from the PARSED catalog fields (a->lcgA/lcgXorA/lcgB/lcgXorB —
 * the ripper emits the same constants; defaults are the engine
 * literals, so a GLB without them stays verbatim).                  */
static int sh_tv_lcg(Sh1xPropAnim *a, int dtRaw) {
    if (dtRaw != 0) {
        uint32_t p = a->lcgS2 * a->lcgA;
        a->lcgS1 = (uint32_t)(((int32_t)p >> 3) ^ (int32_t)a->lcgXorA);
        uint32_t q = a->lcgS1 * a->lcgB;
        a->lcgS2 = (q >> 3) ^ a->lcgXorB;
    }
    return (int)((unsigned short)a->lcgS1 & 0x7FFF);
}

/* func_800D81FC — the blank/off slot (map4_s03.c:964-976) */
static int sh_tv_81FC(Sh1xPropAnim *a, int si, int arg1, int dtRaw) {
    (void)dtRaw;
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg1;
    a->tvSlot[si] = 0; a->tvU[si] = 0; a->tvV[si] = 0;
    return a->tvTimer[si] >= a->tvDur[si];
}

/* func_800D8230 — the picture-segment slot (map4_s03.c:978-990) */
static int sh_tv_8230(Sh1xPropAnim *a, int si, int arg1, int arg2, int dtRaw) {
    (void)dtRaw;
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg2;
    a->tvSlot[si] = arg1 + 6; a->tvV[si] = 0; a->tvU[si] = 0;
    return a->tvTimer[si] >= a->tvDur[si];
}

/* func_800D826C — the static-noise slot with the v-offset ramp
 * (map4_s03.c:992-1027)                                                       */
static int sh_tv_826C(Sh1xPropAnim *a, int si, int arg1, int arg2, int dtRaw) {
    (void)dtRaw;
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg2;
    a->tvSlot[si] = 4; a->tvU[si] = 0;
    switch (arg1) {
        default: case 0: a->tvV[si] = 0; break;
        case 1: a->tvV[si] = 64; break;
        case 2: a->tvV[si] = 32; break;
        case 4:
            a->tvV[si] = (int)((((int64_t)(arg2 < a->tvTimer[si] ? arg2 : a->tvTimer[si])
                             << 12) / arg2) >> 6);
            break;
        case 3:
            a->tvV[si] = 64 - (int)(((((int64_t)(arg2 < a->tvTimer[si] ? arg2
                                                              : a->tvTimer[si])
                                      << 12) / arg2) << 6) >> 12);
            break;
    }
    return a->tvTimer[si] >= a->tvDur[si];
}

/* func_800D8354 — the signal-search segment (map4_s03.c:1029-1099)     */
static int sh_tv_8354(Sh1xPropAnim *a, int si, int arg1, int arg2, int dtRaw) {
    int var_t0, sp10[4], var_v1, temp_a0;
    if (arg1 != 0) var_t0 = 1;
    else var_t0 = ((sh_tv_lcg(a, dtRaw) & 0xFFF) < 0x199);
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg2;
    a->tvV[si] = 0; a->tvU[si] = 0;
    sp10[0] = arg2 - 0x555;
    if (sp10[0] < 0) sp10[0] = 0;
    if (sp10[0] > 0x111) sp10[0] = 0x111;        /* CLAMP(0, 0x111) */
    var_v1 = fx_q12_mul(arg2, 0x4CC);            /* Q12_MULT(arg2, 0x4CC) */
    if (var_v1 > 0x5DD) var_v1 = 0x5DD;
    sp10[1] = var_v1 + sp10[0];
    sp10[2] = sp10[1] + 0x3BB;
    sp10[3] = sp10[1] + 0x45E;
    var_v1 = a->tvTimer[si];
    if (sp10[0] >= a->tvTimer[si]) {
        a->tvSlot[si] = 2;
        temp_a0 = sp10[0];
        var_v1 = (var_v1 <= temp_a0) ? (var_v1 << 12) : (temp_a0 << 12);
        a->tvV[si] = fx_q12_mul(var_v1 / temp_a0, 0x19) - 0x20;
    } else {
        if (var_v1 < sp10[1]) a->tvSlot[si] = 2;
        else if (var_v1 < sp10[2] || var_t0 == 0 || var_v1 >= sp10[3])
            a->tvSlot[si] = 3;
        else a->tvSlot[si] = 2;
    }
    return a->tvTimer[si] >= arg2;
}

/* func_800D84C0 — the rolling-brightness segment (map4_s03.c:1101-1131) */
static int sh_tv_84C0(Sh1xPropAnim *a, int si, int arg1, int arg2, int dtRaw) {
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg2;
    a->tvU[si] = 0;
    switch (arg1) {
        case 0: default:
            a->tvSlot[si] = 5;
            /* (FP_TO(timer % Q12(2/3), 12) / Q12(2/3)) >> 6; Q12(2/3)=2730 */
            a->tvV[si] = (int)(((int64_t)(a->tvTimer[si] % 2730) << 12) / 2730) >> 6;
            if (a->tvV[si] > 24 && a->tvV[si] < 29) a->tvV[si] = 32;
            break;
        case 1:
            a->tvSlot[si] = 5;
            a->tvU[si] = sh_tv_lcg(a, dtRaw) % 6;
            a->tvV[si] = 32;
            break;
    }
    return !(a->tvTimer[si] < a->tvDur[si]);
}

/* func_800D85E4 — the blank hold slot 15 (map4_s03.c:1133-1145)        */
static int sh_tv_85E4(Sh1xPropAnim *a, int si, int arg1, int dtRaw) {
    (void)dtRaw;
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg1;
    a->tvSlot[si] = 15; a->tvV[si] = 0; a->tvU[si] = 0;
    return a->tvTimer[si] >= a->tvDur[si];
}

/* func_800D8874 — the pattern-change interval (map4_s03.c:1242-1251):
 * Q12_MULT_PRECISE(Q12(0.5), Q12_FRACT(lcg)) + Q12(1.0) = 1.0..1.5 s   */
static int sh_tv_8874(Sh1xPropAnim *a, int si, int dtRaw) {
    int temp2 = sh_tv_lcg(a, dtRaw) & 0xFFF;      /* Q12_FRACT */
    return fx_q12_mul(2048, temp2) + 4096;
}

/* func_800D87AC — the picture-pattern random walk (map4_s03.c:1197-1240) */
static int sh_tv_87AC(Sh1xPropAnim *a, int si, int dtRaw) {
    int cond = 0, temp;
    if (a->tvTimer[si] == 0) {
        cond = 1;
        a->tvPatT[si] = sh_tv_8874(a, si, dtRaw);
    } else if (a->tvTimer[si] >= a->tvPatT[si]) {
        cond = 1;
        a->tvPatT[si] += sh_tv_8874(a, si, dtRaw);
    }
    if (cond) {
        temp = sh_tv_lcg(a, dtRaw) & 0xFFF;       /* Q12_FRACT */
        if (temp < 1228) a->tvPat[si] = 0;            /* Q12(0.3f)  */
        else if (temp < 2048) a->tvPat[si] = 1;       /* Q12(0.5f)  */
        else if (temp < 3153) a->tvPat[si] = 2;       /* Q12(0.77f) */
        else if (temp < 3399) a->tvPat[si] = 3;       /* Q12(0.83f) */
        else a->tvPat[si] = 4;
    }
    return a->tvPat[si];
}

/* func_800D8620 — the wobble/picture slots (map4_s03.c:1147-1195)      */
static int sh_tv_8620(Sh1xPropAnim *a, int si, int arg1, int arg2, int dtRaw) {
    if (a->tvTimer[si] == 0) a->tvDur[si] = arg2;
    if (arg1 == -1 /* NO_VALUE */) arg1 = sh_tv_87AC(a, si, dtRaw);
    switch (arg1 + 1) {
        default: case 0:
            a->tvSlot[si] = 1; a->tvU[si] = 0; a->tvV[si] = 0;
            break;
        case 2:
            a->tvSlot[si] = 1; a->tvU[si] = 50; a->tvV[si] = 24;
            break;
        case 3:
            a->tvSlot[si] = 1; a->tvU[si] = 128; a->tvV[si] = 0;
            break;
        case 4:
            a->tvU[si] = 0; a->tvSlot[si] = 4;
            /* FP_FROM(-(Q12_DIV(timer % Q12(1.5), Q12(1.5)) * 80), 12) - 108 */
            {
                int64_t z = ((int64_t)(a->tvTimer[si] % 6144) << 12) / 6144 * 80;
                a->tvV[si] = (int)((-z) >> 12) - 108;
            }
            break;
        case 5:
            a->tvSlot[si] = 1; a->tvU[si] = 0; a->tvV[si] = 0;
            a->tvV[si] = sh_tv_lcg(a, dtRaw) % 320;
            break;
    }
    return !(a->tvTimer[si] < a->tvDur[si]);
}

/* D_800CACA8 — the state-1 attract-sequence durations per screen
 * (map4_s03.c:603-614; the tracked near screen is index 9 = 0x4CC)     */
static const int sh_tv_caca8[10] = {
    0x00000B33, 0x00001E66, 0x00001999, 0x00001B33, 0x00002333,
    0x00000E66, 0x00001E66, 0x00001800, 0x00001CCC, 0x000004CC,
};

/* func_800D78F4 — master state 1, the power-on attract sequence
 * (map4_s03.c:616-695; screenIdx = the tracked screen index 9)          */
static int sh_tv_state1(Sh1xPropAnim *a, int si, int dtRaw) {
    int var_s0 = 0, var_s2 = 0;
    switch (a->tvSub[si]) {
        case 0: default:
            var_s0 = sh_tv_81FC(a, si, sh_tv_caca8[si] + 2048, dtRaw);
            break;
        case 1:  var_s0 = sh_tv_826C(a, si, 0, 409, dtRaw); break;
        case 2:  var_s0 = sh_tv_826C(a, si, 1, 409, dtRaw); break;
        case 3:  var_s0 = sh_tv_826C(a, si, 3, 955, dtRaw); break;
        case 4:  var_s0 = sh_tv_826C(a, si, 4, 546, dtRaw); break;
        case 5:  var_s0 = sh_tv_8620(a, si, 0, 6144, dtRaw); break;
        case 6:  var_s0 = sh_tv_826C(a, si, 2, 682, dtRaw); break;
        case 7:  var_s0 = sh_tv_8354(a, si, 1, 8192, dtRaw); break;
        case 8:  var_s0 = sh_tv_826C(a, si, 3, 1365, dtRaw); break;
        case 9:  var_s0 = sh_tv_84C0(a, si, 0, 9011, dtRaw); break;
        case 10: var_s0 = sh_tv_826C(a, si, 4, 1365, dtRaw); break;
        case 11: var_s0 = sh_tv_85E4(a, si, 409, dtRaw); break;
        case 12: var_s0 = sh_tv_826C(a, si, 3, 1365, dtRaw); break;
        case 13: var_s2 = sh_tv_84C0(a, si, 1, 2048, dtRaw); break;
    }
    a->tvTimer[si] += dtRaw;
    if (var_s0) { a->tvSub[si]++; a->tvTimer[si] = 0; }
    return var_s2;
}

/* func_800D7AE0 — master state 2, the channel-change noise walk
 * (map4_s03.c:697-830); durations (LCG>>5) + the per-state bases        */
static int sh_tv_state2(Sh1xPropAnim *a, int si, int dtRaw) {
    int var_s0 = 0, var_s2 = 0;
    switch (a->tvSub[si]) {
        case 0:  var_s0 = sh_tv_84C0(a, si, 0, (sh_tv_lcg(a, dtRaw) >> 5) + 0x1199, dtRaw); break;
        case 1:  var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 2:  var_s0 = sh_tv_8620(a, si, 1, (sh_tv_lcg(a, dtRaw) >> 5) + 0x1800, dtRaw); break;
        case 3:  var_s0 = sh_tv_826C(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 4:  var_s0 = sh_tv_8230(a, si, 0, (sh_tv_lcg(a, dtRaw) >> 5) + 0x2AA, dtRaw); break;
        case 5:  var_s0 = sh_tv_826C(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 6:  var_s0 = sh_tv_8230(a, si, 1, (sh_tv_lcg(a, dtRaw) >> 5) + 0xAAA, dtRaw); break;
        case 7:  var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 8:  var_s0 = sh_tv_8230(a, si, 2, (sh_tv_lcg(a, dtRaw) >> 5) + 0x1000, dtRaw); break;
        case 9:  var_s0 = sh_tv_826C(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 10: var_s0 = sh_tv_8230(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0xAAA, dtRaw); break;
        case 11: var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 12: var_s0 = sh_tv_8230(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x2AA, dtRaw); break;
        case 13: var_s0 = sh_tv_8230(a, si, 5, (sh_tv_lcg(a, dtRaw) >> 5) + 0xAAA, dtRaw); break;
        case 14: var_s0 = sh_tv_826C(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 15: var_s0 = sh_tv_8230(a, si, 6, (sh_tv_lcg(a, dtRaw) >> 5) + 0x2AA, dtRaw); break;
        case 16: var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 17: var_s0 = sh_tv_8230(a, si, 7, (sh_tv_lcg(a, dtRaw) >> 5) + 0xD55, dtRaw); break;
        case 18: var_s0 = sh_tv_826C(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 19: var_s0 = sh_tv_8230(a, si, 6, (sh_tv_lcg(a, dtRaw) >> 5) + 0xAAA, dtRaw); break;
        case 20: var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x555, dtRaw); break;
        case 21: var_s0 = sh_tv_8230(a, si, 8, (sh_tv_lcg(a, dtRaw) >> 5) + 0x1555, dtRaw); break;
        case 22: var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x444, dtRaw); break;
        case 24: var_s0 = sh_tv_8620(a, si, 2, (sh_tv_lcg(a, dtRaw) >> 5) + 0x1800, dtRaw); break;
        case 25: var_s0 = sh_tv_85E4(a, si, (sh_tv_lcg(a, dtRaw) >> 5) + 0x199, dtRaw); break;
        case 26: var_s0 = sh_tv_826C(a, si, 4, (sh_tv_lcg(a, dtRaw) >> 5) + 0x444, dtRaw); break;
        case 23: case 27:
            var_s0 = sh_tv_826C(a, si, 3, (sh_tv_lcg(a, dtRaw) >> 5) + 0x2AA, dtRaw); break;
        case 28:
            var_s2 = sh_tv_8620(a, si, 0, (sh_tv_lcg(a, dtRaw) >> 5) + 0x1800, dtRaw); break;
    }
    a->tvTimer[si] += dtRaw;
    if (var_s0) { a->tvTimer[si] = 0; a->tvSub[si] += 1; }
    return var_s2;
}

/* func_800D7F1C — master state 3, the ON program walk (map4_s03.c:
 * 832-962): clip segments (var_s0) finish -> JUMP to a random checkpoint
 * (LCG % 17) * 10; static segments (var_s2) finish -> the next entry.  */
static void sh_tv_state3(Sh1xPropAnim *a, int si, int dtRaw) {
    int var_s0 = 0, var_s2 = 0;
    switch (a->tvSub[si]) {
        case 0: default: var_s0 = sh_tv_8620(a, si, -1, 0xAAA, dtRaw); break;
        case 0x0A: var_s0 = sh_tv_8620(a, si, -1, 0xAAA, dtRaw); break;
        case 0x14: var_s0 = sh_tv_8620(a, si, -1, 0xD55, dtRaw); break;
        case 0x1E: var_s0 = sh_tv_8620(a, si, -1, 0x1000, dtRaw); break;
        case 0x28: var_s0 = sh_tv_8620(a, si, -1, 0x12AA, dtRaw); break;
        case 0x32: var_s0 = sh_tv_8620(a, si, -1, 0x1555, dtRaw); break;
        case 0x3C: var_s0 = sh_tv_8354(a, si, 0, 0x1AAA, dtRaw); break;
        case 0x46: var_s0 = sh_tv_8354(a, si, 0, 0x1AAA, dtRaw); break;
        case 0x50: var_s2 = sh_tv_826C(a, si, 4, 0x3BB, dtRaw); break;
        case 0x51: var_s0 = sh_tv_8230(a, si, 0, 0x2AA, dtRaw); break;
        case 0x5A: var_s2 = sh_tv_826C(a, si, 3, 0x444, dtRaw); break;
        case 0x5B: var_s0 = sh_tv_8230(a, si, 1, 0xAAA, dtRaw); break;
        case 0x64: var_s2 = sh_tv_826C(a, si, 4, 0x444, dtRaw); break;
        case 0x65: var_s0 = sh_tv_8230(a, si, 2, 0x1000, dtRaw); break;
        case 0x6E: var_s2 = sh_tv_826C(a, si, 3, 0x444, dtRaw); break;
        case 0x6F: var_s0 = sh_tv_8230(a, si, 3, 0xAAA, dtRaw); break;
        case 0x78: var_s2 = sh_tv_826C(a, si, 4, 0x444, dtRaw); break;
        case 0x79: var_s2 = sh_tv_8230(a, si, 4, 0x2AA, dtRaw); break;
        case 0x7A: var_s0 = sh_tv_8230(a, si, 5, 0xAAA, dtRaw); break;
        case 0x82: var_s2 = sh_tv_826C(a, si, 3, 0x555, dtRaw); break;
        case 0x83: var_s0 = sh_tv_8230(a, si, 6, 0x2AA, dtRaw); break;
        case 0x8D: var_s0 = sh_tv_8230(a, si, 7, 0xD55, dtRaw); break;
        case 0x96: var_s2 = sh_tv_826C(a, si, 3, 0x555, dtRaw); break;
        case 0x97: var_s0 = sh_tv_8230(a, si, 6, 0xAAA, dtRaw); break;
        case 0x8C: case 0xA0: var_s2 = sh_tv_826C(a, si, 4, 0x555, dtRaw); break;
        case 0xA1: var_s0 = sh_tv_8230(a, si, 8, 0x1000, dtRaw); break;
    }
    a->tvTimer[si] += dtRaw;
    if (var_s2) { a->tvSub[si]++; a->tvTimer[si] = 0; }
    if (var_s0) {
        a->tvSub[si] = (sh_tv_lcg(a, dtRaw) % 17) * 10;
        a->tvTimer[si] = 0;
    }
}

/* v39: sharedFunc_800CBA4C_1_s02 (water.c:20-68) VERBATIM — the droplet
 * spawn/respawn. arg1=2 (initial spawn: a RANDOM segment + the scatter
 * along the heading); arg1=3 (respawn at segment arg2, NO scatter).
 * The engine stores the segment in wfSel>>2 (field_C.s_1.field_0),
 * the position-along in wfAlong (field_10.s_0.field_0), the flow speed
 * in wfVy (field_10.s_0.field_2). Rng_GenerateUInt(a,b) = a + Rng%(b-a+1)
 * (rng.c); Math_Sin/Cos = the verbatim LUT (sh_sin_q12/sh_cos_q12). */
static void sh_wf_spawn(Sh1xPropAnim *a, int q, int arg1, int arg2) {
    int var_s2 = arg2;
    if (arg1 == 2) {
        var_s2 = (int)(sh_rng_next() % a->wfSegCount);         /* :30 */
        a->wfAlong[q] = (int)(sh_rng_next() % a->wfSeg[var_s2].len); /* :31 */
    } else {
        var_s2 = var_s2 % a->wfSegCount;                        /* :35 */
        a->wfAlong[q] = 0;                                      /* :36 */
    }
    a->wfX[q] = a->wfSeg[var_s2].x;                            /* :39 */
    a->wfY[q] = a->wfSeg[var_s2].y;                            /* :40 */
    a->wfZ[q] = a->wfSeg[var_s2].z;                            /* :41 */
    if (a->wfSeg[var_s2].horiz) {
        if (arg1 == 2) {
            a->wfX[q] += (int)(((int64_t)a->wfAlong[q] *
                    sh_sin_q12(a->wfSeg[var_s2].heading)) >> 12); /* :47 */
            a->wfZ[q] += (int)(((int64_t)a->wfAlong[q] *
                    sh_cos_q12(a->wfSeg[var_s2].heading)) >> 12); /* :48 */
        }
        /* :51 — (field_6c * Rng_GenerateUInt(96, 159)) >> 7             */
        a->wfVy[q] = (int)(((int64_t)a->wfSeg[var_s2].flowBase *
                (96 + (sh_rng_next() % 64))) >> 7);
    } else {
        if (arg1 == 2) a->wfY[q] += a->wfAlong[q];              /* :57 */
        a->wfVy[q] = 112 + (int)(sh_rng_next() % 32);           /* :60 */
        a->wfVyAcc[q] = 0;                                      /* :61 */
    }
    /* :64-67 — (Rng%3 ? Rng%3+1 : 0) + segment*4 (the sprite selector) */
    {
        int t = (int)(sh_rng_next() % 3);
        a->wfSel[q] = (t ? (t + 1) : 0) + (var_s2 * 4);
    }
    a->wfAlive[q] = 1;
}

/* v39: the school waterfall per-tick — the PLAYER_IN_MAP_CHUNK(-1,-2)
 * gate (map1_s02.c:1537-1562: spawn on entering the chunk with the
 * drain flag set, despawn on leaving — the engine's camera stands in
 * for the player, the waterRipple precedent) + the VERBATIM spawn
 * (water.c:70-92), the droplet advance (water.c:154-180 horizontal /
 * 326-340 vertical) and the surface scroll (water.c:702-707 — the
 * scroll advance runs after the func_9C draw in the game; the engine's
 * tick/draw split advances it in the tick — a documented one-frame
 * scroll lead of dt*scrollSpd ~ 0.0017 m).
 * MAP_CHUNK_IDX(pos) = trunc(pos/40m) + sign (game.h:41-42) on the
 * GAME-frame camera position (engine x = game x, game z = -engine z);
 * MAP_CHUNK_IDX_FROM_GRID(n) = n>=0 ? n+1 : n (game.h:44-46).
 * dt derives from the SESSION clock (the animsLastSessionT discipline
 * — v38's fix class; wfLastT is the waterfall's own base so the sync
 * and this tick stay independent).                                 */
static void sh1x_waterfall_tick(Sh1x *sx, const CamPose *cam,
                                 double sessionT) {
    if (!sx || !cam) return;
    for (int i = 0; i < sx->nAnims; i++) {
        Sh1xPropAnim *a = &sx->anims[i];
        if (a->driver != 22 || !a->wfHasStream) continue;
        int camXgame = (int)(cam->pos.x * 4096.0f);
        int camZgame = (int)(-cam->pos.z * 4096.0f);
        int idxX = camXgame / 163840 + (camXgame > 0 ? 1 : -1);
        int idxZ = camZgame / 163840 + (camZgame > 0 ? 1 : -1);
        int gateX = (a->chunkGate[0] >= 0) ? a->chunkGate[0] + 1
                                           : a->chunkGate[0];
        int gateZ = (a->chunkGate[1] >= 0) ? a->chunkGate[1] + 1
                                           : a->chunkGate[1];
        int inChunk = (idxX == gateX && idxZ == gateZ);
        if (getenv("FOGPOC_WFDBG"))
            fprintf(stderr,
                    "WFDBG tick t=%.3f cam=(%.2f,%.2f,%.2f) chunk=(%d,%d) "
                    "gate=(%d,%d) in=%d gated=%d seeded=%d drops=%d\n",
                    sessionT, cam->pos.x, cam->pos.y, cam->pos.z,
                    idxX, idxZ, gateX, gateZ, inChunk, a->gated,
                    a->seeded, a->wfDrops);
        if (!inChunk || a->gated) {
            /* the despawn (water.c:94-107 / map1_s02.c:1550-1557)      */
            if (a->seeded) {
                for (int q = 0; q < 16; q++) a->wfAlive[q] = 0;
                a->seeded = 0;
                a->wfSurfaceOn = 0;      /* D_800C4414 &= ~(1 << 3)     */
            }
            a->wfLastT = sessionT;
            continue;
        }
        double dt = sessionT - a->wfLastT;
        if (dt < 0) dt = 0;
        if (dt > 0.1) dt = 0.1;         /* clamp like the env tick       */
        a->wfLastT = sessionT;
        const int dtRaw = (int)(dt * 4096.0);
        if (!a->seeded) {
            a->seeded = 1;              /* sharedFunc_800CBC98         */
            a->wfSurfaceOn = 1;         /* D_800C4414 |= 1 << 3        */
            for (int q = 0; q < a->wfDrops; q++)
                sh_wf_spawn(a, q, 2, 0);              /* water.c:75-84  */
            for (int sgi = 0; sgi < a->wfSegCount; sgi++)
                a->wfScroll[sgi] = 0;                /* water.c:86-89  */
        }
        /* the surface scroll (water.c:702-707)                         */
        for (int sgi = 0; sgi < a->wfSegCount; sgi++) {
            a->wfScroll[sgi] += (int)(((int64_t)dtRaw *
                    a->wfSeg[sgi].scrollSpd) >> 12);
            while (a->wfScroll[sgi] >= a->wfSeg[sgi].tileLen)
                a->wfScroll[sgi] -= a->wfSeg[sgi].tileLen;
        }
        /* the droplet advance                                            */
        for (int q = 0; q < a->wfDrops; q++) {
            if (!a->wfAlive[q]) continue;
            int idx0 = a->wfSel[q] >> 2;               /* water.c:154  */
            if (idx0 < 0 || idx0 > 2) idx0 = 0;
            if (a->wfSeg[idx0].horiz) {
                /* water.c:158-180 VERBATIM                                */
                int temp_s4 = (int)(((int64_t)dtRaw *
                        a->wfVy[q]) >> 12);
                if (a->wfAlong[q] + temp_s4 < a->wfSeg[idx0].len) {
                    a->wfX[q] += (int)(((int64_t)temp_s4 *
                            sh_sin_q12(a->wfSeg[idx0].heading)) >> 12);
                    a->wfZ[q] += (int)(((int64_t)temp_s4 *
                            sh_cos_q12(a->wfSeg[idx0].heading)) >> 12);
                } else if (a->wfAlong[q] + temp_s4 >=
                        a->wfSeg[idx0].len + a->wfSeg[idx0].rampHalf) {
                    sh_wf_spawn(a, q, 3, idx0 + 1);     /* water.c:167  */
                    continue;
                } else if (a->wfAlong[q] < a->wfSeg[idx0].len) {
                    int d = a->wfSeg[idx0].len - a->wfAlong[q];
                    a->wfX[q] += (int)(((int64_t)d *
                            sh_sin_q12(a->wfSeg[idx0].heading)) >> 12);
                    a->wfZ[q] += (int)(((int64_t)d *
                            sh_cos_q12(a->wfSeg[idx0].heading)) >> 12);
                }
                a->wfAlong[q] += temp_s4;              /* water.c:180  */
            } else {
                /* water.c:328-340 — the vertical fall (map1_s03's drain
                 * cutscene). W117: the engine's g_GravitySpeed is
                 * Q12_MULT(vCount, 10419) (game_main.c:294) — 1337 at
                 * vCount 526 (the 30 Hz tick), 2675 at vCount 1052 (the
                 * V_BLANKS_MAX stall frame) — the SAME law the glass and
                 * drool twins already carry (GLASS_GRAVITY30/_STALL,
                 * DROOL_GRAVITY/_STALL). Derive it from this frame's
                 * dtRaw (g_DeltaTime = Q12_MULT(vCount, 1063)): the
                 * stall frame's dtRaw 273 => gravity 2675; the normal
                 * 136 => 1337. The old hard-coded 1337 accelerated the
                 * stall frame's droplets at half the engine's rate. */
                int wfGrav = (dtRaw > 204) ? 2675 : 1337;
                a->wfVyAcc[q] += (wfGrav * a->wfVy[q]) >> 7;
                if (a->wfVyAcc[q] > 24576) a->wfVyAcc[q] = 24576;
                int temp_s4 = (int)(((int64_t)dtRaw *
                        a->wfVyAcc[q]) >> 12);
                if (a->wfAlong[q] + temp_s4 >=
                        a->wfSeg[idx0].len + a->wfSeg[idx0].rampHalf) {
                    sh_wf_spawn(a, q, 3, idx0 + 1);
                    continue;
                }
                a->wfAlong[q] += temp_s4;
                a->wfY[q] += temp_s4;
            }
        }
    }
}

static void sh1x_anims_tick(Sh1x *sx, double dt, const v3 *camGltf) {
    /* FOGPOC_ANIMDBG (S20): the per-tick driver-state proof — one line per
     * anim whenever the state MOVED (rawVy/rwVy/cur/master differ from the
     * last print). The camera-independent animation evidence. */
    static double lastPrint = -1;
    if (getenv("FOGPOC_ANIMDBG") && sx->animsLastSessionT != lastPrint) {
        lastPrint = sx->animsLastSessionT;
        for (int ai = 0; ai < sx->nAnims; ai++) {
            const Sh1xPropAnim *a = &sx->anims[ai];
            fprintf(stderr, "ANIMDBG t=%.3f drv=%d obj=%s rawVy=%d rawVel=%d "
                    "cur=(%.3f,%.3f,%.3f) master=%d kick=%d gated=%d "
                    "fl=(%d,%d,%d,%d)\n",
                    sx->animsLastSessionT, a->driver, a->object,
                    a->rawVy, a->rawVel, a->cur[0], a->cur[1], a->cur[2],
                    a->mvMaster, a->kickPhase, a->gated,
                    a->flAmp, a->flT0, a->flPer0, a->flT1);
        }
    }
    const int dtRaw = (int)(dt * 4096.0);
    /* v48 (A16-4): the engine's ride block is an ELSE-IF chain
     * (map6_s04_2.c:3493-3508): when the FERRIS rect matches
     * (!Get(452) && PLAYER_NEAR_POS(vx,8,20) && PLAYER_NEAR_POS(vz,-28,22)
     * && AABB) the LISSAJOUS update is SKIPPED that frame — and vice
     * versa. The port ticked both rides independently, so inside the
     * rects' overlap strip (engine vx in (-12,4) AND vz in (-50,-44), a
     * ~16x6 m band) it advanced BOTH rides where the engine advances
     * only the ferris. Pre-scan: did any ferris (driver 14) pass its
     * full gate set this tick (event gate + rect)? */
    int ferrisFired = 0;
    for (int i = 0; i < sx->nAnims && !ferrisFired; i++) {
        const Sh1xPropAnim *fa = &sx->anims[i];
        if (fa->driver != 14 || !anim_gate_on(sx, fa)) continue;
        /* mirror the main loop's dgNear contract: the rect freeze only
         * applies when BOTH dgNear is set AND the camera is known —
         * otherwise the ferris updates unconditionally and fires. */
        if (!fa->dgNear || !camGltf) { ferrisFired = 1; break; }
        int exq = (int)(camGltf->x * 4096.0f);
        int ezq = (int)(-camGltf->z * 4096.0f);
        int dx = exq - fa->dgBaseXQ12;
        int dz = ezq - fa->dgBaseZQ12;
        int nearX = (dx >= 0) ? (dx < fa->dgTolXQ12) : (-dx < fa->dgTolXQ12);
        int nearZ = (dz >= 0) ? (dz < fa->dgTolZQ12) : (-dz < fa->dgTolZQ12);
        if (nearX && nearZ) ferrisFired = 1;
    }
    for (int i = 0; i < sx->nAnims; i++) {
        Sh1xPropAnim *a = &sx->anims[i];
        a->gated = !anim_gate_on(sx, a);
        if (a->gated) {
            if (a->driver == 11)
                g_sh1xLightFlicker = 1.0f;  /* fresh: Q12(1.0) identity */
            /* v32 (S18): the waterfall despawns when the gate closes
             * (map1_s02.c:1550-1557 — leaving chunk (-1,-2) runs
             * sharedFunc_800CBD58_1_s02; the tick's gate-continue skips
             * gated anims, so the clear lives HERE) */
            if (a->driver == 22 && a->seeded) {
                for (int q = 0; q < 16; q++) a->wfAlive[q] = 0;
                a->seeded = 0;
            }
            continue;        /* engine: the update loop is gated */
        }
        if (a->sharedLeader >= 0) continue;  /* follower: leader's state */
        /* v48 (A16-4): the engine's else-if — when the ferris branch
         * ran this frame the lissajous update does not run at all
         * (its angle D_800EBB36 freezes, exactly like the rect miss). */
        if (a->driver == 15 && ferrisFired) continue;
        /* v44 (C-6): the driveGate proximity freeze. The engine runs the
         * ferris/lissajous update ONLY inside its two PLAYER_NEAR_POS
         * rects (map6_s04_2.c:3493-3508 — ferris |vx-8|<20 ∧ |vz+28|<22,
         * lissajous |vx+16|<20 ∧ |vz+64|<20, STRICT < per game.h:67-69)
         * AND its AABB screen test; the WorldObjects_Adds live INSIDE
         * those funcs (:3817-3845) — a gated ride does not advance AT
         * ALL (no master tick, no pendulum RNG draws). The port has no
         * player — the CAMERA stands in (engine coords: x identity,
         * z = -glTF z, ipd2gltf.py:6921-6923), tested in Q12 raw counts
         * like the engine. FREEZE the tick only (the drawn state holds —
         * on re-entry the phase differs from the engine's frozen frame
         * only by the port's always-draw contract); the DRAW stays
         * unconditional (the engine's gated-ADD — ride NOT drawn at all
         * when outside — is the separate design question C-U1). The
         * AABB-visible sub-gate is NOT ported (a camera-frustum test the
         * port's fixed-camera framing cannot reproduce). DESIGN FLAG:
         * cabin parity g_WorldObject7[(D_800EBB34+i)&1] (map6_s04_2.c:
         * 3838) stays UNMODELED — the port draws BOTH cabin models at
         * all 5 arms (the t=0 layout, permanent); modeling it would hide
         * half the drawn cabins, a draw-side change that belongs with
         * C-U1's always-draw contract (left to the primary agent). */
        if (a->dgNear && camGltf) {
            int exq = (int)(camGltf->x * 4096.0f);   /* engine Q12 vx */
            int ezq = (int)(-camGltf->z * 4096.0f);  /* engine z=-glTF z */
            int dx = exq - a->dgBaseXQ12;
            int dz = ezq - a->dgBaseZQ12;
            int nearX = (dx >= 0) ? (dx < a->dgTolXQ12)
                                  : (-dx < a->dgTolXQ12);
            int nearZ = (dz >= 0) ? (dz < a->dgTolZQ12)
                                  : (-dz < a->dgTolZQ12);
            if (!(nearX && nearZ))
                continue;    /* outside the rect: the ride update FREEZES */
        }
        switch (a->driver) {
        case 0: {  /* spinRng / spinConst — map0_s00_2.c:1238,
                    * map1_s02.c:1564-1570, map1_s05.c:383-387: the
                    * accumulator is the engine's RAW Q12 angle count
                    * (D_800E3AAC.vz / g_ObjRotC[i].vz / g_WorldObject[i]
                    * .rotation.vy) and the increment is
                    * Q12_MULT_PRECISE(g_DeltaTime, rate) with the per-frame
                    * >>12 truncation — rate = Q12_ANGLE(rngBase) -
                    * (Rng_Rand16() & mask); spinConst (map1_s05.c:383-387)
                    * carries ONLY rate = Q12_ANGLE(rate) — v27.2 (B-2): no
                    * parse-default RNG poisoning for rate-only entries.
                    * V44 C-7: was float-degree accumulation ((float)dt*deg
                    * — the ~0.13 counts/frame truncation residue at
                    * -90deg/s compounded into a visible phase drift). */
            int rateRaw;
            if (a->hasRng) {
                rateRaw = fx_q12_angle(a->rngBase);
                if (a->rngMask)
                    rateRaw -= (int)(sh_rng_next() & a->rngMask);
            } else {
                rateRaw = fx_q12_angle(a->rate);
            }
            /* cur[axis] holds the RAW Q12 angle count (bind init above) */
            a->cur[a->axis] +=
                (float)((int)(((int64_t)dtRaw * rateRaw) >> 12));
            break;
        }
        case 1: {  /* fanArray — map4_s02.c:131,140-149 VERBATIM: per-fan
                    * raw angle D_800ED8B0[i]; tmp0 = Q12_MULT_PRECISE(
                    * dt, Q12_ANGLE(90)); i < 7 -= tmp0, i >= 7 += tmp0
                    * (v27.2 (B-9): the ±split was missing; one shared
                    * master made all 16 fans spin the same way). */
            int tmp0 = (int)(((int64_t)dtRaw * 1024) >> 12);
            for (int q = 0; q < a->count && q < 16; q++)
                a->fanAng[q] += (q < a->fanSplit) ? -tmp0 : tmp0;
            break;
        }
        case 3: {  /* translate/MOVACHES — map5_s03_2.c:712 placement
                    * (104.2225, -0.1683, 60.0667) static at engine-fresh
                    * (the shelf WorldObjects_Add carries the PLACEMENT
                    * pose; only the cutscene cases move it). v27.2 (B-4):
                    * cur[2] starts at the authored pos (was 0 — a ~60m
                    * teleport on tick 1); the crawl is cutscene/demo-only
                    * and CLAMPS at Q12(60.44f) = 247,562 raw
                    * (map5_s03_2.c:676-681; step-5 trigger vz >
                    * Q12(60.35f) = 247,193, :667). The old clamp 0x3C720
                    * = 247,584 = 60.4453125 m is the flag-389 RESTING
                    * pose Q12(60.4454f) (map5_s03_2.c:728) — 22 raw
                    * counts (5.4 mm) PAST the crawl clamp; 60.35/60.44
                    * are executable literals in the if-chain, not the
                    * "wrong guesses" the v27 comment claimed. */
            if (g_animsDemo) {
                float z = a->cur[2] + (float)dt * 0.14f;
                float clampM = (float)247562 / 4096.0f;  /* Q12(60.44f), map5_s03_2.c:676-681 */
                if (z > clampM) z = clampM;
                a->cur[2] = z;
            }
            break;
        }
        case 4: {  /* doorRattle — map1_s01.c:1229-1290 VERBATIM in raw
                    * Q12 angle units, one discrete step per 30Hz frame.
                    * v27 fixes (vs v26): the D>0 guard on the vy>0
                    * branch, the D>=8 && 1-in-4 stop, Rng(0,3)=%4, and
                    * the bounce limit is the RAW -20 (Q12_ANGLE(-1.8f)
                    * truncates to -20), not -1.8 degrees. */
            a->mvTimer += (float)(dt * 30.0);
            int steps = 0;
            while (a->mvTimer >= 1.0f && steps < 8) {
                a->mvTimer -= 1.0f; steps++;
                if (a->rawVel == 0 && (sh_rng_next() & 31) == 0)
                    a->rawVel = -(2 + (int)(sh_rng_next() & 7)); /*Rng(2,9)*/
                if (a->rawVel != 0) {
                    if (a->rawVel == 1 || a->rawVel == -1)
                        a->rawVy += a->rawVel;      /* engine adds twice */
                    a->rawVy += a->rawVel;
                    if (a->rawVel > 0) {
                        if (a->rawVy > 0) {
                            a->rawVy = 0;
                            if (a->rawVel >= 8 && (sh_rng_next() & 3) == 0)
                                a->rawVel = 0;
                            else
                                a->rawVel = (int)(sh_rng_next() & 3)
                                            - a->rawVel + 1;
                            if (a->rawVel > 0) a->rawVel = 0; /* MIN(D,0) */
                        }
                    } else if (a->rawVy < -20) {
                        a->rawVel = ~(int)(sh_rng_next() & 3) - a->rawVel;
                        if (a->rawVel < 1) a->rawVel = 1;     /* MAX(D,1) */
                    }
                }
            }
            break;
        }
        case 5: {  /* dampedSwing — map2_s00.c:1937-1943 VERBATIM in raw
                    * Q12 units: angVel += dt*Q12(-0.0277) floored at
                    * Q12(-0.0137) (MAX); vy += dt*angVel; vy floored at
                    * Q12(-0.02222f) = -91 raw = Q12_ANGLE(-8.0f) — the
                    * drawbridge rests at -8 deg (map2_s00.c:1942-1946;
                    * the v26 'truncates to 0' reading was the Q12/Q12_ANGLE
                    * mixup, fixed with the v27.2 ripper). */
            a->rawVel += (int)(((long long)dtRaw * a->rawAngAccel) >> 12);
            if (a->rawVel < a->rawAngVelFloor) a->rawVel = a->rawAngVelFloor;
            a->rawVy += (int)(((long long)dtRaw * a->rawVel) >> 12);
            if (a->rawVy < a->rawVyFloor) a->rawVy = a->rawVyFloor;
            break;
        }
        case 8: {  /* kickSwing — map1_s03.c:1956-1999 VERBATIM in raw
                    * units, one discrete step per 30Hz frame (the kick
                    * velocity is added PER FRAME, no dt multiply).
                    * v27.2 (B-7): when the halving bounce ends (vel==0)
                    * the door rests at the flag-106 settle pose
                    * Q12_ANGLE(-157.4f) = -1790 raw (map1_s03.c:1994). */
            if (a->kickPhase == 0) {
                if (g_animsDemo) {       /* the cutscene state-6 kick fires */
                    a->rawVel = a->rawKickVel;
                    a->kickPhase = 1;
                } else break;
            }
            a->mvTimer += (float)(dt * 30.0);
            int steps = 0;
            while (a->mvTimer >= 1.0f && steps < 8) {
                a->mvTimer -= 1.0f; steps++;
                a->rawVy += a->rawVel;
                if (a->rawVel == a->rawKickVel) {       /* initial kick */
                    if (a->rawVy < a->rawOpenLimit) {
                        a->rawVy = a->rawOpenLimit;
                        a->rawVel = a->rawRebound;
                    }
                } else if ((a->rawVy < a->rawOpenLimit && a->rawVel < 0) ||
                           (a->rawVy >= a->rawBounceHi && a->rawVel > 0)) {
                    int t = -a->rawVel >> 1;
                    a->rawVel = t;
                    if (t == 1 || t == -1) a->rawVel = 0;
                }
                if (a->rawVel == 0 && a->kickPhase == 1) {
                    /* v48 (A16-3): the engine sets flag 106 on the frame
                     * the halving ends (map1_s03.c:1977-1988) but applies
                     * the settle pose vy = Q12_ANGLE(-157.4f) only on the
                     * NEXT frame via the else-if flag branch (:1992-1996).
                     * The old form snapped in the SAME step — one frame
                     * early. Phase 2 now applies the settle one step
                     * later, matching the engine's frame N / N+1 split. */
                    a->kickPhase = 2;
                } else if (a->rawVel == 0 && a->kickPhase == 2) {
                    a->rawVy = a->rawSettle;    /* rest: Q12_ANGLE(-157.4) */
                    a->kickPhase = 3;
                }
            }
            break;
        }
        case 9: {  /* gravityScatter — map7_s02_2.c:1167-1188 VERBATIM:
                    * one discrete step per 30Hz frame; the fall velocity
                    * D_800E9ED0 += g_GravitySpeed (= Q12_MULT(vCount,
                    * 10419) = 1337 raw at the 30Hz tick, vCount 526 —
                    * game_main.c:294; v27.2 (B-5): was 10419 = 7.8x),
                    * clamped Q12(5.0)=20480; PER-INSTANCE scatter
                    * (map7_s02_2.c:1179-1180): vy += Q12_MULT_PRECISE(dt,
                    * vel + FP_FROM(amp[i]*sin(ang[i]),12)); vz +=
                    * Q12_MULT_PRECISE(dt, FP_FROM(amp[i]*cos(ang[i]),12));
                    * floor: vy > 0 -> vy = 0 per bean. */
            if (a->kickPhase == 0) {
                if (g_animsDemo)          /* the bag cutscene case 13 fires */
                    a->kickPhase = 1;
                else break;
            }
            a->mvTimer += (float)(dt * 30.0);
            int steps = 0;
            while (a->mvTimer >= 1.0f && steps < 8) {
                a->mvTimer -= 1.0f; steps++;
                a->mvVel += (int)(((int64_t)526 * 10419) >> 12);
                if (a->mvVel > 20480) a->mvVel = 20480;
                for (int q = 0; q < a->count && q < 16; q++) {
                    int rateY = a->mvVel +
                        (int)(((int64_t)a->scatterAmp[q] *
                               sh_sin_q12(a->scatterAng[q])) >> 12);
                    int rateZ =
                        (int)(((int64_t)a->scatterAmp[q] *
                               sh_cos_q12(a->scatterAng[q])) >> 12);
                    a->liveVy[q] += (int)(((int64_t)dtRaw * rateY) >> 12);
                    a->liveVz[q] += (int)(((int64_t)dtRaw * rateZ) >> 12);
                    if (a->liveVy[q] > 0) a->liveVy[q] = 0; /* floor 0 */
                }
            }
            break;
        }
        case 11: { /* lightFlicker — map1_s05.c:371-396 VERBATIM (raw Q12):
                    * t0 ramp: t0*per0 >= Q12(SQUARE(8))=262144 -> reroll
                    * per0 = Rng(32,95), amp = Rng(32,63); envelope sp0 =
                    * Q12_MULT(amp, Sin(t1)); t1 advances; sp1 = (t1*per1)>>6
                    * wraps at Q12(1.0) with per1 reroll (Rng(32,95));
                    * intensity = Q12(1.35)=5529 + (((Q12(0.9)=3686 +
                    * Q12_MULT_PRECISE(sp0, Q12(0.6)=2457)) * Sin(sp1)) >> 15)
                    * (v27.2 (B-3): periods init 64/64 (0x40) — the v27
                    * zero-init never flickered — and the constants were
                    * 5534/2458). */
            a->flT0 += dtRaw;
            if (a->flT0 * a->flPer0 >= a->flRampThresh) {
                a->flT0 = 0;
                a->flPer0 = 32 + (int)(sh_rng_next() % 64);  /* Rng(32,95) */
                a->flAmp  = 32 + (int)(sh_rng_next() % 32);  /* Rng(32,63) */
            }
            int sp0 = (int)(((int64_t)a->flAmp *
                             sh_sin_q12(a->flT1)) >> 12);
            a->flT1 += dtRaw;
            int sp1 = (int)(((int64_t)a->flT1 * a->flPer1) >> 6);
            if (sp1 >= 4096) {
                a->flT1 = 0;
                a->flPer1 = 32 + (int)(sh_rng_next() % 64);
                sp1 &= 0xFFF;
            }
            int inten = 5529 /* Q12(1.35f) */
                      + (int)((long long)(
                          (3686 +
                           (int)(((long long)sp0 * 2457) >> 12)) *
                          sh_sin_q12(sp1)) >> 15);
            g_sh1xLightFlicker = (float)inten / 4096.0f;
            break;
        }
        case 13:  /* carouselSpin master — map6_s04_2.c:3550-3551:
                    * D_800ED5B6 = (dt*(D_800EBA30+D_800ED5B4)+m)&0xFFF;
                    * engine-fresh both speeds are 0 (static carousel);
                    * --anims-demo uses the post-Cybil D_800ED5B4=-122. */
            a->mvMaster = (a->mvMaster +
                          (int)(((long long)dtRaw *
                                 (g_animsDemo ? -122 : 0)) >> 12)) & 0xFFF;
            break;
        case 14: { /* ferrisWheel — map6_s04_2.c:3746-3845 VERBATIM raw:
                    * master += dt*Q12(45.511)=186413; wrap Q12(307.2);
                    * 4 tracked cabin pendulums: idle timer > 186413 &&
                    * (rand16 % 186413)+186413 < timer -> swing starts;
                    * vel += dt*Q12(-68.2667) floored -139810; angle
                    * += dt*vel; settle -93206; damping vel>>=1.
                    * W221 (R1-A2-F1): the ENGINE ticks this ONCE per frame
                    * — func_800E6CB8 is one call site (Map_WorldObjects
                    * Update's default case, map6_s04_2.c:3493-3497) over the
                    * file-scope ONE master D_800EBB30, ONE wrap counter
                    * D_800EBB34 and ONE pendulum set D_800EBB10[4]/
                    * D_800EBB20[4] (include/maps/map6/map6_s04.h:199-202).
                    * The 5 GLB families are 5 MODELS of that one system
                    * (the arm loop draws all 3 wheel models per arm
                    * :3821-3824 + ONE parity-selected cabin :3838), NOT 5
                    * independent tickers: the old per-family tick kept the
                    * masters in lockstep (identical adds) but gave every
                    * family its OWN pendulum set + its OWN sh_rng draws —
                    * 5x the engine's RNG rate (5 families x 4 slots vs the
                    * ONE update's 4) and 5 diverging pendulum sequences.
                    * Now only the leader (ferrisLead, the first driver-14
                    * anim — set at parse, sh1_scene.c) runs the engine's
                    * once-per-frame update and pushes the shared state to
                    * the followers, whose pose paths read the ONE set. */
            if (a->ferrisLead >= 0 && i != a->ferrisLead)
                break;   /* follower: the leader's ONE tick is the engine's */
            int add = (int)(((long long)dtRaw * 186413) >> 12);
            a->mvMaster += add;
            if (a->mvMaster > 1258291) {
                a->mvMaster -= 1258291;
                a->mvWrapCount++;
                for (int q = 3; q > 0; q--) {
                    a->mvPend[q] = a->mvPend[q - 1];
                    a->mvPendVel[q] = a->mvPendVel[q - 1];
                }
                a->mvPend[0] = 0; a->mvPendVel[0] = 0;
            }
            for (int q = 0; q < 4; q++) {
                if (a->mvPendVel[q] == 0) {
                    a->mvPend[q] += add;
                    if (a->mvPend[q] > 186413 &&
                        ((sh_rng_next() % 186413) + 186413) < a->mvPend[q])
                        a->mvPendVel[q]--;
                } else if (a->mvPend[q] > 0) {
                    a->mvPendVel[q] +=
                        (int)(((int64_t)dtRaw * -279620) >> 12);
                    if (a->mvPendVel[q] < -139810) a->mvPendVel[q] = -139810;
                    a->mvPend[q] +=
                        (int)(((int64_t)dtRaw * a->mvPendVel[q]) >> 12);
                    if (a->mvPend[q] < 0) {
                        if (a->mvPendVel[q] > -93206) {
                            a->mvPendVel[q] = 0; a->mvPend[q] = 0;
                        } else {
                            a->mvPendVel[q] >>= 1;
                        }
                    }
                } else {  /* v27.2 (B-6): the ENGINE's THIRD branch
                            * (map6_s04_2.c:3793-3811) — the RETURN swing
                            * (position <= 0): +68.2667 accel, CLAMP_HIGH
                            * +34.1334, settle at +22.7554, else halve.
                            * v27 shipped only 2 of the 3 branches. */
                    a->mvPendVel[q] +=
                        (int)(((int64_t)dtRaw * 279620) >> 12);
                    if (a->mvPendVel[q] > 139810) a->mvPendVel[q] = 139810;
                    a->mvPend[q] +=
                        (int)(((int64_t)dtRaw * a->mvPendVel[q]) >> 12);
                    if (a->mvPend[q] > 0) {
                        if (a->mvPendVel[q] < 93206) {
                            a->mvPendVel[q] = 0; a->mvPend[q] = 0;
                        } else {
                            a->mvPendVel[q] >>= 1;
                        }
                    }
                }
            }
            /* the shared-state push: the engine's ONE set (D_800EBB10/20/
             * BB30/BB34) readable from every family's pose path — the
             * cabins AND the wheels ride the same live values. */
            if (a->ferrisLead >= 0) {
                for (int m = 0; m < sx->nAnims; m++) {
                    Sh1xPropAnim *f = &sx->anims[m];
                    if (m == i || f->driver != 14) continue;
                    f->mvMaster = a->mvMaster;
                    f->mvWrapCount = a->mvWrapCount;
                    for (int q = 0; q < 4; q++) {
                        f->mvPend[q] = a->mvPend[q];
                        f->mvPendVel[q] = a->mvPendVel[q];
                    }
                }
            }
            break;
        }
        case 15:  /* lissajousOrbit — map6_s04_2.c:3856-3860 VERBATIM raw:
                    * A += dt*(Q12(0.197f)+1) = 807; B += dt*Q12(0.275f) */
            a->mvMaster  += (int)(((long long)dtRaw * 807) >> 12);
            a->mvMaster2 += (int)(((long long)dtRaw * 1126) >> 12);
            break;
        case 2: { /* tvNoise — map4_s03.c VERBATIM LCG + master/channel
                    * state machine + duration timers (see the helpers
                    * above for the full citations). v36: ALL TEN SCREENS
                    * tick (func_800D7718's loop map4_s03.c:555-559), each
                    * drawing its 3 paint LCG values per frame
                    * (temp_s6/spB0/temp_s4, map4_s03.c:1285-1287) in loop
                    * order — the shared LCG stream (D_800DB914/918) is
                    * consumed exactly at the engine's per-screen rate.
                    * The SCREEN QUAD PAINT itself is sh_tv_paint (below).
                    * W189: a dtRaw==0 frame skips the 3 paint draws too —
                    * the engine still paints, u0/u1/v0 all the SAME frozen
                    * LCG term (func_800D7394's g_DeltaTime gate,
                    * map4_s03.c:408); unreachable engine-side (the TV
                    * update is chunk-gated (3|4),1, map4_s03.c:1779-1782,
                    * away from the rifle freeze's dt=0 frames (2|3),3,
                    * map4_s03.c:104); PoC-side needs dt < ~0.24 ms — the
                    * one-frame approximation is deliberate.               */
            if (dtRaw == 0) break;   /* func_800D7808: g_DeltaTime == 0   */
            for (int si = 0; si < 10; si++) {
                /* func_800D7808 (map4_s03.c:562-596) over the master state */
                switch (a->tvChannel) {
                    case 0:  /* off: the screens run func_800D78D4 = 81FC(0) */
                        sh_tv_81FC(a, si, 0, dtRaw);
                        break;
                    case 1:  /* attract: per-screen func_800D78F4(a, i) */
                        if (sh_tv_state1(a, si, dtRaw))
                            a->tvDone[si] = 1;  /* field_21 = master state */
                        break;
                    case 2:  /* channel-change: func_800D7AE0            */
                        if (sh_tv_state2(a, si, dtRaw)) {
                            /* func_800D76BC(3): master -> 3 + ALL screens
                             * reset (func_800D7548 -> func_800D761C zeroes
                             * field_21/22/23/24/2C for EVERY screen)     */
                            a->tvChannel = 3;
                            for (int sj = 0; sj < 10; sj++) {
                                a->tvSub[sj] = 0; a->tvTimer[sj] = 0;
                                a->tvDone[sj] = 0;
                                a->tvPat[sj] = 0; a->tvPatT[sj] = 0;
                            }
                        }
                        break;
                    case 3:  /* on: func_800D7F1C                        */
                        sh_tv_state3(a, si, dtRaw);
                        break;
                }
                /* the paint LCG draws: func_800D88C8 draws 3 LCG values
                 * per screen per frame (temp_s6 / spB0 / temp_s4,
                 * map4_s03.c:1285-1287) — the u0 draw, the u1 draw and the
                 * v0 draw, in the engine's own evaluation order; the
                 * values are STORED (tvR1/R2/R3) for the render pass's
                 * UV windows (sh_tvpaint_collect).                        */
                {
                    const TvStyle *st_ = (sx->tvp.hasTv &&
                                         a->tvSlot[si] >= 0 &&
                                         a->tvSlot[si] < TV_STYLES)
                                        ? &sx->tvp.style[a->tvSlot[si]] : NULL;
                    int m1 = st_ ? (st_->ru + 1) : 1;
                    int m2 = st_ ? (st_->rv + 1) : 1;
                    a->tvR1[si] = sh_tv_lcg(a, dtRaw) % (m1 ? m1 : 1);
                    a->tvR2[si] = sh_tv_lcg(a, dtRaw) % (m1 ? m1 : 1);
                    a->tvR3[si] = sh_tv_lcg(a, dtRaw) % (m2 ? m2 : 1);
                }
            }
            /* FOGPOC_TVDBG (debug env, the FOGPOC_TICKDBG precedent):
             * the tracked near screen (index 9) state — the trace the T2
             * tick-match harness consumes.                              */
            if (getenv("FOGPOC_TVDBG"))
                fprintf(stderr,
                        "TVDBG ch=%d sub=%d t=%d dur=%d slot=%d u=%d v=%d "
                        "pat=%d patT=%d done=%d lcg=%08x/%08x\n",
                        a->tvChannel, a->tvSub[9], a->tvTimer[9], a->tvDur[9],
                        a->tvSlot[9], a->tvU[9], a->tvV[9], a->tvPat[9], a->tvPatT[9],
                        a->tvDone[9], a->lcgS1, a->lcgS2);
            break;
        }
        case 17: { /* rngWalk — map6_s03.c:375-444 VERBATIM (SITAI_NE:
                    * the corpse twitch; UNGATED ambient in chunk (1,0) —
                    * the ONLY idle-family driver that animates at
                    * engine-fresh). RNG draw order preserved incl. the
                    * engine's short-circuits.                            */
            int temp_a0 = (sh_rng_next() & a->rwMask) + a->rwBias;
            if (a->rwVelVy > 0 && a->rwVy > 0 && temp_a0 < a->rwVy)
                a->rwVelVy = -((int)(sh_rng_next() & 0x1) + 1);
            else if (a->rwVelVy < 0 && a->rwVy < 0 && temp_a0 < -a->rwVy)
                a->rwVelVy = (int)(sh_rng_next() & 0x1) + 1;
            else if (!a->rwVelVy || !(sh_rng_next() % 32))   /* Rng_GenerateInt(0, 0x1F) */
                a->rwVelVy = (int)(sh_rng_next() % 5) - 2;   /* Rng_GenerateInt(-2, 2) */
            /* step D_800DFEF0 by +-1 with prob Q8_FRACT(Rng) < (ABS(v)<<6)+0x40 */
            if ((sh_rng_next() & 0xFF) < ((abs(a->rwVelVy) << 6) + 0x40))
                a->rwVy += (a->rwVelVy <= 0) ? -1 : 1;
            /* rot.vy = D_800DFEF0 + 0x800 (the pose apply, case 17)     */
            temp_a0 = (int)(sh_rng_next() & 0x1F) + 0x10;
            if (a->rwVelVz > 0 && temp_a0 < (a->rwVz + abs(a->rwVy >> 1)))
                a->rwVelVz = -((int)(sh_rng_next() & 0x1) + 1);
            else if (a->rwVelVz == 0 || !(sh_rng_next() & 0x3F))
                a->rwVelVz = (int)(sh_rng_next() % 5) - 2;    /* (Rng%5)-2 */
            /* step D_800DFEF2 by +-1 with prob (Rng&0xFF) < (ABS(v)<<6)+0x60 */
            if ((sh_rng_next() & 0xFF) < ((abs(a->rwVelVz) << 6) + 0x60))
                a->rwVz += (a->rwVelVz <= 0) ? -1 : 1;
            if (a->rwVz < 0) a->rwVz = 0;                    /* MAX(0, ...) */
            /* pos.vz = D_800DFEF2 + Q12(19.7) (the pose apply)         */
            /* FOGPOC_RWDBG (debug env, FOGPOC_TICKDBG precedent): the
             * walker trace — the per-tick step is +-1 RAW Q12 unit
             * (0.088 deg / 0.24 mm), so a 1-tick pixel-diff is legitimately
             * sub-pixel; this line is the observable tick proof.        */
            if (getenv("FOGPOC_RWDBG"))
                fprintf(stderr,
                        "RWDBG vy=%d velVy=%d vz=%d velVz=%d "
                        "rot=%d posZ=%.4f\n",
                        a->rwVy, a->rwVelVy, a->rwVz, a->rwVelVz,
                        a->rwVy + a->rwRotBase,
                        (a->rwVz + a->rwVzBaseQ12) / 4096.0);
            break;
        }
        case 16: { /* slideDoor — sharedFunc_800D15F0_3_s01.h:341-353 VERBATIM
                    * (map3 hospital elevators, map7_s01/s02 rides):
                    * sharedData_800D4D0C_3_s01.vx = MIN(vx + dt*Q12(0.8),
                    * Q12(0.35)); g_WorldObject_Dr[i].position.vz +=
                    * Q12_MULT_PRECISE(dt, (i & 1) ? vx : -vx). The map7_s01
                    * local variant (:2081-2105) ramps dt*Q12(0.25) clamped
                    * Q12(0.1) — per-entry accel/speed. v27 shipped this
                    * driver mapped but with NO tick case (A_SWEEP §4b-1:
                    * 36 catalog entries sat frozen); engine-fresh they
                    * still rest at resetZ (the slide runs only in the
                    * elevator-arrival cutscene states 14-16 — the demo
                    * gate below stands in for the state machine).       */
            if (g_animsDemo) {
                int accelQ = (int)(a->kick * 4096.0f);
                int speedQ = (int)(a->rate * 4096.0f);
                a->slideVelRaw += (int)(((int64_t)dtRaw * accelQ) >> 12);
                if (a->slideVelRaw > speedQ) a->slideVelRaw = speedQ;
                /* V45 (E1-F1): floor the NEGATED product for the
                 * even-parity door, not negate the floored positive.
                 * The engine evaluates Q12_MULT_PRECISE(dt, -vx) =
                 * floor(dt*(-vx)/4096) directly (sharedFunc_800D15F0_3_s01
                 * .h:336, the i&1==0 branch); the old `-add` form is
                 * -floor(dt*vx/4096) — one raw Q12 count (0.24 mm) short
                 * per tick whenever dt*vx is not an exact multiple of
                 * 4096 (the norm with dt=136 and the ramped vx),
                 * accumulating ~2-7 mm over the slide. Every other
                 * negative-multiplier site in this file computes the
                 * negative product's floor directly (case 0 spin
                 * :603-604, case 13 :802-804, case 10 sub 3/4 :1102/
                 * :1114, sh_tv_8620 case 4 :199-200) — this was the lone
                 * inconsistent site. */
                int step = (a->slideIdx & 1)
                    ? (int)(((int64_t)dtRaw * a->slideVelRaw) >> 12)
                    : (int)(((int64_t)dtRaw * -(int64_t)a->slideVelRaw) >> 12);
                a->cur[2] += (float)step / 4096.0;
            }
            break;
        }
        case 18: { /* fallOnce — map4_s03.c:1688-1735 VERBATIM (FENCE_HI
                    * falls after EventFlag_320): first armed frame does
                    * D_800E05AE += Q12(1.0); then timer += dt;
                    * var = ratan2(Q12_ANGLE(360), FP_FROM(g_GravitySpeed*
                    * Math_Cos(rot.vx), 12)) with g_GravitySpeed LIVE
                    * (game_main.c:294; the fallGrav split below; the
                    * consumers at map4_s03.c:1701/:1706); damping
                    * var_a0 = MAX(0, Q12(1) - timer*2); torque =
                    * MULT_PRECISE(var_a0, torque + var); rot.vx +=
                    * MULT_PRECISE(dt, torque); fallVel = MIN(Q12(15),
                    * fallVel + g + (g>>4)); vy += MULT_PRECISE(dt,
                    * fallVel); rot.vx clamped Q12_ANGLE(90). v27 shipped
                    * driver 18 with NO tick case (A_SWEEP §4b-3).      */
            if (!a->fallArmed) {
                if (!g_animsDemo) break;   /* engine: fires on flag 320 */
                a->fallArmed = 1;
                a->fallVel += 4096;                     /* Q12(1.0f)   */
            }
            a->mvTimer += (float)dt;   /* D_800E05A8 raw Q12 accumulator */
            /* W145: g_GravitySpeed is LIVE per frame — Q12_MULT(vCount,
             * 10419) (game_main.c:294; vCount = MIN(GsGetVcount(), 1052)
             * at :287): 1337 at the nominal 30Hz tick (vCount 526), 2675
             * at the V_BLANKS_MAX stall frame (vCount 1052). Both
             * consumers take it live (map4_s03.c:1701 the ratan2 torque
             * draw, :1706 D_800E05AE = MIN(Q12(15), (D_800E05AE +
             * g_GravitySpeed) + (g_GravitySpeed >> 4))) — the same split
             * the waterfall already carries in this file (:464-474,
             * dtRaw 136 => 1337 / 273 => 2675). The old pinned 1337 ran
             * the stall frame at half the engine's rate. */
            int fallGrav = (dtRaw > 204) ? 2675 : 1337;
            {
                int rotVx = (int)(a->cur[0] * (4096.0f / 360.0f));
                int cosV = sh_math_cos(rotVx);
                int gx = (int)(((int64_t)fallGrav * cosV) >> 12);
                /* engine map4_s03.c:1701: var = ratan2(Q12_ANGLE(360)=4096,
                 * gx) — the PSX BIOS A(8F) 257-entry quarter-wave arc-tan
                 * table. That table is EXTERN-ONLY in the decomp
                 * (psyq/libgte.h:446) and no BIOS image ships with the
                 * repos, so the port routes through the codebase's
                 * documented r2_ratan2 approximation (float atan2
                 * truncated to the same Q12 grid, sub-count) — V44 C-7
                 * documented deviation (identical policy to the R2
                 * self-view trackers that use the helper).
                 * (fallGrav = the C-3 gravity law, g_GravitySpeed =
                 * Q12_MULT(vCount,10419), game_main.c:294 — LIVE per
                 * frame, the 1337/2675 stall split above.) */
                int var = r2_ratan2(4096, gx);
                int varA0 = 4096 - (int)(a->mvTimer * 2.0f * 4096.0f);
                if (varA0 < 0) varA0 = 0;
                a->fallTorque = (int)(((int64_t)varA0 *
                                       (a->fallTorque + var)) >> 12);
                rotVx += (int)(((int64_t)dtRaw * a->fallTorque) >> 12);
                if (rotVx > 1024) rotVx = 1024;          /* Q12_ANGLE(90) */
                a->cur[0] = (float)rotVx * (360.0f / 4096.0f);
            }
            a->fallVel += fallGrav + (fallGrav >> 4);  /* MIN(Q12(15),..) */
            if (a->fallVel > 61440) a->fallVel = 61440;
            a->cur[1] += (float)(((int64_t)dtRaw * a->fallVel) >> 12)
                         / 4096.0f;
            break;
        }
        case 10: { /* stoneChoreo — map7_s01_2.c:1516-1596 VERBATIM (the
                    * levitating stone, 5 sub-states of cutscene case 13):
                    * 1) slide vz = (stepData*Q12(0.1))/Q12(2) - Q12(140.6),
                    * stepData += dt up to Q12(2.0) (model swaps to
                    * STONE3_H — NOT ported: one GLB model per entry);
                    * 2) rise vel += g>>1, vy += dt*vel to the -1.05 m
                    * cap (y-down: UP); 3) wobble 0.5s: rotZ +=
                    * dt*Q12_ANGLE(-25), vy = MULT(cos, Q12(0.15)) -
                    * (Q12(1.2)-1), vz = MULT(sin, Q12(-0.15)) -
                    * Q12(140.5); 4) tumble: vel += g, rotZ += dt*
                    * Q12_ANGLE(-120), vy += MULT(vel, dt), vz += dt*
                    * Q12(0.3) until vy >= 0; 5) rest (Q12(-139.5),
                    * Q12(-0.05), Q12(-140.0)) rotZ Q12(-0.25). v27 shipped
                    * driver 10 with NO tick case (A_SWEEP §4b-2).        */
            if (!g_animsDemo) break;   /* engine: cutscene case 13 only */
            /* W145: g_GravitySpeed is LIVE per frame — Q12_MULT(vCount,
             * 10419) (game_main.c:294; vCount = MIN(GsGetVcount(), 1052)
             * at :287): 1337 at the nominal 30Hz tick, 2675 at the
             * V_BLANKS_MAX stall frame. Both stone consumers take it
             * live (map7_s01_2.c:1507 D_800E168E += g_GravitySpeed >> 1,
             * :1539 D_800E168E += g_GravitySpeed) — the same split the
             * waterfall already carries in this file (:464-474). */
            int stoneGrav = (dtRaw > 204) ? 2675 : 1337;
            switch (a->stoneStep) {
            case 0:
                a->stoneStep = 1;                     /* sfx 1647 kick  */
                /* v48 (A16-1): the engine's case 0 has NO break
                 * (map7_s01_2.c:1488-1493): Sfx_WithFlagsPlay +
                 * SysWork_StateStepIncrement(1) fall STRAIGHT into
                 * case 1's slide accumulation — the kick tick ALSO
                 * advances the slide. The old break burned the whole
                 * first tick on the marker alone (slide started one
                 * 30Hz tick late). */
                /* fall through */
            case 1: {
                a->stoneData += dtRaw;
                if (a->stoneData > 8192) a->stoneData = 8192; /* Q12(2.0) */
                a->cur[2] = (float)(((a->stoneData * 409) / 8192) - 575897)
                             / 4096.0f;   /* Q12(0.1)/Q12(2) - Q12(140.6) */
                if (a->stoneData >= 8192) a->stoneStep = 2;
                break;
            }
            case 2: {
                a->stoneVel += stoneGrav >> 1;        /* D_800E168E += g_GravitySpeed>>1 (map7_s01_2.c:1507; 668 at the 30Hz tick / 1337 at the stall frame; the old "1336>>1" comment text was the same 668) */
                int vyQ = (int)(a->cur[1] * 4096.0f);
                if (vyQ < -4300) {   /* vy < Q12(-1.05): the stone RISES */
                    vyQ += (int)(((int64_t)dtRaw * a->stoneVel) >> 12);
                    if (vyQ > -4300) {
                        vyQ = -4300;               /* Q12(-1.05) clamp    */
                        a->stoneStep = 3;           /* sfx 1648          */
                        a->stoneData = 0;
                        a->stoneVel = 0;
                    }
                    a->cur[1] = (float)vyQ / 4096.0f;
                }
                break;
            }
            case 3: {
                int rz = (int)(a->cur[0] * (4096.0f / 360.0f));
                rz += (int)(((int64_t)dtRaw * -284) >> 12);
                /* dt*Q12_ANGLE(-25): -25*4096/360 = -284 raw (truncated) */
                rz &= 0xFFF;
                a->cur[0] = (float)rz * (360.0f / 4096.0f);
                a->cur[1] = (float)(((sh_math_cos(rz) * 614) >> 12) - 4914)
                             / 4096.0f;
                a->cur[2] = (float)(((sh_math_sin(rz) * -614) >> 12) - 575488)
                             / 4096.0f;
                a->stoneData += dtRaw;
                if (a->stoneData > 2048) {              /* Q12(0.5)       */
                    a->stoneStep = 4;
                    a->stoneData = 0;
                }
                break;
            }
            case 4: {
                a->stoneVel += stoneGrav;  /* D_800E168E += g_GravitySpeed (map7_s01_2.c:1539) */
                int rz = (int)(a->cur[0] * (4096.0f / 360.0f));
                rz += (int)(((int64_t)dtRaw * -1365) >> 12);
                /* dt*Q12_ANGLE(-120) = -1365 raw */
                rz &= 0xFFF;
                a->cur[0] = (float)rz * (360.0f / 4096.0f);
                int vyQ = (int)(a->cur[1] * 4096.0f);
                vyQ += (int)(((int64_t)a->stoneVel * dtRaw) >> 12);
                a->cur[1] = (float)vyQ / 4096.0f;
                a->cur[2] += (float)(((int64_t)dtRaw * 1228) >> 12) / 4096.0f;
                if (vyQ > 0) a->stoneStep = 5;         /* hit the floor  */
                break;
            }
            case 5:
                a->cur[0] = -90.0f;  /* Q12(-0.25) = -1024 raw = -90deg */
                a->cur[1] = -0.05f; a->cur[2] = -140.0f;
                a->stoneStep = 0;                      /* sfx 1649, loop */
                break;
            }
            break;
        }
        case 19: { /* binSpin — map7_s03_3.c:8238-8245 VERBATIM (the
                    * ending bin): rot.vx = D_800F482C each frame;
                    * D_800F482C -= Q12_DIV(dt, Q12(3.6)) =
                    * (dtRaw<<12)/14745 (100 deg/s). Runs only while
                    * g_Cutscene_UpdateBin (step 21) — the demo stands
                    * in; v27 shipped the mapping with NO tick case and
                    * the catalog said "cutscene" (A_SWEEP §4b-6).      */
            if (!g_animsDemo) break;
            if (!a->fallArmed) {       /* cutscene step 21 init (6297):  */
                a->fallArmed = 1;      /* D_800F482C = Q12_ANGLE(-167.6) */
                a->binAng = -1906;    /* = -1906 raw                    */
            }
            /* v48 (A16-2): the engine order is POSE-THEN-DECREMENT
             * (map7_s03_3.c:8200-8202): Math_SetSVectorFast(rot,
             * D_800F482C,...) poses with the CURRENT accumulator,
             * WorldObjects_Add, and only THEN D_800F482C -=
             * Q12_DIV(dt, Q12(3.6)). The old decrement-first form drew
             * the engine's NEXT frame every tick (a constant one-frame
             * ~3.33 deg lead) and never drew the initial -1906 pose. */
            a->cur[0] = (float)a->binAng * (360.0f / 4096.0f);
            a->binAng -= (int)(((int64_t)dtRaw << 12) / 14745);
            if (a->binAng < -32768) a->binAng += 65536; /* SVECTOR vy s16 */
            break;
        }
        case 20: { /* scrollBelt — map7_s03_3.c:8296-8355 VERBATIM (the
                    * finale conveyor): D_800F48A4 += MULT_PRECISE(dt,
                    * Q12(2.67)); > Q12(20) -= Q12(20); 3 segment copies
                    * vz = base - scroll, -20, +20 (all three objects
                    * REAL/URA/UNDER ride the SAME g_WorldObject_UnkPos
                    * (100,0,-140); the D_800F4818/19/1A flags pick which
                    * version draws — the demo drives the scroll).      */
            if (!g_animsDemo) break;
            g_sh1xBeltScroll += (int)(((int64_t)dtRaw * 10936) >> 12);
            if (g_sh1xBeltScroll > 81920) g_sh1xBeltScroll -= 81920;
            break;
        }
        case 21:   /* waterRipple (map5_s00.c:20-48): the spawn + the
                    * per-draw t walk + the QUAD paint all live in
                    * sh1x_water_fx_draw (the engine runs them inside the
                    * draw func_800CB25C, gated on the PLAYER position —
                    * the PoC camera stands in; see the FX pass).
                    * v32.2: BREAK (the v32 fall-through into case 22 set
                    * seeded=1 on the RIPPLE anim — the waterfall tick —
                    * so the ripple spawn never ran and t stayed 0).   */
            break;
        case 22:  /* particles/<waterfall> — the school water. The tick
                   * lives in sh1x_waterfall_tick (the PLAYER_IN_MAP_CHUNK
                   * camera-proxy gate needs the cam; the tick trio calls
                   * it next to sh1x_water_ripple_tick). See water.c:20-107
                   * (the spawn), 154-180 (the droplet advance) and
                   * 702-707 (the surface scroll) — all VERBATIM there. */
            break;
        case 7:   /* cutscene: idle (engine-true default)                  */
        default:
            break;
        }
    }
}

/* v26.2: per-frame hook — called from the 30Hz env tick discipline (the
 * engine's Map_WorldObjectsUpdate runs on the same 30Hz game frames).
 * v38: dt derives from the SESSION clock (monotonic, never wraps — the
 * camtrack PHASE wraps at the cycle boundary and scrub/restart jump it;
 * the old function-static phase derivation held one tick per wrap) and
 * the clock is per-Scene, not function-static. */
static void sh1x_anims_sync(Sh1x *sx, double sessionT, const v3 *camGltf) {
    if (!sx || sx->nAnims <= 0) return;
    double dt = sessionT - sx->animsLastSessionT;
    if (dt < 0) dt = 0;                 /* restart: fresh state, 0 dt re-prime */
    if (dt > 0.1) dt = 0.1;             /* clamp like the env tick */
    sx->animsLastSessionT = sessionT;
    sh1x_anims_tick(sx, dt, camGltf);   /* v44 C-6: cam pos for the driveGate */
}

/* v38: R restart — restore the engine-fresh driver state (the engine
 * re-enters the room's WorldObjectsInit fresh; the pre-v38 live state
 * carried the whole previous session into the 'restarted' one). */
static void sh1x_anims_reset(Sh1x *sx) {
    if (!sx || sx->nAnims <= 0) return;
    memcpy(sx->anims, sx->animsFresh,
           sizeof(Sh1xPropAnim) * (size_t)sx->nAnims);
    sx->animsLastSessionT = 0.0;
}

/* v37 (W1-2/W1-3/W1-5/W1-15): the WATER GLINT — func_8008E794 VERBATIM
 * (lens_flare.c:610-681). A TEXTURED POLY_FT4: tpage 45 = 4bpp page 13
 * (x 832) with ABR bits 5-6 = mode 1 = B+F ADDITIVE, CLUT
 * getClut(WATER_CLUT_X, WATER_CLUT_Y+1) = the DR_WAVE row 1, UVs u 64..127
 * v 0..31 V-FLIPPED (u0=64,v0=31 / u1=64,v1=0 / u2=127,v2=31 / u3=127,v3=0),
 * quad = ±24 x ±48 ENGINE px around the projected mirrored-light point,
 * prim color r=sin>>6 g=(sin*7)>>9 b=(sin*5)>>9, OT bucket 641
 * (lens_flare.c:678) = mesh-rule zQ8 [5128,5136) = [20.03125,
 * 20.0625) m — covered by any NEARER opaque geometry (V41 C-3: the
 * old "zQ8 5000 -> 19.53 m" inverted the RIPPLE rule (z+128)>>3
 * (map5_s00.c:167) — the glint bucket competes against MESH geometry,
 * whose insert rule is (maxSZ>>otShift)>>2 = SZ>>3 (otShift 1,
 * bodyprog_80056D8C.c:855), so bucket 641 is the [20.03, 20.06) m
 * band, not 19.53 m). The blend: the PS1 semi-trans mode-1 FT4 =
 * F5 = T5*C8 >> 7 (DuckStation (texture_color * vertex_color) >> 7)
 * then dst5 = B5 + F5 (clamped 31). (The v32 port was an untextured
 * AVERAGE-blend quad — half-strength and up to 5x over-bright at full
 * sin; wrong texture, wrong blend, no depth gate.) Screen extents: ±24
 * in the 320-wide frame, ±48 in the 224-high frame (W1-15). */
static void fx_water_glint_blit(Frame *fb, int px0, int py0,
                                int r0, int g0, int b0,
                                int quantize, int dither) {
    float scaleX = (float)fb->w / 320.0f;
    float scaleY = (float)fb->h / 224.0f;
    int x0 = (int)(fb->w / 2) + (int)((px0 - 24) * scaleX);
    int x1 = (int)(fb->w / 2) + (int)((px0 + 24) * scaleX);
    int y0 = (int)(fb->h / 2) + (int)((py0 - 48) * scaleY);
    int y1 = (int)(fb->h / 2) + (int)((py0 + 48) * scaleY);
    if (x1 <= x0 || y1 <= y0) return;
    int bx0 = x0 < 0 ? 0 : x0, bx1 = x1 > (int)fb->w ? (int)fb->w : x1;
    int by0 = y0 < 0 ? 0 : y0, by1 = y1 > (int)fb->h ? (int)fb->h : y1;
    for (int yy = by0; yy < by1; yy++)
        for (int xx = bx0; xx < bx1; xx++) {
            size_t pi = (size_t)yy * fb->w + xx;
            /* W89 (item 3 of the W88 §9 list): NO per-pixel depth gate.
             * The glint rides the PostEnt OT walk at its FIXED bucket
             * 641 = mesh-rule zQ8 [5128,5136) = [20.03125, 20.0625) m
             * (the engine's glint AddPrim — lens_flare.c:683,
             * AddPrim(g_OrderingTable0[...].org + 641, poly); the ring
             * pairs' spD0 = &ot[641] at :723) — the
             * whole-prim OT order is the engine's only occlusion rule
             * (the GPU has no per-pixel depth test: swanstation
             * gpu_sw_backend.cpp DrawSpan :360-402). The retired
             * V41 C-3 far-edge 20.0625 form was a per-pixel fb->z gate
             * the hardware never had.                                  */
            /* affine sprite UVs — the ENGINE window axes (V43 E-14-1):
             * the FT4 corners are u0=64 u1=64 u2=127 u3=127 (u runs
             * top->bottom, the 96-px quad height) and v0=31 v1=0 v2=31
             * v3=0 (v runs left->right, FLIPPED, the 48-px width) —
             * lens_flare.c:661-676. The old form sampled the window
             * TRANSPOSED (u from the horizontal fraction, v from the
             * vertical): the 63-texel u axis squeezed into 48 px and
             * the 32-texel v axis stretched over 96 — the wide streaked
             * blob was rotated 90 degrees.                              */
            double fu = (double)(xx - x0) / (double)(x1 - x0);
            double fv = (double)(yy - y0) / (double)(y1 - y0);
            int tu = 64 + (int)(fv * 63.0);   /* u: top->bottom  64..127 */
            int tv = 31 - (int)(fu * 31.0);   /* v: left->right  31..0   */
            if (tu < 64 || tu > 127 || tv < 0 || tv > 31) continue;
            /* v40 audit (A-F1): g_drWaveIdx is the UNPACKED byte-per-texel
             * sheet (dr_wave_data.h: [64][128], one palette index per
             * texel — every other consumer indexes [y][x] directly, e.g.
             * fx_water_tile_update / fx_water_static_tile). The old
             * packed-nibble fetch [tv][tu>>1] >> ((tu&1)*4) read the WRONG
             * half of the sheet (columns pair-packed) and forced index 0
             * on odd columns — the glint sampled garbage. Verbatim
             * reference: the FT4's u0..u3 = 64..127 window (lens_flare.c
             * shLensFlareExec, the glint quad) reads the sheet's right
             * half — one index per texel. */
            unsigned idx = (unsigned)(g_drWaveIdx[tv][tu] & 0xFu);
            unsigned short tc = g_drWaveClut[1][idx];
            uint8_t *p = fb->rgb + pi * 3;
            /* W88-h (item 8, dither): the modulated foreground through
             * the ordered dither LUT (swanstation gpu_sw_backend.cpp:
             * 133-139) before the ABR-1 add — the glint is a textured
             * non-raw polygon with DTE ON like every engine prim. */
            int Fr, Fg, Fb;
            if (quantize) {
                Fr = quantize8(((int)(tc & 31u) * r0) >> 4, dither, xx, yy) >> 3;
                Fg = quantize8((int)(((tc >> 5) & 31u) * g0) >> 4, dither, xx, yy) >> 3;
                Fb = quantize8((int)(((tc >> 10) & 31u) * b0) >> 4, dither, xx, yy) >> 3;
            } else {
                Fr = ((int)(tc & 31u) * r0) >> 7;
                Fg = (int)(((tc >> 5) & 31u) * g0) >> 7;
                Fb = (int)(((tc >> 10) & 31u) * b0) >> 7;
            }
            int rr5 = (p[0] >> 3) + Fr; if (rr5 > 31) rr5 = 31;
            int gg5 = (p[1] >> 3) + Fg; if (gg5 > 31) gg5 = 31;
            int bb5 = (p[2] >> 3) + Fb; if (bb5 > 31) bb5 = 31;
            p[0] = (uint8_t)((rr5 << 3) | (rr5 >> 2));
            p[1] = (uint8_t)((gg5 << 3) | (gg5 >> 2));
            p[2] = (uint8_t)((bb5 << 3) | (bb5 >> 2));
        }
}

/* v43: the engine light anchor — ONE shared copy (was duplicated in
 * fx_pass and fx_water_scroll_sync): camera-bone offset (-0.08, 0.28,
 * -0.12 glTF) UNPITCHED / the authored camdat offset / the EXTRAs
 * userLight offset / the free-world or ahead light; writes g_fxLightPos
 * (Q12, glTF axes). See the full provenance comment in fx_lens_exec. */
static void fx_light_anchor(const Sh1x *sx, const CamPose *cam) {
    /* v49: the shared ONE-light anchor (sh_user_light_world_pos) — the
     * pre-v49 body resolved the same chain inline with a camera-
     * coincident mode-0 default (Gate-2 dead); the EXTRAs offset is
     * resolved ONCE at boot into g_userLightOffset (the rot twin at
     * :19692 was already the pattern), so the sx param is no longer
     * needed here (kept for the call sites' signatures).              */
    (void)sx;
    sh_pose_lookat_set(&cam->ev);   /* V53: the frame's look-at (fresh) */
    /* V53: the water plane height (static per scene — the first enabled
     * zone's illumination, lens_flare.c:88; already ENGINE meters at
     * parse (raw Q4/16, sh1x_load) — the glTF y-up plane is the
     * NEGATED value, the same form fx_water_zone_collect uses) */
    if (sx && sx->nWaterZones > 0 && sx->waterZones[0].enabled)
        g_waterPlaneY = -sx->waterZones[0].illumination;
    else
        g_waterPlaneY = -1e9f;
    float wp[3];
    sh_user_light_world_pos(cam->pos, cam->q, wp);
    /* w5-audit (A1-3, reimplemented): the mode-split Q8-grid store —
     * see sh_env_update_pose; the FX anchor rides the SAME engine light
     * (mode 1 = the NULL-branch raw Q12, the rest = the bone-branch
     * Q8 grid: trunc -> >>4 -> <<4). */
    if (g_userLightMode == 1) {
        g_fxLightPos[0] = (int)(wp[0] * 4096.0f);
        g_fxLightPos[1] = (int)(wp[1] * 4096.0f);
        g_fxLightPos[2] = (int)(wp[2] * 4096.0f);
    } else {
        g_fxLightPos[0] = (((int)(wp[0] * 4096.0f)) >> 4) * 16;  /* Q8 grid — <<4-on-negative UB (w62-B F1); *16 bit-identical */
        g_fxLightPos[1] = (((int)(wp[1] * 4096.0f)) >> 4) * 16;
        g_fxLightPos[2] = (((int)(wp[2] * 4096.0f)) >> 4) * 16;
    }
}

/* v43 — shLensFlareExec's COMPUTE half, moved OUT of fx_pass to run
 * BEFORE the OT walk exactly like the engine: WorldGfx_Draw(draw.c:431-
 * 446) collects objects -> chunks -> 2dEffects (shLensFlareExec INSIDE
 * WorldGfx_2dEffectsDraw, computing the target rate + building the
 * water ring/glint prims into the OT) BEFORE the GPU walk. fx_pass keeps
 * only the POST-WALK half (the fb->z occlusion probe, the rate easing,
 * shLensFlareDraw's sprite paint — the flare rides the FRONT OT slots
 * drawn LAST over everything). Per-frame semantics unchanged: the exec
 * sets g_flaresys (scr pos/angles/tgt rate), the draw consumes them in
 * the SAME frame. */
/* W60: the shot-path per-tick flare advance. The ENGINE runs
 * shLensFlareExec EVERY RENDERED FRAME (WorldGfx_2dEffectsDraw,
 * draw.c:431-446) and the game renders every tick, so the target-rate
 * easing (lens_flare.c:182-192: now += (tgt-now)/2) advances 30x/s. The
 * realtime window matches (render_frame per displayed frame). The
 * DETERMINISTIC SHOT paths walk the ticks WITHOUT rendering — a single
 * final fx_pass eased the rate exactly ONCE, freezing every still at
 * half-target (measured: nowRate 1170 stuck vs tgt 2340 at t=4/10/20 —
 * every --shot render AND every GIF frame, one process each). Fix: run
 * the exec half (the light screen info + the target, no framebuffer
 * reads — fx_lens_exec never touches fb) plus one easing step per
 * walked tick, exactly the engine's per-tick cadence. The occlusion
 * probe stays at paint time (fx_pass probes the final depth buffer);
 * the walk assumes the bounds-visible branch — the engine's own steady
 * state for a static light once the VRAM feedback stabilises (frame 2+:
 * the white TILE reads the PREVIOUS frame's identical position). */
static int fx_lens_exec(Frame *fb, const Renderer *R, const CamPose *cam);
/* W102 A2: the vcam chase-kill read (lens_flare.c:199) — defined in
 * sh1_vcam.c, later in the unity TU (the sh1_preview.c declaration
 * pattern for the vcam accessors). */
int vcam_flare_chase_kill(void);

static int fx_flare_walk_tick(const Renderer *R, const CamPose *cp) {
    /* W130: fx_lens_exec returns the flare branch's Gate-2 verdict —
     * the engine's own exec->draw pairing within one frame: the exec
     * (WorldGfx_2dEffectsDraw) runs first, the draw (shLensFlareDraw,
     * game_main.c:222 — one call per MainLoop iteration) then consumes
     * lfl_sync_draw_func_exec_f and CLEARS it (lens_flare.c:176-179:
     * `if (!flag) return;` then `flag = false`). When the exec's flare
     * branch did not run this tick (lightMode != Spot / flareInhibit /
     * the Gate-2 vz <= 112 early return) the flag the draw reads is
     * the one the PREVIOUS frame's draw cleared = 0 -> the draw returns
     * BEFORE the easing: the rate is FROZEN, not decayed. The twin's
     * return reproduces exactly that (the flag stays for the final
     * paint's own draw half — the paint's probe/ease contract is
     * untouched; only the WALK's per-tick easing is the engine's). */
    int ran = fx_lens_exec(NULL, R, cp);
    if (!ran) return 0;
    /* W130 (the law's missing half): the centerVisible BRANCH —
     * shLensFlareDraw lens_flare.c:190-199 VERBATIM:
     *   center_visible_f = shLensFlareLightCenterIsVisible();
     *   add_rate = center ? (tgt - now) : (-now);
     *   now += DIV_FAST(add_rate, 2);
     * The readback's own verdict is the TILE-DRAWN gate: the 1x1 white
     * TILE is AddPrim'd ONLY when check_screen_bounds passes
     * (lens_flare.c:124/:136-146: in-screen vx/vy + vz >= 0 +
     * ang_z >= Q12(75deg)) — otherwise the DR_MOVE at org[5] copies the
     * STALE scratch (rect 784,113, :157-165) and the readback is NOT
     * 0x7FFF -> NOT visible -> the DECAY branch. The walk twin uses
     * exactly that gate (syncDrawExecF == the Gate-2 pass; the vz >= 0
     * term is subsumed by Gate 2's vz > 112 Q8); the fb->z OCCLUSION
     * half of the paint-time probe stays the documented frame-2+
     * steady-state approximation (the W60 note) — a static occluded
     * light can over-hold the rate on the walk path only.
     * The OLD form always eased TOWARD tgt — a not-visible light (the
     * DRU0100 sewer's 21deg ahead-beam, engine-true < 75deg) held
     * now ~= tgt FOREVER instead of the engine's decay-to-0 fade-out
     * (the rate-scaled core-3/ghosts/streaks never faded: measured
     * now=972 tgt=973 at t=2.0 where the engine's 60 ticks decay
     * 973 -> 0). */
    int visible = g_flaresys.scrLPos[0] >= -160 &&
                  g_flaresys.scrLPos[0] <=  160 &&
                  g_flaresys.scrLPos[1] >= -112 &&
                  g_flaresys.scrLPos[1] <=  112 &&
                  g_flaresys.scrLPos[2] >=    0 &&
                  g_flaresys.scrLAngZ >= fx_q12_angle(75.0f);
    int add = visible ? g_flaresys.tgtEffRate - g_flaresys.nowEffRate
                      : -g_flaresys.nowEffRate;
    g_flaresys.nowEffRate += fx_div_fast(add, 2);
    /* W102 A2: the shLensFlareDraw chase-kill (lens_flare.c:197-203) —
     * AFTER the ease, exactly the engine order (`now += DIV_FAST(add,2)`
     * then the `vcRetCamMvSmoothF() == VC_MV_CHASE` zeroing). The
     * verdict is stored in chaseKill so the FINAL paint's re-probe
     * cannot resurrect the visible branch the engine killed for this
     * frame; fx_pass consumes + clears it. */
    g_flaresys.chaseKill = vcam_flare_chase_kill();
    if (g_flaresys.chaseKill) g_flaresys.nowEffRate = 0;
    return 1;
}

static int fx_lens_exec(Frame *fb, const Renderer *R, const CamPose *cam) {
    const Sh1x *sx = &R->sc->sh1x;
    const ShEnv *env = R->env;
    if (!env) return 0;
    /* ---- GATE 1 (shLensFlareExec trigger, bodyprog_80055028.c:102-106):
     * lightMode == Spot AND lensFlareIntensity != 0 — this gates the
     * WHOLE shLensFlareExec call: the flare branch AND the water shimmer
     * branch (M7b). flareInhibit only gates the flare branch inside
     * (lens_flare.c:63), waterInhibit only the water branch (:84).
     * The PoC env's Spot mode = field_0 == SHENUM_1;
     * flashlightLensFlareIntensity is env's flashlightLensFlareIntensity
     * (preset flag EnableLensFlare).                                      */
    int execOn = (env->field_0 == SHENUM_1) &&
                 (env->cur.flashlightLensFlareIntensity != 0);
    int spotOn = execOn && !g_flaresys.flareInhibit;
    int skipWater = 0;
    int ranFlare = 0;   /* W130: the flare branch's Gate-2 verdict */

    /* the light = the engine anchor (Game_FlashlightAttribsSet effects.c:
     * 210-218 — the verbatim Harry anchor; the M5 no-pitch note and the
     * T7 authored-offset precedence apply as documented in fx_pass's
     * original comment, carried verbatim by fx_light_anchor).          */
    fx_light_anchor(sx, cam);
    const ShLight *L = &env->light;

    /* ---- light screen projection (WorldEnvRender_LightScreenInfoGet,
     * lighting.c:203-292) — computed with the PoC view matrix in ENGINE
     * px: scr pos centered on screen (geom offset), Q12 fixed-point     */
    int scrLPos[3] = { 0, 0, 0 }, scrAngXY = 0, scrAngZ = 0;
    if (spotOn) {
        /* world light position (Q12, glTF axes) -> view space (m)      */
        float lx = (float)g_fxLightPos[0] * (1.0f / 4096.0f);
        float ly = (float)g_fxLightPos[1] * (1.0f / 4096.0f);
        float lz = (float)g_fxLightPos[2] * (1.0f / 4096.0f);
        mat4 view = mat4_view_from_quat(cam->pos, cam->q);
        float vx = view.m[0] * lx + view.m[4] * ly + view.m[8] * lz + view.m[12];
        float vy = view.m[1] * lx + view.m[5] * ly + view.m[9] * lz + view.m[13];
        float vz = view.m[2] * lx + view.m[6] * ly + view.m[10] * lz + view.m[14];
        float d = -vz;                       /* forward depth            */
        if (d > 0.05f) {
            /* project with the ENGINE geom screen H=224 — v40: SCREEN_GEOM_DIST
             * is gsScreenHeight = 224 on NTSC (draw.c:35 + game_main.c:84
             * Screen_Init(320,false)); the old 240 was the PAL SCREEN_HEIGHT
             * branch (data.h:40-47). ReadGeomScreen at boot; the flare's own
             * bounds use the 320x224 screen halves)                   */
            float invd = 224.0f / d;
            scrLPos[0] = (int)(vx * invd);          /* screen-centered px */
            /* V48 (W-audit B root cause): the ENGINE screen Y axis is
             * y-DOWN and light_overlap.c:270-272 projects the ENGINE
             * view-space vy straight onto it; the PoC's view matrix is
             * glTF (y-UP), so the engine screen y = -(glTF view vy) * H/d.
             * The old +vy fed the y-UP component into the y-DOWN formula
             * and mirrored the ENTIRE lens/water FX family vertically
             * about the screen center: the cone-of-light + glint painted
             * at the TOP of the frame (visually "floating above the
             * water") while the water floor band sits low — the user's
             * "the lens effect is above the water and is incredibly
             * broken". The engine view frame is the T=diag(1,-1,-1)
             * reflection of the PoC glTF view frame (the standing axis
             * map engine=(x,-y,-z)*glTF, fog_poc.c:6169-6173).         */
            scrLPos[1] = (int)(-vy * invd);
            scrLPos[2] = (int)(d * 256.0f);          /* Q8-ish depth       */
            /* scr_l_ang_xy/z: angle between the eye->light ray and the
             * light direction (lighting.c:203-238). V41 C-1: the ENGINE
             * rotates the WORLD-space light DIRECTION into VIEW space
             * FIRST — WorldEnvRender_LightScreenInfoGet's ApplyRotMatrix
             * (lighting.c:228) applies the same world->view rotation it
             * just used for the position (RotTrans, lighting.c:226;
             * Vw_CoordToViewSpaceMatrix :223) — and only then feeds BOTH
             * view-space vectors to WorldEnvRender_LightScreenAngleGet
             * (:230). The old code fed the raw L->dir (stored WORLD-space
             * by sh_env_update_pose for every mode) into view-space math:
             * a mixed-frame angle that wandered with camera pose (the
             * engine-true value is CONSTANT for a camera-mounted light —
             * 82.01deg for the default anchor/beam, 27.1deg for the
             * sewer/TV ahead-light; the mixed value swung 77.7..89.1deg /
             * 27..175deg with yaw, wobbling the flare rate, the streak
             * angles and the glint brightness). Rotate L->dir by the view
             * rotation ROWS — the same rows that transform the position
             * above, WITHOUT the translation (a direction has none).
             * Mode 1's world-fixed dir needs the same rotation (the
             * engine ApplyRotMatrix's it too).                           */
            float dwx = (float)L->dir[0] * (1.0f / 4096.0f);
            float dwy = (float)L->dir[1] * (1.0f / 4096.0f);
            float dwz = (float)L->dir[2] * (1.0f / 4096.0f);
            float dxv = view.m[0] * dwx + view.m[4] * dwy + view.m[8] * dwz;
            float dyv = view.m[1] * dwx + view.m[5] * dwy + view.m[9] * dwz;
            float dzv = view.m[2] * dwx + view.m[6] * dwy + view.m[10] * dwz;
            float ex = vx + dxv, ey = vy + dyv, ez = vz + dzv;
            float dex = ex - vx, dey = ey - vy, dez = ez - vz;
            /* normalize both view-space vectors                        */
            float nl = sqrtf(vx * vx + vy * vy + vz * vz) + 1e-9f;
            float nd = sqrtf(dex * dex + dey * dey + dez * dez) + 1e-9f;
            float ox = vx / nl, oy = vy / nl, oz = vz / nl;
            float lxv = dex / nd, lyv = dey / nd, lzv = dez / nd;
            /* outer product (plane normal) */
            float pxn = oy * lzv - oz * lyv;
            float pyn = oz * lxv - ox * lzv;
            float pzn = ox * lyv - oy * lxv;
            float pn = sqrtf(pxn * pxn + pyn * pyn + pzn * pzn) + 1e-9f;
            pxn /= pn; pyn /= pn; pzn /= pn;
            /* scr_l_ang_xy = atan2(norm.y, norm.x) - 90deg (Q12) —
             * Q12_ANGLE_NORM_U-wrapped like the engine (lighting.c:241).
             * V48 (W-audit B): the plane normal above is computed in the
             * glTF view frame; the ENGINE view frame is T=diag(1,-1,-1)
             * of it, so the ENGINE normal is (pxn, -pyn, -pzn) — the
             * atan2 must take the NEGATED y or the streak axis mirrors
             * about the vertical. (ang_z is frame-invariant: its cos is a
             * plain dot (T-canceled), its sin a double-T-canceled triple
             * product — see the V48 worklog note.)                        */
            scrAngXY = (fx_q12_angle(atan2f(-pyn, pxn) * (180.0f / (float)M_PI))
                        - fx_q12_angle(90.0f)) & 4095;
            /* scr_l_ang_z = atan2(sin, cos) with sin = (lvec . (norm x
             * pos)), cos = (pos . lvec) — engine verbatim, then the
             * UNSIGNED normalization Q12_ANGLE_NORM_U (lighting.c:244,
             * fixed_point.h:489 = angle & 4095 -> [0,4096)). M6: the v30
             * value stayed SIGNED (-2048..2048], so the ang_z_rate table
             * (853..1900) clamped LOW (0.15) for >180deg inputs where
             * the engine wraps HIGH (1.3).                                  */
            float cosz = ox * lxv + oy * lyv + oz * lzv;
            float rx = pyn * oz - pzn * oy;
            float ry = pzn * ox - pxn * oz;
            float rz = pxn * oy - pyn * ox;
            float sinz = lxv * rx + lyv * ry + lzv * rz;
            scrAngZ = fx_q12_angle(atan2f(sinz, cosz) * (180.0f / (float)M_PI))
                      & 4095;

            /* ---- GATE 2 (lens_flare.c:69/:79): scr z > proj/2 ----------
             * proj = ReadGeomScreen() = SCREEN_GEOM_DIST = gsScreenHeight
             * = 224 on NTSC (v40 fix; the old 240/120 was the PAL branch,
             * data.h:40-47) — so the gate is vz > 112 in the SAME
             * units as ws_l_pos: Q8 view meters (RotTrans of the Q8-
             * translated light; lighting.c:226). The light must be more
             * than 0.4375m AHEAD of the camera — the engine's Harry light
             * seen from the trailing camera (~2-5m), never a coincident
             * camera light. The dist-rate table 204..3328 (0.8..13m) is
             * in the SAME Q8 units — passed as-is below.               */
            if (scrLPos[2] > 112) {
                g_flaresys.syncDrawExecF = 1;
                g_flaresys.scrLPos[0] = scrLPos[0];
                g_flaresys.scrLPos[1] = scrLPos[1];
                g_flaresys.scrLPos[2] = scrLPos[2];
                g_flaresys.scrLAngXY = scrAngXY;
                g_flaresys.scrLAngZ = scrAngZ;
                /* W130: the return value = the flare branch's Gate-2 pass
                 * (the exec ran + the seed/tgt were set) — the walk twin's
                 * per-tick draw-half pairing key. */
                ranFlare = 1;
                /* shLensFlareMakeEffectTargetRate — C2: the pow input is
                 * ONLY the blended EnableLensFlare flag
                 * (effects.c:476-478 -> Gfx_FlashlightPositionUpdate arg1
                 * -> shLensFlareExec(light.lensFlareIntensity),
                 * bodyprog_80055028.c:102-105) — NO spot-intensity factor.
                 * The v30 code multiplied by min(spotI*flareI,1), which
                 * on presets 4/14/20 (spot 0.7/0.7/0.8) left pow strictly
                 * interior (0,4096) — with the v30 broken step-interpolator
                 * that returned dat[0]=0 and KILLED the flare entirely. */
                int powIn = env->cur.flashlightLensFlareIntensity;
                g_flaresys.tgtEffRate = fx_flare_target_rate(
                    powIn, scrLPos[2], scrAngZ);
            } else {
                skipWater = 1;   /* lens_flare.c:77-80: `return` — no water */
            }
        } else {
            skipWater = 1;   /* light unprojectable (z<=0) => z<=proj/2 too */
        }
    }
    g_flaresys.skipWater = skipWater;
    (void)execOn; (void)spotOn;
    return ranFlare;
}

/* v43 — THE WATER SHIMMER COLLECT (func_8008E794 glint + func_8008EA68
 * caustic ring), moved OUT of fx_pass into the pre-walk collect so the
 * prims join post[] at the ENGINE OT buckets 641 (opaque pair + glint)
 * and 639 (semi pair) — the painter walk then layers them exactly like
 * the engine's far->near OT walk: UNDER the water-floor quads (the DWAVE
 * additive floor rides its OWN nearer buckets and blends over the ring),
 * covered by any nearer opaque geometry. The v42 bug painted the ring
 * AFTER the whole mesh walk = ON TOP of the water floor — the octagonal
 * faceted blob over the water the owner reported ("the lens effect is
 * above the water and is incredibly broken"). Add order (the 2dEffects
 * run AFTER the mesh quads): the glint FIRST (the 641 chain tail =
 * painted LAST within 641 = ON TOP of the ring's opaque pair), then per
 * segment g4[0] BEFORE g3[0] (641) and g4[1] BEFORE g3[1] (639) — the
 * engine's own AddPrim order (AddPrim(spD0,g4[0]) then AddPrim(spD0,
 * g3[0]), lens_flare.c:812-815; AddPrim is a HEAD insert, so the
 * last-added g3 sits at the chain head and draws FIRST = underneath).
 * V44 (A-3): the emission order now MATCHES that add order (g4 first,
 * g3 after => g3 gets the higher add-seq), and within a bucket the
 * higher add-seq paints FIRST = BELOW — so each bucket paints g3
 * UNDER g4 (the pre-V44 code emitted g3 first = lower seq = painted
 * ON TOP, inverted vs the engine).
 * W89 (item 3 of the W88 §9 list): NO per-pixel depth gate — the ring
 * pair / the glint ride the PostEnt OT walk at their FIXED buckets
 * (641/639) exactly like the engine's addPrim'd chain; the retired
 * V41 C-3 far-edge forms (20.0625/20.0) were per-pixel fb->z gates the
 * GPU never had (swanstation gpu_sw_backend.cpp DrawSpan :360-402 — no
 * depth test). */
typedef struct {
    int kind;              /* 0 = opaque G-tri, 1 = semi G-tri, 2 = glint  */
    int x[3], y[3];        /* the tri corners / the glint center (kind 2)  */
    int c[3][3];           /* per-vertex colors / (r,g,b) (kind 2)        */
} FxPrim;
static FxPrim g_fxPrims[64];
static int g_nFxPrims;

/* store one ring/glint prim + emit its OT entry (v43) */
static int fx_emit_prim(PostEnt *post, int *nPost, int *seq, int maxPost,
                        int bucket, int semi,
                        int x0, int y0, const int c0[3],
                        int x1, int y1, const int c1[3],
                        int x2, int y2, const int c2[3]) {
    if (*nPost >= maxPost || g_nFxPrims >= 64) return 0;
    FxPrim *p = &g_fxPrims[g_nFxPrims];
    p->kind = semi;
    p->x[0] = x0; p->y[0] = y0;
    p->x[1] = x1; p->y[1] = y1;
    p->x[2] = x2; p->y[2] = y2;
    memcpy(p->c[0], c0, 3 * sizeof(int));
    memcpy(p->c[1], c1, 3 * sizeof(int));
    memcpy(p->c[2], c2, 3 * sizeof(int));
    int idx = g_nFxPrims++;
    PostEnt pe;
    memset(&pe, 0, sizeof(pe));
    pe.bucket = bucket; pe.seq = (*seq)++;
    pe.kind = 6; pe.item = -1; pe.tri0 = idx; pe.ntri = 0;
    post[(*nPost)++] = pe;
    return 1;
}
/* store the glint quad prim (kind 2) + its 641 entry — emitted FIRST
 * (the engine's add order: func_8008E794 runs BEFORE func_8008EA68, so
 * the glint sits at the 641 chain TAIL = painted LAST within the bucket
 * = ON TOP of the ring's opaque pair). */
static int fx_emit_glint(PostEnt *post, int *nPost, int *seq, int maxPost,
                         int px, int py, int r, int g, int b) {
    if (*nPost >= maxPost || g_nFxPrims >= 64) return 0;
    FxPrim *p = &g_fxPrims[g_nFxPrims];
    p->kind = 2;
    p->x[0] = px; p->y[0] = py;
    p->c[0][0] = r; p->c[1][0] = g; p->c[2][0] = b;
    int idx = g_nFxPrims++;
    PostEnt pe;
    memset(&pe, 0, sizeof(pe));
    pe.bucket = 641; pe.seq = (*seq)++;
    pe.kind = 6; pe.item = -1; pe.tri0 = idx; pe.ntri = 0;
    post[(*nPost)++] = pe;
    return 1;
}

static int fx_water_zone_collect(Frame *fb, const Renderer *R,
                                 const CamPose *cam,
                                 PostEnt *post, int *nPost, int *seq,
                                 int maxPost) {
    const Sh1x *sx = &R->sc->sh1x;
    const ShEnv *env = R->env;
    g_nFxPrims = 0;
    if (!env) return 0;
    int execOn = (env->field_0 == SHENUM_1) &&
                 (env->cur.flashlightLensFlareIntensity != 0);
    if (!(execOn && !g_flaresys.waterInhibit && !g_flaresys.skipWater &&
          sx->nWaterZones > 0 && R->sc && !getenv("FOGPOC_NORING")))
        return 0;
    mat4 view = mat4_view_from_quat(cam->pos, cam->q);
    const ShLight *L = &env->light;
    /* V43 E-14-2: the G3 apex + ring-corner projections below are
     * ENGINE px (the GTE 320x224 screen, H=224) — scale them to fb px
     * with the SAME factors the sibling FX use (the glint blit:
     * fb->w/320, fb->h/224; FX_TO_PX/FX_TO_PY in fx_pass). At the
     * default 320x224 res the factors are 1 — bit-identical.       */
    const float fxpX = (float)fb->w / 320.0f;
    const float fxpY = (float)fb->h / 224.0f;
        float ex = (float)g_fxLightPos[0] * (1.0f / 4096.0f);  /* the LIGHT */
        float ez = -(float)g_fxLightPos[2] * (1.0f / 4096.0f); /* not camera */
        for (int z = 0; z < sx->nWaterZones; z++) {
            const Sh1xWaterZone *wz = &sx->waterZones[z];
            /* v40 (audit B3): engine search (lens_flare.c:504-523)
             * `for (cur = zones; cur->isEnabled; cur++)` — the loop
             * TERMINATES at the first disabled entry; a later zone is
             * unreachable. The old `continue` skipped past disabled
             * entries and could match a later one — not verbatim.   */
            if (!wz->enabled) break;
            if (ex >= wz->minX && ex < wz->maxX && ez >= wz->minZ && ez < wz->maxZ) {
                /* inside: draw the wave tiles + glint + caustics.
                 * v32 (S18): DR_WAVE.TIM is NOW locally available — the
                 * func_8008E5B4 scroll (the two 32x32 quads into the
                 * live water tile, UV phases (ctr>>1)&0x1F and
                 * ((ctr+1)>>2)&0x1F, tpage 45 CLUT (224,0)) is ported:
                 * the counter lives on the 30Hz TICK discipline now
                 * (fx_water_scroll_sync, v34 — moved from here: this
                 * render pass runs once per OUTPUT frame, wrong for the
                 * shot / scrub paths); the tile state read here is
                 * whatever the tick grid advanced. The glint quad
                 * (func_8008E794) + the caustic ring (func_8008EA68)
                 * below are geometry-only: VERBATIM. */
                float lx = (float)g_fxLightPos[0] * (1.0f / 4096.0f);
                float ly = (float)g_fxLightPos[1] * (1.0f / 4096.0f);
                float lz = (float)g_fxLightPos[2] * (1.0f / 4096.0f);
                /* C3: illumination is RAW q11_4 (the GLB emits 8): the
                 * engine posY = Q4_TO_Q12(illum) = illum/16 ENGINE meters
                 * (lens_flare.c:88 — 0.5). The engine frame is y-DOWN, so
                 * the glTF y-UP plane height is NEGATED: 8 -> -0.5 m.
                 * Cross-checked against a freshly ripped DR0100.glb: the
                 * zone box (engine x -120..80, z -120..40) contains the
                 * MIZ*_DWA water channel (glTF x -0.5..0, z 46..58 =
                 * engine z -46..-58 -> inside), the SKIN6_1_ walkway tops
                 * sit at glTF y == 0 (the engine datum), and the water
                 * plane 0.5 m BELOW that datum (illumination 8 = engine
                 * y-down +0.5) is the under-the-grating sewer level — the
                 * MIZ*_DWA falls descend from y 0 through -8 into it.  */
                float posY = -wz->illumination;   /* glTF water plane     */
                /* func_8008E794: mirrored light position vy = posY*2 - vy */
                float gx = lx, gy = posY * 2.0f - ly, gz = lz;
                float vx = view.m[0] * gx + view.m[4] * gy + view.m[8] * gz + view.m[12];
                float vy = view.m[1] * gx + view.m[5] * gy + view.m[9] * gz + view.m[13];
                float vz = view.m[2] * gx + view.m[6] * gy + view.m[10] * gz + view.m[14];
                float d = -vz;
                /* v37: the glint COMPUTE ONLY — the PAINT runs AFTER the
                 * caustic ring below (W1-13: within OT bucket 641 the
                 * engine's AddPrim chain has the glint at the HEAD =
                 * drawn LAST = ON TOP of the ring pair). */
                int glintOn = 0, glintPx = 0, glintPy = 0;
                int glintR = 0, glintG = 0, glintB = 0;
                /* w55 e5r2 (cross-question d4p, closed): the engine near-gate
                 * is (RotTransPers()*4) >= 128 (func_8008E794,
                 * lens_flare.c:640; the same 0.5m family as billboard.c:263).
                 * RotTransPers returns SZ3>>2 (libgte smp_02.o disassembly —
                 * the ipd2gltf/V45 E-1 chain), so the gate is Q8 view z >=
                 * 128, i.e. the MIRRORED point >= 0.5 m ahead INCLUSIVE. The
                 * old `d > 0.5f` failed only at exactly 0.5 m — the literal
                 * Q8-lattice form restores the engine boundary.        */
                if ((int)(d * 256.0f) >= 128) {
                    /* the engine glint projection: the mirrored point
                     * (v40: NTSC GTE H=224)                             */
                    float invd = 224.0f / d;
                    /* w5-audit (F16, reimplemented): the GTE screen store
                     * is FLOOR (MAC>>16 == arithmetic floor) + PushSXY
                     * saturation (gte.cpp:353-380 — the gte_snap_screen
                     * family, v43 E-11-2); the PR's (int) TRUNC form (and
                     * the pre-fix C's) is a latent deviation for negative
                     * center-relative coords. w9-audit (F16-bounds): the
                     * saturation window applies to the CENTER-RELATIVE
                     * store — the world path runs OFX=OFY=0 (no
                     * SetGeomOffset in the engine's world render; the
                     * tree-wide sites are the item-screen save/restore
                     * and the special-pass -1024 pairs), so PushSXY's
                     * [-1024,1023] per axis (gte.cpp:691-698 adds OFX
                     * BEFORE the :353-380 clamp) applies directly; the
                     * center enters at raster. The old [-1184,863]/
                     * [-1136,911] windows presumed screen-absolute
                     * storage (OFX=160/OFY=112) — off by the center
                     * shift for far-offscreen corners. */
                    glintPx = (int)floorf(vx * invd);
                    if (glintPx < -1024) glintPx = -1024;
                    else if (glintPx > 1023) glintPx = 1023;
                    /* V48 (W-audit B): engine y-DOWN screen — negate the
                     * glTF view vy. The mirrored light point is correct in
                     * world space (gy = posY*2 - ly, the engine mirror
                     * lens_flare.c:624); only the screen projection was
                     * flipped, painting the glint mirrored above the
                     * water band instead of ON it (:635-676 projects the
                     * ENGINE view y onto the y-DOWN screen).            */
                    glintPy = (int)floorf(-vy * invd);
                    if (glintPy < -1024) glintPy = -1024;
                    else if (glintPy > 1023) glintPy = 1023;
                    /* brightness: sin(clamp(angle-40°,<=90°)) — the
                     * angle is scr_l_ang_z; r=sin>>6 g=(sin*7)>>9 b=(sin*5)>>9 */
                    int ang0 = g_flaresys.scrLAngZ - fx_q12_angle(40.0f);
                    if (ang0 > fx_q12_angle(90.0f)) ang0 = fx_q12_angle(90.0f);
                    int sinA = sh_math_sin(ang0);
                    if (sinA < 0) sinA = 0;
                    glintR = sinA >> 6;
                    glintG = (sinA * 7) >> 9;
                    glintB = (sinA * 5) >> 9;
                    glintOn = 1;
                }   /* engine glint gate only (func_8008E794:635) */
                /* v43: the glint joins the OT at bucket 641 BEFORE the ring
                 * segments (the engine's add order — func_8008E794 runs
                 * before func_8008EA68) = the LOWEST water seq = painted
                 * LAST within 641 = ON TOP of the ring's opaque pair
                 * (W1-13). */
                if (getenv("FOGPOC_GINTDBG"))
                    fprintf(stderr, "[gint] zone=%d light=(%.2f,%.2f,%.2f) "
                            "mirror=(%.2f,%.2f,%.2f) d=%.2f glintOn=%d "
                            "px,py=(%d,%d) rgb=(%d,%d,%d) angZ=%d illum=%.2f\n",
                            z, lx, ly, lz, gx, gy, gz, d, glintOn,
                            glintPx, glintPy, glintR, glintG, glintB,
                            g_flaresys.scrLAngZ, posY);
                if (glintOn)
                    fx_emit_glint(post, nPost, seq, maxPost,
                                  glintPx, glintPy,
                                  glintR, glintG, glintB);
                /* func_8008EA68 (lens_flare.c:690-823) — the caustic
                 * ring, VERBATIM geometry: 8 segments of 45deg in the
                 * LIGHT's yaw frame; the ring sits AT the water plane
                 * posY (sp50.coord.t[1] = Q12_TO_Q8(posY) — M3: NOT
                 * the mirrored-light height gy) with the anchor x/z =
                 * the LIGHT position (func_8008EA68(rot, pos, posY)).
                 * Inner ring radius = FP_MULTIPLY(sin, Q8(0.2), 10)
                 * (MINOR-2: the engine's shift-10 quirk = 4x the
                 * intended 0.2 m — max 0.8 m, 0.56 m at the 45deg
                 * sample) at +Q8(1.2); outer = Q12_MULT(sin, Q8(2.2))
                 * = 2.2 m at +Q8(1.5); the outer edge floats Q8(0.2)
                 * BELOW the plane (engine y-down +0.2 -> glTF -0.2).
                 * The yaw = ratan2(rot->vx, rot->vz) (lens_flare.c:721)
                 * over the ENGINE frame = atan2(dir[0], -dir[2]) in
                 * glTF (MINOR-3). M4: per segment the engine draws an
                 * OPAQUE G4 + OPAQUE G3 + SEMI G4 + SEMI G3 (762-791):
                 * the v30 port drew only the semi pair.
 *
 * v31.1: the ring draw is UNCONDITIONAL in the engine — only the
 * GLINT has a depth gate ((RotTransPers()*4)>=128, func_8008E794:
 * 635); func_8008EA68 has NO gate (lens_flare.c:683-825) — the v30
 * nest put the ring under the glint gate.                 */
                {
                    /* the engine 2D rotation (sp50.coord):
                     * m[0][0]=cos m[0][2]=sin m[2][0]=-sin m[2][2]=cos
                     * over the ENGINE x/z; glTF = (x,-y,-z) of the
                     * engine vertex + the glTF light anchor:
                     *   v.gl.x = lx + ( cos*x + sin*z)>>12 /256
                     *   v.gl.y = posY - vy/256
                     *   v.gl.z = lz + ( sin*x - cos*z)>>12 /256       */
                    float yawDeg = atan2f((float)L->dir[0],
                                          -(float)L->dir[2])
                                  * (180.0f / (float)M_PI);
                    int yawQ = fx_q12_angle(yawDeg);
                    int cyw = sh_math_cos(yawQ), syw = sh_math_sin(yawQ);
                    /* the projected CENTER spC0 = (0, 0, Q8(0.7)) —
                     * the G3 wedge apex; the engine projects it ONCE
                     * (packedXy, lens_flare.c:736-738)                */
                    int cScx = 0, cScy = 0, cVis = 0;
                    {
                        float cwx = lx + (float)(((int64_t)syw * 179) >> 12) / 256.0f;
                        float cwz = lz - (float)(((int64_t)cyw * 179) >> 12) / 256.0f;
                        float cpx = view.m[0] * cwx + view.m[4] * posY + view.m[8] * cwz + view.m[12];
                        float cpy = view.m[1] * cwx + view.m[5] * posY + view.m[9] * cwz + view.m[13];
                        float cpz = view.m[2] * cwx + view.m[6] * posY + view.m[10] * cwz + view.m[14];
                        float cdd = -cpz;
                        if (cdd > 0.05f) {
                            float civ = 224.0f / cdd;  /* v40: NTSC 224 */
                            /* w5-audit (F16, reimplemented): floor +
                             * PushSXY saturation (see the glint site) */
                            int aex = (int)floorf(cpx * civ);
                            if (aex < -1024) aex = -1024; else if (aex > 1023) aex = 1023;
                            /* V48 (W-audit B): engine y-DOWN screen — the
                             * G3 apex must negate the glTF view cpy      */
                            int aey = (int)floorf(-cpy * civ);
                            if (aey < -1024) aey = -1024; else if (aey > 1023) aey = 1023;
                            cScx = (int)(aex * fxpX) + (int)(fb->w / 2);
                            cScy = (int)(aey * fxpY) + (int)(fb->h / 2);
                            cVis = 1;
                        }
                    }
                    for (int i = 0; i < 8; i++) {
                        int curA = i * fx_q12_angle(45.0f);
                        int nxtA = (i + 1) * fx_q12_angle(45.0f);
                        int sn1 = sh_math_sin(curA), cs1 = sh_math_cos(curA);
                        int sn2 = sh_math_sin(nxtA), cs2 = sh_math_cos(nxtA);
                        /* inner: FP_MULTIPLY(sin, Q8(0.2), 10) + the
                         * Q8(1.2) base — Q8 ints (lens_flare.c:755-758) */
                        int in0x = (int)(((int64_t)sn1 * 51) >> 10);
                        int in0z = (int)(((int64_t)cs1 * 51) >> 10) + 307;
                        int in1x = (int)(((int64_t)sn2 * 51) >> 10);
                        int in1z = (int)(((int64_t)cs2 * 51) >> 10) + 307;
                        /* outer: Q12_MULT(sin, Q8(2.2)) + Q8(1.5)      */
                        int ou0x = (int)(((int64_t)sn1 * 563) >> 12);
                        int ou0z = (int)(((int64_t)cs1 * 563) >> 12) + 384;
                        int ou1x = (int)(((int64_t)sn2 * 563) >> 12);
                        int ou1z = (int)(((int64_t)cs2 * 563) >> 12) + 384;
                        /* glTF corners: inner (vy=0) at the plane,
                         * outer (vy=Q8(0.2)=51) 0.2m BELOW (glTF -0.2) */
                        float wpts[4][3] = {
                            { lx + (float)(((int64_t)cyw * in0x + (int64_t)syw * in0z) >> 12) / 256.0f,
                              posY,
                              lz + (float)(((int64_t)syw * in0x - (int64_t)cyw * in0z) >> 12) / 256.0f },
                            { lx + (float)(((int64_t)cyw * in1x + (int64_t)syw * in1z) >> 12) / 256.0f,
                              posY,
                              lz + (float)(((int64_t)syw * in1x - (int64_t)cyw * in1z) >> 12) / 256.0f },
                            { lx + (float)(((int64_t)cyw * ou0x + (int64_t)syw * ou0z) >> 12) / 256.0f,
                              posY - 51.0f / 256.0f,
                              lz + (float)(((int64_t)syw * ou0x - (int64_t)cyw * ou0z) >> 12) / 256.0f },
                            { lx + (float)(((int64_t)cyw * ou1x + (int64_t)syw * ou1z) >> 12) / 256.0f,
                              posY - 51.0f / 256.0f,
                              lz + (float)(((int64_t)syw * ou1x - (int64_t)cyw * ou1z) >> 12) / 256.0f },
                        };
                        /* project the 4 corners (RotTransPers4)       */
                        int sxp[4], syp[4];
                        int vis = 1;
                        for (int k = 0; k < 4; k++) {
                            float wx = wpts[k][0], wy = wpts[k][1], wz2 = wpts[k][2];
                            float px = view.m[0] * wx + view.m[4] * wy + view.m[8] * wz2 + view.m[12];
                            float py = view.m[1] * wx + view.m[5] * wy + view.m[9] * wz2 + view.m[13];
                            float pz = view.m[2] * wx + view.m[6] * wy + view.m[10] * wz2 + view.m[14];
                            float dd = -pz;
                            if (dd <= 0.05f) { vis = 0; break; }
                            float iv = 224.0f / dd;    /* v40: NTSC 224 (RotTransPers4) */
                            /* w5-audit (F16, reimplemented): floor +
                             * PushSXY saturation — see the glint site */
                            int rex = (int)floorf(px * iv);  /* engine px, ctr */
                            if (rex < -1024) rex = -1024; else if (rex > 1023) rex = 1023;
                            /* V48 (W-audit B): engine y-DOWN screen — the
                             * ring corners must negate the glTF view py;
                             * the ring geometry itself is already AT the
                             * water plane in world space (posY), so this
                             * is what puts the visible annulus ON the
                             * water band instead of at the frame top   */
                            int rey = (int)floorf(-py * iv);
                            if (rey < -1024) rey = -1024; else if (rey > 1023) rey = 1023;
                            sxp[k] = (int)(rex * fxpX) + (int)(fb->w / 2);
                            syp[k] = (int)(rey * fxpY) + (int)(fb->h / 2);
                        }
                        if (getenv("FOGPOC_RINGDBG"))
                            fprintf(stderr, "[ring] seg=%d vis=%d ctr=(%d,%d) "
                                    "corners=(%d,%d)(%d,%d)(%d,%d)(%d,%d) "
                                    "light=(%.2f,%.2f,%.2f) posY=%.2f "
                                    "yawDeg=%.1f\n",
                                    i, vis, cScx, cScy,
                                    sxp[0], syp[0], sxp[1], syp[1],
                                    sxp[2], syp[2], sxp[3], syp[3],
                                    lx, ly, lz, posY, yawDeg);
                        if (vis) {
                            /* the engine's per-segment polys
                             * (lens_flare.c:762-791; GPU quad split
                             * (v0,v1,v2)+(v1,v2,v3); the opaque pair
                             * at the FARTHER OT slot 641, the semi
                             * pair at the NEARER 639 blends OVER).
                             * PAINT ORDER (v31.1, exact): the OT walks
                             * bucket DESC (641 first) and within a
                             * bucket AddPrim is a HEAD insert — the
                             * LAST-added prim is at the chain head and
                             * draws FIRST = underneath; the engine adds
                             * g4 THEN g3 per bucket (812-815), so each
                             * bucket paints g3 UNDER g4 (paint seq g3[0]
                             * then g4[0], g3[1] then g4[1]). V44 (A-3):
                             * the port emits g4 BEFORE g3 (the engine's
                             * add order) so g3 takes the higher add-seq
                             * and paints first = below.                  */
                            const int g4o0[3] = { 20, 18, 12 };  /* P0 */
                            const int g4o1[3] = { 20, 18, 12 };  /* P1 */
                            const int g4o2[3] = { 4, 4, 4 };     /* P2 */
                            const int g4o3[3] = { 4, 4, 4 };     /* P3 */
                            const int g3o0[3] = { 24, 22, 12 };   /* C  */
                            const int g3s0[3] = { 8, 8, 4 };      /* C  */
                            const int g4s0[3] = { 4, 8, 4 };     /* P0 */
                            const int g4s1[3] = { 4, 8, 4 };     /* P1 */
                            const int g4s2[3] = { 0, 0, 0 };     /* P2 */
                            const int g4s3[3] = { 0, 0, 0 };     /* P3 */
                            const int g3s1[3] = { 4, 8, 4 };     /* P0 */
                            const int g3s2[3] = { 4, 8, 4 };     /* P1 */
                            /* v37 (W1-5): both ring pairs ride the OT
                             * walk at their buckets — opaque pair 641,
                             * semi pair 639. V41 C-3: the buckets are
                             * MESH-rule (insert (maxSZ>>otShift)>>2 =
                             * SZ>>3, otShift 1, bodyprog_80056D8C.c:855):
                             * bucket 641 = zQ8 [5128,5136) = [20.03125,
                             * 20.0625) m, bucket 639 = [5112,5120) =
                             * [19.96875, 20.0) m. W89 (item 3): the
                             * per-pixel fb->z gates (20.0625/20.0) are
                             * RETIRED — the OT walk's whole-prim order
                             * is the engine's only occlusion rule.
                             * Covered by NEARER-bucket prims exactly like
                             * the engine's OT walk. */
                            /* g4[0] OPAQUE (20,18,12)/(20,18,12)/(4,4,4)/(4,4,4)
                             * — emitted FIRST (V44 A-3: the engine's add
                             * order, lens_flare.c:812) so the g3 below
                             * takes the higher seq = painted first.     */
                            fx_emit_prim(post, nPost, seq, maxPost,
                                         641, 0,
                                         sxp[0], syp[0], g4o0,
                                         sxp[1], syp[1], g4o1,
                                         sxp[2], syp[2], g4o2);
                            fx_emit_prim(post, nPost, seq, maxPost,
                                         641, 0,
                                         sxp[1], syp[1], g4o1,
                                         sxp[2], syp[2], g4o2,
                                         sxp[3], syp[3], g4o3);
                            /* g3[0] OPAQUE (C,P0,P1) (24,22,12) — UNDER:
                             * emitted AFTER g4[0] (AddPrim(spD0,g4[0])
                             * then AddPrim(spD0,g3[0]), lens_flare.c:812-
                             * 813 — head insert => g3 draws FIRST =
                             * beneath the wedge)                            */
                            if (cVis)
                                fx_emit_prim(post, nPost, seq, maxPost,
                                             641, 0,
                                             cScx, cScy, g3o0,
                                             sxp[0], syp[0], g4o1,
                                             sxp[1], syp[1], g4o1);
                            /* g4[1] SEMI (4,8,4)/(4,8,4)/(0,0,0)/(0,0,0)
                             * — emitted FIRST (V44 A-3, lens_flare.c:814) */
                            fx_emit_prim(post, nPost, seq, maxPost,
                                         639, 1,
                                         sxp[0], syp[0], g4s0,
                                         sxp[1], syp[1], g4s1,
                                         sxp[2], syp[2], g4s2);
                            fx_emit_prim(post, nPost, seq, maxPost,
                                         639, 1,
                                         sxp[1], syp[1], g4s1,
                                         sxp[2], syp[2], g4s2,
                                         sxp[3], syp[3], g4s3);
                            /* g3[1] SEMI (C,P0,P1) (8,8,4)/(4,8,4)/(4,8,4) — UNDER:
                             * emitted AFTER g4[1] (AddPrim(spD4,g4[1])
                             * then AddPrim(spD4,g3[1]), lens_flare.c:814-
                             * 815)                                          */
                            if (cVis)
                                fx_emit_prim(post, nPost, seq, maxPost,
                                             639, 1,
                                             cScx, cScy, g3s0,
                                             sxp[0], syp[0], g3s1,
                                             sxp[1], syp[1], g3s2);
                        }
                    }
                }
                /* (the glint was ALREADY emitted above at its engine
                 * position — BEFORE the ring segments: the v43 conversion
                 * of this old tail blit left a SECOND fx_emit_glint here,
                 * a double-additive glint against the engine's single
                 * quad; found by the V42-gate re-review of PR #52 — the
                 * duplicate emission deleted.) */
            break;      /* first matching zone wins (engine returns it) */
        }
    }
    return g_nFxPrims;
}


/* ==================================================================== */
/* W87-B — THE LIGHT OVERLAP OVERLAY (the "cone of light").              */
/* WorldEnvRender_LightOverlapDraw + LightOverlapPolysDraw +             */
/* WorldEnvRender_LightScreenInfoGet/PositionGet — decomp                 */
/* src/bodyprog/world/light_overlap.c:176-405 (VERBATIM math; the        */
/* session-10 scope note at sh1_env.c "the overlap OVERLAY itself is     */
/* excluded" is hereby CLOSED — Aim 4 "ALL lens effects").               */
/*                                                                      */
/* ENGINE structure (all screen-space, center-relative ENGINE px):        */
/*  - Gate: g_WorldEnvRenderWork.enableTintLightOverlap (set per tick    */
/*    by WorldEnv_Apply -> WorldEnvRender_WorldLightTintSet,            */
/*    effects.c:918; the blend's func_8003FE04 flag — the PoC's          */
/*    env->cur.effectsInfo.enableTintLightOverlap, sh_blend_overlap).  */
/*    Drawn for EVERY light mode (None/Spot/Directional) — only preset  */
/*    5's tints carry it in the 21-preset table.                         */
/*  - radius = (Q12_MULT_ALT(intensity,500)<<10)/vz, then               */
/*    radius*(Q12(3)-Q12_MULT(depthScale, cos(ang_z)))/Q12(4);           */
/*    depthScale = vz < Q12(0.25) ? Q12(1) : Q12(1024)/vz                */
/*    (light_overlap.c:296-303; Q12_MULT_ALT = (a*b)/4096 TRUNC,        */
/*    fixed_point.h:187-189).                                           */
/*  - ringRadii = [2,4,7,10]/10 * radius; the ring CENTERS shift along   */
/*    the light's screen direction (cos(ang_xy), sin(ang_xy)) by         */
/*    sin(ang_z) (the beam seen side-on stretches the spot).            */
/*  - 4 rings of 17 points, j*Q12_ANGLE(22.5deg) = j*256, vertex CLAMP   */
/*    [-1024,1023] (the GPU 11-bit signed range).                       */
/*  - PRIMS (Init, light_overlap.c:45-122 + Draw :351-387):              */
/*      16 POLY_G3 fans  — center lightColor (pointLightTint), ring-0    */
/*          corners black — at org[0] under the tpages[1] DR_TPAGE      */
/*          (BlendMode_ADDITIVE) = ADDITIVE, drawn LAST of all buckets  */
/*          (over everything incl. the brightness G4).                  */
/*      3*16 POLY_G4 rings — ringColors = {black, worldTint/3,           */
/*          worldTint*2/3, worldTint} gradient (WorldLightTintParamSet, */
/*          :131-139) — at org[1] under tpages[0] (BlendMode_           */
/*          SUBTRACTIVE) = SUBTRACTIVE, over the flare's front sprites. */
/*      16 POLY_F4 edges — flat worldTint, joining ring-3's points to    */
/*          the screen BORDER 16-gon (edgePoints, :53-74: gsScreenWidth */
/*          320 / gsScreenHeight 224 halves) — SUBTRACTIVE at org[1].   */
/*  - PoC layering (the engine's bucket walk N..2 -> 1 -> 0): the        */
/*    under stage (rings+edges) paints after the flare sprites          */
/*    (fx_pass) + the water fx; the fan stage paints after the           */
/*    brightness overlay — both wired in render_frame's tail.           */
/* ==================================================================== */

/* Q12_MULT_ALT(a, b) = (a*b)/Q12(1.0f) — TRUNCATING division (C ints: */
/* toward zero), NOT the >>12 floor of Q12_MULT (fixed_point.h:183-189). */
static int fx_q12_mult_alt(int a, int b) {
    return (a * b) / 4096;
}

/* the shared per-frame overlay geometry (computed by the UNDER stage,
 * consumed by the FAN stage — the engine computes both in ONE draw)   */
typedef struct {
    int on;
    int sx, sy;                 /* the light's screen pos (engine px) */
    int ringRadii[4];
    int cx[4], cy[4];           /* ring centers (engine px)           */
    int px[4][17], py[4][17];   /* ring points (CLAMPed, engine px)    */
    int fanCol[3];              /* lightColor = pointLightTint         */
    int ringCol[4][3];          /* black, wt/3, 2wt/3, wt              */
} FxOverlapGeom;
static FxOverlapGeom g_fxOv;

/* WorldEnvRender_LightScreenInfoGet (light_overlap.c:178-207) — the
 * OVERLAY's OWN screen info. Unlike the flare exec (whose Gate 2 kills
 * the whole branch at vz <= proj/2), the overlay CONSUMES the CLAMPED
 * position: LightScreenPositionGet (:253-276) projects the point
 * CLAMPED to the vz = scr_z/2 (=112 Q8) plane ALONG THE BEAM when the
 * light is nearer than half the geom screen distance. The pos is
 * Q12->Q8 quantized (coord.workm.t = Q12_TO_Q8(pos), :193-195) and the
 * projection is INTEGER division ((tmp*scr_z)/vz, :271-273 — C trunc).
 * The angles (AngleGet, :209-249) run BEFORE the clamp on the TRUE
 * view pos/dir — the same math fx_lens_exec carries (V48: the engine
 * view frame is the T=diag(1,-1,-1) reflection of the PoC glTF view;
 * ang_xy needs the negated normal y, ang_z is frame-invariant).       */
static void fx_overlap_geom_build(const Renderer *R, const CamPose *cam) {
    const ShEnv *env = R->env;
    const ShLight *L = &env->light;
    memset(&g_fxOv, 0, sizeof(g_fxOv));
    if (!env->cur.effectsInfo.enableTintLightOverlap) {
        if (getenv("FOGPOC_OVDBG"))
            fprintf(stderr, "[ov] OFF plt=(%d,%d,%d) wt8=(%d,%d,%d)\n",
                    env->cur.effectsInfo.pointLightTint[0],
                    env->cur.effectsInfo.pointLightTint[1],
                    env->cur.effectsInfo.pointLightTint[2],
                    env->cur.effectsInfo.worldTint8[0],
                    env->cur.effectsInfo.worldTint8[1],
                    env->cur.effectsInfo.worldTint8[2]);
        return;
    }
    fx_light_anchor(&R->sc->sh1x, cam);   /* the ONE shared light anchor */
    /* world pos (Q12, glTF) -> the engine Q8 grid (>>4 floor) — the
     * coord.workm.t = Q12_TO_Q8(pos) quantize happens BEFORE the view
     * transform (light_overlap.c:193-195); the PoC view matrix is float
     * METERS, so carry the Q8-grid value as meters (q8/256)            */
    float pxm = (float)(g_fxLightPos[0] >> 4) * (1.0f / 256.0f);
    float pym = (float)(g_fxLightPos[1] >> 4) * (1.0f / 256.0f);
    float pzm = (float)(g_fxLightPos[2] >> 4) * (1.0f / 256.0f);
    mat4 view = mat4_view_from_quat(cam->pos, cam->q);
    float vx = view.m[0] * pxm + view.m[4] * pym + view.m[8] * pzm
               + view.m[12];
    float vy = view.m[1] * pxm + view.m[5] * pym + view.m[9] * pzm
               + view.m[13];
    float vz = view.m[2] * pxm + view.m[6] * pym + view.m[10] * pzm
               + view.m[14];
    /* NOTE: NO d>0 guard — the engine's overlay does NOT bail for a
     * light behind the camera: the PositionGet CLAMP branch extrapolates
     * the point to the vz=112 plane ALONG THE BEAM (:253-268), which for
     * a behind-light lands far off-screen (the vertex CLAMPs bound the
     * geometry). fx_lens_exec's `d > 0.05` early-out is the FLARE's own
     * Gate-2 structure — NOT part of the overlay path.                  */
    {
        /* the angles on the UNCLAMPED view pos/dir (engine frame)      */
        float dwx = (float)L->dir[0] * (1.0f / 4096.0f);
        float dwy = (float)L->dir[1] * (1.0f / 4096.0f);
        float dwz = (float)L->dir[2] * (1.0f / 4096.0f);
        float dxv = view.m[0] * dwx + view.m[4] * dwy + view.m[8] * dwz;
        float dyv = view.m[1] * dwx + view.m[5] * dwy + view.m[9] * dwz;
        float dzv = view.m[2] * dwx + view.m[6] * dwy + view.m[10] * dwz;
        /* engine view coords: (vx, -vy, -vz) — the V48 axis map
         * (engine view +z = forward = the NEGATED glTF view z)          */
        int evx = (int)(vx * 256.0f), evy = (int)(-vy * 256.0f);
        int evz = (int)(-vz * 256.0f);
        int edx = (int)(dxv * 4096.0f), edy = (int)(-dyv * 4096.0f),
            edz = (int)(dzv * 4096.0f);
        /* ---- the clamp branch (LightScreenPositionGet :253-276) ---- */
        int tvx, tvy, tvz;
        if (112 < evz) {
            tvx = evx; tvy = evy; tvz = evz;
        } else {
            int tvecz = (edz != 0) ? edz : 1;   /* :259-264 the vz==0->1 */
            tvz = 112;
            tvx = ((112 - evz) * edx) / tvecz + evx;
            tvy = ((112 - evz) * edy) / tvecz + evy;
        }
        /* angles BEFORE the clamp (AngleGet on the true pos/dir) —
         * computed in the glTF view frame with the V48 negations     */
        float nl = sqrtf(vx * vx + vy * vy + vz * vz) + 1e-9f;
        float nd = sqrtf(dxv * dxv + dyv * dyv + dzv * dzv) + 1e-9f;
        float ox = vx / nl, oy = vy / nl, oz = vz / nl;
        float lxv = dxv / nd, lyv = dyv / nd, lzv = dzv / nd;
        float pxn = oy * lzv - oz * lyv;
        float pyn = oz * lxv - ox * lzv;
        float pzn = ox * lyv - oy * lxv;
        float pn = sqrtf(pxn * pxn + pyn * pyn + pzn * pzn) + 1e-9f;
        pxn /= pn; pyn /= pn; pzn /= pn;
        int angXY = (fx_q12_angle(atan2f(-pyn, pxn) * (180.0f / (float)M_PI))
                     - fx_q12_angle(90.0f)) & 4095;
        float cosz = ox * lxv + oy * lyv + oz * lzv;
        float rx = pyn * oz - pzn * oy;
        float ry = pzn * ox - pxn * oz;
        float rz = pxn * oy - pyn * ox;
        float sinz = lxv * rx + lyv * ry + lzv * rz;
        int angZ = fx_q12_angle(atan2f(sinz, cosz) * (180.0f / (float)M_PI))
                   & 4095;
        /* ---- LightOverlapPolysDraw (:296-349) — VERBATIM ---------- */
        int depthScale;
        if (tvz < 1024)                    /* vz < Q12(0.25) */
            depthScale = 4096;              /* Q12(1.0f)                */
        else
            depthScale = 4194304 / tvz;    /* Q12(1024.0f) / vz (trunc)*/
        int radius = (fx_q12_mult_alt(L->intensity, 500) << 10) / tvz;
        /* W87-B fix: the engine divides by Q12(4.0f) = 16384 — the
         * predecessor's port carried 4096 (4<<10, a 10-bit shift slip),
         * making every ring 4x too large (radius 1716 vs the engine's
         * 429 at the same inputs — FOGPOC_OVDBG before/after evidence).
         * The factor (Q12(3)-ds*cosZ)/Q12(4) is a [0,1]-ish FRACTION of
         * radius1 ("Halves in size as the light turns away", :302).      */
        radius = (radius * (12288 -
                            (int)(((int64_t)depthScale *
                                   (int64_t)sh_math_cos(angZ)) >> 12)))
                 / 16384;
        int rr[4];
        rr[0] = (radius * 2) / 10;
        rr[1] = (radius * 4) / 10;
        rr[2] = (radius * 7) / 10;
        rr[3] = radius;
        int aXyCos = sh_math_cos(angXY), aXySin = sh_math_sin(angXY);
        int aZSin = sh_math_sin(angZ);
        int sx = (tvx * 224) / tvz;        /* ((tmp*scr_z)/vz, :271)  */
        int sy = (tvy * 224) / tvz;
        for (int i = 0; i < 4; i++) {
            /* engine: Q12(radius - (rr>>1))/radius — a 0 radius (the
             * mid-blend intensity->0 transient, e.g. pair {5,2} +
             * --lensflare 0: fade in [3413,4096) has mode enum-2 + the
             * Default lightWeight=0 branch WHILE the tints stay non-zero
             * — PROBED: "[ov2] I=0 field0=2 flareType=0 fade=3808", the
             * render died in this division) is a MIPS div-by-zero =
             * UNPREDICTABLE on hardware; the C port guards it. The guard
             * is OUTPUT-IDENTICAL to the engine: with radius=0, rr[i]=0
             * so every downstream product carries a 0 factor (ccx =
             * mult(mult(mult(0, centerScale), cos), sin) = 0 however the
             * hardware's garbage centerScale reads) — the rings collapse
             * onto the light pos either way.                              */
            int centerScale = radius ?
                (radius - (rr[i] >> 1)) * 4096 / radius : 0;
            int ccx = fx_q12_mult_alt(
                fx_q12_mult_alt(fx_q12_mult_alt(rr[i], centerScale), aXyCos),
                aZSin);
            int ccy = fx_q12_mult_alt(
                fx_q12_mult_alt(fx_q12_mult_alt(rr[i], centerScale), aXySin),
                aZSin);
            g_fxOv.cx[i] = sx + ccx;
            g_fxOv.cy[i] = sy + ccy;
            g_fxOv.ringRadii[i] = rr[i];
            for (int j = 0; j < 17; j++) {
                int pc = sh_math_cos(j * 256);   /* j*Q12_ANGLE(22.5)   */
                int ps = sh_math_sin(j * 256);
                int ppx = fx_q12_mult_alt(rr[i], pc) + g_fxOv.cx[i];
                int ppy = fx_q12_mult_alt(rr[i], ps) + g_fxOv.cy[i];
                g_fxOv.px[i][j] = ppx < -1024 ? -1024 : (ppx > 1023 ? 1023 : ppx);
                g_fxOv.py[i][j] = ppy < -1024 ? -1024 : (ppy > 1023 ? 1023 : ppy);
            }
        }
        g_fxOv.sx = sx;
        g_fxOv.sy = sy;
        /* the colors (WorldEnvRender_WorldLightTintParamSet, :131-139):
         * ringColors = {black, worldTint/3, worldTint*2/3, worldTint};
         * lightColor = pointLightTint (the G3 fan's center)            */
        int wtR = env->cur.effectsInfo.worldTint8[0];
        int wtG = env->cur.effectsInfo.worldTint8[1];
        int wtB = env->cur.effectsInfo.worldTint8[2];
        g_fxOv.ringCol[0][0] = 0; g_fxOv.ringCol[0][1] = 0;
        g_fxOv.ringCol[0][2] = 0;
        g_fxOv.ringCol[1][0] = wtR / 3; g_fxOv.ringCol[1][1] = wtG / 3;
        g_fxOv.ringCol[1][2] = wtB / 3;
        g_fxOv.ringCol[2][0] = (wtR * 2) / 3;
        g_fxOv.ringCol[2][1] = (wtG * 2) / 3;
        g_fxOv.ringCol[2][2] = (wtB * 2) / 3;
        g_fxOv.ringCol[3][0] = wtR; g_fxOv.ringCol[3][1] = wtG;
        g_fxOv.ringCol[3][2] = wtB;
        g_fxOv.fanCol[0] = env->cur.effectsInfo.pointLightTint[0];
        g_fxOv.fanCol[1] = env->cur.effectsInfo.pointLightTint[1];
        g_fxOv.fanCol[2] = env->cur.effectsInfo.pointLightTint[2];
        g_fxOv.on = 1;
        if (getenv("FOGPOC_OVDBG"))
            fprintf(stderr, "[ov] light=(%d,%d) vz=%d radius=%d "
                    "rr=(%d,%d,%d,%d) angZ=%d tint=(%d,%d,%d)\n",
                    g_fxOv.sx, g_fxOv.sy, tvz, radius, rr[0], rr[1],
                    rr[2], rr[3], angZ, g_fxOv.fanCol[0],
                    g_fxOv.fanCol[1], g_fxOv.fanCol[2]);
    }
}

/* the UNDER stage — the 48 subtractive G4 rings + the 16 subtractive
 * F4 border edges (engine org[1]; painted OVER the flare front sprites,
 * under the brightness overlay). Called after fx_pass + the water fx.  */
static void fx_light_overlap_under(Frame *fb, const Renderer *R,
                                   const CamPose *cam) {
    fx_overlap_geom_build(R, cam);
    if (!g_fxOv.on) return;
    const float fxX = (float)fb->w / 320.0f;
    const float fxY = (float)fb->h / 224.0f;
    #define OV_PX(v) ((int)((v) * fxX) + (int)(fb->w / 2))
    #define OV_PY(v) ((int)((v) * fxY) + (int)(fb->h / 2))
    /* the 3x16 G4 rings: (P0,P1,P2,P3) = (ring i j, ring i j+1,
     * ring i+1 j, ring i+1 j+1); r0/r1 = ringCol[i], r2/r3 =
     * ringCol[i+1] (:368-379) — GPU quad split (v0,v1,v2)+(v1,v2,v3)   */
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 16; j++) {
            int x0 = OV_PX(g_fxOv.px[i][j]),     y0 = OV_PY(g_fxOv.py[i][j]);
            int x1 = OV_PX(g_fxOv.px[i][j + 1]), y1 = OV_PY(g_fxOv.py[i][j + 1]);
            int x2 = OV_PX(g_fxOv.px[i + 1][j]), y2 = OV_PY(g_fxOv.py[i + 1][j]);
            int x3 = OV_PX(g_fxOv.px[i + 1][j + 1]),
                y3 = OV_PY(g_fxOv.py[i + 1][j + 1]);
            fx_blit_gouraud_tri(fb, x0, y0, g_fxOv.ringCol[i],
                                x1, y1, g_fxOv.ringCol[i],
                                x2, y2, g_fxOv.ringCol[i + 1], 2, R->opts.ps1, R->dither);
            fx_blit_gouraud_tri(fb, x1, y1, g_fxOv.ringCol[i],
                                x2, y2, g_fxOv.ringCol[i + 1],
                                x3, y3, g_fxOv.ringCol[i + 1], 2, R->opts.ps1, R->dither);
        }
    }
    /* the 16 F4 border edges: (ring3 j, ring3 j+1, border j,
     * border j+1) FLAT worldTint (Init :88-92 x2/x3 + Draw :356-359)  */
    {
        static const int edgePts[17][2] = {   /* Init :53-74 (320x224) */
            { 160,    0}, { 160,   56}, { 160,  112}, {  80,  112},
            {   0,  112}, { -80,  112}, {-160,  112}, {-160,   56},
            {-160,    0}, {-160,  -56}, {-160, -112}, { -80, -112},
            {   0, -112}, {  80, -112}, { 160, -112}, { 160,  -56},
            { 160,    0}
        };
        for (int j = 0; j < 16; j++) {
            int x0 = OV_PX(g_fxOv.px[3][j]),     y0 = OV_PY(g_fxOv.py[3][j]);
            int x1 = OV_PX(g_fxOv.px[3][j + 1]), y1 = OV_PY(g_fxOv.py[3][j + 1]);
            int x2 = OV_PX(edgePts[j][0]),       y2 = OV_PY(edgePts[j][1]);
            int x3 = OV_PX(edgePts[j + 1][0]),   y3 = OV_PY(edgePts[j + 1][1]);
            fx_blit_gouraud_tri(fb, x0, y0, g_fxOv.ringCol[3],
                                x1, y1, g_fxOv.ringCol[3],
                                x2, y2, g_fxOv.ringCol[3], 2, R->opts.ps1, R->dither);
            fx_blit_gouraud_tri(fb, x1, y1, g_fxOv.ringCol[3],
                                x2, y2, g_fxOv.ringCol[3],
                                x3, y3, g_fxOv.ringCol[3], 2, R->opts.ps1, R->dither);
        }
    }
    #undef OV_PX
    #undef OV_PY
}

/* the FAN stage — the 16 additive G3 fans (center lightColor -> ring-0
 * black; engine org[0] under tpages[1] = BlendMode_ADDITIVE — the
 * bucket-0 tail = painted over everything incl. the brightness G4).
 * Called AFTER the brightness overlay.                               */
static void fx_light_overlap_fans(Frame *fb, const Renderer *R,
                                 const CamPose *cam) {
    (void)R; (void)cam;
    if (!g_fxOv.on) return;
    const float fxX = (float)fb->w / 320.0f;
    const float fxY = (float)fb->h / 224.0f;
    #define OV_PX(v) ((int)((v) * fxX) + (int)(fb->w / 2))
    #define OV_PY(v) ((int)((v) * fxY) + (int)(fb->h / 2))
    int cX = OV_PX(g_fxOv.sx), cY = OV_PY(g_fxOv.sy);
    const int black[3] = { 0, 0, 0 };
    for (int j = 0; j < 16; j++) {
        fx_blit_gouraud_tri(fb, cX, cY, g_fxOv.fanCol,
                            OV_PX(g_fxOv.px[0][j]), OV_PY(g_fxOv.py[0][j]),
                            black, OV_PX(g_fxOv.px[0][j + 1]),
                            OV_PY(g_fxOv.py[0][j + 1]), black, 1, R->opts.ps1, R->dither);
    }
    #undef OV_PX
    #undef OV_PY
}
