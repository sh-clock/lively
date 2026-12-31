/* ==================================================================== */
/* v26 — SH1X v3 ENGINE FX (docs/SH1X_EXTRAS_V3_FX.md)                    */
/* ==================================================================== */
/* LENS FLARE (the flashlight glow; shLensFlareExec/Draw/Effect_Draw,
 * src/bodyprog/gfx/lens_flare.c — VERBATIM math, PS1-fixed-point semantics
 * preserved via Q12 ints) + WATER SHIMMER (the DR/DRU sewer system:
 * func_8008E5B4 wave tiles + func_8008E794 light-glint mirror quad +
 * func_8008EA68 caustic ring) + PROP ANIM DRIVERS (the decomp map
 * WorldObjects_Update code: FAN_HIDE rng spin, FAN0_HID 16-blade ±90°,
 * TV LCG noise, MOVACHES translate) + USER LIGHT (the programmable
 * flashlight — engine-native free-world light via NULL bone coords).
 *
 * THE CUSTOM FLARE PATH'S POSITION HALF IS PORTED (W149, the W148 census
 * C8 residual — it was W89-f "unmodeled", audit/w88/worldobjects.md §6.3
 * item 3). In the game, LensFlareType_Custom (1) is the CUTSCENE-driven
 * flare: func_8003F4DC (effects.c:493-570) takes the light DIRECTION
 * from g_SysWork.lightRotation (the Custom rot, :532) through the
 * lensFlareBoneCoord hierarchy matrix (coord0 — :516: `*lightBoneCoord =
 * sysWork->lensFlareBoneCoord;` game.h:391, GsCOORDINATE2*) and the light
 * POSITION from the bone pair (Gfx_FlashlightPositionUpdate's coord1
 * branch, bodyprog_80055028.c:261-275): Game_FlashlightAttribsSet,
 * effects.c:211-219 sets lightBoneCoord = playerBoneCoords[HarryBone_
 * Torso] (:214 — the position feed) + lensFlareBoneCoord =
 * playerBoneCoords[HarryBone_Root] (:215) + lightPosition Q12(-0.08,
 * -0.28, 0.12) + lightRotation (-15 deg, 0, 0); the room loads arm it
 * (map6_s00.c:386-390), the event scripts NULL/redirect it at runtime
 * (e.g. the Ouroboros stand map7_s02_2.c:1841-1842; the NULL-road
 * fallback screen/data.c:29 `.lens_flare = LensFlareType_Custom`).
 * The PoC now carries the POSITION half verbatim — the g_lensFlareBoneArm
 * carrier (sh1_env.c) feeds the ONE-light anchor
 * (sh_user_light_world_pos's coord1 branch: the ANM skin write's
 * composed Harry torso-bone world, Q12 R + Q8 t, through the exact
 * Q12_TO_Q8 -> ApplyMatrix row-dot -> Q8_TO_Q12 fixed-point law), armed
 * by default (the room-load attribs), NULLed by the cutscene LIGH
 * takeover and re-armed by its restore (sh1_playback_selfview.c). The
 * DIRECTION half keeps its documented stand-in — the verbatim -15 deg,
 * 0, 0 constant in the Custom default (sh1_billboard.c:398-399) rotated
 * by the camera frame, and the authored beam of the --userlight / camdat
 * light.rot free-world light. The schema-side contract is documented in
 * tools/camtrack.html's doc string (the CUSTOM FLARE PATH paragraph) —
 * authors wanting a Custom-flavored light today author it as a
 * per-track/model lensFlare preset or a --userlight world pose; the bone
 * carrier rides the LIVE player inst (no authored surface arms it —
 * the engine's own law: the bones are runtime pointers, never data).
 *
 * All features are GATED by the GLB's SH1X v3 extras: absent fields =
 * feature off, the pre-v26 render unchanged (the graceful no-op
 * contract, docs/SH1X_EXTRAS_V3_FX.md).
 *
 * Q12 helpers (the engine's fixed-point):                            */

/* Q12 fixed-point helpers on s32 (Math_Sin/Cos are the RAW LUT lookups) */
#define FX_Q12_SHIFT 12
static int fx_q12_mul(int a, int b) {              /* Q12_MULT */
    return (int)(((int64_t)a * (int64_t)b) >> FX_Q12_SHIFT);
}
static int fx_q12_angle(float deg) {              /* Q12_ANGLE (truncate) */
    return (int)(deg / 360.0f * 4096.0f);
}
static int fx_div_fast(int a, int b) {             /* DIV_FAST
 * (arithmetic.h:168): a >> log2(b) for the power-of-2 divisors the
 * engine macro supports — FLOOR semantics for odd negatives (C / is
 * trunc-toward-0; the engine's shift floors). v31 MINOR-4.            */
    switch (b) {
    case 2:   return a >> 1;
    case 4:   return a >> 2;
    case 8:   return a >> 3;
    case 16:  return a >> 4;
    case 32:  return a >> 5;
    case 64:  return a >> 6;
    case 128: return a >> 7;
    case 256: return a >> 8;
    /* W119 (the #466 follow-up, repo-wide completion): the macro's
     * terminal row is 0 — the shift-0 IDENTITY for EVERY other b
     * (b==0 included: DIV_FAST(a,0) == a, not 0). The old
     * `b ? a / b : 0` default was the same non-verbatim form PR #466
     * eradicated in sh1_vcam.c's vc_div_fast. Latent only (both call
     * sites pass 2/8/16) but the law is the law. */
    default:  return a;   /* the shift-0 identity row */
    }
}
static int fx_min(int a, int b) { return a < b ? a : b; }

/* vwOresenHokan — vw_calc.c:878-919 (0x8004A7C8) VERBATIM (fixed C1):
 * kukan_w = (max-min)/(n-1) truncating; amari = (x-min) % kukan_w;
 * kukan_no = (x-min) / kukan_w; out = (y[k]*(w-amari) + y[k+1]*amari)/w.
 * The v30 body rounded t = ((x-x0)*(n-1)+span/2)/span with an INTEGER
 * division, so the fraction f was ALWAYS 0 — every interior input
 * stepped to the nearest entry (the n=2 pow table returned dat[0]=0
 * for ALL x in (0,4096); dist 1000 -> 3686 vs the engine's 4454).      */
static int fx_oresen_hokan(const int *dat, int n, int x, int x0, int x1) {
    int amari, kukanW, kukanNo, outY;
    if (x >= x1) return dat[n - 1];
    if (x < x0)  return dat[0];
    kukanW = (x1 - x0) / (n - 1);
    if (kukanW <= 0) return dat[0];       /* degenerate span guard */
    amari  = (x - x0) % kukanW;
    kukanNo = (x - x0) / kukanW;
    if (kukanNo >= (n - 1)) return dat[n - 1];
    if (kukanNo < 0)        return dat[0];
    outY = (dat[kukanNo] * (kukanW - amari) + dat[kukanNo + 1] * amari) / kukanW;
    return outY;
}

/* --- lens flare work state (s_LensFlareWork subset, lens_flare.h) --- */
typedef struct {
    int enabled;          /* gates: Spot mode + EnableLensFlare + user on */
    int flareInhibit;
    int waterInhibit;
    int syncDrawExecF;
    int nowEffRate;       /* Q12 */
    int tgtEffRate;       /* Q12 */
    int scrLPos[3];       /* screen x,y + vz (engine px, screen-centered) */
    int scrLAngXY;        /* Q12 angle */
    int scrLAngZ;         /* Q12 angle */
    int centerVisible;
    int chaseKill;        /* W102 A2: the shLensFlareDraw chase-kill
                             (lens_flare.c:199-203) — the WALK twin's
                             per-tick carry (the last walked tick's
                             vcRetCamMvSmoothF()==CHASE verdict); fx_pass
                             consumes + clears it, and ORs in the LIVE
                             same-frame read (vcam_flare_chase_kill) */
    int counter;          /* D_800AFDAC (water wave scroll counter) */
    int skipWater;        /* v43: the Gate-2 verdict (lens_flare.c:69-79) —
                              the z<=proj/2 early-return skips the water
                              branch; carried by the exec for the collect */
} LensFlareWork;

static LensFlareWork g_flaresys;
static int g_fxLightPos[3];   /* v26: the engine-anchored FX light pos (Q12, glTF) */

/* W135-A4: LensFlare_LensFlareEnable — lens_flare.c:41-44 VERBATIM
 * (`g_LensFlareWork.flare_inhibit_f = false`). The drivers' END restore
 * stack runs it (AMUSE2's own default, map6_s04_2.c:3164; NURSE2's
 * map7_s01_2.c:539; the class list A1 §2.5 #5) after the case-0 boot's
 * LensFlare_LensFlareDisable (:2767) held the flare off for the whole
 * cutscene. Public for the walk's sem_end chain (the unity TU's
 * sh1_dms.c rides before this file). */
void sh1_lens_flare_enable(void)
{
    g_flaresys.flareInhibit = 0;
}
/* W171 (lens-flare audit): LensFlare_LensFlareDisable -- lens_flare.c:36-39
 * VERBATIM (`g_LensFlareWork.flare_inhibit_f = true`). The drivers' case
 * BODIES call it (36 sites over 18 corpus fns, 0 guarded): 12 drivers
 * disable at their first case so the `if (!flare_inhibit_f)` gate at
 * lens_flare.c:63-64 keeps the flare off for the whole cutscene (the
 * water-shimmer branch is OUTSIDE that gate, lens_flare.c:83-98 — under
 * the flag the flare block incl. Gate-2's early return at :77-80 is
 * skipped and the water KEEPS RUNNING, owned by Gate 1
 * (bodyprog_80055028.c:102) + water_inhibit_f at :84 alone), and the
 * driver's own default clause re-enables. The PoC had only the Enable
 * half, so every one of those cutscenes drew the flare the engine held
 * off. */
void sh1_lens_flare_disable(void)
{
    g_flaresys.flareInhibit = 1;
}
/* v45 (N1-F1): the tick-fired easing gate. The ENGINE eases the rate
 * once per 30 Hz MainLoop iteration (shLensFlareDraw inside the single
 * while(true) body, game_main.c:222 — one iteration = one displayed
 * frame; there is no second easing between displayed frames). The PoC
 * had the easing in fx_pass = PER RENDERED FRAME: at --fps 60 that is
 * 2 easings per tick (the flare ramps/fades 2x too fast, and the
 * duplicated frame F(2k+1) is no longer byte-identical to F(2k)), and
 * live_save_final's extra live_render eased one step past the loop's
 * last frame (same class the v40 C-F3 fix closed for the water pair).
 * Gate: live_advance sets the flag when a game tick actually fired;
 * fx_pass eases ONLY on a tick-fired render (once per fired tick) and
 * clears it. The deterministic --shot/--r2shot paths never set it —
 * the W60 walk twin already eases once per walked tick, so the final
 * paint renders the held rate exactly: N eases for N ticks, the
 * engine's tick-N state (the old paint-time ease made every golden
 * one halving-step ahead of the engine: t=1/30 showed 75% where the
 * engine displays 50%). */
static int g_fxEasePending;
/* shLensFlareMakeEffectTargetRate — lens_flare.c:230-255 VERBATIM (tables
 * copied 1:1; vwOresenHokan over the exact ranges).                    */
static int fx_flare_target_rate(int light_eff_pow, int scr_z, int scr_ang_z) {
    static const int pow_rate_dat[2] = { 0, 4096 };              /* Q12 0/1 */
    static const int dist_rate_dat[7] = {
        16384, 5324, 3686, 2867, 2048, 1433, 819   /* Q12 4/1.3/.9/.7/.5/.35/.2 */
    };
    static const int ang_z_rate_dat[7] = {
        614, 819, 1024, 1228, 1433, 2048, 5324    /* Q12 .15/.2/.25/.3/.35/.5/1.3 */
    };
    /* v31.1 truncation audit (self-caught): TO_FIXED(x,12) = (s32)(x*4096)
     * TRUNCATES — 0.3f = 0.3000000119 * 4096 = 1228.8 -> 1228 (the v30
     * 1229/1434 pairs rounded up); 0.35f = 0.3499999940 * 4096 = 1433.6
     * -> 1433. Values now bit-exact vs the decomp .data (lens_flare.c:
     * 237-247).                                                          */
    int pow_rate  = fx_oresen_hokan(pow_rate_dat, 2, light_eff_pow, 0, 4096);
    int dist_rate = fx_oresen_hokan(dist_rate_dat, 7, scr_z, 204, 3328);
    int ang_z_rate = fx_oresen_hokan(ang_z_rate_dat, 7, scr_ang_z,
                                     fx_q12_angle(75.0f), fx_q12_angle(167.0f));
    int ret = fx_q12_mul(ang_z_rate, fx_q12_mul(pow_rate, dist_rate));
    return fx_min(ret, 6144);                   /* MIN(tgt, Q12(1.5)) */
}

/* ---- sprite blit: setSemiTrans(1) + the tpage ABR bits -------------
 * engine: POLY_FT4 setSemiTrans(1) + tpage 44 — setSemiTrans only SETS
 * THE SEMI-FLAG (libgpu.h:253-254); the BLEND MODE is tpage bits 5-6:
 * 44>>5&3 = 01 = ADDITIVE (1.0xB + 1.0xF, saturating 5-bit per
 * channel). The snow/rain/flare sprites (tpage 44) and the DR_WAVE
 * tiles (tpage 45, same bits) all blend B+F — v32.2 relabel of the
 * v31 'mode-1 average' comments (the audit V32-C follow-up): the
 * visuals were pixel-verified before AND after; the change is comment-
 * only for the sprites (the code already did B+F). EXCEPT the flare
 * GHOST-3 sprite: its tpage is 76 (lens_flare.c:486, the ONLY non-
 * 44/45 tpage in the flare chain) — 76>>5&3 = 10 = ABR 2 =
 * BackgroundMinusForeground, the per-channel saturating B5-F5 clamp
 * 0 (swanstation gpu_types.h:56-57 + gpu_sw_backend.cpp:181-190) —
 * V44 A-1: sprAbr passes the caller's tpage ABR (2 = B-F, 1 = B+F). */
static void fx_blit_sprite_quad(
    Frame *fb, int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3,
    const unsigned char *idx_plane, int sw, int sh,
    const unsigned short clut[16], int primR, int primG, int primB,
    int sprAbr, int quantize, int dither) {
    /* rasterize the (possibly rotated) sprite quad: affine UV via edge
     * walk — same approach as raster_tri but on the sprite plane, in
     * PoC pixels (engine px scale fb->w/320).
     * W89 (item 3 of the W88 §9 list): NO per-pixel depth gate. The GPU
     * has no per-pixel depth (swanstation gpu_sw_backend.cpp DrawSpan
     * :360-402 — no depth test); the engine orders whole prims by OT
     * bucket alone. The flare sprites ride front_ot = org[1] (the
     * engine's lens_flare.c:328 `front_ot = &g_OrderingTable0[...].
     * org[1]`; the visible-branch core quads AddPrim there :345/:371,
     * quad 3 + the streaks/ghosts unconditionally :399/:447/:464/:479/
     * :494) = drawn LAST over everything; the PoC paints them in
     * fx_pass AFTER the OT walk (the same front-slot layering). The
     * retired V42 C-2 zGate (every caller passed <= 0 — dead since the
     * V53 carrier-body model mapped the engine's occluded branch to a
     * no-op) was a per-pixel fb->z draw gate this class never had on
     * hardware. */
    int minX = x0, maxX = x0, minY = y0, maxY = y0;
    int xs[4] = { x0, x1, x2, x3 }, ys[4] = { y0, y1, y2, y3 };
    for (int i = 1; i < 4; i++) {
        if (xs[i] < minX) minX = xs[i];
        if (xs[i] > maxX) maxX = xs[i];
        if (ys[i] < minY) minY = ys[i];
        if (ys[i] > maxY) maxY = ys[i];
    }
    /* W130: THE GPU PRIMITIVE SIZE LIMITS (gpu_sw_backend.cpp:452-455,
     * the constants gpu_types.h:16 — the law raster_tri (w77),
     * fire_blit_tri (W76-a5) and the w129 water blitters (PR #557's
     * fx_tri_gpu_oversize) carry): an oversized triangle is DROPPED,
     * not clipped. The GPU splits the quad (v0,v1,v2)+(v2,v1,v3)
     * (gpu_sw_backend.cpp:36-38) and each DrawTriangle runs its OWN
     * size test — so the drop is PER TRIANGLE: a quad with one
     * oversized half still paints the other. In ENGINE pixels on the
     * UNCLAMPED corners (fb px / the engine scale fb->w/320,
     * fb->h/224 — the PR #557 form). The A2c axis-aligned CONTROL
     * VARIANT below is untouched (its byte-identity contract stands —
     * in-limit quads take the same path as before).                    */
    int triOver[2] = { 0, 0 };
    {
        const float sX = (float)fb->w / 320.0f;
        const float sY = (float)fb->h / 224.0f;
        for (int t = 0; t < 2; t++) {
            const int ai = (t == 0) ? 0 : 2;   /* (v0,v1,v2)+(v2,v1,v3) */
            const int ci = (t == 0) ? 2 : 3;   /* corner 1 shared       */
            const float exa = (float)xs[ai] / sX, exb = (float)xs[1] / sX,
                        exc = (float)xs[ci] / sX;
            const float eyT = fminf((float)ys[ai], fminf((float)ys[1],
                                    (float)ys[ci])) / sY;
            const float eyB = fmaxf((float)ys[ai], fmaxf((float)ys[1],
                                    (float)ys[ci])) / sY;
            if (fabsf(exb - exa) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
                fabsf(exc - exb) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
                fabsf(exc - exa) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
                (eyB - eyT) >= (float)GPU_MAX_PRIMITIVE_HEIGHT)
                triOver[t] = 1;
        }
        if (triOver[0] && triOver[1]) return;  /* both halves dropped */
    }
    if (maxX < 0 || minX >= fb->w || maxY < 0 || minY >= fb->h) return;
    if (minX < 0) minX = 0;
    if (minY < 0) minY = 0;
    if (maxX >= fb->w) maxX = fb->w - 1;
    if (maxY >= fb->h) maxY = fb->h - 1;
    /* V42 A-2 (PR #53, gate re-derived): the general 2D affine UV solve
     * — the engine's POLY_FT4 rule. The GPU (swanstation gpu_sw_backend.
     * cpp:36-38) splits the quad (v0,v1,v2)+(v2,v1,v3) and CalcIDeltas
     * (:287-322) derives a FULL 2D affine map per triangle — du_dx AND
     * du_dy, dv_dx AND dv_dy — from the corner UVs; for the engine's
     * parallelogram quads with the INCLUSIVE texel window
     * (0,0)..(sw-1,sh-1) (setUV4's u1-u0+1 == the sheet width — the
     * W125-R1 note at the sample below) both triangles interpolate
     * the SAME map: u = (sw-1)*a, v = (sh-1)*b in sheet texels, where
     * (a,b) are the quad's own parallelogram coordinates P = P0 +
     * a*(P1-P0) + b*(P2-P0) — u follows the V0->V1 EDGE, v the V0->V2
     * edge, whatever the screen heading (the streaks' setUV4,
     * lens_flare.c:429: u along V0->V1, v along V0->V2 at every
     * rotation angle). The old solve took u from screen-x and v from
     * screen-y alone — correct only for upright quads: the 16 STREAK
     * kites (rotated, lens_flare.c:309-314) sheared their texture (u
     * pinned to screen-x) and collapsed to 0 painted px whenever an
     * edge went screen-vertical (the 0.0001 epsilon: x1-x0 or y2-y0 =
     * 0 -> du_dx ~ sw/eps -> every sample lands outside the u window
     * — a dead window per streak around the -45deg/135deg headings).
     * Same sampling semantics as before: the pixel-center (ax,ay)
     * sample, the (int) truncation, the [0,sw) x [0,sh) window reject
     * — so upright cores/ghosts sample the same texels as the axis
     * solve. det = 0 (P0,P1,P2 collinear — every reachable quad here is
     * a parallelogram, so the whole quad is zero-area) rasterizes
     * NOTHING on the GPU (CalcIDeltas returns false on denom 0,
     * gpu_sw_backend.cpp:295-296; the zero-area early-out :449-450)
     * -> skip the quad, like fx_blit_water_quad's degenerate guard.  */
    double ax1 = (double)x1 - x0, ay1 = (double)y1 - y0;
    double ax2 = (double)x2 - x0, ay2 = (double)y2 - y0;
    double det = ax1 * ay2 - ax2 * ay1;
    /* A2c CONTROL VARIANT (byte-identity proof): an EXACTLY axis-aligned
     * quad (edge 0->1 horizontal AND edge 0->2 vertical — the
     * cores/ghosts) keeps the LEGACY solve verbatim, bit-identical
     * including the 0.0001 epsilon's integer-boundary quirks; every
     * other quad (the rotated streak kites) takes the affine solve.   */
    int axisAligned = (y1 == y0 && x2 == x0);
    double du_dx = 0.0, dv_dy = 0.0;
    if (axisAligned) {
        du_dx = (double)(sw - 0) / (double)(x1 - x0 + 0.0001);
        dv_dy = (double)(sh - 0) / (double)(y2 - y0 + 0.0001);
    } else if (fabs(det) < 1e-9) {
        return;                     /* zero-area quad: GPU paints 0 */
    }
    for (int py = minY; py <= maxY; py++) {
        for (int px = minX; px <= maxX; px++) {
            /* point-in-quad via two triangle tests — the fx_tri_covers_px
             * E-10-1 top-left rule (W94-A item 3): the swanstation quad
             * split (v0,v1,v2)+(v2,v1,v3), gpu_sw_backend.cpp:36-38,
             * rasterized on the INTEGER lattice with the top-left
             * tie-breaks (the old (px+0.5,py+0.5) any-sign test — the
             * W11-era deferred E-10-1 port — over-included left/top
             * edges, under-included right/bottom, and the first-hit
             * shared-edge arbitration is now the GPU's own: the
             * top-left rule owns the v1-v2 diagonal exactly once).
             * The GPU's UV DDA also runs on the integer lattice
             * (DrawSpan shades (x, y) — gpu_sw_backend.cpp:389-398),
             * so the UV solve below takes the SAME integer sample.   */
            int inside = 0;
            for (int tsel = 0; tsel < 2 && !inside; tsel++) {
                if (triOver[tsel]) continue;   /* W130: the dropped half */
                const int ai = (tsel == 0) ? 0 : 2;
                const int ci = (tsel == 0) ? 2 : 3;
                inside = fx_tri_covers_px(px, py, xs[ai], ys[ai],
                                          xs[1], ys[1], xs[ci], ys[ci]);
            }
            if (!inside) continue;
            /* the parallelogram coordinates of the sample (the inverse
             * 2x2 solve; u along the P0->P1 edge, v along P0->P2) — at
             * the INTEGER sample (the GPU's UV DDA lattice, W94-A)    */
            double rx = (double)px - x0, ry = (double)py - y0;
            int u, v;
            if (axisAligned) {
                u = (int)(rx * du_dx);      /* legacy axis solve       */
                v = (int)(ry * dv_dy);
            } else {
                double ua = (ay2 * rx - ax2 * ry) / det;
                double vb = (ax1 * ry - ay1 * rx) / det;
                /* W117: the GPU's texel read is floor(u_plane + 0.5) —
                 * the UV DDA's +2048 (<<12) init bias at the core vertex
                 * (gpu_sw_backend.cpp:491-492), the same half-texel law
                 * the v46-B5-F1 sweep put on fx_blit_water_quad
                 * (sh1_water.c: '+ 0.5') and fx_blit_wsheet_q4. The old
                 * plain floor sampled one texel lower on every pixel
                 * whose exact plane value had frac >= 0.5 (~half the
                 * covered pixels). The A2c axis-aligned CONTROL VARIANT
                 * above stays byte-frozen (its own identity proof).
                 *
                 * W125-R1: the PLANE SPAN is sw-1, not sw. The engine's
                 * setUV4 windows are INCLUSIVE [u0,u1] with u1-u0+1 == the
                 * sheet width (streaks u 0x20..0x3F v 0x40..0x5F = the
                 * 32x32 kFlareStreak sheet, lens_flare.c:429; cores
                 * 0..63, :336/:363/:392), so the GPU interpolates u from
                 * u0 to u0+sw-1 across the quad — CalcIDeltas derives the
                 * steps from the corner UVs (gpu_sw_backend.cpp:287-322)
                 * and the DDA walks the closed window, the +2048 init bias
                 * being the only offset. `ua*sw` stretched the sheet by
                 * one texel: the sample ran AHEAD of the GPU
                 * (floor(32a+0.5) vs floor(31a+0.5) on the streaks) and
                 * reached sw at a >= 1-1/(2sw), which the [0,sw) window
                 * reject then DROPPED. Measured on the 0-deg streak kite
                 * (tools/tests/w125_raster_lens_harness.c, FINDING 1):
                 * 3216/4418 doubly-covered px sampled a different texel,
                 * 143 of them a different CLUT index (visible color), and
                 * 93 GPU-painted px were rejected (all at the transparent
                 * texel-31 ring, so invisible on THIS sheet). The span
                 * fix lands the window endpoints exactly (a=0 -> texel 0,
                 * a=1 -> texel sw-1) and leaves only the GPU's own
                 * truncated-step residue: 70 coord / 8 visible-index px.
                 * The A2c axis-aligned CONTROL VARIANT above stays
                 * byte-frozen per its identity-proof contract, so the two
                 * branches now INTENTIONALLY disagree on the span law —
                 * the frozen branch is the documented legacy control, not
                 * the GPU model (its u=(int)(rx*sw/(w+1e-4)) still runs the
                 * pre-W117 law; changing it would break the A2c byte
                 * proof, AUDIT.md:965). */
                u = (int)(ua * (sw - 1) + 0.5);
                v = (int)(vb * (sh - 1) + 0.5);
            }
            if (u < 0 || u >= sw || v < 0 || v >= sh) continue;
            unsigned idxv = idx_plane[(size_t)v * sw + u];
            unsigned short entry = clut[idxv];
            if (entry == 0x0000) continue;       /* PS1 punch-through hole */
            int t5r = entry & 31, t5g = (entry >> 5) & 31, t5b = (entry >> 10) & 31;
            /* texel modulated by prim color — the engine's flat-color FT4
             * rule, as snow_blit_flake. W88-h (item 8, dither): the engine
             * draws these sprites as textured non-raw polygons with DTE ON
             * (every SetDrawMode/SetDrawTPage in the decomp passes dtd=1 —
             * fade.c:37/41, bodyprog_80056D8C.c:117, lens_flare.c:826;
             * nothing clears it; GsInitGraph2's dith=1 sets it at boot,
             * draw.c:38), so the GPU quantizes the modulated foreground
             * through the ordered dither LUT (swanstation gpu_sw_backend.
             * cpp:133-139: s_dither_lut[dy][dx][(T5*C8)>>4] =
             * clamp5((F8+D)>>3); gpu_types.h:207 DITHER_MATRIX) BEFORE the
             * ABR blend — the same W79 form the snow/rain/fire blitters
             * (sh1_render.c) already use. The plain >>7 stays for the
             * non-quantize (modern) path.                        */
            int fr, fg, fbv;
            if (quantize) {
                fr  = quantize8((t5r * primR) >> 4, dither, px, py) >> 3;
                fg  = quantize8((t5g * primG) >> 4, dither, px, py) >> 3;
                fbv = quantize8((t5b * primB) >> 4, dither, px, py) >> 3;
            } else {
                fr = (t5r * primR) >> 7;
                fg = (t5g * primG) >> 7;
                fbv = (t5b * primB) >> 7;
                if (fr > 31) fr = 31;
                if (fg > 31) fg = 31;
                if (fbv > 31) fbv = 31;
            }
            size_t pi = (size_t)py * fb->w + px;
            uint8_t *bp = fb->rgb + pi * 3;
            int or5, og5, ob5;
            if (sprAbr == 2) {  /* tpage 76 ABR 2: B5-F5 clamp 0 (B-F) */
                or5 = (bp[0] >> 3) - fr; if (or5 < 0) or5 = 0;
                og5 = (bp[1] >> 3) - fg; if (og5 < 0) og5 = 0;
                ob5 = (bp[2] >> 3) - fbv; if (ob5 < 0) ob5 = 0;
            } else {            /* tpage 44/45 ABR 1: B5+F5 clamp 31   */
                or5 = (bp[0] >> 3) + fr; if (or5 > 31) or5 = 31;
                og5 = (bp[1] >> 3) + fg; if (og5 > 31) og5 = 31;
                ob5 = (bp[2] >> 3) + fbv; if (ob5 > 31) ob5 = 31;
            }
            bp[0] = (uint8_t)((or5 << 3) | (or5 >> 2));
            bp[1] = (uint8_t)((og5 << 3) | (og5 >> 2));
            bp[2] = (uint8_t)((ob5 << 3) | (ob5 >> 2));
        }
    }
}

/* v31 (M4): Gouraud triangle paint — the engine POLY_G3/G4 primitive
 * (func_8008EA68's caustic ring): the GTE interpolates the u8 corner
 * colors linearly per screen pixel; the GPU truncates each channel to
 * 5 bits on write. semi=1: tpage 32 (the trailing SetDrawTPage(..,32),
 * decomp lens_flare.c:826-828) — 32>>5&3 = 01 = ADDITIVE, and the OT
 * order proves it applies to the ring: the DR_TPAGE is AddPrim'd to the
 * SAME spD4 bucket AFTER the ring prims = drawn FIRST (OTs draw in
 * reverse insertion order), so the ring's semi G4/G3 pair renders with
 * ABR 01 = B+F saturating 5-bit (v32.2 fix — was (B5+F5)>>1, a full mode
 * wrong; pixel re-verified after the change). semi=0: opaque REPLACE.
 * W87-B: semi=2 = ABR 10 (2) SUBTRACTIVE B5-F5 clamp 0 — the LIGHT
 * OVERLAY's rings/edges (light_overlap.c:84-85: tpages[0] =
 * getTPageN(0, BlendMode_Subtractive, 0, 0), AddPrim'd to org[1] whose
 * chain the rings/edges follow; the per-channel saturating B5-F5
 * clamp 0 = the same ABR-2 rule as the flare ghost-3 tpage 76 and the
 * DR_WAVE sprite tpage 45/76 bits, swanstation gpu_types.h:56-57).
 * Engine quad split = GPU tris (v0,v1,v2)+(v1,v2,v3). Colors are the
 * engine's u8 tuples.                                              */
static void fx_blit_gouraud_tri(Frame *fb, int x0, int y0, const int c0[3],
                                int x1, int y1, const int c1[3],
                                int x2, int y2, const int c2[3], int semi,
                                int quantize, int dither) {
    /* W89 (item 3 of the W88 §9 list): NO per-pixel depth gate. The
     * engine OT-sorts these prims — the caustic ring rides FIXED buckets
     * 641 (the opaque pair) / 639 (the semi pair), lens_flare.c:817-820
     * — and the GPU draws the OT far->near with no per-pixel depth test
     * (swanstation gpu_sw_backend.cpp DrawSpan :360-402); occlusion is
     * the whole-prim bucket order alone (these prims ride the walk as
     * PostEnt kind 6 since v43). The retired v37 (W1-5) depthM was a
     * per-pixel fb->z gate the hardware never had. */
    int mnx = x0, mxx = x0, mny = y0, mxy = y0;
    if (x1 < mnx) mnx = x1;
    if (x1 > mxx) mxx = x1;
    if (y1 < mny) mny = y1;
    if (y1 > mxy) mxy = y1;
    if (x2 < mnx) mnx = x2;
    if (x2 > mxx) mxx = x2;
    if (y2 < mny) mny = y2;
    if (y2 > mxy) mxy = y2;
    if (mxx < 0 || mnx >= (int)fb->w || mxy < 0 || mny >= (int)fb->h) return;
    /* W130: THE GPU PRIMITIVE SIZE LIMITS (gpu_sw_backend.cpp:452-455,
     * gpu_types.h:16 — the w77 raster_tri / W76-a5 fire_blit_tri / PR #557
     * water-blitter law, now on EVERY legacy fx blitter): an oversized
     * triangle is DROPPED, not clipped — tested per TRIANGLE in ENGINE
     * pixels on the UNCLAMPED corners (fb px / the engine scale).   */
    {
        const float sX = (float)fb->w / 320.0f;
        const float sY = (float)fb->h / 224.0f;
        const float ex0 = (float)x0 / sX, ex1 = (float)x1 / sX,
                    ex2 = (float)x2 / sX;
        const float eyT = (float)mny / sY, eyB = (float)mxy / sY;
        if (fabsf(ex1 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex1) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            fabsf(ex2 - ex0) >= (float)GPU_MAX_PRIMITIVE_WIDTH ||
            (eyB - eyT) >= (float)GPU_MAX_PRIMITIVE_HEIGHT)
            return;
    }
    if (mnx < 0) mnx = 0;
    if (mny < 0) mny = 0;
    if (mxx >= (int)fb->w) mxx = fb->w - 1;
    if (mxy >= (int)fb->h) mxy = fb->h - 1;
    /* edge functions e_i = 2*signed area of (P, P_{i+1}, P_{i+2}):
     * e0 opposite v0 (edge v1->v2), e1 opposite v1, e2 opposite v2;
     * e0+e1+e2 = 2*area = the barycentric denominators                */
    for (int yy = mny; yy <= mxy; yy++)
        for (int xx = mnx; xx <= mxx; xx++) {
            /* W94-A (item 3): the E-10-1 top-left coverage — the integer
             * lattice + the tie-breaks (fx_tri_covers_px, sh1_raster.c),
             * replacing the pixel-center all-inclusive test. The
             * ring/overlay G4 pairs ride an engine-style quad split
             * (v0,v1,v2)+(v1,v2,v3) whose shared v1-v2 diagonal the
             * center test DOUBLE-BLENDED under the additive semi pair
             * (bucket 639, ABR-1) and the subtractive overlay fan edges
             * (ABR-2) — the W79 D3 defect class; the top-left rule owns
             * the diagonal exactly once (the GPU's own span rule).     */
            if (!fx_tri_covers_px(xx, yy, x0, y0, x1, y1, x2, y2))
                continue;
            /* w10 (E-10-3 class — the mesh rasterizer's v43 rule): the
             * COLOR plane rides the INTEGER pixel position (the GPU's
             * color accumulator is anchored at integer x/y with its own
             * +2048 init bias — the +0.5 rounding below stays); since
             * W94-A the COVERAGE is the same integer-lattice top-left
             * rule (fx_tri_covers_px above), so color and coverage share
             * the one sample — exactly DrawSpan's single DDA lattice
             * (gpu_sw_backend.cpp:366-398).                        */
            double bx = (double)xx, by = (double)yy;
            double f0 = (double)(x2 - x1) * (by - y1) - (double)(y2 - y1) * (bx - x1);
            double f1 = (double)(x0 - x2) * (by - y2) - (double)(y0 - y2) * (bx - x2);
            double f2 = (double)(x1 - x0) * (by - y0) - (double)(y1 - y0) * (bx - x0);
            double tot = f0 + f1 + f2;
            double c0w = f0 / tot, c1w = f1 / tot, c2w = f2 / tot;
            size_t pi = (size_t)yy * fb->w + xx;
            uint8_t *p = fb->rgb + pi * 3;
            /* per-channel u8 interpolation -> 5-bit store               */
            for (int ch = 0; ch < 3; ch++) {
                double dv = c0[ch] * c0w + c1[ch] * c1w + c2[ch] * c2w;
                int ci = (int)(dv < 0 ? dv - 0.5 : dv + 0.5);   /* round */
                if (ci < 0) ci = 0;
                if (ci > 255) ci = 255;
                /* W88-h (item 8, dither): the untextured gouraud path runs
                 * the u8 color through the SAME dither LUT (swanstation
                 * gpu_sw_backend.cpp:144-150 — the flat-color ShadePixel
                 * s_dither_lut[dy][dx][color_r] = clamp5((C8+D)>>3)); the
                 * old plain >>3 was the D=0 entry only. */
                int f5 = quantize ? quantize8(ci, dither, xx, yy) >> 3
                                  : (ci >> 3);
                if (semi == 1) {
                    int b5 = p[ch] >> 3;
                    int o5 = b5 + f5;          /* tpage 32 ABR 01: ADDITIVE */
                    if (o5 > 31) o5 = 31;
                    p[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
                } else if (semi == 2) {
                    /* W87-B: ABR 10 (2) SUBTRACTIVE — B5-F5 clamp 0 (the
                     * light-overlay rings/edges)                        */
                    int b5 = p[ch] >> 3;
                    int o5 = b5 - f5;
                    if (o5 < 0) o5 = 0;
                    p[ch] = (uint8_t)((o5 << 3) | (o5 >> 2));
                } else {
                    p[ch] = (uint8_t)((f5 << 3) | (f5 >> 2));
                }
            }
        }
}

