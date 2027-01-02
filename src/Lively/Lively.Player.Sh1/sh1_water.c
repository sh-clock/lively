/* ==================================================================== */
/* v32 (S18): THE WATER FX — func_8008E5B4 (the DR_WAVE live-tile scroll */
/* — now implementable: DR_WAVE.TIM IS locally available) + the map5_s00 */
/* waterRipple mesh/sprites (func_800CB25C) + the map1_s02 waterfall     */
/* droplets (water.c). Engine refs VERBATIM: lens_flare.c:530-608;       */
/* map5_s00.c:20-231; map1_s02.c:1488-1526; particles/water.c:20-107.    */
/* -------------------------------------------------------------------- */

/* W155: the ANIM-FLAG draw gate (sh1_anm.c) — the engine skips
 * WorldGfx_CharaDraw when AnimFlag_Visible is clear (game_sys_states.c:
 * 173-179 / npc_main.c:362-365). */
int sh1_anm_item_hidden(int vbase);
/* W179 (chara-transparency audit): the registered-model transparency
 * state (sh1_anm.c — WorldGfx_CharaModelTransparentSet's port twin,
 * draw.c:1034-1070) + the ONE MaterialSet ABR override (:1072-1079). */
int sh1_anm_item_transparent(int vbase);
int sh1_anm_item_abr_override(int vbase);

/* func_8008E5B4 VERBATIM (lens_flare.c:530-608): the two 32x32 quads
 * (tpage FIELD 45 — TPX 13 (x 832), ABR bits 5-6 = 01 = ADDITIVE,
 * clut WATER_CLUT (224,0) = DR_WAVE row 0) re-drawn every frame into
 * the 32x32 live water tile (the write area D_800AFDA4 {832,224,32,32}):
 *   poly[0] OPAQUE: window (u 0..31, v (ctr>>1)&0x1F .. +31), prim
 *   (128,128,128) — the BARE modulation is the identity (t5*128>>7 =
 *   t5), but the STORE is not (see the W198 note below: the DTE);
 *   poly[1] SEMI: window (u ((ctr+1)>>2)&0x1F .. +31, v 8..39),
 *   ADDITIVE over poly[0] (B5+F5 clamped 31 — PSX ABR mode 1; B5 is
 *   poly[0]'s DITHERED stored value, F5 is dithered BEFORE the blend).
 * ctr = D_800AFDAC, ++ per non-zero dt while the light is inside a water
 * zone (fx_water_scroll_sync advances it on the tick discipline — the
 * v34 note below; fx_pass only reads the tick-advanced tile).
 * Sampled from the embedded DR_WAVE left 64x64 (the scroll source).
 * v32.1 (audit V32-C): the v32 blend was AVERAGE — WRONG: setSemiTrans
 * only sets the enable bit (libgpu.h:253-254); the ABR mode lives in
 * the TPAGE field bits 5-6 (getTPage, libgpu.h:259-261) and 45 = mode 1
 * = ADDITIVE. Draw order poly[0] then poly[1]-on-top stands (AddPrim
 * head-insert chain).
 * W198 (audit D F1): both quads are textured non-raw POLY_FT4s, so
 * under the engine's dtd=1 (GsInitGraph2 dith=1, draw.c:38; every
 * SetDrawMode site passes dtd=1 — the W88-h law at the blitters below)
 * EVERY pass goes through the PS1 DTE before it lands in VRAM: the
 * modulated texel rides the ordered-dither LUT, THEN the ABR blend
 * (5-bit exact, no second dither) — see fx_water_tile_update's own
 * note for the per-pass formula. The v32..v45 claim that the composite
 * is the raw tA+tB end-to-end was wrong: the engine tile is 1-2/31
 * DARKER on the 8 negative-matrix cells of every 4x4 block. */
/* v33 (S20): the RGBA view of the live DR_WAVE tile the water-floor
 * materials sample (MaterialInfo.waterLive). Updated from the same
 * composite fx_water_tile_update writes (RGB + opaque alpha).
 * V44 (the VIN water-CLUT research): this is THE engine view — the MIZ
 * water-floor models (field_B=0x10) draw the live tile DIRECTLY as
 * 15-bit RGB555 colors (func_80059E34(1)'s forced 15-bit tpage) and
 * SUBTRACT the flat-(56,56,56)-modulated texel from the background
 * (ABR-2, tpage 0x14D bits 5-6); the alpha is 255 for every texel
 * because every DR_WAVE CLUT entry is STP-set -> every texel of the
 * composite blends. */
static unsigned char g_waterLiveRGBA[32 * 32 * 4];

/* v46-2/W71: the waterAdd (field_B_4==2) consumer — func_80059E34 case 2
 * (bodyprog_80056D8C.c:1469-1471 via func_80059D50(2) dispatched by
 * func_80057090:136-164): packedColor 0x2E808080 — SEMI ALWAYS (the
 * pack's own stp bit is NOT consulted on this path), flat (128,128,128)
 * = UNITY modulate, tpage = own bits 0..4 | (0x20<<16) (4bpp CLUT, ABR-1
 * B+F ADDITIVE saturating, page Y=0), Z-SORTED OT bucket
 * (tag[MAX vertex SZ >> (otShift+2)], :1552-1559 — NOT the arg0==1
 * fixed org[640]). The per-texel gate is the CLUT entry's STP bit 15
 * (gpu_sw_backend.cpp:139-156) — the _WADD texture's alpha marks it
 * exactly (127 = STP-set = blend additively, 255 = STP-clear = opaque,
 * 0 = the 0x0000 hole). The fog veil is NONE (the func_80059E34 packet
 * replaces Gfx_MeshDraw's STP-branch veil draw); the depth fade is the
 * water-family far cull alone (the loop's farCullQ8 = MIN(0x79C<<3,
 * fog.far)). Corpus: APU0002 DRL2_ILI, RSU01FF FLOOR4_I, SC00FF
 * G_HIDE_I/R_HIDE_I, SPU0401 REF_NEAR — 5 objects in 4 rooms. */
static void fx_water_live_rgba(void) {
    /* the 32x32 composite as an RGB texture sampled 1:1. v37 had
     * superseded this with the 4bpp nibble-through-room-CLUT view —
     * V44 reverted that: the nibble view is func_80059E34's arg0==2
     * variant, which NO shipped DR room models (every DR MIZ floor is
     * field_B=0x10 -> arg0==1 15-bit DIRECT; the arg0==2 4bpp-CLUT class
     * lives in the APU/RSU/SC/SPU rooms — the W71 waterAdd consumer,
     * driven by the _WADD material extras, not by this tile); the direct
     * view is the engine path for every waterLive model. */
    if (!g_waterTileEverUpdated)
        fx_water_tile_update(0);
    if (getenv("FOGPOC_TILEDBG")) {
        static int dumped = 0;
        if (!dumped) {
            int mn = 255, mx = 0, mnT = 255, mxT = 0;
            for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
                int v = g_waterTileRGB[y][x][0];
                if (v < mn) { mn = v; }
                if (v > mx) { mx = v; }
                v = g_waterTile15[y][x] & 31;
                if (v < mnT) { mnT = v; }
                if (v > mxT) { mxT = v; }
            }
            fprintf(stderr, "[tile] rgb min=%d max=%d | 15bit-r5 min=%d max=%d | everUpdated=%d\n",
                    mn, mx, mnT, mxT, g_waterTileEverUpdated);
            dumped = 1;
        }
    }
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            unsigned char *d = g_waterLiveRGBA + ((size_t)y * 32 + x) * 4;
            const unsigned char *s = g_waterTileRGB[y][x];
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
        }
}

/* v44 REMOVED: the v37 "engine floor view" (4bpp nibbles through the
 * room's slot-0 CLUT — g_waterFloorTex / fx_water_floor_rgba). The VIN
 * water-CLUT research proved that interpretation is func_80059E34's
 * arg0==2 variant (var_a2=0x20, tpage mode 0x20), which NO shipped DR
 * room uses: every MIZ water-floor model in the corpus is field_B=0x10
 * -> func_80059E34(1) (var_a2=0x140 = 15-bit DIRECT color, flat
 * 0x2E383838, fixed org[640]). The renderer now uses fx_water_live_rgba
 * (the direct view) for every waterLive material; the SH1X.waterFloor
 * extras remain in the GLBs (parsed for the contract, record-only). */

/* v34: the water scroll counter advance moved to the TICK discipline.
 * D_800AFDAC (func_8008E5B4) advances per GAME FRAME while the LIGHT
 * is inside a water zone (lens_flare.c:83-98: WaterZoneGet(light x,z)
 * -> func_8008E5B4). The v33 advance lived inside fx_pass (per RENDERED
 * frame): correct only at the 30fps realtime lockstep — the deterministic
 * --shot path renders ONCE at the target time, so the scroll NEVER
 * advanced between shots (a frozen water floor). This helper runs from
 * the same tick sites as sh1x_anims_sync (the engine's per-frame
 * Map_WorldObjects_Update discipline); fx_pass keeps only the glint /
 * caustic paints (draw-time) and reads the tick-advanced tile. */
static void fx_water_scroll_sync(const Sh1x *sx, const ShEnv *env,
                                  const CamPose *cam) {
    if (!sx || !env || !cam || sx->nWaterZones <= 0) return;
    /* GATE 1 (shLensFlareExec trigger, bodyprog_80055028.c:102-106):
     * the whole water branch needs Spot mode + flare intensity. */
    if (!(env->field_0 == SHENUM_1 &&
          env->cur.flashlightLensFlareIntensity != 0))
        return;
    /* the light WORLD pos — the engine anchor (v43: the ONE shared
     * fx_light_anchor copy — this was the third duplicate) */
    fx_light_anchor(sx, cam);
    float wx = (float)g_fxLightPos[0] * (1.0f / 4096.0f);
    float wy = (float)g_fxLightPos[1] * (1.0f / 4096.0f);
    float wz = (float)g_fxLightPos[2] * (1.0f / 4096.0f);
    /* GATE 2 + the water branch's own inhibit (lens_flare.c:56-98
     * structure — the maintainer's reimplementation of audit A-F3;
     * PR #3's hunk was rejected for the stale PAL constant 120):
     * the whole water branch is reachable only past the flare branch's
     * `scr_l_pos.vz > DIV_FAST(ReadGeomScreen(), 2)` gate — the early
     * `return` skips func_8008E5B4 and its D_800AFDAC++ too. proj =
     * ReadGeomScreen() = SCREEN_GEOM_DIST = gsScreenHeight = 224 on
     * NTSC (v40; data.h:43-50, draw.c:35, game_main.c:81) — the SAME
     * `> 112` Q8 gate as the fx_pass draw side, where the light must
     * be more than 0.4375m ahead of the camera. flare_inhibit_f set
     * bypasses the entire first block (the gate does not apply then);
     * water_inhibit_f gates the water branch itself (:84).           */
    if (!g_flaresys.flareInhibit) {
        mat4 view = mat4_view_from_quat(cam->pos, cam->q);
        float vzq = view.m[2] * wx + view.m[6] * wy +
                    view.m[10] * wz + view.m[14];
        float d = -vzq;                   /* forward depth (m)          */
        if (!(d > 0.05f) || !((int)(d * 256.0f) > 112))
            return;                       /* lens_flare.c:77-80        */
    }
    if (g_flaresys.waterInhibit) return; /* lens_flare.c:84            */
    /* the zone test (LensFlare_WaterZoneGet on the LIGHT position):
     * engine x = glTF x; engine z = -glTF z (meters) */
    for (int zi = 0; zi < sx->nWaterZones; zi++) {
        const Sh1xWaterZone *wzp = &sx->waterZones[zi];
        /* v40 (audit B3): engine loop terminates at the first disabled
         * entry (lens_flare.c:513) — `break`, not `continue`.       */
        if (!wzp->enabled) break;
        if (wx >= wzp->minX && wx < wzp->maxX &&
            -wz >= wzp->minZ && -wz < wzp->maxZ) {
            g_flaresys.counter++;          /* D_800AFDAC++ per frame */
            fx_water_tile_update(g_flaresys.counter);
            return;
        }
    }
}

static void fx_water_tile_update(int ctr) {
    g_waterTileEverUpdated = 1;
    int vA = (ctr >> 1) & 0x1F;          /* poly[0] v scroll   */
    int uB = ((ctr + 1) >> 2) & 0x1F;    /* poly[1] u scroll  */
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++) {
            /* poly[0]: opaque copy (clut row 0 = the WATER_CLUT ramp)  */
            unsigned iA = g_drWaveIdx[vA + y][x];
            unsigned short cA = g_drWaveClut[0][iA];
            int rA = cA & 31, gA = (cA >> 5) & 31, bA = (cA >> 10) & 31;
            /* poly[1]: ADDITIVE over poly[0] (v 8..39 window), 5-bit   */
            unsigned iB = g_drWaveIdx[8 + y][uB + x];
            unsigned short cB = g_drWaveClut[0][iB];
            int rB = cB & 31, gB = (cB >> 5) & 31, bB = (cB >> 10) & 31;
            /* W198 (audit D F1): BOTH passes are textured non-raw
             * POLY_FT4s under the engine's dtd=1 (GsInitGraph2 dith=1,
             * draw.c:38; every SetDrawMode site passes dtd=1 — the
             * file's own W88-h law below), so EVERY store rides the
             * PS1 DTE: the modulated foreground goes through the
             * ordered-dither LUT BEFORE the ABR blend — quantize8((
             * t5*prim8)>>4, 1, x, y) >> 3 IS swanstation's
             * s_dither_lut[dy][dx][(t5*prim8)>>4] = clamp5((v+D)>>3)
             * (gpu_sw_backend.cpp:60-77/:133-139; the sh1_raster.c
             * helper is reached through the unity TU order, the same
             * lift sh1_lens_flare.c/sh1_tvnoise.c use). The dither
             * indices are the DEST texel coords (x,y) — the write-area
             * origin (832,224) is 4-aligned, so the tile's (x,y) gives
             * the same (x&3,y&3). The blend itself is 5-bit exact with
             * NO second dither (the blended value is stored verbatim,
             * gpu_sw_backend.cpp:154-216): pass 0 stores DQ(tA); pass 1
             * adds DQ(tB) over that stored B. With the identity prim
             * 128 (v = t5*8) the net per-pass law is DQ(t) = t-1 on
             * the 8 negative DITHER4 cells (clamped at 0), t on the
             * other 8 — the old raw tA+tB was 1-2/31 too bright on
             * half the texels of every 4x4 block. */
            int rA5 = quantize8((rA * 128) >> 4, 1, x, y) >> 3;
            int gA5 = quantize8((gA * 128) >> 4, 1, x, y) >> 3;
            int bA5 = quantize8((bA * 128) >> 4, 1, x, y) >> 3;
            int rB5 = quantize8((rB * 128) >> 4, 1, x, y) >> 3;
            int gB5 = quantize8((gB * 128) >> 4, 1, x, y) >> 3;
            int bB5 = quantize8((bB * 128) >> 4, 1, x, y) >> 3;
            int r5 = rA5 + rB5; if (r5 > 31) r5 = 31;
            int g5 = gA5 + gB5; if (g5 > 31) g5 = 31;
            int b5 = bA5 + bB5; if (b5 > 31) b5 = 31;
            g_waterTile15[y][x] = (unsigned short)((r5 & 31) | ((g5 & 31) << 5) |
                                                   ((b5 & 31) << 10));
            g_waterTileRGB[y][x][0] = (unsigned char)((r5 << 3) | (r5 >> 2));
            g_waterTileRGB[y][x][1] = (unsigned char)((g5 << 3) | (g5 >> 2));
            g_waterTileRGB[y][x][2] = (unsigned char)((b5 << 3) | (b5 >> 2));
        }
    }
}

/* W87-A: the sel tiles — the ENGINE content: the map5_s00 ripple prims
 * read tpage 43 (mesh, clut word 0x0293 = CLUT(304,10)) / tpage 75
 * (sprites, clut word 19 = CLUT(304,0)) at u 224..255, v 160+(sel<<5)..+31
 * — the boot-loaded BLD.TIM strip (b_konami.c:43
 * Map_EffectTexturesLoad(NO_VALUE) via D_800A9084 data.c:112
 * {tPage{0,11}, clut (304,0)}); VRAM persists into the sewer (the
 * DR_WAVE upload targets page 13, page 11 untouched). The content IS on
 * disc — the V32-C "not on disc" DR_WAVE stand-in was STALE (the
 * ipd2gltf.py waterRefract consumers note already carried the correct
 * chain). Emits the RAW 15-bit texels: the 0x0000 clut entries are the
 * PSX transparent holes on the semi-trans prims (30% of the window —
 * sprite row 0: nibbles 14+15; mesh row 10: nibble 15 only, 14=0x8002
 * draws) — fx_blit_water_quad gates on the value. mesh=1 -> BLD clut
 * row 10, mesh=0 -> row 0. */
static void fx_water_static_tile(int sel, int mesh,
                                 unsigned short out[32][32]) {
    const unsigned short *pal =
            g_bldRippleClut[mesh ? 1 : 0];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++)
            out[y][x] = pal[g_bldRippleIdx[sel * 32 + y][x]];
}

/* W129-C: the GPU drops an OVERSIZED primitive instead of clipping it:
 * swanstation gpu_sw_backend.cpp:452-455 returns when any pairwise
 * |dx| >= MAX_PRIMITIVE_WIDTH (1024) or the y-sorted top-to-bottom span
 * >= MAX_PRIMITIVE_HEIGHT (512). raster_tri and fire_blit_tri carry this
 * law; the water blitters clipped to the framebuffer and painted a
 * cropped additive quad where the console draws nothing. The test is in
 * ENGINE pixels (fb->w/320 x fb->h/224), on the triangle's own three
 * corners (the GPU sorts them by y; this helper does the same). */
static int fx_tri_gpu_oversize(const Frame *fb, int x0, int y0,
                               int x1, int y1, int x2, int y2) {
    const float sX = (float)fb->w / 320.0f;
    const float sY = (float)fb->h / 224.0f;
    const float ex0 = (float)x0 / sX, ex1 = (float)x1 / sX,
                ex2 = (float)x2 / sX;
    const float eyTop = fminf((float)y0, fminf((float)y1, (float)y2)) / sY;
    const float eyBot = fmaxf((float)y0, fmaxf((float)y1, (float)y2)) / sY;
    return fabsf(ex1 - ex0) >= 1024.0f ||
           fabsf(ex2 - ex1) >= 1024.0f ||
           fabsf(ex2 - ex0) >= 1024.0f ||
           (eyBot - eyTop) >= 512.0f;
}

/* the water quad rasterizer: a world-space POLY_FT4 sampling a 32x32
 * 15-bit tile (raw CLUT halfwords; 0x0000 = the PSX transparent hole)
 * through an affine UV map. The prim color modulation = the snow
 * rule (F5 = t5*prim8>>7 — the verified BG_ETC particle path); the FB
 * blend = the engine's TPAGE ABR bits (getTPage libgpu.h:259-261):
 * mode 1 ADDITIVE (B5+F5 clamp 31 — the MESH tpage 43 and the DROPLET
 * tpage 45) / mode 2 SUBTRACTIVE (B5-F5 clamp 0 — the SPRITE tpage 75).
 * v32.1 (audit V32-C): v32 used average everywhere — WRONG.
 * W87-A: the hole rule — the BLD ripple tiles' nibble 14/15 entries are
 * 0x0000 (a fully transparent texel on hardware; swanstation
 * gpu_sw_backend.cpp:124 `if (texture_color.bits == 0) return;`). */
static void fx_blit_water_quad(Frame *fb, const int sx[4], const int sy[4],
                               const unsigned short tile[32][32],
                               int u0, int v0, int u1, int v1,
                               int primR, int primG, int primB, int abr,
                               int quantize, int dither) {
    /* W89 (item 3 of the W88 §9 list): NO per-pixel depth gate. The
     * engine OT-inserts every water prim at its own BIASED bucket —
     * the ripple mesh/sprites at ((avgQ8+128)>>3, map5_s00.c:167/:234)
     * — and the GPU orders whole prims by bucket with no per-pixel
     * depth test (swanstation gpu_sw_backend.cpp DrawSpan :360-402);
     * these quads now ride the PostEnt walk (kind 8) at that bucket.
     * The retired v37 (W1-5) depthM was a per-pixel fb->z gate the
     * hardware never had. */
    int mnx = sx[0], mxx = sx[0], mny = sy[0], mxy = sy[0];
    for (int i = 1; i < 4; i++) {
        if (sx[i] < mnx) mnx = sx[i];
        if (sx[i] > mxx) mxx = sx[i];
        if (sy[i] < mny) mny = sy[i];
        if (sy[i] > mxy) mxy = sy[i];
    }
    if (mxx < 0 || mnx >= (int)fb->w || mxy < 0 || mny >= (int)fb->h) return;
    if (mnx < 0) mnx = 0;
    if (mny < 0) mny = 0;
    if (mxx >= (int)fb->w) mxx = (int)fb->w - 1;
    if (mxy >= (int)fb->h) mxy = (int)fb->h - 1;
    /* v41 (A-6): the affine UV solve for OBLIQUE quads — the v39
     * school-water blits' (fx_blit_wsheet_ft4/gt4) parallelogram solve:
     * the parametric (a, b) in P = P0 + a*(P1-P0) + b*(P2-P0), the
     * PS1's own screen-space linear interpolation along the quad EDGES
     * (a POLY_FT4 interpolates u along corner0->corner1 and v along
     * corner0->corner2 whatever their screen orientation — the ripple
     * setters, map5_s00.c:160-163/227-230, give the four corners
     * independent UVs). The old solve took u from screen-x and v from
     * screen-y (axis-aligned) — correct only when edge 0->1 is
     * horizontal and 0->2 vertical; under the oblique sewer camera the
     * +x edge (u) and the -z edge (v) project to arbitrary headings
     * and the tile sheared. Same contract as before:
     * (u0,v0)->corner0, (u1,v0)->corner1, (u0,v1)->corner2.          */
    /* W129-B: the GPU solves the affine UV map PER TRIANGLE, not once for
     * the whole quad (swanstation gpu_sw_backend.cpp:36-38 splits
     * (v0,v1,v2)+(v2,v1,v3) and :286-322 CalcIDeltas runs for each). The
     * old single P0-basis map is only exact for the first triangle; on the
     * second (A=v2, B=v1, C=v3) it shears the v plane and rejects the near
     * corner (a trapezoid's corner 3 is not P1+P2-P0). Port the same
     * per-triangle solve fx_blit_wsheet_q4 carries (:459-472): A=v0/v2,
     * B=v1, C=v2/v3; cu={u0,u1,u0,u1}, cv={v0,v0,v1,v1}. */
    const int cu[4] = { u0, u1, u0, u1 };
    const int cv[4] = { v0, v0, v1, v1 };
    int triOK[2];
    int tAi[2], tCi[2];
    double tAx[2], tAy[2];
    double tIa[2], tIb[2], tIc[2], tId[2];
    for (int t = 0; t < 2; t++) {
        const int ai = (t == 0) ? 0 : 2;
        const int ci = (t == 0) ? 2 : 3;   /* B is corner 1 in both     */
        tAi[t] = ai; tCi[t] = ci;
        tAx[t] = (double)sx[ai]; tAy[t] = (double)sy[ai];
        double e1x = (double)sx[1] - sx[ai], e1y = (double)sy[1] - sy[ai];
        double e2x = (double)sx[ci] - sx[ai], e2y = (double)sy[ci] - sy[ai];
        double det = e1x * e2y - e2x * e1y;
        triOK[t] = (fabs(det) >= 1e-9);
        if (!triOK[t]) continue;
        tIa[t] =  e2y / det; tIb[t] = -e2x / det;
        tIc[t] = -e1y / det; tId[t] =  e1x / det;
        if (fx_tri_gpu_oversize(fb, sx[ai], sy[ai], sx[1], sy[1],
                                sx[ci], sy[ci])) triOK[t] = 0;
    }
    if (!triOK[0] && !triOK[1]) return;    /* fully degenerate quad     */
    for (int py = mny; py <= mxy; py++) {
        for (int px = mnx; px <= mxx; px++) {
            /* W94-A (item 3): point-in-quad via the fx_tri_covers_px
             * E-10-1 top-left rule over the GPU's own quad split
             * (v0,v1,v2)+(v2,v1,v3), swanstation gpu_sw_backend.cpp:36-38
             * — the integer lattice + the tie-breaks (the old
             * (px+0.5,py+0.5) any-sign test double-blended the shared
             * v1-v2 diagonal where the two triangles both accepted the
             * on-edge center, and its edge sets over/under-filled the
             * oblique ripple quads by the half-pixel phase — the W79
             * D2/D3 defect class). The UV solve takes the SAME integer
             * sample as the coverage (the GPU's UV DDA lattice, DrawSpan
             * :389-398) PLUS the DDA's constant +0.5-TEXEL accumulator
             * bias (the +2048 Q12 init at gpu_sw_backend.cpp:491-492,
             * read back with the truncating shift at :389-393): the
             * hardware texel is floor(exact_plane + 0.5), so the (int)
             * truncations below carry +0.5 (v46-B5-F1 — the old plain
             * floor read one texel lower on every pixel whose exact
             * plane value had frac < 0.5, roughly half the covered
             * pixels).                                                    */
            int t = -1;
            for (int ts = 0; ts < 2; ts++) {
                if (!triOK[ts]) continue;
                if (fx_tri_covers_px(px, py, (int)tAx[ts], (int)tAy[ts],
                                     sx[1], sy[1],
                                     sx[tCi[ts]], sy[tCi[ts]])) { t = ts; break; }
            }
            if (t < 0) continue;
            double rx = (double)px - tAx[t], ry = (double)py - tAy[t];
            double a = tIa[t] * rx + tIb[t] * ry;   /* along A->B (u axis) */
            double b = tIc[t] * rx + tId[t] * ry;   /* along A->C (v axis) */
            const int ai = tAi[t], ci = tCi[t];
            /* B5-F1: +0.5 = the GPU DDA's half-TEXEL init bias — the
             * hardware samples floor(plane + 0.5), not floor(plane). */
            int u = (int)((double)cu[ai] + (double)(cu[1] - cu[ai]) * a +
                          (double)(cu[ci] - cu[ai]) * b + 0.5);
            int v = (int)((double)cv[ai] + (double)(cv[1] - cv[ai]) * a +
                          (double)(cv[ci] - cv[ai]) * b + 0.5);
            if (u < 0 || u > 31 || v < 0 || v > 31) continue;
            size_t pi = (size_t)py * fb->w + px;
            /* flat FT4 modulation (the snow rule), then the ABR blend;
             * the 0x0000 hole first (W87-A — see the banner)            */
            unsigned short tc = tile[v][u];
            /* W121: the hardware hole test is the FULL 16 bits —
             * swanstation's ShadePixel (gpu_sw_backend.cpp:124
             * `if (texture_color.bits == 0) return;`): a 0x8000 (black,
             * STP-set) texel is NOT a hole, it modulates and blends;
             * the &0x7FFF mask wrongly holed it. */
            if (tc == 0) continue;
            /* W88-h (item 8, dither): the engine's water prims are
             * textured non-raw polygons drawn with DTE ON (dtd=1 on every
             * SetDrawMode; GsInitGraph2 dith=1 at boot), so the modulated
             * foreground goes through the ordered dither LUT BEFORE the
             * ABR blend (swanstation gpu_sw_backend.cpp:133-139) — the
             * same W79 form as the snow/rain/fire blitters. */
            int fr, fg, fbv;
            if (quantize) {
                fr  = quantize8(((int)(tc & 31u) * primR) >> 4, dither, px, py) >> 3;
                fg  = quantize8(((int)((tc >> 5) & 31u) * primG) >> 4, dither, px, py) >> 3;
                fbv = quantize8(((int)((tc >> 10) & 31u) * primB) >> 4, dither, px, py) >> 3;
            } else {
                fr  = ((int)(tc & 31u) * primR) >> 7;
                fg  = ((int)((tc >> 5) & 31u) * primG) >> 7;
                fbv = ((int)((tc >> 10) & 31u) * primB) >> 7;
            }
            if (fr > 31) fr = 31;
            if (fg > 31) fg = 31;
            if (fbv > 31) fbv = 31;
            uint8_t *p = fb->rgb + pi * 3;
            int orr, ogg, obb;
            /* W121: the ABR blend is gated on the TEXEL's own STP bit —
             * swanstation's ShadePixel modulates the color with the
             * texel's bit 15 riding along (gpu_sw_backend.cpp:139) and
             * blends ONLY when that bit is set (:154-156); an STP-clear
             * texel falls through to the OPAQUE SetPixel write
             * (:207-216). The _WADD raster path already carries this law
             * (sh1_raster.c:1039's alpha gate); the two direct blitters
             * blended unconditionally. */
            if (tc & 0x8000u) {
                if (abr == 2) {     /* subtractive B5-F5 (sprite tpage 75) */
                    orr = (p[0] >> 3) - fr; if (orr < 0) orr = 0;
                    ogg = (p[1] >> 3) - fg; if (ogg < 0) ogg = 0;
                    obb = (p[2] >> 3) - fbv; if (obb < 0) obb = 0;
                } else {            /* additive B5+F5 clamp 31 (mesh/drop)  */
                    orr = (p[0] >> 3) + fr; if (orr > 31) orr = 31;
                    ogg = (p[1] >> 3) + fg; if (ogg > 31) ogg = 31;
                    obb = (p[2] >> 3) + fbv; if (obb > 31) obb = 31;
                }
            } else {   /* STP-clear texel: the OPAQUE modulated write */
                orr = fr; ogg = fg; obb = fbv;
            }
            p[0] = (uint8_t)((orr << 3) | (orr >> 2));
            p[1] = (uint8_t)((ogg << 3) | (ogg >> 2));
            p[2] = (uint8_t)((obb << 3) | (obb >> 2));
        }
    }
}

/* v39: the WATER-sheet tile fetch — g_waterTexIdx[v][u] through the CLUT
 * row (the 4bpp nibble + (224,0)/(224,1) palette banks, water.c's tpage
 * 45 / clut 0xE/0x4E). Returns the 15-bit color. */
static unsigned short sh_wspr_texel(int clutRow, int u, int v) {
    if (u < 0) u = 0;
    if (u > 127) u = 127;
    if (v < 0) v = 0;
    if (v > 127) v = 127;
    return g_waterTexClut[clutRow & 1][g_waterTexIdx[v][u]];
}

/* v43 (E-15-1): the WATER-sheet QUAD rasterizer — the GPU's own quad
 * split. swanstation rasterizes a POLY_FT4/GT4 as the two triangles
 * (v0,v1,v2)+(v2,v1,v3), the shared edge v1-v2 (gpu_sw_backend.cpp:37-40
 * DrawPolygon — (v0,v1,v2) then (v2,v1,v3)), so ALL FOUR projected
 * corners shape coverage: the engine's water prims set x0..x3 from four
 * INDEPENDENT GTE projections (the droplets' rtpt + rtps with x3 stored
 * at water.c:421, corners projected :395-402; the strips' setXY0-3Fast of
 * field_13C[k][0..1] / [k+1][0..1], water.c:681-684), and a stream row
 * viewed along its flow is a perspective TRAPEZOID, not a parallelogram.
 * The v39/v41 solve P = P0 + a*(P1-P0) + b*(P2-P0) with a,b in
 * [-0.01,1.01] FABRICATED corner 3 at P1+P2-P0 — the far edge ran ~2 GTE
 * px past the true quad (a spurious additive band outside the stream +
 * the shared row double-blended where the GPU's walk draws it once; the
 * 1.96 GTE px corner-3 error on the SUFFFE map1_s02 stream, V43 E-15-1).
 * Coverage = the 5e9489d fx_blit_sprite_quad form: the two tsel
 * triangles, the three edge functions AT the sample center, the
 * inclusive same-sign test, first hit wins the shared edge (no
 * double-paint on v1-v2). UVs and Gouraud are PER-TRIANGLE affine — the
 * PS1 interpolates u/v and the color linearly within each triangle
 * (swanstation sets up each triangle's own u/v/color DDAs), with the
 * quad's corner UVs cu={u0,u1,u0,u1}, cv={v0,v0,v1,v1} = water.c's
 * setUV corner map (u spans corner0->1, v spans corner0->2, :423-433 /
 * 693-696) and the corner colors riding each triangle's own 3 vertices
 * (setRGB0-3, :688-691). For a true screen parallelogram corner 3 sits
 * exactly at P1+P2-P0 and the split reduces to the old solve's map.  */
static void fx_blit_wsheet_q4(Frame *fb, const int sx[4], const int sy[4],
                              int clutRow, int u0, int v0, int u1, int v1,
                              const int cr[4], const int cg[4],
                              const int cb[4],
                              int quantize, int dither) {
    /* W89 (item 3 of the W88 §9 list): NO per-pixel depth gate. The
     * engine OT-inserts the school water at its own BIASED bucket —
     * the strips at (((4-corner sum)>>2)+0x100)>>3 (water.c:698), the
     * droplets at ((avgQ8+0x100)>>3) (water.c:439) — and the GPU
     * orders whole prims by bucket with no per-pixel depth test
     * (swanstation gpu_sw_backend.cpp DrawSpan :360-402); these quads
     * now ride the PostEnt walk (kind 9) at that bucket. The retired
     * v37/V44 depthM was a per-pixel fb->z gate the hardware never
     * had. */
    int mnx = sx[0], mxx = sx[0], mny = sy[0], mxy = sy[0];
    for (int i = 1; i < 4; i++) {
        if (sx[i] < mnx) mnx = sx[i];
        if (sx[i] > mxx) mxx = sx[i];
        if (sy[i] < mny) mny = sy[i];
        if (sy[i] > mxy) mxy = sy[i];
    }
    if (mxx < 0 || mnx >= (int)fb->w || mxy < 0 || mny >= (int)fb->h) return;
    if (mnx < 0) mnx = 0;
    if (mny < 0) mny = 0;
    if (mxx >= (int)fb->w) mxx = (int)fb->w - 1;
    if (mxy >= (int)fb->h) mxy = (int)fb->h - 1;
    /* the corner UVs (water.c's setUV4 corner map): u spans corner0->1,
     * v spans corner0->2; corners 1/3 and 2/3 complete the grid.       */
    const int cu[4] = { u0, u1, u0, u1 };
    const int cv[4] = { v0, v0, v1, v1 };
    /* the two GPU triangles: tsel 0 = (v0,v1,v2), tsel 1 = (v2,v1,v3).
     * Per triangle: the parametric solve (a, b) in P = A + a*(B-A) +
     * b*(C-A) — the SAME inverse-edge solve the parallelogram form used
     * (for tsel 0, A=v0/B=v1/C=v2 is literally the old corner basis),
     * so each channel interpolates as chan(A) + (chan(B)-chan(A))*a +
     * (chan(C)-chan(A))*b.                                              */
    int triOK[2];
    int tAi[2], tCi[2];
    double tAx[2], tAy[2];
    double tIa[2], tIb[2], tIc[2], tId[2];
    for (int t = 0; t < 2; t++) {
        const int ai = (t == 0) ? 0 : 2;
        const int ci = (t == 0) ? 2 : 3;   /* B is corner 1 in both     */
        tAi[t] = ai; tCi[t] = ci;
        tAx[t] = (double)sx[ai]; tAy[t] = (double)sy[ai];
        double e1x = (double)sx[1] - sx[ai], e1y = (double)sy[1] - sy[ai];
        double e2x = (double)sx[ci] - sx[ai], e2y = (double)sy[ci] - sy[ai];
        double det = e1x * e2y - e2x * e1y;
        triOK[t] = (fabs(det) >= 1e-9);    /* a degenerate triangle
                                              rasterizes to nothing     */
        if (!triOK[t]) continue;
        tIa[t] =  e2y / det; tIb[t] = -e2x / det;
        tIc[t] = -e1y / det; tId[t] =  e1x / det;
        if (fx_tri_gpu_oversize(fb, sx[ai], sy[ai], sx[1], sy[1],
                                sx[ci], sy[ci])) triOK[t] = 0;
    }
    if (!triOK[0] && !triOK[1]) return;    /* fully degenerate quad     */
    for (int py = mny; py <= mxy; py++) {
        for (int px = mnx; px <= mxx; px++) {
            /* point-in-quad over the two GPU triangles — the W94-A
             * fx_tri_covers_px E-10-1 top-left rule on the INTEGER
             * lattice (the swanstation quad split (v0,v1,v2)+(v2,v1,v3),
             * gpu_sw_backend.cpp:36-38; the old (px+0.5,py+0.5) any-sign
             * test was the W11-era deferred E-10-1 port — a half-pixel
             * coverage phase error and the all-inclusive on-edge
             * acceptance). The first containing triangle wins the shared
             * v1-v2 edge, and under the top-left rule that ownership is
             * the GPU's own (exactly one triangle accepts an on-edge
             * pixel), so the edge still paints exactly once.           */
            int t = -1;
            for (int ts = 0; ts < 2; ts++) {
                if (!triOK[ts]) continue;
                if (fx_tri_covers_px(px, py, (int)tAx[ts], (int)tAy[ts],
                                     sx[1], sy[1],
                                     sx[tCi[ts]], sy[tCi[ts]])) { t = ts; break; }
            }
            if (t < 0) continue;
            /* the per-triangle affine UV + Gouraud (corner B = index 1) —
             * at the SAME integer sample as the coverage (the GPU's DDA
             * lattice) + the DDA's constant +0.5 init bias on BOTH the
             * UV and the color planes (the +2048 Q12 accumulator init,
             * gpu_sw_backend.cpp:491-492 u/v and :495-497 r/g/b, read
             * back truncated at :389-393) — the +0.5 roundings below
             * (v46-B5-F1 for the UVs; the Gouraud already had it).     */
            double rx = (double)px - tAx[t], ry = (double)py - tAy[t];
            double a = tIa[t] * rx + tIb[t] * ry;   /* along A->B (u)   */
            double b = tIc[t] * rx + tId[t] * ry;   /* along A->C (v)   */
            const int ai = tAi[t], ci = tCi[t];
            int u = (int)((double)cu[ai] +
                    (double)(cu[1] - cu[ai]) * a +
                    (double)(cu[ci] - cu[ai]) * b + 0.5);
            int v = (int)((double)cv[ai] +
                    (double)(cv[1] - cv[ai]) * a +
                    (double)(cv[ci] - cv[ai]) * b + 0.5);
            if (u < 0 || u > 127 || v < 0 || v > 127) continue;
            size_t pi = (size_t)py * fb->w + px;
            unsigned short tc = sh_wspr_texel(clutRow, u, v);
            /* W121: the full-16-bit hole test (gpu_sw_backend.cpp:124) —
             * 0x8000 modulates+blends, only 0x0000 is the hole */
            if (tc == 0) continue;
            /* the Gouraud corner modulation (0..255 corners) — the SAME
             * (a, b) parametric interpolation as the UVs, per triangle  */
            int pr = (int)((double)cr[ai] +
                    (double)(cr[1] - cr[ai]) * a +
                    (double)(cr[ci] - cr[ai]) * b + 0.5);
            int pg = (int)((double)cg[ai] +
                    (double)(cg[1] - cg[ai]) * a +
                    (double)(cg[ci] - cg[ai]) * b + 0.5);
            int pb = (int)((double)cb[ai] +
                    (double)(cb[1] - cb[ai]) * a +
                    (double)(cb[ci] - cb[ai]) * b + 0.5);
            /* W88-h (item 8, dither): same LUT form as the water quad. */
            int fr, fg, fbv;
            if (quantize) {
                fr  = quantize8(((int)(tc & 31u) * pr) >> 4, dither, px, py) >> 3;
                fg  = quantize8((int)(((tc >> 5) & 31u) * pg) >> 4, dither, px, py) >> 3;
                fbv = quantize8((int)(((tc >> 10) & 31u) * pb) >> 4, dither, px, py) >> 3;
            } else {
                fr = ((int)(tc & 31u) * pr) >> 7;
                fg = (int)(((tc >> 5) & 31u) * pg) >> 7;
                fbv = (int)(((tc >> 10) & 31u) * pb) >> 7;
                if (fr > 31) fr = 31;
                if (fg > 31) fg = 31;
                if (fbv > 31) fbv = 31;
            }
            uint8_t *p = fb->rgb + pi * 3;
            /* W121: the same TEXEL-STP blend gate as the quad blitter
             * above (gpu_sw_backend.cpp:139/:154-156 — the modulated
             * color carries the texel's bit 15; the blend runs only when
             * it is set, the STP-clear texel writes OPAQUE). */
            int orr, ogg, obb;
            if (tc & 0x8000u) {
                orr = (p[0] >> 3) + fr; if (orr > 31) orr = 31;
                ogg = (p[1] >> 3) + fg; if (ogg > 31) ogg = 31;
                obb = (p[2] >> 3) + fbv; if (obb > 31) obb = 31;
            } else {   /* STP-clear texel: the OPAQUE modulated write */
                orr = fr; ogg = fg; obb = fbv;
            }
            p[0] = (uint8_t)((orr << 3) | (orr >> 2));
            p[1] = (uint8_t)((ogg << 3) | (ogg >> 2));
            p[2] = (uint8_t)((obb << 3) | (obb >> 2));
        }
    }
}

/* W89 (item 3 of the W88 §9 list): the water-FX OT entries — the
 * water sheet/sprite prims COLLECT before the walk (the engine adds
 * them in func_8005E89C — game_sys_states.c:184, AFTER the weather
 * update at :168 and BEFORE WorldGfx_Draw's mesh chunks at :186)
 * and PAINT at their
 * OT buckets inside the PostEnt walk, ordered against the meshes and
 * every other family by the engine's whole-prim bucket rule. Two
 * entry kinds (see the walk loop):
 *   kind 8 = the DR water-ripple mesh/sprite quad (fx_blit_water_quad
 *            through the recomputed BLD tile) — bucket
 *            (avgQ8+128)>>3 (map5_s00.c:167/:234, VERBATIM);
 *   kind 9 = the school water sheet quad (fx_blit_wsheet_q4, the
 *            gouraud corners stored per entry — a flat droplet prim
 *            stores four equal corners, the v39 ft4 form) — bucket
 *            (avgQ8+0x100)>>3 (water.c:439/:698, VERBATIM).
 * The superseded fx_blit_wsheet_ft4/gt4 wrappers (v39) are gone: the
 * collect stores the corner colors and the paint goes straight to
 * fx_blit_wsheet_q4 (the ft4 = the q4 with a constant corner set,
 * v43 E-15-1). */
typedef struct {
    int sx[4], sy[4];
    int u0, v0, u1, v1;
    int sel, mesh;         /* the BLD tile = fx_water_static_tile args  */
    int r, g, b;
    int abr;               /* 1 = B+F (mesh tpage 43) / 2 = B-F (sprite tpage 75) */
} FxWaterQuad;
static FxWaterQuad g_fxWater[40];   /* 16 mesh + 12 sprites + headroom */
static int g_nFxWater;

typedef struct {
    int sx[4], sy[4];
    int clutRow;
    int u0, v0, u1, v1;
    int cr[4], cg[4], cb[4];
} FxSheetQuad;
static FxSheetQuad g_fxSheet[72];   /* strips 3x15 + droplets 16 + headroom */
static int g_nFxSheet;

/* emit one kind-8 ripple quad at the engine's biased bucket */
static int fx_emit_water(PostEnt *post, int *nPost, int *seq, int maxPost,
                         int bucket, const int sx[4], const int sy[4],
                         int u0, int v0, int u1, int v1,
                         int sel, int mesh, int r, int g, int b, int abr) {
    if (*nPost >= maxPost || g_nFxWater >= 40) return 0;
    FxWaterQuad *w = &g_fxWater[g_nFxWater];
    for (int i = 0; i < 4; i++) { w->sx[i] = sx[i]; w->sy[i] = sy[i]; }
    w->u0 = u0; w->v0 = v0; w->u1 = u1; w->v1 = v1;
    w->sel = sel; w->mesh = mesh;
    w->r = r; w->g = g; w->b = b; w->abr = abr;
    int idx = g_nFxWater++;
    PostEnt pe;
    memset(&pe, 0, sizeof(pe));
    pe.bucket = bucket; pe.seq = (*seq)++;
    pe.kind = 8; pe.item = -1; pe.tri0 = idx; pe.ntri = 0;
    post[(*nPost)++] = pe;
    return 1;
}

/* emit one kind-9 water-sheet quad at the engine's biased bucket */
static int fx_emit_sheet(PostEnt *post, int *nPost, int *seq, int maxPost,
                         int bucket, const int sx[4], const int sy[4],
                         int clutRow, int u0, int v0, int u1, int v1,
                         const int cr[4], const int cg[4], const int cb[4]) {
    if (*nPost >= maxPost || g_nFxSheet >= 72) return 0;
    FxSheetQuad *w = &g_fxSheet[g_nFxSheet];
    for (int i = 0; i < 4; i++) {
        w->sx[i] = sx[i]; w->sy[i] = sy[i];
        w->cr[i] = cr[i]; w->cg[i] = cg[i]; w->cb[i] = cb[i];
    }
    w->clutRow = clutRow;
    w->u0 = u0; w->v0 = v0; w->u1 = u1; w->v1 = v1;
    int idx = g_nFxSheet++;
    PostEnt pe;
    memset(&pe, 0, sizeof(pe));
    pe.bucket = bucket; pe.seq = (*seq)++;
    pe.kind = 9; pe.item = -1; pe.tri0 = idx; pe.ntri = 0;
    post[(*nPost)++] = pe;
    return 1;
}

/* v39: project one school-water world point with the MESH pipeline
 * (render_frame's mat4_perspective + mat4_view_from_quat -> NDC -> fb,
 * the SAME math sh_tvpaint_project uses) so the water quads composite
 * EXACTLY over the courtyard floor geometry at any authored fov.
 * W80-a3: with G (the GTE fixed-point transform ON) the projection is
 * the console's OWN rtps of the world point (gte_rtps_world — the
 * integer SXY2 + the Q8 SZ3; map5_s00.c:181-185 stsxy3c / water.c:626-
 * 629), and NO cull runs here: the engine draws EVERY strip quad
 * unconditionally (water.c:657-700 addPrims — the v39-A3 note; a
 * behind/at-camera corner is SZ3 = 0 + PushSXY saturation, the w77
 * no-near-clip stretch). The float cw/depth guards below run ONLY on
 * the --modern path, where the NDC divide cannot survive them. */
static int sh_wspr_project(const ShGteView *G, const mat4 *mvp, const mat4 *view,
                            float wx, float wy, float wz, Frame *fb,
                            float *sx, float *sy, float *zm) {
    if (G) {
        int32_t sx2, sy2, sz3;
        gte_rtps_world(&sx2, &sy2, &sz3, G, wx, wy, wz);
        *sx = (GTE_SCREEN_CX + (float)sx2) * ((float)fb->w / 320.0f);
        *sy = (GTE_SCREEN_CY + (float)sy2) * ((float)fb->h / 224.0f);
        *zm = (float)sz3 * (1.0f / 256.0f);
        return 1;
    }
    float cx = mvp->m[0]*wx + mvp->m[4]*wy + mvp->m[8]*wz  + mvp->m[12];
    float cy = mvp->m[1]*wx + mvp->m[5]*wy + mvp->m[9]*wz  + mvp->m[13];
    float cw = mvp->m[3]*wx + mvp->m[7]*wy + mvp->m[11]*wz + mvp->m[15];
    if (cw <= 1e-6f) return 0;
    float vz = view->m[2]*wx + view->m[6]*wy + view->m[10]*wz + view->m[14];
    if (-vz <= 0.05f) return 0;
    *sx = ((cx / cw) + 1.0f) * 0.5f * (float)fb->w;
    *sy = (1.0f - ((cy / cw) + 1.0f) * 0.5f) * (float)fb->h;
    *zm = -vz;
    return 1;
}

/* v39: THE SCHOOL WATER DRAW — water.c:109-444 (the droplet quads) +
 * 446-711 (the stream surface strips), VERBATIM. References:
 *   - the spawn/update state: sh1x_anims_tick case 22 (water.c:20-107,
 *     154-180, 702-707);
 *   - the droplet band state (the v-window stretch field_17C/17D, the
 *     height interp field_174/176, the brightness field_180, the across
 *     offsets field_164/168 and the elongation field_16C/170):
 *     water.c:183-302;
 *   - the droplet quad vertices: water.c:306-324 (game Q12, the exact
 *     (-field_164 >> 12) arithmetic-shift semantics);
 *   - the cull (water.c:404-419): avgZ <= 0, avgZ>>3 >= 2048,
 *     |sx| > 200, |sy| > 160 (PSX origin-centered, engine-scaled);
 *   - the droplet UVs (water.c:423-433): u 64/96 + ((sel&2)*16), the
 *     v-window field_17C + ((sel&1)<<6) + field_17D, clut row 0;
 *   - the brightness (field_180 * func_80055D78) >> 7 (water.c:436) via
 *     sh_light_query_pos (the exact port) with the GAME Q12 position;
 *   - the OT insert (z + 0x100) >> 3 (water.c:439) = depthM + 1.0 m;
 *   - the surface rows: the walk 0 -> scroll -> scroll+tileLen .. len
 *     (water.c:524-655), the heights interp (water.c:532-547), the
 *     leading window v [127-t, 127] with t = 64*scroll/tileLen and the
 *     body tiles v 64..127 (water.c:657-696), the Gouraud corner
 *     brightness Q12_MULT_PRECISE(cos(var_s2>>2), light) (water.c:578),
 *     the neighbor tapers (water.c:580-618), clut ROW 1 (the 0x4E word),
 *     the OT ((avg4z + 0x100) >> 3) (water.c:698).
 * The engine-axis map: game (x, y-down, z) -> glTF (x, -y, -z)/4096 m.
 * DuckStation's signed DIV-by-zero (cpu_core.cpp:745-751: LO = (num>=0)
 * ? -1 : 1) covers water.c:229's 0/0 (the terminator len 0) — ported
 * via sh_div_ds. */
/* v39: the camera's yaw in degrees (the vertical branch's view-angle
 * analog — vwGetViewAngle's vy; water.c:507-510 uses it for the
 * vertical stream strips, map1_s03's drain cutscene only). */
/* V45 B1-F1 (AUDIT_V45_B1.md F1; VERIFY_V45_V3.md finding 2): the yaw
 * must be the ENGINE-frame forward yaw θ = atan2(f.x_eng, f.z_eng) —
 * vwGetViewAngle's vy is vwMatrixToAngleYXZ's `ratan2(m[0][2], m[2][2])`
 * of the look direction (vw_main.c:54 `rot.vy = ratan2(deltaX, deltaZ)`),
 * consumed in engine world Q12 by particle.c:859-860 (`pos.x + sin(vy)*3`,
 * `pos.z + cos(vy)*3`) exactly like water.c's ±90° cross pair. The old
 * `-view.m[10]` returned the GLTF-frame yaw ψ = 180°−θ (the view's 3rd
 * row negated is the forward in glTF space, where z = −engine z), so
 * both cross-banks' x-offsets flipped sign (mirror in x; z identical) at
 * both call sites (:711 strips, :1017 droplets). Fix per the verifier's
 * probe: fz = view.m[10] (the engine-z of the forward, un-negated) —
 * returns θ exactly. Latent on shipped data (no shipped GLB/JSON authors
 * a vertical `horizontal:false` segment — the map1_s03 drain vertical is
 * engine-runtime data; fires on authored vertical segments).           */
static float cam_yaw_deg(const CamPose *cam) {
    mat4 view = mat4_view_from_quat(cam->pos, cam->q);
    /* the view-space -Z forward in world space = the view matrix's 3rd
     * row; engine z = -glTF z, so the ENGINE-frame yaw = atan2(fx, fz)
     * with fz taken UN-negated (0 = +Z, 90 = +X, degrees).            */
    float fx = -view.m[2], fz = view.m[10];
    return atan2f(fx, fz) * (180.0f / (float)M_PI);
}

static int sh_div_ds(int num, int denom) {
    if (denom == 0) return (num >= 0) ? -1 : 1;
    if (num == (-2147483647 - 1) && denom == -1) return num;
    return num / denom;
}

static void sh1x_school_water_draw(Frame *fb, const Renderer *R,
                                    const CamPose *cam, Sh1xPropAnim *a,
                                    PostEnt *post, int *nPost, int *seq,
                                    int maxPost) {
    if (!a->seeded || !a->wfHasStream) return;
    if (getenv("FOGPOC_NOWATER")) return;  /* the A/B kill switch */
    sh_watertex_default();        /* the compiled-in sheet if no EXTRAs */
    float aspect = (float)fb->w / (float)fb->h;
    mat4 view = mat4_view_from_quat(cam->pos, cam->q);
    mat4 proj = mat4_perspective(cam->fovDeg, aspect, 0.05f, 100.0f);
    mat4 mvp = mat4_mul(&proj, &view);
    /* W80-a3: the fixed-point world->view state for the strip/droplet
     * projections — the SAME camera registers gte_rtps_world feeds (built
     * from THIS camera, the same form render_frame builds; the console
     * projects the water rows/corners through the world view matrix,
     * water.c:626-629 / map5_s00.c:181-185). W80-c: the gate is the
     * renderer's own PS1 flag — --modern keeps the float projections. */
    ShGteView wGteView, *wGte = NULL;
    if (R->opts.ps1) {
        gte_build_view(&wGteView, &view, &cam->pos, 112.0f * proj.m[5]);
        wGte = &wGteView;
    }
    const float cullX = 200.0f * (float)fb->w / 320.0f;
    const float cullY = 160.0f * (float)fb->h / 224.0f;

    /* ---------------- the stream surface (water.c:446-711) ---------- */
    if (a->wfSurfaceOn) {
        /* v48 audit (A4/A5-1): sp14 is FUNCTION-scope in the engine —
         * water.c:466 declares `s32 sp14;` among sharedFunc_800CCE60_1_s02's
         * locals and water.c:485 zeroes it ONCE, BEFORE the segment loop
         * (the `for (i = 0; i < field_78; i++)` walk). It is written only
         * by the row-advance clamp branch (water.c:638
         * `sp14 = field_28[i] - var_s4;`) and read by the last-quad vSpan
         * (water.c:671 `var_t3_2 = (sp14 << 6) / field_44[i];`) — so a
         * segment whose walk ends EXACTLY on len (the `var_s4 == len`
         * break at water.c:653, never entering the clamp) consumes the
         * PREVIOUS segment's sp14 in the engine. The PoC declared it
         * per-segment (reset to 0 every sgi), so those segments read 0
         * instead — live on map1_s03-class data (segment 0 clamps every
         * frame; segment 1 len 20152/tile 2048 hits scroll≡1720
         * periodically → engine last-quad vSpan=(819<<6)/2048=25 vs 0).
         * Hoisted to the walk's outer scope so it persists across
         * segments exactly like water.c. */
        int sp14 = 0;
        for (int sgi = 0; sgi < a->wfSegCount; sgi++) {
            const Sh1xWaterSeg *sg = &a->wfSeg[sgi];
            int temp_s0 = sg->width >> 1;               /* water.c:494  */
            int s25C = 0, s25E = 0;
            int f264[2][2];
            if (sg->horiz) {
                s25C = sh_sin_q12(sg->heading);
                s25E = sh_cos_q12(sg->heading);
                f264[0][0] = (int)(((int64_t)temp_s0 * s25E) >> 12);
                f264[0][1] = -f264[0][0];
                f264[1][0] = (int)(((int64_t)-temp_s0 * s25C) >> 12);
                f264[1][1] = -f264[1][0];
            } else {
                /* the vertical branch rides the VIEW yaw (field_0.field_
                 * 30.vy, vwGetViewAngle) — the camera's yaw analog.    */
                float yawDeg = cam_yaw_deg(cam);
                int vy = (int)(yawDeg * 4096.0f / 360.0f);
                f264[0][0] = (int)(((int64_t)temp_s0 *
                        sh_sin_q12(vy - 1024)) >> 12);
                f264[1][0] = (int)(((int64_t)temp_s0 *
                        sh_cos_q12(vy - 1024)) >> 12);
                f264[0][1] = (int)(((int64_t)temp_s0 *
                        sh_sin_q12(vy + 1024)) >> 12);
                f264[1][1] = (int)(((int64_t)temp_s0 *
                        sh_cos_q12(vy + 1024)) >> 12);
            }
            /* the last segment's end-taper bound (water.c:513-520):
             * field_26E = len[i] - len[terminator].                          */
            int f26E = (sgi == a->wfSegCount - 1)
                       ? (a->wfSeg[a->wfSegCount].len)
                       : -1;    /* 0xFFFF sentinel (no taper)           */
            if (sgi == a->wfSegCount - 1)
                f26E = sg->len - a->wfSeg[a->wfSegCount].len;
            if (f26E < 0) f26E = -1;
            /* (sp14 declared at the WALK scope — see the v48 A4/A5-1 note
             * above; the engine's is function-scope, zeroed once before the
             * segment loop, and the clamp below is its ONLY writer.)      */
            float rowsX[16][2], rowsYm[16][2], rowsZ[16][2];
            int rowsB[16][2];
            int j = 0, var_s4 = 0;
            for (;; j++) {
                if (j >= 16) break;
                int var_s2 = 0;
                int f26C = sg->y;
                if (sg->horiz) {
                    if (var_s4 != 0) {
                        if (var_s4 == sg->len) f26C = a->wfSeg[sgi + 1].y;
                        else if (sg->len != 0)
                            f26C = sg->y + ((a->wfSeg[sgi + 1].y - sg->y) *
                                            var_s4) / sg->len;
                    }
                    if (f26E >= 0 && f26E < var_s4) {
                        /* the end taper (water.c:549-560) — dead for the
                         * map1_s02 terminator len 0 (var_s4 <= len); the
                         * division rides sh_div_ds (DuckStation 0/0).   */
                        var_s2 = sh_div_ds((var_s4 - f26E) << 12,
                                           a->wfSeg[a->wfSegCount].len);
                        temp_s0 = (int)((((4096 - var_s2) *
                                (sg->width >> 1)) >> 12) +
                                (((int64_t)var_s2 *
                                  (a->wfSeg[sgi + 1].width >> 1)) >> 12));
                        f264[0][0] = (int)(((int64_t)temp_s0 * s25E) >> 12);
                        f264[0][1] = -f264[0][0];
                        f264[1][0] = (int)(((int64_t)-temp_s0 * s25C) >> 12);
                        f264[1][1] = -f264[1][0];
                    }
                }
                for (int k = 0; k < 2; k++) {
                    int var_fp, sp18, sp1C;
                    if (sg->horiz) {
                        var_fp = sg->x + f264[0][k] +
                                 (int)(((int64_t)var_s4 * s25C) >> 12);
                        sp18 = f26C;
                        sp1C = sg->z + f264[1][k] +
                               (int)(((int64_t)var_s4 * s25E) >> 12);
                    } else {
                        var_fp = sg->x + f264[0][k];
                        sp18 = sg->y + var_s4;
                        sp1C = sg->z + f264[1][k];
                    }
                    /* the Gouraud corner brightness (water.c:578). W198-D
                     * F2: the engine's store is into the scratch struct's
                     * u8 field_23C[16][2] (water.c:455), so the product's
                     * LOW BYTE rides verbatim — a negative cos·light
                     * product WRAPS mod 256 (−3 → 253, near-white), it
                     * does not clamp to 0 (the old PoC form's black
                     * corners). Negative needs the end-taper angle past
                     * 90° (var_s2 > 4096 ⇒ cos < 0), i.e. a nonzero
                     * terminator len AND var_s4 > field_26E + termLen;
                     * UNREACHABLE on the shipped map1_s02 stream (the
                     * terminator len 0, map1_s02.c:1517 — field_26E ==
                     * len[i] ≥ var_s4 always, the taper branch is dead);
                     * live only on authored nonzero-terminator streams.
                     * The old upper clamp (>255) was mathematically dead
                     * (cos ≤ 4096, light ≤ 255 ⇒ product ≤ 255); the
                     * neighbor tapers below and the quad colors read
                     * rowsB exactly like the engine re-reads the u8
                     * field (water.c:597/:616/:688-691).               */
                    int br = (int)(((int64_t)sh_cos_q12(var_s2 >> 2) *
                            sh_light_query_pos(R->env, var_fp, sp18, sp1C))
                            >> 12);
                    rowsB[j][k] = br & 0xFF;
                    /* the neighbor tapers (water.c:580-618)            */
                    if (sgi < a->wfSegCount - 1 && sg->horiz &&
                        a->wfSeg[sgi + 1].horiz) {
                        int tv0_8 = sh_sin_q12(sg->heading -
                                               a->wfSeg[sgi + 1].heading);
                        int vs2 = (int)(((int64_t)a->wfSeg[sgi + 1].spread *
                                         tv0_8) >> 12);
                        if (k == 0) vs2 = -vs2;
                        int tv1_3 = sg->len - var_s4;
                        if (tv1_3 < vs2)
                            rowsB[j][k] = (int)(((int64_t)
                                    (tv1_3 >= 0
                                     ? ((tv1_3 << 12) / (vs2 ? vs2 : 1))
                                     : 0) * rowsB[j][k]) >> 12);
                    }
                    if (sgi > 0 && sg->horiz && a->wfSeg[sgi - 1].horiz) {
                        /* water.c:602-618 VERBATIM (audit v39-A1: no
                         * rampHalf, no abs — the OLD rampHalf-|vs2| form
                         * inverted the ± branch, dropped the k=0 sign
                         * flip AND invented the rampHalf term, producing
                         * a spurious row-0 fade pumping with the scroll
                         * period on the default data).                    */
                        int vs2 = (int)(((int64_t)a->wfSeg[sgi - 1].spread *
                                sh_sin_q12(a->wfSeg[sgi - 1].heading -
                                           sg->heading)) >> 12);
                        if (k == 0) vs2 = -vs2;
                        if (var_s4 < vs2)
                            rowsB[j][k] = (int)(((int64_t)
                                    ((var_s4 << 12) / (vs2 ? vs2 : 1)) *
                                    rowsB[j][k]) >> 12);
                    }
                    rowsX[j][k] = var_fp;
                    rowsYm[j][k] = sp18;
                    rowsZ[j][k] = sp1C;
                }
                /* the row advance (water.c:632-655)                    */
                if (var_s4 != sg->len) {
                    if (j != 0) {
                        if (sg->len < var_s4 + sg->tileLen) {
                            sp14 = sg->len - var_s4;
                            var_s4 = sg->len;
                        } else {
                            var_s4 += sg->tileLen;
                        }
                    } else {
                        var_s4 += a->wfScroll[sgi];
                    }
                } else break;
            }
            /* the strip quads (water.c:657-700)                          */
            for (int k = 0; k < j; k++) {
                if (k + 1 >= 16) break;
                int vNear, vSpan;
                if (k == 0) {
                    int t = (sg->tileLen != 0)
                            ? (a->wfScroll[sgi] << 6) / sg->tileLen : 0;
                    vNear = 0x7F - t;              /* water.c:661-663   */
                    vSpan = t;
                } else {
                    vNear = 0x40;                  /* water.c:668        */
                    if (k + 1 == j)
                        vSpan = (sg->tileLen != 0)
                                ? (sp14 << 6) / sg->tileLen : 0;
                    else
                        vSpan = 0x3F;
                }
                int sxq[4], syq[4], vis = 1;
                float zq[4];
                for (int c = 0; c < 4; c++) {
                    int rj = (c < 2) ? k : k + 1;
                    int rk = (c & 1) ? 1 : 0;
                    float px, py, zm;
                    /* game Q12 -> engine meters (x, -y, -z)/4096        */
                    if (!sh_wspr_project(wGte, &mvp, &view,
                            rowsX[rj][rk] / 4096.0f,
                            -rowsYm[rj][rk] / 4096.0f,
                            -rowsZ[rj][rk] / 4096.0f,
                            fb, &px, &py, &zm)) { vis = 0; break; }
                    /* v49-audit (A6-1): the ENGINE projects every strip
                     * row corner through gte_rtps/gte_stsxy (water.c:626-
                     * 629) — the PushSXY lattice floor + [-1024,1023]
                     * saturation the JS WATER_VERT twin already carries;
                     * the C twin's sh_wspr_project path had NEITHER (raw
                     * floats, then RT-scale (int) truncs). Snap like
                     * every other projected call site. W80-a3: with G the
                     * projection IS the console's own rtps (integer SXY2
                     * already on the engine lattice — the snap is the
                     * --modern companion). */
                    if (!wGte && R->opts.ps1)
                        gte_snap_screen(&px, &py, R->enginePixScale,
                                        R->enginePixScaleY);
                    sxq[c] = (int)px;
                    syq[c] = (int)py;
                    zq[c] = zm;
                }
                if (!vis) continue;
                /* audit v39-A3: water.c:657-700 addPrims EVERY strip quad
                 * unconditionally (the GPU clips) — the invented
                 * avgZ/corner culls are removed; the blit clips to the
                 * framebuffer itself.                                       */
                float avgZ = (zq[0] + zq[1] + zq[2] + zq[3]) * 0.25f;
                int cr[4], cg[4], cb[4];
                cr[0] = cg[0] = cb[0] = rowsB[k][0];
                cr[1] = cg[1] = cb[1] = rowsB[k][1];
                cr[2] = cg[2] = cb[2] = rowsB[k + 1][0];
                cr[3] = cg[3] = cb[3] = rowsB[k + 1][1];
                fx_emit_sheet(post, nPost, seq, maxPost,
                              /* W89 (item 3): the strip rides the OT
                               * walk (kind 9) at the engine's bucket
                               * (((4-corner sum)>>2)+0x100)>>3
                               * (water.c:698, VERBATIM) — the collect's
                               * avgZ is the 4-corner mean (meters); no
                               * per-pixel gate (the retired V44 far-
                               * edge form under-occluded near-side
                               * only — the engine's rule is the
                               * whole-prim bucket order).          */
                              (((int)(avgZ * 256.0f) + 0x100) >> 3),
                              sxq, syq, 1, 64, vNear, 95,
                              vNear + vSpan, cr, cg, cb);
            }
        }
    }

    /* ---------------- the droplets (water.c:109-443) ------------------ */
    for (int q = 0; q < a->wfDrops; q++) {
        if (!a->wfAlive[q]) continue;
        int sel = a->wfSel[q];
        int idx0 = sel >> 2;                             /* water.c:154 */
        if (idx0 < 0 || idx0 > 2) idx0 = 0;
        const Sh1xWaterSeg *sg = &a->wfSeg[idx0];
        int along = a->wfAlong[q];
        int v17C = 0, v17D = 63, f174 = sg->y, f176 = sg->y;
        int var_s3 = 4096;
        int f180V = 0, f16CV = 0;   /* the vertical branch (water.c:369-370) */
        int xv[4], yv[4], zv[4];    /* the quad vertices (game Q12)     */
        if (sg->horiz) {
            if (along < sg->rampHalf) {
                var_s3 = (sg->rampHalf != 0)
                         ? (along << 12) / sg->rampHalf : 0;
                v17C = 0;
                v17D = var_s3 >> 6;
                f174 = sg->y;
            } else if (along > sg->len) {
                var_s3 = (sg->rampHalf != 0)
                         ? ((sg->len + sg->rampHalf - along) << 12) /
                           sg->rampHalf : 0;
                v17C = 63 - (var_s3 >> 6);
                v17D = var_s3 >> 6;
                f176 = a->wfSeg[idx0 + 1].y;
            } else {
                var_s3 = 4096;
                v17C = 0;
                v17D = 63;
            }
            if (along >= sg->rampHalf) {
                int dl = (sg->len != 0) ? sg->len : 1;
                f174 = sg->y + ((a->wfSeg[idx0 + 1].y - sg->y) *
                                (along - sg->rampHalf)) / dl;
            }
            if (along <= sg->len) {
                int dl = (sg->len != 0) ? sg->len : 1;
                f176 = sg->y + ((a->wfSeg[idx0 + 1].y - sg->y) * along) / dl;
            }
        } else {
            /* water.c:344-367 — the vertical fall's v-window (the same
             * ramp band; no height interps — the LIVE vy carries the
             * descent, water.c:374-391)                              */
            if (along < sg->rampHalf) {
                var_s3 = (sg->rampHalf != 0)
                         ? (along << 12) / sg->rampHalf : 0;
                v17C = 0;
                v17D = var_s3 >> 6;
            } else if (along > sg->len) {
                var_s3 = (sg->rampHalf != 0)
                         ? ((sg->len + sg->rampHalf - along) << 12) /
                           sg->rampHalf : 0;
                v17C = 63 - (var_s3 >> 6);
                v17D = var_s3 >> 6;
            } else {
                var_s3 = 4096;
                v17C = 0;
                v17D = 63;
            }
            /* water.c:369-370 — field_180 = var_s3>>5; field_16C =
             * Q12_MULT_PRECISE(var_s3, rampHalf) — the VERTICAL
             * elongation (no trig), audit v39-A4.                    */
            f180V = var_s3 >> 5;
            f16CV = (int)(((int64_t)var_s3 * sg->rampHalf) >> 12);
        }
        int f180 = 0, f164 = 0, f168 = 0, f16C = 0, f170 = 0;
        if (idx0 == a->wfSegCount - 1 &&
            (sg->len - a->wfSeg[a->wfSegCount].len) < along) {
            /* the last-segment end taper (water.c:224-243) — the
             * division by the terminator len 0 rides sh_div_ds
             * (DuckStation's 0/0 = -1).
             * NOTE the fixed-point scale: field_164/168/16C/170 stay
             * Q24 (the env_effects.c:498-504 scratchpad cache is a
             * PLAIN Q12*Q12 product; Q12_MULT_PRECISE(var_s3, Q24)
             * also stays Q24) — the vertex math's >> 12 (water.c:307-
             * 324) is the Q24->Q12 conversion.                              */
            int term = a->wfSeg[a->wfSegCount].len;
            int minLA = (sg->len >= along) ? along : sg->len;
            int var_s1 = sh_div_ds((minLA - (sg->len - term)) << 12,
                                   term);
            f180 = (int)(((int64_t)(var_s3 >> 5) *
                    sh_cos_q12(var_s1 >> 2)) >> 12);
            int f178 = (int)((((4096 - var_s1) *
                    (sg->spread >> 1)) >> 12) +
                    (((int64_t)var_s1 *
                      (a->wfSeg[idx0 + 1].spread >> 1)) >> 12));
            int f17A = (int)((((4096 - var_s1) * sg->rampHalf) >> 12) +
                    (((int64_t)var_s1 *
                      a->wfSeg[idx0 + 1].rampHalf) >> 12));
            f164 = f178 * sh_sin_q12(sg->heading);
            f168 = f178 * sh_cos_q12(sg->heading);
            f16C = (int)(((int64_t)var_s3 *
                    (f17A * sh_sin_q12(sg->heading))) >> 12);
            f170 = (int)(((int64_t)var_s3 *
                    (f17A * sh_cos_q12(sg->heading))) >> 12);
        } else {
            f180 = var_s3 >> 5;
            f164 = (sg->spread >> 1) * sh_sin_q12(sg->heading);
            f168 = (sg->spread >> 1) * sh_cos_q12(sg->heading);
            f16C = (int)(((int64_t)var_s3 *
                    (sg->rampHalf * sh_sin_q12(sg->heading))) >> 12);
            f170 = (int)(((int64_t)var_s3 *
                    (sg->rampHalf * sh_cos_q12(sg->heading))) >> 12);
        }
        if (!sg->horiz) {
            /* the vertical fall's state (water.c:369-370, audit v39-A4):
             * field_180 = var_s3>>5; field_16C (the VERTICAL elongation,
             * Q12 — added to vy_8 UNshifted) = Q12_MULT_PRECISE(var_s3,
             * rampHalf); the cross pair = the EC/FC view-yaw +-90 pair
             * (env_effects.c:505-510), NOT the segment heading.         */
            f180 = f180V;
            int vy = (int)(cam_yaw_deg(cam) * 4096.0f / 360.0f);
            int ecx0 = (int)(((int64_t)(sg->spread >> 1) *
                    sh_sin_q12(vy - 1024)) >> 12);
            int ecy0 = (int)(((int64_t)(sg->spread >> 1) *
                    sh_sin_q12(vy + 1024)) >> 12);
            int fcx0 = (int)(((int64_t)(sg->spread >> 1) *
                    sh_cos_q12(vy - 1024)) >> 12);
            int fcy0 = (int)(((int64_t)(sg->spread >> 1) *
                    sh_cos_q12(vy + 1024)) >> 12);
            /* water.c:374-391: the LIVE vy_8 heights (the droplet
             * DESCENDS on screen) + the vertical elongation.             */
            xv[0] = a->wfX[q] + ecx0; yv[0] = a->wfY[q];
            zv[0] = a->wfZ[q] + fcx0;
            xv[1] = a->wfX[q] + ecy0; yv[1] = a->wfY[q];
            zv[1] = a->wfZ[q] + fcy0;
            xv[2] = a->wfX[q] + ecx0; yv[2] = a->wfY[q] + f16CV;
            zv[2] = a->wfZ[q] + fcx0;
            xv[3] = a->wfX[q] + ecy0; yv[3] = a->wfY[q] + f16CV;
            zv[3] = a->wfZ[q] + fcy0;
        } else
        /* the neighbor brightness tapers (water.c:256-302 — the
         * HORIZONTAL branch only; water.c:259/282 gate on field_30==0)  */
        if (idx0 < a->wfSegCount - 1 &&
            a->wfSeg[idx0 + 1].horiz) {
            int var_s1 = abs((int)(((int64_t)a->wfSeg[idx0 + 1].spread *
                    sh_sin_q12(sg->heading -
                               a->wfSeg[idx0 + 1].heading)) >> 12));
            int var_v1 = sg->len - along;
            if (var_v1 < var_s1) {
                int tv = (var_v1 >= 0)
                         ? ((var_v1 << 12) / (var_s1 ? var_s1 : 1)) : 0;
                f180 = (int)(((int64_t)tv * f180) >> 12);
            }
        }
        /* v40 audit (A-F6): the backward-neighbor taper lives INSIDE the
         * engine's horizontal branch (water.c:156 gates the whole path on
         * field_30[idx0]==0; the taper :280-302 sits within it, and the
         * vertical else :326-393 has NO tapers). The old condition gated
         * only on the BACKWARD neighbor's horiz — a vertical current
         * segment after a horizontal one leaked the taper into the
         * droplet's brightness. Latent on shipped streams (map1_s02 is
         * all-horizontal; map1_s03's vertical sits at idx 0) but live
         * for authored mixed streams. */
        if (idx0 > 0 && sg->horiz && a->wfSeg[idx0 - 1].horiz) {
            /* water.c:284-295 VERBATIM (audit v39-A2): the product < 0
             * branch SUBTRACTS the (negative) product and the else ADDS
             * — var_s1 = rampHalf + |product| in BOTH branches (the old
             * code inverted the ±, shortening the fade distance).       */
            int vs3 = sg->rampHalf;
            int cross = (int)(((int64_t)a->wfSeg[idx0 - 1].spread *
                    sh_sin_q12(a->wfSeg[idx0 - 1].heading -
                               sg->heading)) >> 12);
            int var_s1 = (cross < 0) ? vs3 - cross : vs3 + cross;
            if (along < var_s1)
                f180 = (int)(((int64_t)((along << 12) /
                        (var_s1 ? var_s1 : 1)) * f180) >> 12);
        }
        /* the quad vertices (water.c:306-324) — game Q12, the exact
         * (-f164 >> 12) arithmetic-shift semantics (the HORIZONTAL
         * branch; the vertical computed its own above)                  */
        if (!sg->horiz) {
            /* filled by the vertical branch above */
        } else {
        xv[0] = a->wfX[q] + (f168 >> 12);
        yv[0] = f174;
        zv[0] = a->wfZ[q] + (-f164 >> 12);
        xv[1] = a->wfX[q] + (-f168 >> 12);
        yv[1] = f174;
        zv[1] = a->wfZ[q] + (f164 >> 12);
        xv[2] = a->wfX[q] + ((f168 - f16C) >> 12);
        yv[2] = f176;
        zv[2] = a->wfZ[q] + ((-f164 - f170) >> 12);
        xv[3] = a->wfX[q] + ((-f168 - f16C) >> 12);
        yv[3] = f176;
        zv[3] = a->wfZ[q] + ((f164 - f170) >> 12);
        }
        int sxq[4], syq[4], vis = 1;
        float zq[4];
        for (int c = 0; c < 4; c++) {
            float px, py, zm;
            if (!sh_wspr_project(wGte, &mvp, &view, xv[c] / 4096.0f,
                                 -yv[c] / 4096.0f, -zv[c] / 4096.0f,
                                 fb, &px, &py, &zm)) { vis = 0; break; }
            sxq[c] = (int)px;
            syq[c] = (int)py;
            zq[c] = zm;
        }
        if (!vis) continue;
        int f160 = (int)((zq[0] + zq[1] + zq[2] + zq[3]) *
                         (256.0f * 0.25f));   /* the GTE avg z (Q8)      */
        if (f160 <= 0 || (f160 >> 3) >= 2048) continue;  /* water.c:406 */
        if (fabsf((float)sxq[3] - (float)fb->w * 0.5f) > cullX)
            continue;                       /* water.c:411             */
        if (fabsf((float)syq[3] - (float)fb->h * 0.5f) > cullY)
            continue;                       /* water.c:416             */
        /* the UVs (water.c:423-433): u 64/96 + (sel&2)*16, the window
         * v17C + (sel&1)*64, span v17D; clut ROW 0                       */
        int u0 = 64 + ((sel & 0x2) * 16);
        int u1 = 95 + ((sel & 0x2) * 16);
        int vv0 = v17C + ((sel & 0x1) << 6);
        /* the brightness (water.c:436) = (f180 * light) >> 7           */
        int br = (int)(((int64_t)f180 *
                sh_light_query_pos(R->env, a->wfX[q], a->wfY[q],
                                   a->wfZ[q])) >> 7);
        if (br < 0) br = 0;
        if (br > 255) br = 255;
        if (getenv("FOGPOC_BRDBG"))
            fprintf(stderr, "BRDBG q=%d f180=%d light=%d br=%d "
                    "pos=(%d,%d,%d)\n", q, f180,
                    sh_light_query_pos(R->env, a->wfX[q], a->wfY[q],
                                       a->wfZ[q]), br,
                    a->wfX[q], a->wfY[q], a->wfZ[q]);
        /* V44 (A-2): the engine OT-inserts the droplet at
         * ((zQ8 + 0x100) >> 3) (water.c:439) — the +0x100 Q8 bias is a
         * 1.0 m = 32-bucket FAR-SHIFT (one OT slot = 8 Q8 = 3.125 cm,
         * NOT "slot granularity"), so opaque geometry up to B+8 Q8 =
         * 1.03125 m FARTHER than the droplet still paints over it. The
         * old v37 gate fed the plain own depth (under-occlusion).     */
        {
            /* W89 (item 3): the droplet rides the OT walk (kind 9) at
             * the engine's bucket ((avgQ8 + 0x100)>>3) (water.c:439,
             * VERBATIM; f160 IS the GTE 4-corner avg Q8) — the v39 ft4
             * form = the q4 with a constant corner set (v43 E-15-1). */
            const int dr[4] = { br, br, br, br };
            fx_emit_sheet(post, nPost, seq, maxPost,
                          ((f160 + 0x100) >> 3),
                          sxq, syq, 0, u0, vv0, u1, vv0 + v17D,
                          dr, dr, dr);
        }
    }
}

/* the water FX collect — the map5_s00 waterRipple (mesh + 12 ripple
 * sprites, func_800CB25C VERBATIM math) + the map1_s02 waterfall
 * droplets. GATE (map5_s00.c:80-93): player.vx > Q12(-80) -> off,
 * player.vz < Q12(0) -> off, flashlightAllowed && darkness -> off —
 * the PoC camera stands in for the player (no player entity; the
 * engine-frame coordinates via the glTF axis map: engine z = -glTF z).
 * W89 (item 3 of the W88 §9 list): the pass COLLECTS into the PostEnt
 * OT (kinds 8/9) at the engine's biased water buckets — it runs BEFORE
 * the walk (the engine's func_8005E89C phase, game_sys_states.c:184)
 * and the prims paint INSIDE the walk; the retired v26 form painted
 * them AFTER the walk through per-pixel fb->z gates the GPU never
 * had. */
static void sh1x_water_fx_collect(Frame *fb, const Renderer *R,
                                   const CamPose *cam,
                                   PostEnt *post, int *nPost, int *seq,
                                   int maxPost) {
    /* the anims' live state (wrT walk, seeded flags) is runtime state —
     * the same mutation sh1x_anims_tick performs through Sh1x*; R's
     * const covers the render inputs, the scene anim state is mutable  */
    Sh1x *sx = (Sh1x *)&R->sc->sh1x;
    if (!sx || !R->env) return;
    g_nFxWater = 0;   /* W89: fresh entry pools per frame (the walk's
                         tri0 bounds read these counts after the collect) */
    g_nFxSheet = 0;
    int drew = 0;
    for (int i = 0; i < sx->nAnims; i++) {
        Sh1xPropAnim *a = &sx->anims[i];
        if (a->driver == 21) {  /* waterRipple — map5_s00.c:20-231 */
            if (drew) continue;  /* one entry per room GLB            */
            drew = 1;
            /* the player gate (camera proxy; engine coords)           */
            float camX = cam->pos.x;
            float camZeng = -cam->pos.z;
            if (camX > -80.0f) continue;
            if (camZeng < 0.0f) continue;
            /* v37 (W1-1 FIXED — map5_s00.c:90-93 VERBATIM): skip ONLY when
             * WorldEnv_IsFlashlightAllowed() && WorldEnv_IsInDarkness() —
             * both read the CURRENT BLENDED preset flags (effects.h:58-66,
             * g_SysWork.worldEnv.current.params.flags). With the sewer
             * pair {6,3}: flashlight ON -> current = preset 3
             * (FLASHLIGHT|BRIGHTNESS|LENSFLARE, NO Dark) -> NOT in
             * darkness -> the ripples DRAW; flashlight OFF -> preset 6
             * (DARKENV|FLASHLIGHT) -> skip. (The v32 gate on the Spot
             * light mode was exactly INVERTED — the ripple shimmer was
             * missing precisely in the flashlight-ON reference state.) */
            if ((R->env->cur.effectsInfo.flags[0] & SHENV_FLAG_FLASHLIGHT) &&
                (R->env->cur.effectsInfo.flags[0] & SHENV_FLAG_DARKENV))
                continue;
            /* v37 (W1-4): the per-GAME-FRAME t walk runs in the TICK
             * discipline (sh1x_water_ripple_tick — the same fix class as
             * the v34 scroll counter: map5_s00.c:94-99 walks per game
             * frame; the old render-pass walk froze between --shot
             * frames). v41 (audit A-3): the SPAWN moved OUT of the tick
             * to sh1x_water_ripple_spawn — the engine's func_800CB0D8
             * runs from Map_WorldObjectsInit at MAP LOAD, before frame 1
             * (map5_s00.c:1247-1250); the particles exist from load, so
             * the draw gates alone decide. The draw only READS the
             * state; unseeded = no driver-21 entry was loaded. */
            if (!a->seeded) continue;
            /* the 5x5 mesh (func_800CB25C:166-231): grid x -93.5 +
             * col*0.75 (exact: engine Q12_TO_Q8(col*3072 - Q12(93.5))
             * = (col*3072 - 382976)>>4, all multiples of 1/256), z the
             * v45 (D-1) engine lattice below, y 0.5 (engine); 4x4 quads,
             * per-quad UV (u 224+8j .. 231+8j, v 160+sel*32+8i .. +7);
             * v37 (W1-7): brightness = !(func_80055D78(Q12(-92.0),
             * Q12(0.5), Q12(8.1)) < 129) * 8 — the VERBATIM light probe
             * (map5_s00.c:198) via sh_light_query_pos (the exact
             * func_80055D78 port); the old hardcoded `8' was the
             * documented approximation. mesh quads tpage 43 bits 5-6 =
             * 01 = ADDITIVE (B+F saturating — v32.2 relabel).          */
            /* v40 (A-F4): the mesh reads its OWN selector (slot 12) —
             * map5_s00.c:226-231 draws the mesh's quads with
             * g_Particle_Buffer[idx].field_C.s_1.field_2, the MESH
             * particle's own value (field_B=0), NOT sprite 0's.     */
            int sel = a->wrSel[12];
            unsigned short tile[32][32];
            /* W87-A: the sel tile = the ENGINE content (the boot-loaded
             * BLD.TIM strip through the MESH clut word 0x0293 =
             * CLUT(304,10) — map5_s00.c:227; see fx_water_static_tile's
             * banner). The old sel-2 = the live-composite STAND-IN branch
             * (v41 A-5) is superseded: all three sel values read the BLD
             * window v 160+(sel<<5), exactly like the hardware.        */
            fx_water_static_tile(sel, 1, tile);
            int brt = (sh_light_query_pos(R->env, -376832, 2048, 33177) < 129)
                      ? 0 : 8;   /* Q12(-92.0)= -376832, Q12(0.5)=2048,
                                   Q12(8.1)=33177 (truncating TO_FIXED) */
            mat4 view = mat4_view_from_quat(cam->pos, cam->q);
            /* W81-a2 (MED): the console projects EVERY ripple corner through
             * gte_rtpt (map5_s00.c:181-185 gte_ldv3c/rtpt/stsxy3c + stsz3 —
             * the site gte_rtps_world's own banner cites) — under R->opts.ps1
             * the fixed-point ShGteView is built the same way
             * sh1x_school_water_draw builds its own (the same camera, the
             * same 112*proj[1][1] H), and the mesh/sprite corners below run
             * the console's own rtps (integer SXY2 + Q8 SZ3); the float
             * emulation (the w5/w8 F16 family form) stays the --modern
             * path. Keeps ONE frame from mixing GTE-quantized and float
             * projections under --ps1 (the ripple OT buckets and the
             * dsum-based culls now read the console's own integers). */
            ShGteView rgv, *rg = NULL;
            if (R->opts.ps1) {
                float aspect = (float)fb->w / (float)fb->h;
                mat4 proj = mat4_perspective(cam->fovDeg, aspect,
                                             0.05f, 100.0f);
                gte_build_view(&rgv, &view, &cam->pos, 112.0f * proj.m[5]);
                rg = &rgv;
            }
            /* W219 (B-1, binary-verified): the map5_s00 mesh lattice's
             * PHANTOM-VERTEX DEPTH CLOBBER. The engine fills the 5x5
             * lattice in rtpt batches of 3 under `for (i = 0; i < 25;
             * i += 3)` (map5_s00.c:172-186) — NINE batches storing 27
             * slots into the 25-entry arrays DVECTOR sp10[5][5] / s32
             * sp78[5][5]: the i=24 batch's stsxy3c/stsz3c triples reach
             * flats 24, 25, 26, and the third SXY store — SXY2 of the
             * phantom "row 5" vertex 26 (flat 26 = col 1, row 5) —
             * lands at sp+0x78 = sp78[0][0], lattice corner (0,0)'s
             * DEPTH slot. Binary-verified by W219-INV1: the function
             * recompiled with the decomp repo's own Psy-Q GCC 2.8.1 cc1
             * under the repo's exact build flags (the slti 25 bound, the
             * sp+16/sp+120 array bases, the swc2 $12/$13/$14 + $17/$18/
             * $19 triples at +0/+4/+8; decomp.dev 113/113 functions
             * matched at that commit); the frame layout leaves a 4-byte
             * pad at 0x74 and dead slots at 0xDC/0xE0, so the OTHER
             * three OOB stores are unobservable and are NOT emulated.
             * sp78[0][0] is then read by the quad loop's depth cull
             * (:204) and the OT bucket (:232) — on hardware quad
             * [0][0]'s "depth" is the packed SXY2 screen word
             * (sy26<<16)|(sx26&0xFFFF) of the phantom point: engine
             * world (x,y,z) = (-92.75, +0.5, +5.84765625) m — x =
             * ((1*3072-382976)>>4) = -23744 Q8, z = ((39321-5*3072)>>4)
             * = 1497 Q8 (the row-5 extension of the v45 D-1 z lattice,
             * 0.75 m past the near edge), y = Q8(0.5) = 128. Read as
             * the s32 depth, that word fails `<=0 || >>3>=2048` for
             * every sy26 != 0 and for sy26 == 0 with sx26 <= 0; only
             * sy26 == 0 with 1 <= sx26 <= 1023 survives (a 1-px
             * center-line crossing, right-of-center) and then draws at
             * the JUNK bucket. Net hardware law: the far-corner water
             * tile [0][0] is effectively never drawn. Emulated here
             * EXACTLY: project the phantom once per frame through the
             * SAME GTE path as the mesh corners (the glTF feed
             * (wx,-wy,-wz) = (-92.75, -0.5, -5.84765625); sz26's own
             * OOB store is dead — sp+0xE0 is rewritten by the quad loop
             * before its first read), pack the PushSXY pair into the
             * SXY2 register word, and let ONLY quad [mi==0][mj==0]'s
             * depth cull + OT-bucket corner-0 term read it (the XY cull
             * and the quad geometry keep the TRUE corner-0 SXY —
             * sp10[0][0] is never clobbered; the 12 sprites, the
             * waterfall and every other water surface are untouched;
             * the true depth is re-stored and re-clobbered every frame,
             * so the quirk re-arms per frame).
             * Naming note (W219-INV1): map5_s00 is the SEWERS' water
             * room per the decomp project's own naming (decomp.dev:
             * "5_00 — Sewers lower and upper levels"), NOT the school
             * courtyard — the "school" descriptors and the legacy
             * sh1x_school_water_draw name are mislabels kept for
             * continuity (NOT renamed in this wave).                      */
            int32_t junk26 = 0;   /* sp78[0][0] <- SXY2 of phantom 26  */
            {
                int32_t sx26, sy26, sz26;   /* sz26's store is dead    */
                if (rg) {
                    gte_rtps_world(&sx26, &sy26, &sz26, rg,
                                   -92.75f, -0.5f, -5.84765625f);
                } else {
                    /* the --modern float fallback's mirror of the
                     * phantom projection — the same view/floor/PushSXY-
                     * saturation form the corner loop below uses (the F16
                     * family form), with NO d<=0.05 skip: the console
                     * always projects vertex 26. Inside the UNR warp
                     * zone (sz3*2 <= H = 224, i.e. d <= 0.4375 m —
                     * sh1_gte.c:90-91) or behind the plane (PushSZ
                     * clamps MAC3 < 0 to 0) UNRDivide returns 0x1FFFF,
                     * so S = (0x1FFFF*IR)>>16 ~= 2*IR — mirrored on the
                     * IR ints rather than a divide-by-tiny-d float.    */
                    float p26x = view.m[0] * -92.75f + view.m[4] * -0.5f
                               + view.m[8] * -5.84765625f + view.m[12];
                    float p26y = view.m[1] * -92.75f + view.m[5] * -0.5f
                               + view.m[9] * -5.84765625f + view.m[13];
                    float p26z = view.m[2] * -92.75f + view.m[6] * -0.5f
                               + view.m[10] * -5.84765625f + view.m[14];
                    float d26 = -p26z;
                    int mqx, mqy;
                    if (d26 > 0.4375f) {
                        float iv = 224.0f / d26;
                        mqx = (int)floorf(p26x * iv);
                        mqy = (int)floorf(-p26y * iv);
                    } else {
                        int ir1 = (int)floorf(p26x * 256.0f);
                        int ir2 = (int)floorf(-p26y * 256.0f);
                        mqx = (int)(((int64_t)0x1FFFF * ir1) >> 16);
                        mqy = (int)(((int64_t)0x1FFFF * ir2) >> 16);
                    }
                    if (mqx < -1024) mqx = -1024;
                    else if (mqx > 1023) mqx = 1023;
                    if (mqy < -1024) mqy = -1024;
                    else if (mqy > 1023) mqy = 1023;
                    sx26 = mqx;
                    sy26 = mqy;
                }
                /* the SXY2 register word: x | y<<16, both 16-bit
                 * two's-complement fields — what swc2 $14 writes at
                 * sp+0x78 (gte_stsxy3c's third store)                  */
                junk26 = (int32_t)(((uint32_t)(uint16_t)sx26) |
                                   ((uint32_t)(uint16_t)sy26 << 16));
            }
            /* W219: the default-off test hook (the WATERDBG class) — the
             * gate (tools/tests/w219_water_corner0_quirk_gate.py) reads
             * the collect's OWN junk word per frame.                       */
            if (getenv("FOGPOC_W219DBG"))
                fprintf(stderr, "W219DBG junk=%d sx26=%d sy26=%d\n", junk26,
                        (int)(int16_t)(junk26 & 0xFFFF),
                        (int)(int16_t)(((uint32_t)junk26 >> 16) & 0xFFFF));
            /* V43 E-14-2: the mesh/sprite projections below are ENGINE px
             * (the GTE 320x224 screen) — scale to fb px with the SAME
             * factors the sibling FX use (the glint blit: fb->w/320,
             * fb->h/224). The ENGINE-PX cull bounds further down
             * (±200/±160, pxi3/pyi3) keep the UNSCALED values — the
             * engine tests screen-centered 320x224 px. At the default
             * res the factors are 1 — bit-identical.                  */
            const float fxpX = (float)fb->w / 320.0f;
            const float fxpY = (float)fb->h / 224.0f;
            for (int mi = 0; mi < 4; mi++) {
                for (int mj = 0; mj < 4; mj++) {
                    int sxq[4], syq[4], vis = 1;
                    float dsum = 0.0f;
                    float d0 = 0.0f;   /* v41 (A-4): corner [i][j]'s depth */
                    int m0xe = 0, m0ye = 0;  /* E-14-2: corner-0 engine px */
                    int sz3q[4] = {0, 0, 0, 0};  /* W219: the rg path's
                                 * per-corner Q8 SZ3 ints — the engine's
                                 * own s32 sp78 values the OT bucket
                                 * sums (map5_s00.c:232)             */
                    const int q0quirk = (mi == 0 && mj == 0); /* W219 */
                    /* grid corners (engine coords -> glTF)             */
                    float wx[4] = { -93.5f + mj * 0.75f, -93.5f + (mj + 1) * 0.75f,
                                    -93.5f + mj * 0.75f, -93.5f + (mj + 1) * 0.75f };
                    /* v45 (audit D-1): the engine z base — map5_s00.c:179
                     *   z_Q8 = Q12_TO_Q8(Q8(153.6f) - row*(Q12(1.5f)>>1))
                     *       = (39321 - row*3072) >> 4
                     * (Q8(153.6f) = (s32)(float32(153.6)*256) =
                     * (s32)39321.6015625 = 39321 — a raw value the engine
                     * then subtracts the Q12 row term from and re-shifts
                     * >>4; rows 0..4 -> 2457,2265,2073,1881,1689 Q8 =
                     * 9.59765625, 8.84765625, 8.09765625, 7.34765625,
                     * 6.59765625 m — the DOUBLE-TRUNCATED lattice, not the
                     * decimal 9.6 - row*0.75 (each row was +2.34 mm).
                     * Cross-check: the center corner Q8(6.6f) = 1689 = the
                     * row-4 value — the same lattice.                      */
                    int zq8r0 = (39321 - mi * 3072) >> 4;
                    int zq8r1 = (39321 - (mi + 1) * 3072) >> 4;
                    float wzE[4] = {
                        (float)zq8r0 * (1.0f / 256.0f),
                        (float)zq8r0 * (1.0f / 256.0f),
                        (float)zq8r1 * (1.0f / 256.0f),
                        (float)zq8r1 * (1.0f / 256.0f)
                    };
                    for (int k = 0; k < 4; k++) {
                        /* engine (x, y-down 0.5, z) -> glTF (x, -y, -z) */
                        float gx = wx[k], gy = -0.5f, gz = -wzE[k];
                        if (rg) {
                            /* W81-a2: the console's own rtps of the corner
                             * (map5_s00.c:181-185) — the PushSXY int pair
                             * (already the [-1024,1023] saturation) + the
                             * Q8 SZ3; NO cw/depth guard (the engine's own
                             * sp78<=0 / >>3>=OT per-quad cull below is the
                             * test — a behind corner is SZ3 0 -> dropped
                             * there, the w77 no-near-clip stretch). */
                            int32_t sx2, sy2, sz3;
                            gte_rtps_world(&sx2, &sy2, &sz3, rg, gx, gy, gz);
                            sz3q[k] = (int)sz3;  /* W219: the s32 Q8 SZ */
                            float dz = (float)sz3 * (1.0f / 256.0f);
                            if (k == 0) d0 = dz;  /* sp78[i][j], cull corner */
                            dsum += dz;
                            if (k == 0) { m0xe = sx2; m0ye = sy2; }
                            sxq[k] = (int)(sx2 * fxpX) + (int)(fb->w / 2);
                            syq[k] = (int)(sy2 * fxpY) + (int)(fb->h / 2);
                            continue;
                        }
                        float px = view.m[0] * gx + view.m[4] * gy + view.m[8] * gz + view.m[12];
                        float py = view.m[1] * gx + view.m[5] * gy + view.m[9] * gz + view.m[13];
                        float pz = view.m[2] * gx + view.m[6] * gy + view.m[10] * gz + view.m[14];
                        float d = -pz;
                        if (d <= 0.05f) { vis = 0; break; }
                        if (k == 0) d0 = d;   /* sp78[i][j], the cull corner */
                        dsum += d;
                        float iv = 224.0f / d;      /* v40: NTSC 224 (gte_rtpt) */
                        /* w8-audit (D4-1): the engine stores the lattice
                         * corner from gte_rtpt's SATURATED screen coord
                         * (map5_s00.c:182-185: gte_stsxy3c -> sp10[i][j];
                         * both the ±200/±160 cull and the quad read it) —
                         * floor + PushSXY saturation, the F16 family form */
                        int mqx = (int)floorf(px * iv);
                        if (mqx < -1024) mqx = -1024; else if (mqx > 1023) mqx = 1023;
                        /* V48 (W-audit B): engine y-DOWN screen — negate
                         * the glTF view py (the ripple mesh + sprites are
                         * the same FX family; the "no ripple room" note is
                         * STALE — waterRipple ships in DR0000/DR01FE/DR0100/
                         * DRFD00 and the draw runs from the gate region) */
                        int mqy = (int)floorf(-py * iv);
                        if (mqy < -1024) mqy = -1024; else if (mqy > 1023) mqy = 1023;
                        if (k == 0) { m0xe = mqx; m0ye = mqy; }
                        sxq[k] = (int)(mqx * fxpX) + (int)(fb->w / 2);
                        syq[k] = (int)(mqy * fxpY) + (int)(fb->h / 2);
                    }
                    if (!vis) continue;
                    /* v40 (audit B2) + v41 (A-4): the engine's PER-QUAD
                     * culls (map5_s00.c:203-211) the mesh loop was missing
                     * — `if (sp78[i][j] <= 0 || (sp78[i][j] >> 3) >=
                     * ORDERING_TABLE_SIZE) continue; if (ABS(sp10[i][j].vx)
                     * > 200 || ABS(sp10[i][j].vy) > 160) continue;` on the
                     * quad's FIRST projected corner (screen-centered px +
                     * Q8 z, ORDERING_TABLE_SIZE = 2048, data.h:56). v40
                     * tested the 4-corner AVERAGE z here — the engine tests
                     * sp78[i][j], the [i][j] corner's OWN Q8 z; the average
                     * is only the OT-bucket value (line 232: (sp78[i][j]+
                     * sp78[i+1][j]+sp78[i][j+1]+sp78[i+1][j+1])>>2 = the
                     * blit's dsum*0.25 depth below).                       */
                    {
                        /* E-14-2: the ±200/±160 bounds are ENGINE px —
                         * read corner 0's UNSCALED projection (m0xe/m0ye
                         * captured in the loop above), not the fb-px sxq  */
                        int m0x = m0xe;
                        int m0y = m0ye;
                        /* W219: quad [0][0]'s corner-0 DEPTH is the junk
                         * word (sp78[0][0] <- SXY2 of phantom vertex 26)
                         * — the depth cull reads it FIRST, exactly like
                         * map5_s00.c:204; the ±200/±160 XY cull below
                         * keeps the TRUE corner-0 SXY (sp10[0][0] is
                         * never clobbered). The exact int form on BOTH
                         * paths (the (float)junk/256 mirror round-trips
                         * to the same word for every value whose cull
                         * verdict it could flip — |junk| >= 2^24 culls
                         * by a landslide on either form).                 */
                        int mzQ8 = q0quirk ? junk26 : (int)(d0 * 256.0f);
                        if (mzQ8 <= 0 || (mzQ8 >> 3) >= 2048) continue;
                        if (m0x > 200 || m0x < -200 ||
                            m0y > 160 || m0y < -160) continue;
                    }
                    /* V44 (A-2) + W89 (item 3): the engine OT bucket
                     * ((avgQ8+128)>>3, map5_s00.c:234) — the +128 Q8 =
                     * 0.5 m = 16-bucket far-shift (meshes insert at
                     * their plain (SZ>>3) bucket, bodyprog_80056D8C.c:
                     * 855, so opaque geometry up to 0.53125 m FARTHER
                     * still covers the mesh quad — the v37 "nearer only"
                     * gate under-occluded). The mesh quad now rides the
                     * OT walk (kind 8) at that bucket — field_158 = the
                     * >>2 4-corner mean, map5_s00.c:232, VERBATIM — no
                     * per-pixel gate; the BLD tile is recomputed at
                     * paint time from (sel, mesh).
                     * mesh: tpage 43 = ADD; prim color (field_160, 0, 0)
                     * r-only — map5_s00.c:223-224 (v32.3 audit fix: g
                     * was brt). */
                    /* W219: the bucket's corner-0 term — the engine sums
                     * the s32 Q8 SZ slots (map5_s00.c:232: sp78[i][j] +
                     * sp78[i+1][j] + sp78[i][j+1] + sp78[i+1][j+1]) >> 2,
                     * then (+128)>>3 at the addPrim :234) with the JUNK
                     * word in corner (0,0)'s slot: the rg path uses the
                     * exact ints (junk26 + the true sz3 of corners (0,1),
                     * (1,0), (1,1)); the float fallback mirrors with
                     * d0 := (float)junk26/256. Only reachable in the rare
                     * survive case (sy26 == 0 && 1 <= sx26 <= 1023) — the
                     * cull above skips the quad otherwise.               */
                    int bucket26;
                    if (q0quirk) {
                        if (rg) {
                            bucket26 = (((junk26 + sz3q[1] + sz3q[2] +
                                          sz3q[3]) >> 2) + 128) >> 3;
                        } else {
                            float dj = (float)junk26 * (1.0f / 256.0f);
                            bucket26 = (((int)((dsum - d0 + dj) * 0.25f *
                                               256.0f)) + 128) >> 3;
                        }
                    } else {
                        bucket26 = (((int)(dsum * 0.25f * 256.0f) + 128) >> 3);
                    }
                    fx_emit_water(post, nPost, seq, maxPost, bucket26,
                                  sxq, syq,
                                  8 * mj, 8 * mi, 8 * mj + 7, 8 * mi + 7,
                                  sel, 1, brt, 0, 0, 1);
                }
            }
            /* the 12 ripple sprites (func_800CB25C:96-164): quad at
             * (x-s, y, z+s)/(x+s, y, z+s)/(x-s, y, z-s)/(x+s, y, z-s),
             * half-size s = Q12_MULT_PRECISE(t, Q12(1.5)) engine m;
             * UV the full 32x32 window; brightness = MIN(MAX((1-t)*32,
             * 0), 16); the sprite tpage 75 bits 5-6 = 10 = SUBTRACTIVE
             * (B5-F5 clamp 0 — v32.2 relabel of the stale 'ABR-1').
             * v37 (W1-11): the engine's screen culls — |x3|>200 |y3|>160
             * (field_144, the last-projected corner), z<=0 and the OT
             * bucket bound (map5_s00.c:135-143).                        */
            for (int q = 0; q < 12; q++) {
                int st = a->wrSel[q];
                /* W87-A: the ENGINE content (the BLD strip through the
                 * SPRITE clut word 19 = CLUT(304,0) — map5_s00.c:160; the
                 * old sel-2 live-composite stand-in superseded). W89: the
                 * tile is recomputed at paint time from (st, 0) by the
                 * kind-8 entry (fx_water_static_tile is pure).         */
                /* W121: the engine's half-size is the Q12 FLOOR —
                 * field_15C = Q12_MULT_PRECISE(t, Q12(1.5f)) =
                 * (s32)((s64)t * 6144) >> 12 (map5_s00.c:100 +
                 * fixed_point.h:95-96/:196-197), NOT the exact float
                 * t*1.5 — the corner offsets then take the floored
                 * value (t odd: 0.5 Q12 = 0.122 mm off before). */
                float sM = (float)(int)(((int64_t)a->wrT[q] * 6144) >> 12)
                    / 4096.0f;
                float ex = (float)a->wrX[q] / 4096.0f;
                float ez = (float)a->wrZ[q] / 4096.0f;
                if (sM <= 0.0f) continue;
                int sxq[4], syq[4], vis = 1;
                int pxi3 = 0, pyi3 = 0;
                float dsum = 0.0f;
                float wx[4] = { ex - sM, ex + sM, ex - sM, ex + sM };
                float wzE[4] = { ez + sM, ez + sM, ez - sM, ez - sM };
                for (int k = 0; k < 4; k++) {
                    float gx = wx[k], gy = -0.5f, gz = -wzE[k];
                    if (rg) {
                        /* W81-a2: the console's own rtps of the corner
                         * (map5_s00.c:127-131 gte_ldv0/rtps/stsxy -> the
                         * field_144 SXY the ±200/±160 cull reads) — the
                         * PushSXY int pair + the Q8 SZ3; no cw/depth guard
                         * (the sprite's own z cull below is the test). */
                        int32_t sx2, sy2, sz3;
                        gte_rtps_world(&sx2, &sy2, &sz3, rg, gx, gy, gz);
                        dsum += (float)sz3 * (1.0f / 256.0f);
                        sxq[k] = (int)(sx2 * fxpX) + (int)(fb->w / 2);
                        syq[k] = (int)(sy2 * fxpY) + (int)(fb->h / 2);
                        if (k == 3) {
                            pxi3 = sx2;   /* engine px — the ±200/±160 cull */
                            pyi3 = sy2;
                        }
                        continue;
                    }
                    float px = view.m[0] * gx + view.m[4] * gy + view.m[8] * gz + view.m[12];
                    float py = view.m[1] * gx + view.m[5] * gy + view.m[9] * gz + view.m[13];
                    float pz = view.m[2] * gx + view.m[6] * gy + view.m[10] * gz + view.m[14];
                    float d = -pz;
                    if (d <= 0.05f) { vis = 0; break; }
                    dsum += d;
                    float iv = 224.0f / d;          /* v40: NTSC 224 (gte_rtps) */
                    /* w8-audit (D4-1): the engine stores gte_rtps's
                     * SATURATED coord (map5_s00.c:127-131:
                     * gte_stsxy -> field_144; the ±200/±160 cull at
                     * :141-143 reads it) — floor + PushSXY saturation,
                     * the F16 family form                                   */
                    int spx = (int)floorf(px * iv);
                    if (spx < -1024) spx = -1024; else if (spx > 1023) spx = 1023;
                    /* V48 (W-audit B): engine y-DOWN screen — negate the
                     * glTF view py (same FX-family flip as the mesh site) */
                    int spy = (int)floorf(-py * iv);
                    if (spy < -1024) spy = -1024; else if (spy > 1023) spy = 1023;
                    sxq[k] = (int)(spx * fxpX) + (int)(fb->w / 2);
                    syq[k] = (int)(spy * fxpY) + (int)(fb->h / 2);
                    if (k == 3) {
                        pxi3 = spx;   /* engine px — the ±200/±160 cull */
                        pyi3 = spy;
                    }
                }
                if (!vis) continue;
                if (pxi3 > 200 || pxi3 < -200 || pyi3 > 160 || pyi3 < -160)
                    continue;      /* map5_s00.c:140-143                  */
                {   /* the OT bucket bound — v40 (audit B1): engine
                     * map5_s00.c:135 `field_148.vx <= 0 || (field_148.vx >> 3)
                     * >= ORDERING_TABLE_SIZE` with ORDERING_TABLE_SIZE=2048
                     * (data.h:56) and NO +128 bias — the old `+128>>3>=1024`
                     * culled at Q8 8064 (31.5 m) instead of 16384 (64 m). */
                    float avgZQ8 = dsum * 0.25f * 256.0f;
                    int az = (int)avgZQ8;
                    if (az <= 0 || (az >> 3) >= 2048) continue;
                }
                int b = ((4096 - a->wrT[q]) * 32) >> 12;
                if (b < 0) b = 0;
                if (b > 16) b = 16;
                /* W89 (item 3): the sprite rides the OT walk (kind 8)
                 * at the engine's bucket ((avgQ8+128)>>3) (map5_s00.c:167
                 * VERBATIM; field_148.vx = the >>2 4-corner mean, :134) —
                 * no per-pixel gate; sprite: tpage 75 = SUB. */
                fx_emit_water(post, nPost, seq, maxPost,
                              (((int)(dsum * 0.25f * 256.0f) + 128) >> 3),
                              sxq, syq, 0, 0, 31, 31,
                              st, 0, b, b, b, 2);
            }
            if (getenv("FOGPOC_WATERDBG")) {
                fprintf(stderr, "WATERDBG sel=%d t[]=", sel);
                for (int q = 0; q < 12; q++)
                    fprintf(stderr, "%s%d", q ? "," : "", a->wrT[q]);
                fprintf(stderr, " meshTile15(0,0)=0x%04X\n", tile[0][0]);
            }
        }
        else if (a->driver == 22) {  /* the school waterfall — water.c
                                      * 109-711 (v39: the VERBATIM surface
                                      * strips + droplets; see
                                      * sh1x_school_water_draw)          */
            sh1x_school_water_draw(fb, R, cam, a, post, nPost, seq, maxPost);
        }
    }
    (void)sx;
}

/* v41 (audit A-3): the water-ripple SPAWN — func_800CB0D8 VERBATIM,
 * which the engine calls from Map_WorldObjectsInit (map5_s00.c:1247-
 * 1250) at MAP LOAD: UNCONDITIONALLY, before ANY per-frame consumer of
 * the shared RNG stream. The v37 design (W1-4) nested these 49 draws
 * (the mesh selector + 12 sprites x {x, z, t, sel}) inside
 * sh1x_water_ripple_tick's GATED path, so a camera that never passed
 * the player/darkness gates never consumed them (every LATER stream
 * consumer — spinRng/rngWalk/lightFlicker/waterfall — sat 49 draws off
 * the engine sequence), and when the gates DID pass the spawn ran
 * AFTER that tick's other consumers (the fired-tick order is anims ->
 * scroll -> ripple), inverting the engine's load-then-per-frame order.
 * The gates gate ONLY the per-particle draw + t-walk in the engine
 * (func_800CB25C:76-99); the spawn itself is a map-load call. Runs at
 * the engine's own sites: scene load (the Map_WorldObjectsInit
 * stand-in in main), the per-shot engine-fresh reset (a fresh process
 * re-parses the map: the same 49 draws from the reset seed 1) and the
 * R restart (the engine re-enters WorldObjectsInit on every room
 * reload). W1-8: the Z spawn base = Q12(7.35) = 30105 (the truncating
 * TO_FIXED), not 30106. */
static void sh1x_water_ripple_spawn(Sh1x *sx) {
    if (!sx) return;
    for (int i = 0; i < sx->nAnims; i++) {
        Sh1xPropAnim *a = &sx->anims[i];
        if (a->driver != 21) continue;
        a->seeded = 1;
        /* v40 (A-F4, the maintainer's reimplementation — PR #4's hunk
         * was rejected as incomplete: it added this draw but never
         * updated the read site): func_800CB0D8 draws the MESH
         * particle's OWN selector FIRST (map5_s00.c:31-35: field_B=0
         * mesh, field_C.s_1.field_2 = Rng_GenerateInt(0,2)) BEFORE the
         * 12 sprite spawns (:36-51). The old spawn drew only 48 of the
         * 49 values and the mesh draw read wrSel[0] (sprite 0's
         * selector) — every downstream RNG consumer sat one draw off
         * the engine stream. Slot 12 holds the mesh's own selector
         * (wrSel[16]). */
        a->wrSel[12] = (int)(sh_rng_next() % 3);
        for (int q = 0; q < 12; q++) {
            a->wrX[q] = -379904 + (int)(sh_rng_next() % 6144);
            /* Rng(Q12(-92.75), Q12(-91.25)-1) = the 1.5m box         */
            a->wrZ[q] = 30105 + (int)(sh_rng_next() % 6144);
            /* Rng(Q12(7.35), Q12(8.85)-1); Q12(7.35) = 30105          */
            a->wrT[q] = (int)(sh_rng_next() % 4096);
            a->wrSel[q] = (int)(sh_rng_next() % 3);
        }
        return;   /* one waterRipple entry per room GLB (one spawn set)  */
    }
}

/* v37 (W1-4): the water-ripple per-GAME-FRAME t-walk tick — the t
 * random-walk (map5_s00.c:94-99: t += Rng_GenerateUInt(-32, 31), CLAMP
 * 0..4095 per GAME FRAME while the system draws — i.e. gated by the
 * player position AND the flashlight-darkness gate, exactly like the
 * draw: the walk lives inside the gated func_800CB25C, and only the
 * field_B != 0 SPRITES walk — they exist only after the load-time
 * spawn). Runs from the same tick sites as fx_water_scroll_sync (the
 * 30Hz discipline); the v32 render-pass walk froze between --shot
 * frames (the same defect class the v34 scroll-counter fix resolved).
 * v41 (audit A-3): the SPAWN itself moved to sh1x_water_ripple_spawn
 * (map load / per-shot fresh / R restart — the engine's
 * Map_WorldObjectsInit sites), so the shared stream order is
 * spawn-at-load THEN per-frame consumers, exactly like the engine. */
static void sh1x_water_ripple_tick(Sh1x *sx, const ShEnv *env,
                                    const CamPose *cam) {
    if (!sx || !env || !cam) return;
    for (int i = 0; i < sx->nAnims; i++) {
        Sh1xPropAnim *a = &sx->anims[i];
        if (a->driver != 21) continue;
        /* the player gate (camera proxy; engine coords) — map5_s00.c:80-88 */
        float camX = cam->pos.x;
        float camZeng = -cam->pos.z;
        if (camX > -80.0f) return;
        if (camZeng < 0.0f) return;
        /* the flashlight-darkness gate — map5_s00.c:90-93 (see the draw) */
        if ((env->cur.effectsInfo.flags[0] & SHENV_FLAG_FLASHLIGHT) &&
            (env->cur.effectsInfo.flags[0] & SHENV_FLAG_DARKENV))
            return;
        /* engine-true: no particles = no walk (func_800CB25C:95 tests
         * field_B != 0 — the sprites exist only past the load-time
         * spawn). Unseeded here = no driver-21 entry / a reset is
         * pending its re-spawn. */
        if (!a->seeded) return;
        /* the per-frame t walk (func_800CB25C:94-99)                    */
        for (int q = 0; q < 12; q++) {
            a->wrT[q] += (int)(sh_rng_next() & 63) - 32;
            if (a->wrT[q] > 4095) a->wrT[q] = 4095;
            if (a->wrT[q] < 0) a->wrT[q] = 0;
        }
        return;   /* one waterRipple entry per room GLB                    */
    }
}

/* v18 diagnostics — FOGPOC_LIGHTDUMP (globals declared above utils) */

/* ---- v36: THE TV PAINT QUADS (func_800D88C8 VERBATIM) ------------------
 * One quad per small screen; the big near screen subdivides 3x3 with the
 * PROJECTED-space midpoint interpolation (sp10/sp30, map4_s03.c:1289-
 * 1373); the color is the flat grayscale (var_s2 188 / the pad&0xB flicker
 * 164, map4_s03.c:540-550) modulated with the style's noise plane.     */
typedef struct {
    RVert v[4];              /* the quad corners (snapped, UV'd)            */
    const unsigned char *tex;  /* the style's 256x256 RGBA plane          */
    int bright;              /* var_s2 (188 or 164)                       */
} TvQuad;

static int g_tvpaint_pad;   /* D_800DB924.pad — the flicker counter (s16)  */

/* project one corner: world (glTF m) -> RVert (snapped when ps1).
 * W80-a3: with G the projection is the console's own RotTransPers
 * (gte_rtps_world — the integer SXY2 + Q8 SZ3; the engine projects every
 * TV corner this way, map4_s03.c func_800D88C8:1290-1292), so NO per-
 * corner cull runs here (the engine's own cull is the max-corner test
 * the collect applies); the float guards run only on --modern. */
static int sh_tvpaint_project(const ShGteView *G, const mat4 *viewProj,
                              const mat4 *view,
                              float wx, float wy, float wz,
                              Frame *fb, const Renderer *R, RVert *out) {
    if (G) {
        int32_t sx2, sy2, sz3;
        gte_rtps_world(&sx2, &sy2, &sz3, G, wx, wy, wz);
        out->sx = (GTE_SCREEN_CX + (float)sx2) * R->enginePixScale;
        out->sy = (GTE_SCREEN_CY + (float)sy2) * R->enginePixScaleY;
        /* W121: the engine's TV-paint corner lattice — func_800D88C8
         * stores RotTransPers(...)*4 (map4_s03.c:1292), i.e. (SZ3>>2)*4
         * = SZ3 & ~3 (the Q6->Q8 OTZ restore: gtemac.h:7-13 gte_stszotz
         * = the SZ3 COP2 reg >>2, inline_c.h:1082-1089) — the sub-quad
         * midpoints (:1348-1372) and the MAX>>3 bucket (:1380-1384) then
         * run on that truncated lattice; the raw-SZ3 form shifted the
         * midpoint buckets (the W55 &~3-commutes-with-max proof at
         * :1893-1920 covers only the corner-max sites, not the
         * midpoints: floor((a+b)/2) vs ((a&~3)+(b&~3))>>1 differ by
         * 0..3, a one-bucket (8 Q8) OT mis-sort on straddles). */
        out->z = (float)(sz3 & ~3) * (1.0f / 256.0f);
        out->vcol[0] = out->vcol[1] = out->vcol[2] = 0;   /* set by caller */
        out->ocol[0] = out->ocol[1] = out->ocol[2] = 0;
        return 1;
    }
    float cx = viewProj->m[0]*wx + viewProj->m[4]*wy + viewProj->m[8]*wz  + viewProj->m[12];
    float cy = viewProj->m[1]*wx + viewProj->m[5]*wy + viewProj->m[9]*wz  + viewProj->m[13];
    float cw = viewProj->m[3]*wx + viewProj->m[7]*wy + viewProj->m[11]*wz + viewProj->m[15];
    if (getenv("FOGPOC_TVPP"))
        fprintf(stderr, "TVPP w=(%.2f,%.2f,%.2f) cw=%.3f\n", wx, wy, wz, cw);
    if (cw <= 1e-6f) return 0;
    float vz = view->m[2]*wx + view->m[6]*wy + view->m[10]*wz + view->m[14];
    float depth = -vz;
    if (depth <= 0.05f) return 0;
    out->sx = ((cx / cw) + 1.0f) * 0.5f * (float)fb->w;
    out->sy = (1.0f - ((cy / cw) + 1.0f) * 0.5f) * (float)fb->h;
    if (R->opts.ps1)
        gte_snap_screen(&out->sx, &out->sy, R->enginePixScale, R->enginePixScaleY);
    out->z = depth;
    out->vcol[0] = out->vcol[1] = out->vcol[2] = 0;   /* set by caller */
    out->ocol[0] = out->ocol[1] = out->ocol[2] = 0;
    return 1;
}

/* func_800D88C8 (map4_s03.c:1252-1409) — collect the screen quads into
 * the OT. Collected FIRST, BEFORE the weather flakes and the mesh quads
 * (the engine's func_44@:155 -> weather-draw@:168 -> WorldGfx_Draw@:186
 * order, game_sys_states.c; the v43 E-16-2 note at the call site — the
 * old "AFTER the flakes" text here was the pre-v36 bug description).
 * nTvq/maxTvq: the side array; the return is always 0 — the pushed
 * PostEnt count rides *nPost (the sole caller ignores it). */
static int sh_tvpaint_collect(const ShGteView *G, const Sh1x *sx,
                              const mat4 *viewProj,
                              const mat4 *view, Frame *fb, const Renderer *R,
                              PostEnt *post, int *nPost, int *seq,
                              TvQuad *tvq, int *nTvq, int maxTvq,
                              int maxPost) {
    if (!sx->tvp.hasTv) return 0;
    if (getenv("FOGPOC_TVPDBG"))
        fprintf(stderr, "TVPDBG collect: hasTv=1 nAnims=%d\n", sx->nAnims);
    for (int ai = 0; ai < sx->nAnims; ai++) {
        const Sh1xPropAnim *a = &sx->anims[ai];
        if (a->driver != 2) continue;         /* the tvNoise family only */
        if (getenv("FOGPOC_TVPDBG"))
            fprintf(stderr, "TVPDBG anim '%s' gated=%d ch=%d slot0=%d\n",
                    a->object, a->gated, a->tvChannel, a->tvSlot[0]);
        if (a->gated) continue;
        /* D_800DB924.pad++ (the flicker) — master != 0 only. ENGINE
         * CADENCE (V45 D-4): the engine advances the pad once per 30 Hz
         * GAME frame with nonzero dt (map4_s03.c:540-550: if (field_0
         * != 0) { if (g_DeltaTime != Q12(0)) pad++; ... }); this collect
         * runs per RENDERED frame — exact only under the default 30 fps
         * presentation lock (maxFps=30, one present per tick — the
         * v22 CLI default); --fps 60 doubles the 164/188 flicker cadence
         * (the camtrack twin got the tick-grid fix in PR #132). */
        if (a->tvChannel != 0) {
            g_tvpaint_pad++;
            if ((int16_t)g_tvpaint_pad < 0) g_tvpaint_pad &= 0xFFFF;
        }
        int var_s2 = ((a->tvChannel != 0) &&
                      !((int16_t)g_tvpaint_pad & 0xB))
                     ? sx->tvp.dim : sx->tvp.bright;
        for (int si = 0; si < TV_SCREENS; si++) {
            int st = a->tvSlot[si];
            if (st < 0 || st >= TV_STYLES) continue;
            const TvStyle *sty = &sx->tvp.style[st];
            const unsigned char *tex = sh_tvpaint_plane((TvPaint *)&sx->tvp, st);
            if (!tex) continue;
            /* the UV window (func_800D88C8:1284-1287; setUV4 u8 wrap) */
            int u0 = a->tvU[si] + sty->u0 + a->tvR1[si];
            int u1 = a->tvU[si] + sty->u0 + a->tvR2[si] + sty->du - 1;
            int v0 = a->tvV[si] + sty->v0 + a->tvR3[si];
            int v1 = v0 + sty->dv - 1;
            /* v48 (A-2): NO early &0xFF wrap here. The engine keeps the RAW
             * sums in the u16 fields (map4_s03.c:1258-1259 sp30[][].field_8/
             * field_A; the corner stores at :1330-1344 are the UNWRAPPED
             * s32 sums temp_s6/spB0/temp_s4/var_t0), interpolates the
             * midpoints on those raw u16s ((a+b)>>1, :1349/:1355/...), and
             * only TRUNCATES to u8 at setUV4 (:1396-1400). Wrapping before
             * the >>1 midpoints (the old form) gives ((A&0xFF)+(B&0xFF))>>1
             * where the engine gives ((A+B)>>1)&0xFF — different whenever a
             * window crosses 255 (e.g. v corners 202/256: engine mid 229,
             * old form 101 — the big screen's mid row/col UVs, live in the
             * func_800D8620 case-4/case-5 sub-states whose v ramps cross
             * 0/256). The &0xFF now happens at each consumption point
             * below (the setUV4-equivalent sites). */
            /* the corners (func_800D761C's cross-wiring): c0 = A,
             * c1 = (B.x, A.y, B.z), c2 = (A.x, B.y, A.z), c3 = B.
             * World = anchor(engine Q12 m) + corner(Q8)/256, glTF map
             * (x, -y, -z). anchor = (160, 0, 40) func_800D7718:536.     */
            const int *A = sx->tvp.cA[si], *B = sx->tvp.cB[si];
            const float ax = 160.0f, aeng_y = 0.0f, az = 40.0f;
            float wx[4] = { ax + A[0] / 256.0f, ax + B[0] / 256.0f,
                            ax + A[0] / 256.0f, ax + B[0] / 256.0f };
            float wy[4] = { -(aeng_y + A[1] / 256.0f),
                             -(aeng_y + A[1] / 256.0f),
                             -(aeng_y + B[1] / 256.0f),
                             -(aeng_y + B[1] / 256.0f) };
            float wz[4] = { -(az + A[2] / 256.0f), -(az + B[2] / 256.0f),
                            -(az + A[2] / 256.0f), -(az + B[2] / 256.0f) };
            RVert rv[4];
            int ok = 1;
            for (int c = 0; c < 4; c++) {
                if (!sh_tvpaint_project(G, viewProj, view, wx[c], wy[c], wz[c],
                                        fb, R, &rv[c])) { ok = 0; break; }
                if (getenv("FOGPOC_TVPDBG") && si < 2 && c == 0)
                    fprintf(stderr, "TVPDBG si=%d c0 proj=(%.1f,%.1f,z=%.2f) "
                            "w=(%.2f,%.2f,%.2f)\n", si, rv[c].sx, rv[c].sy,
                            rv[c].z, wx[c], wy[c], wz[c]);
                rv[c].vcol[0] = rv[c].vcol[1] = rv[c].vcol[2] = var_s2;
                rv[c].ocol[0] = rv[c].ocol[1] = rv[c].ocol[2] = 0;
            }
            if (G) {
                /* W80-a3 — the engine's own TV cull (func_800D88C8:1294-
                 * 1302): the MAX corner's (SZ3&~3)>>3 bucket must land in
                 * (0, ORDERING_TABLE_SIZE-1); under G every corner's
                 * rv.z is the exact Q8 SZ3/256, so the max recovers the
                 * console's own integers. The float path keeps the
                 * per-corner guards (ok). */
                int maxSz = 0;
                for (int c = 0; c < 4; c++) {
                    int s = (int)floorf(rv[c].z * 256.0f);
                    if (s > maxSz) maxSz = s;
                }
                if (!((maxSz >> 3) > 0 && (maxSz >> 3) < 2047)) continue;
            } else if (!ok) continue;
            if (getenv("FOGPOC_TVPDBG") && si < 2)
                fprintf(stderr, "TVPDBG si=%d st=%d u0=%d u1=%d v0=%d v1=%d "
                        "A=(%d,%d,%d) B=(%d,%d,%d) proj=(%.1f,%.1f,z=%.2f)\n",
                        si, st, u0, u1, v0, v1, A[0], A[1], A[2],
                        B[0], B[1], B[2], rv[0].sx, rv[0].sy, rv[0].z);
            if (sx->tvp.big[si]) {
                /* the 3x3 subdivided near screen (sp10 -> sp30 midpoints,
                 * map4_s03.c:1329-1407): interpolate on the SNAPPED screen
                 * lattice + the depth + the UVs, all >>1 like the engine. */
                int ex[4], ey[4];
                for (int c = 0; c < 4; c++) {
                    ex[c] = (int)lrintf(rv[c].sx / R->enginePixScale);
                    ey[c] = (int)lrintf(rv[c].sy / R->enginePixScaleY);
                }
                int uu[4] = { u0, u1, u0, u1 }, vv[4] = { v0, v0, v1, v1 };
                float zz[4];
                for (int c = 0; c < 4; c++) zz[c] = rv[c].z;
                /* grid[j][k]: j = row (v), k = col (u); corners c0,c1,c2,c3
                 * map to (0,0),(0,2),(2,0),(2,2) per func_800D88C8:1329 */
                int gx[3][3], gy[3][3], gu[3][3], gv[3][3];
                float gz[3][3];
                int cx_[4] = { ex[0], ex[1], ex[2], ex[3] };
                int cy_[4] = { ey[0], ey[1], ey[2], ey[3] };
                int cu_[4] = { uu[0], uu[1], uu[2], uu[3] };
                int cv_[4] = { vv[0], vv[1], vv[2], vv[3] };
                float cz_[4] = { zz[0], zz[1], zz[2], zz[3] };
                /* corners at grid (0,0)=c0 (0,2)=c1 (2,0)=c2 (2,2)=c3 */
                gx[0][0] = cx_[0]; gy[0][0] = cy_[0]; gz[0][0] = cz_[0];
                gx[0][2] = cx_[1]; gy[0][2] = cy_[1]; gz[0][2] = cz_[1];
                gx[2][0] = cx_[2]; gy[2][0] = cy_[2]; gz[2][0] = cz_[2];
                gx[2][2] = cx_[3]; gy[2][2] = cy_[3]; gz[2][2] = cz_[3];
                gu[0][0] = cu_[0]; gv[0][0] = cv_[0];
                gu[0][2] = cu_[1]; gv[0][2] = cv_[1];
                gu[2][0] = cu_[2]; gv[2][0] = cv_[2];
                gu[2][2] = cu_[3]; gv[2][2] = cv_[3];
                /* the edge midpoints (func_800D88C8:1345-1373, >>1 each) */
                gx[0][1] = (gx[0][0] + gx[0][2]) >> 1;
                gy[0][1] = (gy[0][0] + gy[0][2]) >> 1;
                gz[0][1] = (gz[0][0] + gz[0][2]) * 0.5f;
                gu[0][1] = (gu[0][0] + gu[0][2]) >> 1;
                gv[0][1] = (gv[0][0] + gv[0][2]) >> 1;
                gx[1][0] = (gx[0][0] + gx[2][0]) >> 1;
                gy[1][0] = (gy[0][0] + gy[2][0]) >> 1;
                gz[1][0] = (gz[0][0] + gz[2][0]) * 0.5f;
                gu[1][0] = (gu[0][0] + gu[2][0]) >> 1;
                gv[1][0] = (gv[0][0] + gv[2][0]) >> 1;
                gx[1][2] = (gx[0][2] + gx[2][2]) >> 1;
                gy[1][2] = (gy[0][2] + gy[2][2]) >> 1;
                gz[1][2] = (gz[0][2] + gz[2][2]) * 0.5f;
                gu[1][2] = (gu[0][2] + gu[2][2]) >> 1;
                gv[1][2] = (gv[0][2] + gv[2][2]) >> 1;
                gx[2][1] = (gx[2][0] + gx[2][2]) >> 1;
                gy[2][1] = (gy[2][0] + gy[2][2]) >> 1;
                gz[2][1] = (gz[2][0] + gz[2][2]) * 0.5f;
                gu[2][1] = (gu[2][0] + gu[2][2]) >> 1;
                gv[2][1] = (gv[2][0] + gv[2][2]) >> 1;
                gx[1][1] = (gx[1][0] + gx[1][2]) >> 1;
                gy[1][1] = (gy[1][0] + gy[1][2]) >> 1;
                gz[1][1] = (gz[1][0] + gz[1][2]) * 0.5f;
                gu[1][1] = (gu[1][0] + gu[1][2]) >> 1;
                gv[1][1] = (gv[1][0] + gv[1][2]) >> 1;
                for (int jj = 0; jj < 2; jj++) {
                    for (int kk = 0; kk < 2; kk++) {
                        if (*nTvq >= maxTvq || *nPost >= maxPost) continue;
                        TvQuad *q = &tvq[(*nTvq)++];
                        for (int c2 = 0; c2 < 4; c2++) {
                            const int *gxq, *gyq, *guq, *gvq;
                            float *gzq;
                            switch (c2) {
                            case 0: gxq=&gx[jj][kk];   gyq=&gy[jj][kk];
                                     guq=&gu[jj][kk];   gvq=&gv[jj][kk];
                                     gzq=&gz[jj][kk];   break;
                            case 1: gxq=&gx[jj][kk+1]; gyq=&gy[jj][kk+1];
                                     guq=&gu[jj][kk+1]; gvq=&gv[jj][kk+1];
                                     gzq=&gz[jj][kk+1]; break;
                            case 2: gxq=&gx[jj+1][kk]; gyq=&gy[jj+1][kk];
                                     guq=&gu[jj+1][kk]; gvq=&gv[jj+1][kk];
                                     gzq=&gz[jj+1][kk]; break;
                            default: gxq=&gx[jj+1][kk+1]; gyq=&gy[jj+1][kk+1];
                                     guq=&gu[jj+1][kk+1]; gvq=&gv[jj+1][kk+1];
                                     gzq=&gz[jj+1][kk+1]; break;
                            }
                            RVert *o = &q->v[c2];
                            o->sx = (float)(*gxq) * R->enginePixScale;
                            o->sy = (float)(*gyq) * R->enginePixScaleY;
                            o->z  = *gzq;
                            o->u  = (float)(*guq & 0xFF) / 256.0f;
                            o->v  = (float)(*gvq & 0xFF) / 256.0f;
                            o->vcol[0] = o->vcol[1] = o->vcol[2] = var_s2;
                            o->ocol[0] = o->ocol[1] = o->ocol[2] = 0;
                        }
                        q->tex = tex;
                        q->bright = var_s2;
                        /* the sub-quad OTZ: MAX corner SZ (Q8) >> 3 —
                         * the SAME bucket space as the mesh walk
                         * ((OTZ>>1)>>2 = Q8>>3, bodyprog_80056D8C.c:855).
                         * V53 (the TV-rotation regression fix): the v48
                         * A-1 form ((Q8*4)>>3 = Q8>>1) claimed the engine
                         * sorts the paint "4x NEARER" — but the OT walk
                         * is FAR bucket -> NEAR bucket (the established
                         * family head above), so 4x the bucket = 4x
                         * FARTHER: the paint buried under every
                         * nearer-bucketed quad sharing its pixels —
                         * including geometry physically BEHIND it (the
                         * 201_3_BA wall at ~14.7 m drew over the 9.2 m
                         * paint; the user's report: the screens "rotated
                         * on the floor" — the paint visible only through
                         * STP holes, lying in the geometry). Reverted to
                         * the v40 form, byte-identical to the camtrack
                         * twin (its `Math.floor(zm*256)>>3`). The
                         * literal decomp *4 (map4_s03.c:1292) was an
                         * OPEN engine question (V53): under the far-first
                         * walk it seemed NOT depth-comparable with mesh
                         * buckets — RESOLVED by W55 below: RotTransPers
                         * returns SZ3>>2, so the *4 RESTORES the Q8 scale
                         * and the bucket IS the mesh space — and the
                         * restored form is PROVEN IDENTICAL to the V53
                         * revert (see the W55 block below).
                         * V44 (D-3): truncates, no +0.5. */
                        /* W55 (F16 RESOLVED — code form PROVEN IDENTICAL,
                         * no change): RotTransPers returns SZ3 >> 2 — the
                         * PSY-Q runtime headers ship in the decomp repo
                         * itself: include/psyq/gtemac.h:7-13 (the C
                         * function's return = gte_RotTransPers's 5th macro
                         * output = gte_stszotz's store) + include/psyq/
                         * inline_c.h:1082-1087 (gte_stszotz = "mfc2 $12,
                         * $19; nop; sra $12, $12, 2; sw $12, 0(%0)" —
                         * COP2 reg 19 = SZ3, arithmetic >> 2). Therefore
                         * the literal *4 (map4_s03.c:1292) is (SZ3>>2)*4 =
                         * SZ3 & ~3 — the Q6-return -> Q8-SCALE RESTORE
                         * (the same idiom at lens_flare.c:640
                         * ((Ret*4) >= 128 == SZ >= 128 == 0.5 m) and
                         * billboard.c:264 (temp_v0_2 << 2 == the Q8 depth)),
                         * NOT a 4x-farther sort: the paint bucket IS
                         * depth-comparable with the mesh Q8>>3 walk by
                         * design. The bucket: (max(SZ_i & ~3)) >> 3 —
                         * the &~3 commutes with max (monotone) — and this
                         * is IDENTICAL to plain maxSZ >> 3 for EVERY
                         * non-negative SZ: a bucket spans 8 counts, the
                         * truncation drops at most (z mod 4) <= 3 < the
                         * distance to the bucket floor (z - z mod 8), so
                         * (z & ~3) >> 3 == z >> 3 always (proved by
                         * residues; renders byte-identical). The V53
                         * revert is therefore the EXACT engine form; the
                         * v48 "4x NEARER" and v53 "not depth-comparable"
                         * readings both assumed the return was raw Q8.
                         * V44 (D-3): truncates, no +0.5. */
                        float zm = fmaxf(fmaxf(q->v[0].z, q->v[1].z),
                                         fmaxf(q->v[2].z, q->v[3].z));
                        /* w64-s2: the defined saturated conversion — a hostile
                         * tvPaint corner table (cA/cB Q8) puts the screen
                         * ~8.4e6 m out and zm*256 past INT_MAX (UBSAN,
                         * reproduced on the hostile-tvPaint GLB); saturated
                         * INT_MAX>>3 = 268435455 fails `bucket < 2047`
                         * exactly like the practical x86 INT_MIN drop.    */
                        int bucket = sh_f2i_sat(floorf(zm * 256.0f)) >> 3;
                        if (!(bucket > 0 && bucket < 2047)) continue;
                        PostEnt pe;
                        memset(&pe, 0, sizeof(pe));
                        pe.bucket = bucket; pe.seq = (*seq)++;
                        pe.kind = 5; pe.item = -1; pe.tri0 = (*nTvq) - 1;
                        pe.ntri = 0;
                        post[(*nPost)++] = pe;
                    }
                }
            } else {
                /* the small screen: ONE POLY_FT4 (func_800D88C8:1294-1325) */
                if (*nTvq >= maxTvq || *nPost >= maxPost) continue;
                TvQuad *q = &tvq[(*nTvq)++];
                for (int c = 0; c < 4; c++) {
                    q->v[c] = rv[c];
                    /* setUV4's u8 truncation (func_800D88C8:1316-1320) */
                    q->v[c].u = (float)((c == 1 || c == 3 ? u1 : u0) & 0xFF) / 256.0f;
                    q->v[c].v = (float)((c >= 2 ? v1 : v0) & 0xFF) / 256.0f;
                }
                q->tex = tex;
                q->bright = var_s2;
                float zm = fmaxf(fmaxf(rv[0].z, rv[1].z),
                                 fmaxf(rv[2].z, rv[3].z));
                /* V44 (D-3): SZ truncates. V53: the Q8>>3 mesh-space
                 * bucket (the v48 *4 form reverted — see the big-screen
                 * comment above). W55 (F16 resolved): the literal engine
                 * form ((RotTransPers()*4)>>3 = (SZ3 & ~3) >> 3 — the
                 * return is SZ3>>2, gte_stszotz, inline_c.h:1082-1087)
                 * is PROVEN IDENTICAL to plain SZ>>3 for every
                 * non-negative SZ (the &~3 truncation can never cross
                 * the 8-wide bucket floor) — the W55 block at the
                 * big-screen site above. */
                /* w64-s2: the defined saturated conversion (the same
                 * hostile-tvPaint class as the big-screen site above). */
                int bucket = sh_f2i_sat(floorf(zm * 256.0f)) >> 3;
                if (!(bucket > 0 && bucket < 2047)) {
                    (*nTvq)--;               /* the engine drops this quad */
                    continue;
                }
                PostEnt pe;
                memset(&pe, 0, sizeof(pe));
                pe.bucket = bucket; pe.seq = (*seq)++;
                pe.kind = 5; pe.item = -1; pe.tri0 = (*nTvq) - 1;
                pe.ntri = 0;
                post[(*nPost)++] = pe;
            }
        }
        break;      /* ONE tvNoise anim per overlay carries the tvPaint */
    }
    return 0;
}

/* draw one collected TV paint quad (the OT walk's kind 5) */
static void sh_tvpaint_draw_quad(Frame *fb, const Renderer *R,
                                 const TvQuad *q) {
    if (!q->tex) return;
    /* v43: the GPU quad split VERBATIM — swanstation gpu_sw.cpp:696/715
     * draws a POLY_FT4 as (v0,v1,v2)+(v2,v1,v3): BOTH triangles share the
     * v1->v2 diagonal (TR->BL for the FT4 corner order c0..c3 = TL,TR,BL,
     * BR). The v42 form (v0,v1,v2)+(v0,v2,v3) used TWO different
     * diagonals (TR-BL then TL-BR): their union misses the quad's RIGHT
     * WEDGE — every TV screen lost its right quarter ("the PoC has
     * 'triangles' on the right hand side of the TV — only a partial view
     * of the TV is shown", the owner's report). The same bug class the
     * 461d0bd flare fix (fsq streaks) corrected for fx_blit_sprite_quad. */
    /* W128-D (D3-F2): the paint sub-quad's own flat OTZ slab — the SAME
     * MAX-corner rule its collect-side bucket took (the V53 form:
     * max(SZ_i & ~3) >> 3); the 2x2 subdivision's corner z's differ, so
     * the legacy per-pixel reference carried a gradient where the engine
     * orders the quad by ONE OTZ. */
    float zm = fmaxf(fmaxf(q->v[0].z, q->v[1].z),
                     fmaxf(q->v[2].z, q->v[3].z));
    float tvSlab = (float)sh_f2i_sat(floorf(zm * 256.0f)) * (1.0f / 256.0f);
    raster_tri(fb, &q->v[0], &q->v[1], &q->v[2], q->tex, 256, 256, NULL,
               RP_OPAQUE, &R->opts, R->opts.ps1, R->dither,
               R->enginePixScale, R->enginePixScaleY, tvSlab, DIAG_OFF);
    raster_tri(fb, &q->v[2], &q->v[1], &q->v[3], q->tex, 256, 256, NULL,
               RP_OPAQUE, &R->opts, R->opts.ps1, R->dither,
               R->enginePixScale, R->enginePixScaleY, tvSlab, DIAG_OFF);
}

/* ---- V44 (D-2 companion): the particle Q8 input lattice ----------------
 * The engine never projects a raw Q12 weather-particle position: every
 * gte_ldv0/rtps input is particlePosQ8 = Q12_TO_Q8(pos) (particle.c:2562-
 * 2571 snow, :2773-2782 rain streak tail/head, :2907-2921 splash corners;
 * fixed_point.h:399-400 = pos>>4, arithmetic shift), and gte_ldv3/rtpt of
 * the splash corners likewise feeds Q12_TO_Q8(position0 -/+ c). This snap
 * (Q12 -> Q8 -> back to Q12) puts the port's float world position on that
 * exact lattice before projection — it moves BOTH the screen xy (stsxy of
 * the same rtps) and the depth chain. RESIDUAL, documented: the RTPS-
 * internal ((T<<12) + Sum R*V) >> 12 truncation (swanstation gte.cpp:659)
 * is NOT modeled — it is sub-count here (< 1 Q8 unit of depth); and the
 * port's float view matrix carries ~±0.6 Q8 counts of noise at 20 m vs
 * the engine's s16-quantized matrix (see the D-3 family note at
 * sh_billboard_colors). Bit-exactness would need the integer MAC chain. */
static inline float sh_particle_pos_q8_snap(float pos_q12) {
    return floorf(pos_q12 / 16.0f) * 16.0f;  /* Q12_TO_Q8, then back to Q12 */
}

/* ---- v6 (W63): the MIPS float->int32 conversion for the depth chain ----
 * (int) of an out-of-range/NaN float is UB (C11 6.3.1.4), and the bucket
 * chain below hits it on a NORMAL render: the transform loop marks
 * behind-camera vertices (cw <= 1e-6f) with the SENTINEL z = -1e9f, MASK
 * (ams==1) quads are never nclip-culled (the sx < -1e8f check rides
 * `ams != 1`) and MESH quads only sx-check 3 of the 4 corners, so an
 * 3-front+1-behind MESH quad (SU0203 t=2.0/5.5, THRF9FD t 0.5-18.5,
 * DRU0100, fan SU0203, user3map APU00FF, SU00FF — the shipped corpus;
 * UBSAN float-cast-overflow at the per-vertex MESH site) or an
 * all-behind MASK billboard quad (the same -1e9 sentinel class; no
 * nclip cull at `ams != 1') reaches the Q8 conversion with
 * floorf(z*256) = -2.56e11. (w3 verify note: the first pass's MASK-site
 * THR t=10.5 trip was NOT reproducible on fresh builds — all
 * shipped-corpus trips are the per-vertex site; both sites get the
 * defined conversion regardless.) PS1 truth: every equivalent
 * console conversion is DEFINED-saturating — the GTE PushSZ clamps the
 * raw depth into the u16 SZ3 register [0,0xFFFF] (swanstation gte.cpp:
 * 382-399; RTPS :659 PushSZ(z>>12)), so RotTransPers's OTZ = SZ3>>2 is
 * in [0,0x3FFF]: a negative depth saturates to OTZ 0 (fails Gfx_Billboard
 * Draw's `temp_v0_2 > 32', billboard.c:263-266) and an enormous positive
 * one to 0x3FFF (fails `(OTZ<<2) < sp494' — farCullQ8 <= 0x79C<<3 = 0x3CE0
 * always); the R3000A FPU cvt.w.s saturates to INT_MIN/INT_MAX likewise.
 * This helper emulates cvt.w.s — which is EXACTLY what the current x86-64
 * build already produces for every REACHABLE value: gcc emits cvttss2si,
 * whose out-of-range "integer indefinite" result is 0x80000000, identical
 * for the negative overflow that actually occurs (the -1e9 sentinel); for
 * a positive overflow (only possible on a hostile far-away GLB vertex —
 * room bounds are ~130 m diag and the camera is domain-capped |v| <= 1e5,
 * W62-B F3) the render is byte-identical on every VALIDATED/shipped
 * input (buckets are only ever ASSIGNED from in-range depths, cq8/mz
 * <= farCullQ8 <= 0x3CE0). EXCEPTION (w3, verified on a hostile
 * far-vertex GLB): on the MESH MAX-vertex cull the pre-fix x86 INT_MIN
 * was ABSORBED by the max() (quad kept on its other corners — UB luck)
 * while the saturated INT_MAX fails `mz <= farCullQ8' (quad dropped) —
 * a hostile-class divergence TOWARD the PS1 truth, not a regression
 * (pre 3ce1d8f9 vs post bb5de3ec).
 * w64-s2 (backlog triage): the class was COMPLETED — the same far-vertex
 * hostile family also overflowed the remaining raw float->int casts of
 * the documented GTE-SZ family (the V44 family head at sh_billboard_
 * colors): the cluster anchor t2q8 + anchorQ8[] and the per-quad MASK
 * veil zq8 (sh_billboard_colors / transform_item2), the per-vertex mesh
 * fog zq8 and the func_80057658 vertex-light dx/dy/dz inner casts
 * (transform_item2), and the STP-tri far-cull guard (render_frame — a
 * MASK quad passing the CENTER-depth entry cull with cancelling
 * far-front/-sentinel corner depths). All now go through sh_f2i_sat —
 * the same saturate-INT_MAX-drops verdicts the PS1 PushSZ chain would
 * produce. (The snow ground-grid gnx/gnz casts and the chunkX*10240
 * multiply are the same hostile class but took their own minimal
 * domain/wrap guards — see those sites.)
 * w77: the behind-camera SENTINEL (z = -1e9) is GONE — transform_item2 now
 * gives a behind vertex the PS1's saturated SZ3 = 0 and PushSXY screen
 * edge (the no-near-clip stretch), so the negative-overflow half of this
 * family no longer occurs on the shipped corpus. sh_f2i_sat stays: it is
 * the cvt.w.s model for the remaining HOSTILE far-vertex class (positive
 * overflow) and the NaN case, and every depth conversion keeps it so the
 * verdicts remain defined on any input. */
/* W234 (the chara mean-cull fix): is this Scene item a CHARA skin item —
 * does [it->vbase, +vcount) overlap any live anm instance's render slice
 * [sceneVertBase, +c->vertCount)? The same overlap test the QD diag
 * (:5340-5344), sh1_cutscene_npc_cleared (:2828-2834) and
 * sh1_anm_item_transparent (sh1_anm.c:5478-5488) use. The unity build
 * gives this TU sh1_anm.c's statics (g_anmInsts/g_anmInstCount). */
static int sh1_anm_item_is_chara(int vbase, int vcount) {
    if (vcount <= 0) return 0;
    for (int ci = 0; ci < g_anmInstCount; ci++) {
        if (!g_anmInsts[ci].c) continue;
        int lo = g_anmInsts[ci].sceneVertBase;
        int hi = lo + g_anmInsts[ci].c->vertCount;
        if (vbase < hi && vbase + vcount > lo) return 1;
    }
    return 0;
}

static int sh_f2i_sat(float v) {
    if (v != v) return INT_MAX;              /* NaN -> 0x7FFFFFFF (MIPS FPU) */
    if (v >= 2147483648.0f) return INT_MAX;  /* cvt.w.s saturates, no UB */
    if (v < -2147483648.0f) return INT_MIN;
    return (int)v;                           /* in range: truncate toward 0 */
}

/* W80 (MapDataRun): the SH1X.mapData debug overlay (src/sh1_mapdata.c,
 * the component below sh1_hud.c in the unity TU — the same fwd-decl
 * pattern as fx_water_tile_update in sh1_scene.c). Draws the collision
 * trigger rects / speed zones / map points / spawn instances on top of
 * the rendered frame (a debug layer, not engine draw order). */
static void sh1_mapdata_debug_draw(Frame *fb, const Renderer *R,
                                   const CamPose *cam, const mat4 *vp);

/* ---- W87-k: the ACID + SMOKE render collects' shared projection --------
 * (the fire/glass pattern, factorized): one decomp-frame Q12 world
 * position -> the Q8 lattice snap (the engine's Q12_TO_Q8 SVECTOR feed,
 * acid.c:93-95 / smoke.c:146-148; the documented PoC deviation projects
 * from the REAL camera, not the player-anchored worldToScreenMat of
 * func_8005E89C:402-409) -> the glTF point (x, -y, -z) -> gte_rtps_world
 * (the console's own rtps: the center-relative SXY2 + the Q8 SZ3) or the
 * --modern float fallback with the ps1 snap. Returns 0 only on the float
 * path's behind/at-camera guards (the GTE path returns SZ3 = 0 there and
 * the caller's SZ <= 0 cull drops it, exactly like the engine).          */
static int sh_acidsmoke_project(const Renderer *R, const mat4 *viewProj,
                                const mat4 *view, const ShGteView *gteViewP,
                                Frame *fb, int32_t qx, int32_t qy, int32_t qz,
                                int32_t *rxOut, int32_t *ryOut, int32_t *szOut) {
    float gx = (float)(qx >> 4) * (1.0f / 256.0f);   /* exact Q8 multiples  */
    float gy = -(float)(qy >> 4) * (1.0f / 256.0f);
    float gz = -(float)(qz >> 4) * (1.0f / 256.0f);
    if (gteViewP) {
        int32_t sx2, sy2, sz3;
        gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, gx, gy, gz);
        *rxOut = sx2; *ryOut = sy2; *szOut = sz3;
        return 1;
    }
    float cx = viewProj->m[0]*gx + viewProj->m[4]*gy + viewProj->m[8]*gz  + viewProj->m[12];
    float cy = viewProj->m[1]*gx + viewProj->m[5]*gy + viewProj->m[9]*gz  + viewProj->m[13];
    float cw = viewProj->m[3]*gx + viewProj->m[7]*gy + viewProj->m[11]*gz + viewProj->m[15];
    if (cw <= 1e-6f) return 0;
    float vz = view->m[2]*gx + view->m[6]*gy + view->m[10]*gz + view->m[14];
    if (-vz <= 0.05f) return 0;
    float sx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
    float sy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
    float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
    float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
    if (R->opts.ps1)
        gte_snap_screen(&sx, &sy, R->enginePixScale, R->enginePixScaleY);
    /* the GTE integer sXY (absolute engine px) -> center-relative; the
     * PushSXY saturation window in ABSOLUTE px (the same clamp
     * gte_snap_screen applies — the GTE store is s16 center-relative
     * [-1024,1023], gte.cpp:353-380) keeps the subtraction defined on
     * the un-snapped --modern path (the |rx|>200 cull then drops the
     * saturated far-offscreen particles, as the engine's own cull does) */
    int32_t ex = sh_f2i_sat(floorf(sx / scaleX));
    int32_t ey = sh_f2i_sat(floorf(sy / scaleY));
    if (ex < -864) ex = -864; else if (ex > 1183) ex = 1183;
    if (ey < -912) ey = -912; else if (ey > 1135) ey = 1135;
    *rxOut = ex - 160;
    *ryOut = ey - 112;
    *szOut = sh_f2i_sat(floorf(-vz * 256.0f));       /* gte_stsz: Q8 depth */
    return 1;
}

/* W87-k: one ACID/SMOKE quad onto the fire-blit post list (kind 7, the
 * fire/glass emission shape — sh1_render.c fire_blit_quad, sheet 2 = the
 * BLOOD sheet (the acid, two CLUT rows 0x000E/0x004E), sheet 3 = the BLD
 * region (the smoke, CLUT 0x0113)). The corners arrive as ENGINE px (the
 * engine's setXY0Fast stores, 160+rx / 112+ry forms); the helper rescales
 * to PoC px like the fire/glass blocks. *seq advances per ENGINE addPrim
 * (the LIFO tie order: pass 2 of a stacked pair is added second and draws
 * BELOW pass 1 — postent_cmp's seq DESC).                              */
static int sh_acidsmoke_emit(PostEnt *post, int nPost, int nPostCap, int *seq,
                             int bucket, int sheet, int clutRow, int ablend,
                             int prim, int szQ8,
                             const int xe[4], const int ye[4],
                             const int uc[4], const int vc[4],
                             float scaleX, float scaleY) {
    if (nPost >= nPostCap) return nPost;
    PostEnt pe;
    memset(&pe, 0, sizeof(pe));
    pe.bucket = bucket; pe.seq = (*seq)++; pe.kind = 7; pe.item = -1;
    pe.tri0 = -1; pe.ntri = 0;
    FireDraw *fd = &pe.fdraw;
    fd->sheet = sheet;
    fd->clutRow = clutRow;
    fd->ablend = ablend;
    fd->primR = fd->primG = fd->primB = prim;
    fd->depth = (float)szQ8 * (1.0f / 256.0f);
    fd->x0 = (int)floorf((float)xe[0] * scaleX); fd->y0 = (int)floorf((float)ye[0] * scaleY);
    fd->x1 = (int)floorf((float)xe[1] * scaleX); fd->y1 = (int)floorf((float)ye[1] * scaleY);
    fd->x2 = (int)floorf((float)xe[2] * scaleX); fd->y2 = (int)floorf((float)ye[2] * scaleY);
    fd->x3 = (int)floorf((float)xe[3] * scaleX); fd->y3 = (int)floorf((float)ye[3] * scaleY);
    fd->u0 = uc[0]; fd->v0 = vc[0];
    fd->u1 = uc[1]; fd->v1 = vc[1];
    fd->u2 = uc[2]; fd->v2 = vc[2];
    fd->u3 = uc[3]; fd->v3 = vc[3];
    post[nPost++] = pe;
    return nPost;
}

/* ---- W102 A1-F2: THE DROOL FAMILY COLLECT — the render half of drool.c's
 * three fused advance+draw drawers (the tick half is src/sh1_drool.c, the
 * W84 module; this emit is THE REMAINS #2 wiring):
 *   the DROPLET (sharedFunc_800CBF74_1_s05, drool.c:85-129): the player-
 *   distance Manhattan cull (`ABS(PLAYER_CHARA().position.vx - ...vx_0) +
 *   ABS(...vz - ...vz_4) > Q12(20.0f)` :85-89), the center projection, the
 *   culls `(ptr->field_140 - 16) <= 0 || ((ptr->field_140 - 16) >> 3) >=
 *   ORDERING_TABLE_SIZE || ABS(ptr->field_144.vx) > 200 || ABS(ptr->
 *   field_144.vy) > 160` (:101-102), the half-sizes `field_148 =
 *   field_2C * 4 / SZ` + `field_14C = ((((cameraRotation.vx +
 *   Q12_ANGLE(90.0f)) >> 9) + 7) * field_2C) / SZ` (:109-110 — the pitch
 *   is vwGetViewAngle's vx, Vw_SetLookAtMatrix's `rot.vx = ratan2(-deltaY,
 *   Math_Vector2MagCalc(deltaX, deltaZ))` vw_main.c:53-55), the 32x32
 *   droplet cell (0,0) of the BLD page, the brightness `MIN(func_80055D78
 *   (...) * 0x31 >> 5, 0xC4)` (:122-123), the OT bucket `(SZ - 8) >> 3`
 *   (:126);
 *   the SPLAT (sharedFunc_800CC618_1_s05, :179-358): the same Manhattan
 *   cull, the growing half-size `CLAMP_HIGH(radius, (age * radius) / 2456
 *   + 8)` on the POST-advance age (:186), the 4-corner world-offset
 *   projection (±168 in camera-relative Q8, corners (x-,z+) (x+,z+)
 *   (x-,z-) (x+,z-), :188-209), the merged SZ = the 4-corner mean
 *   (:220), the culls on corner D's sxy (:222-223), the 2x8 drying-frame
 *   grid + the orientation flips (the VERBATIM boolean blocks :233-346),
 *   the brightness `CLAMP_HIGH(field_160, field_160 * light >> 7)`
 *   (:230-231 — field_160 = the tick's PRE-advance record), the bucket
 *   `(SZ - 16) >> 3` (:354);
 *   the STRAND (sharedFunc_800CCF30_1_s05, :434-519): the TWO endpoint
 *   projections (the raw Q8 records, `<< 4` to the Q12 world scale),
 *   the LOOSER culls `ABS(field_13C.vx) > 320 || ABS(...) > 240` on
 *   endpoint A only (:444-447 — NO Manhattan gate), the merged SZ =
 *   `(3 * near + far) >> 2` (:459-470), the screen-space ratan2 strand
 *   angle (:477), the half-width `CLAMP_LOW(Q12_MULT_PRECISE(Q12(1.0f)
 *   - |AB|, 24) * field_2C / SZ, 1)` (:479-483 — |AB| in the records'
 *   own Q8 scale: Math_Vector2MagCalcSafeQ6 is scale-preserving, the
 *   >>6/<<6 round trip), the 128x12 EF strip at row field_B, the
 *   brightness `MIN(alpha, alpha * light >> 6)` at the Q19.12 midpoint
 *   (:498-512), the bucket `SZ >> 3` (:515).
 * All three prims: clut 0x0053 / tpage 0x006B (droplet+splat, the BLD
 * page 11 ABR-3) and clut 0x010E / tpage 0x006D (strand, the EF page 13
 * ABR-3) — B + F/4, the flat FT4 (setRGBC0 c,c,c + RECT_BLEND). The
 * engine projects from the PLAYER's integer position (func_8005E89C
 * posX/Y/Z, env_effects.c:399-406); the PoC projects from the real camera
 * (the fire family's documented deviation) — the Manhattan cull keeps
 * the player proxy (the camera) in the same Q12 form. Emitted through
 * sh_acidsmoke_emit as fire-blit sheets 4 (BLD) / 5 (EF).            */
static int32_t r2_ratan2(int32_t y, int32_t x);   /* the TU's libkmath
                                                   * ratan2 (defined in
                                                   * sh1_playback_selfview.c;
                                                   * the acid/glass fwd
                                                   * decl discipline) */

/* SquareRoot0 (libgte): floor(sqrt), the glass/acid twin */
static uint32_t sh_drool_sqrt0(uint32_t a) {
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}

static int sh1x_drool_fx_collect(const Renderer *R, const CamPose *cam,
                                 const mat4 *viewProj, const mat4 *view,
                                 const ShGteView *gteViewP, Frame *fb,
                                 PostEnt *post, int nPost, int nPostCap,
                                 int *seq) {
    const Drool *D = R->drool;
    if (!D || !D->enabled) return nPost;
    float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
    float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
    /* the player proxy (engine Q12) for the Manhattan culls */
    int32_t pvx = (int32_t)(cam->pos.x * 4096.0f);
    int32_t pvz = (int32_t)(-cam->pos.z * 4096.0f);
    /* the camera pitch (vwGetViewAngle's vx): the engine-frame forward is
     * f_e = (-view.m[2], view.m[6], view.m[10]) (the axis map's own yaw
     * derivation, cam_yaw_deg above); rot.vx = ratan2(-f_e.y, |f_e.xz|) */
    int32_t pitchQ12;
    {
        float fx = -view->m[2], fy = view->m[6], fz = view->m[10];
        float mag = sqrtf(fx * fx + fz * fz);
        pitchQ12 = r2_ratan2((int32_t)(-fy * 4096.0f),
                             (int32_t)(mag * 4096.0f));
    }
    for (int i = 0; i < D->count && nPost < nPostCap; i++) {
        const DroolPart *p = &D->p[i];
        if (!p->draw) continue;
        int32_t rx, ry, SZ;
        if (getenv("FOGPOC_DROOLDBG"))
            fprintf(stderr, "DROOLDBG slot=%d type=%u state=%u pos=(%d,%d,%d) "
                    "B=(%d,%d,%d) alpha=%u bright=%d radius=%u orient=%u\n",
                    i, p->type, p->state, p->dx, p->dy, p->dz,
                    p->bx, p->by, p->bz, p->alpha, p->bright,
                    p->radius, p->orient);
        if (p->drawState == 0) {
            /* ---- the falling droplet (drool.c:85-129) ----
             * W120 (the dispatch-at-entry law): the drawer is the one the
             * TICK dispatched (drool_drop_advance records it) — the
             * LANDING tick included: the engine reads field_B once at
             * entry (drool.c:360-370), the landing flips it
             * MID-function (drool.c:67-80) and the SAME call still
             * draws the droplet quad at the landed position; the splat
             * branch only fires from the NEXT tick. */
            if (DROOL_ABS(p->vx - pvx) + DROOL_ABS(p->vz - pvz) >
                DROOL_CULL_DIST)
                continue;                                    /* :85-89 */
            if (!sh_acidsmoke_project(R, viewProj, view, gteViewP, fb,
                                      p->dx, p->dy, p->dz, &rx, &ry, &SZ))
                continue;
            if ((SZ - 16) <= 0 || ((SZ - 16) >> 3) >= DROOL_OT_SIZE ||
                rx > 200 || rx < -200 || ry > 160 || ry < -160)
                continue;                                    /* :101-102 */
            int32_t hw = DROOL_GEOM_SCREEN * 4 / SZ;          /* :109 */
            int32_t hv = ((((pitchQ12 + 1024) >> 9) + 7) *
                          DROOL_GEOM_SCREEN) / SZ;            /* :110 */
            const int xe[4] = { 160 + (int)rx - (int)hw, 160 + (int)rx + (int)hw,
                               160 + (int)rx - (int)hw, 160 + (int)rx + (int)hw };
            const int ye[4] = { 112 + (int)ry - (int)hv, 112 + (int)ry - (int)hv,
                                112 + (int)ry + (int)hv, 112 + (int)ry + (int)hv };
            const int uc[4] = { 0, 31, 0, 31 };               /* :117-120 */
            const int vc[4] = { 0, 0, 31, 31 };
            int32_t br = (sh_light_query_pos(R->env, p->dx, p->dy, p->dz)
                          * 0x31) >> 5;                       /* :122 */
            if (br > 0xC4) br = 0xC4;                         /* :123 */
            if (getenv("FOGPOC_DROOLDBG"))
                fprintf(stderr, "DROOLDBG drop emit rx=%d ry=%d SZ=%d hw=%d hv=%d "
                        "bucket=%d br=%d\n", (int)rx, (int)ry, (int)SZ,
                        (int)hw, (int)hv, (int)((SZ - 8) >> 3), (int)br);
            nPost = sh_acidsmoke_emit(post, nPost, nPostCap, seq,
                                      (int)((SZ - 8) >> 3), 4, 0, 3,
                                      (int)br, (int)SZ, xe, ye, uc, vc,
                                      scaleX, scaleY);       /* :126 */
        } else if (p->drawState == 1) {
            /* ---- the landed splat (drool.c:179-358) ----
             * W120: dispatch on the recorded drawer, not the freed
             * type — the DEATH frame included (the engine kills
             * :173-177 and still draws the same call's quad, the
             * PR #447 acid law's twin; a draw-flagged type-0 slot is
             * no longer necessarily the strand). */
            if (DROOL_ABS(p->vx - pvx) + DROOL_ABS(p->vz - pvz) >
                DROOL_CULL_DIST)
                continue;                                    /* :179-184 */
            int32_t age = p->vyVel;     /* the POST-advance age (the s16 store) */
            int32_t grown = (age * (int32_t)p->radius) / DROOL_SPLAT_RATE + 8;
            int32_t sz168 = (int32_t)p->radius;   /* CLAMP_HIGH = MIN (:186) */
            if (grown < sz168) sz168 = grown;
            /* the 4 corners (x-,z+) (x+,z+) (x-,z-) (x+,z-) — ±168 in
             * camera-relative Q8 (:188-209) -> the Q12 world record   */
            int32_t rxc[4], ryc[4], szc[4];
            static const int sgn[4][2] = { {-1, 1}, {1, 1}, {-1, -1}, {1, -1} };
            int ok = 1;
            for (int c = 0; c < 4; c++) {
                if (!sh_acidsmoke_project(R, viewProj, view, gteViewP, fb,
                                          p->dx + sgn[c][0] * sz168 * 16,
                                          p->dy,
                                          p->dz + sgn[c][1] * sz168 * 16,
                                          &rxc[c], &ryc[c], &szc[c])) {
                    ok = 0;
                    break;
                }
            }
            if (!ok) continue;
            int32_t szAvg = (szc[0] + szc[1] + szc[2] + szc[3]) >> 2;  /* :220 */
            if ((szAvg - 16) <= 0 || ((szAvg - 16) >> 3) >= DROOL_OT_SIZE ||
                rxc[3] > 200 || rxc[3] < -200 ||
                ryc[3] > 160 || ryc[3] < -160)
                continue;                                    /* :222-223 */
            /* the orientation flips — VERBATIM (drool.c:233-346) */
            int temp_a0_3 = p->orient & 0x7;
            int uOff = (!(p->orient & 8)) << 5;               /* :234 */
            int32_t rowA = age / DROOL_SPLAT_RATE;
            if (rowA > 7) rowA = 7;                           /* MIN(age/2456,7) */
            int row = (int)rowA << 5;                         /* :235 */
            int temp_v1_7, temp_v1_8, var_v0_4, fu0, fv0, fu1, fv1;
            int fu2, fv2, fu3, fv3;
            temp_v1_7 = temp_a0_3 ^ 0x1; temp_v1_7 &= 0x1;    /* :237-238 */
            temp_v1_8 = (int)((unsigned)temp_a0_3 >> 1);
            temp_v1_8 ^= 0x1; temp_v1_8 &= 0x1;               /* :240-242 */
            temp_v1_8 = temp_v1_7 ^ temp_v1_8;                /* :244 */
            var_v0_4 = ((!(temp_a0_3 & 4) && ((temp_v1_8 ^ 1) != 0)) ||
                        ((temp_a0_3 & 4) && temp_v1_8 != 0)) ? 0 : 0x1F;
            fu0 = var_v0_4;                                   /* :255 */
            fv0 = (temp_a0_3 >= 4) ? 0x1F : 0;                /* :257-264 */
            temp_v1_8 = temp_a0_3 ^ 0x1; temp_v1_8 &= 0x1;    /* :266-267 */
            var_v0_4 = ((!(temp_a0_3 & 4) && ((temp_v1_8 ^ 1) != 0)) ||
                        ((temp_a0_3 & 4) && temp_v1_8 != 0)) ? 0 : 0x1F;
            fu1 = var_v0_4;                                   /* :269-277 */
            temp_v1_8 = (int)((unsigned)temp_a0_3 >> 1);
            temp_v1_8 ^= 0x1; temp_v1_8 &= 0x1;               /* :279-281 */
            var_v0_4 = ((!(temp_a0_3 & 4) && ((temp_v1_8 ^ 1) != 0)) ||
                        ((temp_a0_3 & 4) && temp_v1_8 != 0)) ? 0x1F : 0;
            fv1 = var_v0_4;                                   /* :283-291 */
            temp_v1_8 = temp_a0_3 ^ 0x1; temp_v1_8 &= 0x1;    /* :293-294 */
            var_v0_4 = ((!(temp_a0_3 & 4) && ((temp_v1_8 ^ 1) != 0)) ||
                        ((temp_a0_3 & 4) && temp_v1_8 != 0)) ? 0x1F : 0;
            fu2 = var_v0_4;                                   /* :296-304 */
            temp_v1_8 = (int)((unsigned)temp_a0_3 >> 1);
            temp_v1_8 ^= 0x1; temp_v1_8 &= 0x1;               /* :306-308 */
            var_v0_4 = ((!(temp_a0_3 & 4) && ((temp_v1_8 ^ 1) != 0)) ||
                        ((temp_a0_3 & 4) && temp_v1_8 != 0)) ? 0 : 0x1F;
            fv2 = var_v0_4;                                   /* :310-318 */
            temp_v1_7 = temp_a0_3 ^ 0x1; temp_v1_7 &= 0x1;    /* :320-321 */
            temp_v1_8 = (int)((unsigned)temp_a0_3 >> 1);
            temp_v1_8 ^= 0x1; temp_v1_8 &= 0x1;               /* :323-325 */
            temp_v1_8 = temp_v1_7 ^ temp_v1_8;                /* :327 */
            var_v0_4 = ((!(temp_a0_3 & 4) && ((temp_v1_8 ^ 1) != 0)) ||
                        ((temp_a0_3 & 4) && temp_v1_8 != 0)) ? 0x1F : 0;
            fu3 = var_v0_4;                                   /* :329-337 */
            fv3 = (temp_a0_3 < 4) ? 0x1F : 0;                 /* :339-346 */
            const int uc[4] = { uOff + fu0, uOff + fu1, uOff + fu2, uOff + fu3 };
            const int vc[4] = { row + fv0, row + fv1, row + fv2, row + fv3 };
            int32_t br = p->bright;   /* the tick's PRE-advance record (:171) */
            int32_t lit = (int32_t)(((int64_t)br *
                    sh_light_query_pos(R->env, p->dx, p->dy, p->dz)) >> 7);
            if (lit < br) br = lit;    /* CLAMP_HIGH(br, lit) = MIN (:230-231) */
            const int xe[4] = { 160 + (int)rxc[0], 160 + (int)rxc[1],
                                160 + (int)rxc[2], 160 + (int)rxc[3] };
            const int ye[4] = { 112 + (int)ryc[0], 112 + (int)ryc[1],
                                112 + (int)ryc[2], 112 + (int)ryc[3] };
            if (getenv("FOGPOC_DROOLDBG"))
                fprintf(stderr, "DROOLDBG splat emit D=(%d,%d) szAvg=%d 168=%d "
                        "bucket=%d br=%d uv=(%d,%d)\n",
                        (int)rxc[3], (int)ryc[3], (int)szAvg, (int)sz168,
                        (int)((szAvg - 16) >> 3), (int)br, uc[0], vc[0]);
            nPost = sh_acidsmoke_emit(post, nPost, nPostCap, seq,
                                      (int)((szAvg - 16) >> 3), 4, 0, 3,
                                      (int)br, (int)szAvg, xe, ye, uc, vc,
                                      scaleX, scaleY);       /* :348-354 */
        } else if (p->drawState == 2) {
            /* ---- the one-shot strand (drool.c:434-519) ----
             * W102 A1-F2 catch: the strand's draw record lives in the
             * Drool0 slot the tick ALREADY FREED — drool.c frees BOTH
             * slots FIRST, then emits the quad once (`g_Particle_Buffer
             * [idx].field_A = 0; ... [temp_s3].field_A = 0;` :431-432),
             * so the record's type is 0 at collect time, not Drool0 —
             * the dispatch is the recorded drawer (W120: drool_strand
             * draw marks drawState=2; the old draw-flag-only dispatch
             * relied on "a dead splat returns before setting it",
             * which the W120 death-frame law removed — the freed splat
             * record now carries drawState=1 and reaches its own
             * branch). */
            /* W229 (the strand's 16-bit ALIAS READS, drool.c:434-437/
             * :449-452): the engine feeds the endpoints to rtps through
             * the particle union's low-half members — x via field_0.
             * s_1.field_0 (a u16 aliasing the s32 vx_0's LOW 16 bits,
             * map.h:185/:193), z via field_4.s_0.field_0 (an s16 aliasing
             * vz_4's low half, map.h:199/:202) — while the |AB| magnitude
             * at :480-481 reads the FULL s32 vx_0/vz_4. The PoC feeds
             * the full s32 records to BOTH (p->dx/bx/dz/bz << 4 here).
             * Value-identical on every engine-reachable strand: the
             * endpoints are Q12_TO_Q8(bonePos) room-scale values (a few
             * thousand Q8, split_head.c:1743-1745), far inside the
             * aliases' ±32767 wrap point (= ±128 m in Q8) — the engine's
             * truncation only bites beyond that, which no Split-Head
             * bone reaches. Do NOT "fix" the full-s32 feed without
             * re-deriving the wrap behavior of the truncated reads. */
            int32_t rxA, ryA, SZa, rxB, ryB, SZb;
            if (!sh_acidsmoke_project(R, viewProj, view, gteViewP, fb,
                                      p->dx << 4, (int32_t)p->dy << 4,
                                      p->dz << 4, &rxA, &ryA, &SZa))
                continue;
            if (getenv("FOGPOC_DROOLDBG"))
                fprintf(stderr, "DROOLDBG strand projA rxA=%d ryA=%d SZa=%d\n",
                        (int)rxA, (int)ryA, (int)SZa);
            if (rxA > 320 || rxA < -320 || ryA > 240 || ryA < -240)
                continue;                                    /* :444-447 */
            if (!sh_acidsmoke_project(R, viewProj, view, gteViewP, fb,
                                      p->bx << 4, (int32_t)p->by << 4,
                                      p->bz << 4, &rxB, &ryB, &SZb))
                continue;
            int32_t merged = (SZb >= SZa) ? (((SZa * 3) + SZb) >> 2)
                                          : (((SZb * 3) + SZa) >> 2);  /* :459-468 */
            if (merged <= 0 || (merged >> 3) >= DROOL_OT_SIZE)
                continue;                                    /* :472-475 */
            int32_t ang = r2_ratan2(ryB - ryA, rxB - rxA);   /* :477 */
            /* |AB| in the records' own Q8 scale — Math_Vector2MagCalcSafeQ6
             * is scale-preserving (the >>6/<<6 round trip), so the Q8
             * endpoints give the Q8 magnitude the engine feeds Q12(1.0)-  */
            int32_t qx = (p->dx - p->bx) >> 6, qz = (p->dz - p->bz) >> 6;
            int32_t mag = (int32_t)sh_drool_sqrt0(
                    (uint32_t)(qx * qx + qz * qz)) << 6;    /* :480-481 */
            int32_t hw = (int32_t)(((int64_t)(4096 - mag) * 24) >> 12) *
                         DROOL_GEOM_SCREEN / merged;         /* :479-482 */
            if (hw < 1) hw = 1;                              /* CLAMP_LOW */
            int32_t offX = (int32_t)(((int64_t)hw * sh_sin_q12(ang)) >> 12);
            int32_t offY = (int32_t)(((int64_t)hw * sh_cos_q12(ang)) >> 12);
                                                              /* :485-486 */
            const int xe[4] = { 160 + (int)rxA - (int)offX,
                                160 + (int)rxB - (int)offX,
                                160 + (int)rxA + (int)offX,
                                160 + (int)rxB + (int)offX };
            const int ye[4] = { 112 + (int)ryA - (int)offY,
                                112 + (int)ryB - (int)offY,
                                112 + (int)ryA + (int)offY,
                                112 + (int)ryB + (int)offY };
            int sv = (int)p->state * 12;   /* field_B: the strip row, sheet-
                                            * local = prim v - 64 (:493-496) */
            const int uc[4] = { 0, 127, 0, 127 };
            const int vc[4] = { sv, sv, sv + 11, sv + 11 };
            /* the light at the Q19.12 midpoint (:498-500) */
            int32_t light = sh_light_query_pos(R->env,
                    ((p->dx + p->bx) * 16) >> 1,
                    (int32_t)(p->dy + p->by) * 8,
                    ((p->dz + p->bz) * 16) >> 1);
            int32_t br = (int32_t)(((int64_t)p->alpha * light) >> 6);  /* :502 */
            if (br > (int32_t)p->alpha) br = p->alpha;       /* MIN (:504-511) */
            if (getenv("FOGPOC_DROOLDBG"))
                fprintf(stderr, "DROOLDBG strand emit A=(%d,%d) B=(%d,%d) merged=%d "
                        "hw=%d ang=%d bucket=%d br=%d sv=%d\n",
                        (int)rxA, (int)ryA, (int)rxB, (int)ryB, (int)merged,
                        (int)hw, (int)ang, (int)(merged >> 3), (int)br, sv);
            nPost = sh_acidsmoke_emit(post, nPost, nPostCap, seq,
                                      (int)(merged >> 3), 5, 0, 3,
                                      (int)br, (int)merged, xe, ye, uc, vc,
                                      scaleX, scaleY);       /* :515 */
        }
    }
    return nPost;
}

/* W117 — the cutscene NPC MODEL-CLEAR item gate: does this item's vertex
 * slice belong to a chara instance the cutscene's driver has model-cleared
 * (the engine's Chara_ModelCharaIdClear + the npc_main.c draw skip — see
 * the sh1_dms_npc_model_cleared law note)? The item -> instance link is the
 * skin vert slice (the anm merge writes each instance's skinned verts at
 * its sceneVertBase; an item whose [vbase, vbase+vcount) overlaps the
 * instance's slice IS that chara's skin — the same test the QD diag uses).
 * Returns 1 = skip the item's draw (the engine's record-level `continue`). */
static int sh1_cutscene_npc_cleared(const DrawItem *it) {
    if (it->vcount <= 0) return 0;
    /* W159: THE DESPAWN GATE, ENGINE-LAW FIRST. The instance this item
     * skin-belongs to carries its own despawn flag (model.charaId ==
     * Chara_None, set by the driver's own Chara_ModelCharaIdClear /
     * func_800E9490 row through sh1_anm_chara_slot_despawn). That flag IS
     * npc_main.c:256-260's `continue`, so it answers for EVERY driver in
     * the corpus — not just the one row the old hardcoded NURSE2 timer
     * table covered. It also answers for the NON-cutscene callers (the
     * flag lives on the instance, not on the DMS player). */
    if (sh1_anm_item_despawned(it->vbase)) return 1;
    if (!g_cutPlayer.dms.buf) return 0;
    for (int ci = 0; ci < g_anmInstCount; ci++) {
        int lo = g_anmInsts[ci].sceneVertBase;
        int hi = lo + g_anmInsts[ci].c->vertCount;
        if (it->vbase >= hi || it->vbase + it->vcount <= lo)
            continue;                 /* not this chara's skin slice */
        int di = g_anmInsts[ci].dmsIdx;
        if (di < 0 || di >= g_cutPlayer.dms.charaCount) return 0;
        return sh1_dms_npc_model_cleared(
            &g_cutPlayer, g_cutPlayer.dms.charas[di].name);
    }
    return 0;
}

/* ---- W181-S5: THE CLOSE-RANGE ADMISSION PAIR ----------------------------
 * WorldGfx_CloseRangeChunksInit (decomp world/draw.c:307-424) — the engine
 * computes TWO points per tick and feeds WorldMap_ChunkInit(pos.vx, pos.vz,
 * projPos.vx, projPos.vz) (:419):
 *   pos     the LOAD point (draw.c:327-342) — PLAYER_CHARA().position,
 *           advanced by moveDist = (moveSpeed*Q12(5.5))/Q12(3.91) clamped
 *           [0, Q12(5.5)] along the heading (the <= 5.5 m velocity
 *           look-ahead). WorldMap_ChunkLoad's ring admits chunks around
 *           THIS point (map.c:758-759, :774, :781).
 *   projPos the DRAW point — fog OFF (draw.c:386-391): player position +
 *           1 m facing (Math_Sin/Cos of player->rotation.vy return Q12 —
 *           FP_FROM(Q12(x), Q12_SHIFT) nets the identity, so the step is
 *           sin*Q12(1) per axis); fog ON (draw.c:352-385): the camera
 *           position (vwGetViewPosition) + projDist = Q12_MULT(Math_Cos(
 *           camRot.vx), Q12(9.0f)) along the camera yaw (the X/Z offsets
 *           each clamped to +-PROJ_DIST_NEAR = +-Q12(6)), where projDist
 *           is 0 for interior multi-chunk maps (:359-366); if the result
 *           is farther than Q12(16) from the player (vwRet3DLength,
 *           :377-379) it is replaced by player + PROJ_DIST_FAR = Q12(14)
 *           along the camera yaw (:380-384).
 * Interior multi-chunk maps (MapFlag_Interior && (One|TwoActiveChunks),
 * draw.c:359/:394 — the endings' ER2 class, map_info.c:526) additionally
 * clamp BOTH points into the player's 2.5 m align cell (draw.c:393-417:
 * ALIGN_STEP_SIZE Q12(2.5); the decomp's divide-then-decrement floor at
 * :397-411, the CLAMP to [align+1, align+ALIGN_STEP_SIZE-1] at :413-416)
 * — which pins the whole window into the player's own 40 m chunk cell
 * (16 align cells per chunk edge), the interior stability law.
 * WorldMap_ChunkInit then stores projPos as the terrain position
 * (map.c:664-665) — the draw window (WorldMap_Draw, map.c:1358) and the
 * interior draw match (map.c:763-764, :1136-1145) both key on it.
 *
 * THE PORT: player = the cutscene player instance (the staged Harry
 * chara's AnmCharaInst — sh1_anm.c's sh1_chara_tick writes the DMS TRS
 * sample per tick, the same Game_NpcUpdate -> CloseRangeChunksInit order
 * the engine runs, game_sys_states.c:183-185). moveDist is 0 here: the
 * port's player is the DMS-frozen HERO — no velocity state exists (the
 * endings' player is control-frozen on PS1 too, so the engine's own
 * look-ahead reads moveSpeed 0 there). The fog branch's camera
 * position/angles are the render's own camera (cam/view — the engine's
 * vwGetViewPosition/vwGetViewAngle analogs; the pitch/yaw derivations
 * are the TU's established engine-frame forms). Returns 0 when NO player
 * instance exists (free-roam: no Harry chara staged) — the caller keeps
 * the legacy camera point, keeping every EXTERIOR non-cutscene render
 * byte-identical; interior non-cutscene renders now gate on the CAMERA
 * cell instead (the engine-faithful law — the engine never admits
 * interior neighbour cells at all; the camera is the player surrogate).
 * W182 audit note: the decomp's two non-ported branches are filed as
 * follow-ups — draw.c:329-331 useStoredPoint (the map-transition sample
 * point store; no port analog — static renderer) and draw.c:344-352 the
 * THR box pin (pos.vz=Q12(200) when THR && player in x +/-40 m,
 * z 200..240 m; THR is FourActiveChunks exterior-class, so the corpus
 * rooms this law serves are unaffected).                        */

/* ---- W198-F4: the close-range family's vwRet3DLength twin ----------------
 * The engine feeds the 16 m leash's separation through vwRet3DLength
 * (draw.c:377-379) — the SHIFT-QUANTIZED magnitude, vc_main.c:2944-2954:
 *   mag = MAX(|x|,|y|,|z|); shift = Math_MagnitudeShiftGet(mag);
 *   x >>= shift; y >>= shift; z >>= shift;
 *   return Math_Vector3MagCalc(x,y,z) << shift;   [SquareRoot0 of the
 *   squared sum, math.h:204-205]
 * with Math_MagnitudeShiftGet (player_control.c:9390-9411): shift 0 below
 * Q12(4), 4 up to Q12(64), 8 up to Q12(1024), else 12 — the overflow-safe
 * pre-shift whose lattice step in the leash's 16 m band (max component
 * ~65536 Q12 -> shift 4) is 16 Q12 counts (~3.9 mm): each component is
 * floor-shifted (>> floors toward -inf, so magnitudes FLOOR for positive
 * components and CEIL for negative ones) and the returned magnitude is a
 * multiple of 16 within one lattice step (15 counts) of the exact
 * floor(sqrt) on EITHER side. The #993 twin law (W194 P2-1:
 * r2_sqrt0 / r2_magnitude_shift_get / r2_ret_3d_length,
 * sh1_playback_selfview.c:1266-1290; the vc_* pair,
 * sh1_vcam.c:176/240-255) ports these as statics LATER in the unity TU —
 * unreachable from here — so the same law is mirrored locally (the
 * TU-ordering twin discipline, cf. r2_ratan2 above). sh1_sh1x_ot.c's
 * sh_cs_dist_edge_q8 keeps the exact double form BY PROOF, not convention:
 * its components are Q8 counts, so every admission decision (< 16 m =
 * 4096 Q8 counts) sits in the shift-0 class (max component < Q12(4) =
 * 16384 counts = 64 m at the Q8 scale) where the pre-shift is the identity
 * and the two forms are equal — the LEASH's components are Q12 counts
 * (16 m = 65536), deep in the shift-4 class, which is why only this site
 * rides the quantized form (W198-D F5).                            */
static uint32_t sh_cs_sqrt0(uint32_t a) {
    /* SquareRoot0 (libgte): the exact integer floor(sqrt(a)) */
    uint32_t r = (uint32_t)sqrt((double)a);
    while (r > 0 && r * r > a) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= a) r++;
    return r;
}
/* Math_MagnitudeShiftGet (player_control.c:9390-9411) */
static int32_t sh_cs_magnitude_shift_get(int32_t mag) {
    if (mag < 16384) return 0;            /* < Q12(4.0)             */
    if (mag > 262143) {                   /* > Q12(64.0) - 1        */
        if (mag > 4194303) return 12;     /* > Q12(1024.0) - 1      */
        return 8;
    }
    return 4;
}
/* vwRet3DLength (vc_main.c:2944-2954) — the overflow-safe q19.12 magnitude */
static int32_t sh_cs_ret_3d_length(int32_t x, int32_t y, int32_t z) {
    int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, az = z < 0 ? -z : z;
    int32_t mag = ax > ay ? (ax > az ? ax : az) : (ay > az ? ay : az);
    int32_t shift = sh_cs_magnitude_shift_get(mag);
    x >>= shift; y >>= shift; z >>= shift;
    return (int32_t)sh_cs_sqrt0((uint32_t)x * (uint32_t)x + (uint32_t)y * (uint32_t)y +
                                (uint32_t)z * (uint32_t)z) << shift;
}

static int sh1x_close_range_points(const Scene *sc, const Renderer *R,
                                   const CamPose *cam, const mat4 *view,
                                   int32_t *outPosX, int32_t *outPosZ,
                                   int32_t *outProjX, int32_t *outProjZ) {
    /* draw.c:309-311 — the verbatim constants */
    const int32_t ALIGN_STEP_SIZE = 10240;  /* Q12(2.5f)              */
    const int32_t PROJ_DIST_NEAR = 24576;  /* Q12(6.0f)              */
    const int32_t PROJ_DIST_FAR  = 57344;  /* Q12(14.0f)             */
    const int32_t LEASH_DIST     = 65536;  /* Q12(16.0f), :379       */
    int32_t ppos[3], prot[3];
    if (!sh1_anm_player_pos(ppos, prot)) return 0;
    /* pos: draw.c:335 (player->position; moveDist look-ahead 0 — above) */
    int32_t posX = ppos[0], posZ = ppos[2];
    int32_t projX, projZ;
    /* draw.c:359/:394 — the interior multi-chunk class test
     * (MapFlag_Interior && (MapFlag_OneActiveChunk|MapFlag_TwoActiveChunks);
     * the port's mapLink carries the same MAP_INFOS facts: isExterior 0 +
     * activeChunks 1|2. MapFlag_FourActiveChunks is 0 — exterior maps). */
    const Sh1xMapLink *ml = &sc->sh1x.mapLink;
    int interiorMulti = !ml->isExterior &&
                        (ml->activeChunks == 1 || ml->activeChunks == 2);
    if (R->env && R->env->isFogEnabled) {
        /* draw.c:352-385 — fog ON */
        int32_t camX = sh_f2i_sat(floorf(cam->pos.x * 4096.0f));
        int32_t camZ = sh_f2i_sat(floorf(-cam->pos.z * 4096.0f));
        /* vwGetViewAngle (draw.c:355): vx = the view pitch, vy = the view
         * yaw, Q3.12 brad angles — the TU's engine-frame derivations (the
         * drool pitch :2359-2366; the yaw = cam_yaw_deg's atan2(fx, fz)
         * of the engine-frame forward). */
        int32_t pitch, yaw;
        {
            float fx = -view->m[2], fy = view->m[6], fz = view->m[10];
            pitch = r2_ratan2((int32_t)(-fy * 4096.0f),
                              (int32_t)(sqrtf(fx * fx + fz * fz) * 4096.0f));
            yaw = (int32_t)(cam_yaw_deg(cam) * (4096.0f / 360.0f));
        }
        /* draw.c:358-366 — projDist = Q12_MULT(Math_Cos(vx), Q12(9.0f)),
         * 0 for interior multi-chunk maps */
        int32_t projDist = interiorMulti
            ? 0
            : (int32_t)(((int64_t)sh_cos_q12(pitch) * 36864) >> 12);
        /* draw.c:369-372 — the yaw offsets, each clamped +-Q12(6) */
        int32_t offX = (int32_t)(((int64_t)projDist * sh_sin_q12(yaw)) >> 12);
        if (offX > PROJ_DIST_NEAR) offX = PROJ_DIST_NEAR;
        if (offX < -PROJ_DIST_NEAR) offX = -PROJ_DIST_NEAR;
        int32_t offZ = (int32_t)(((int64_t)projDist * sh_cos_q12(yaw)) >> 12);
        if (offZ > PROJ_DIST_NEAR) offZ = PROJ_DIST_NEAR;
        if (offZ < -PROJ_DIST_NEAR) offZ = -PROJ_DIST_NEAR;
        projX = camX + offX;
        projZ = camZ + offZ;
        /* draw.c:377-384 — the 16 m leash: vwRet3DLength(projPos - player,
         * Q12(0), projPos - player) > Q12(16) -> player + Q12(14) along the
         * camera yaw. The magnitude is the engine's shift-quantized form —
         * the sh_cs_ret_3d_length twin above (vc_main.c:2944-2954 + the
         * #993 twin law): the multiple-of-16 (~3.9 mm) lattice verdict,
         * NOT the exact floor(sqrt) — positive-axis separations in
         * (Q12(16), Q12(16)+15] hold where the exact form leashed them,
         * and the floor-shift's magnitude-ceil on negative components
         * leashes some (mixed-sign) separations the exact form held
         * (W198-D F5; the gate drives one of each).                   */
        {
            int32_t dx = projX - ppos[0], dz = projZ - ppos[2];
            int32_t mag = sh_cs_ret_3d_length(dx, 0, dz);
            if (mag > LEASH_DIST) {
                projX = ppos[0] +
                        (int32_t)(((int64_t)sh_sin_q12(yaw) * PROJ_DIST_FAR) >> 12);
                projZ = ppos[2] +
                        (int32_t)(((int64_t)sh_cos_q12(yaw) * PROJ_DIST_FAR) >> 12);
            }
        }
    } else {
        /* draw.c:386-391 — fog OFF: player + 1 m facing (rotation.vy) */
        projX = ppos[0] + sh_sin_q12(prot[1]);
        projZ = ppos[2] + sh_cos_q12(prot[1]);
    }
    if (interiorMulti) {
        /* draw.c:393-417 — the 2.5 m align clamp of BOTH points into the
         * player's own cell (the decomp's divide / negative-decrement /
         * multiply sequence :397-411 — NOT pure floor at exact negative
         * multiples, ported verbatim), CLAMP to [align+1, align+10239]. */
        int32_t stepsX = ppos[0] / ALIGN_STEP_SIZE;
        if (ppos[0] < 0) stepsX--;
        int32_t stepsZ = ppos[2] / ALIGN_STEP_SIZE;
        if (ppos[2] < 0) stepsZ--;
        int32_t alignX = stepsX * ALIGN_STEP_SIZE;
        int32_t alignZ = stepsZ * ALIGN_STEP_SIZE;
        int32_t loX = alignX + 1, hiX = alignX + (ALIGN_STEP_SIZE - 1);
        int32_t loZ = alignZ + 1, hiZ = alignZ + (ALIGN_STEP_SIZE - 1);
        if (posX < loX) posX = loX;
        if (posX > hiX) posX = hiX;
        if (posZ < loZ) posZ = loZ;
        if (posZ > hiZ) posZ = hiZ;
        if (projX < loX) projX = loX;
        if (projX > hiX) projX = hiX;
        if (projZ < loZ) projZ = loZ;
        if (projZ > hiZ) projZ = hiZ;
    }
    *outPosX = posX;
    *outPosZ = posZ;
    *outProjX = projX;
    *outProjZ = projZ;
    return 1;
}

/* W181 (S6): func_80055A90's TWO outputs (bodyprog_80055028.c:463-506) —
 * the blood prims' lit pass pair: pass1 = the DPCS fog composite (IR0 =
 * Q12(1) - fog.intensity - fogRamp<<4, RGB = fog.color, FC = 0), pass2 =
 * the DPCL brightness x worldTint (IR1..3 = bright << 5, IR0 = fogRamp<<4).
 * The port's own gte_dpcs_fc0/gte_dpcl_fc0 (sh1_env.c, DuckStation-verified)
 * + engine_fog_vertex's ramp (sh1_fog.c). The engine's depth arg is the
 * merged SZ << 4; :468-476 shifts it >> 4 back to the raw SZ and indexes
 * the fog ramp (the same index engine_fog_vertex uses). */
extern int sh1_blood_data190(void);  /* sh1_blood.c — *data_190 (the weather flag) */

static void blood_80055A90_colors(const Renderer *R, int bright, int szQ8,
                                  int p1[3], int p2[3]) {
    int ramp = 0xFF << 4;
    if (R->fog) {
        int d = szQ8;
        if (d < 0) d = 0;
        if (d < (1 << R->fog->depthShift))
            ramp = R->fog->fogRamp[(d << 7) >> R->fog->depthShift] << 4;
    }
    int dp = 4096 - (R->fog ? R->fog->fogIntensity : 0) - ramp;
    if (dp < 0) dp = 0;
    for (int c = 0; c < 3; c++) {
        p1[c] = R->fog ? gte_dpcs_fc0(R->fog->fogColor[c], dp) : 128;
        p2[c] = R->env ? gte_dpcl_fc0(R->env->worldTintColor[c],
                                      bright << 5, ramp) : bright;
    }
}

static void render_frame(Frame *fb, const Renderer *R, const CamPose *cam) {
    const Scene *sc = R->sc;
    if (g_lightDump && R->env) {
        const ShLight *Ld = &R->env->light;
        fprintf(g_lightDump, "POSE F%d pos=%d,%d,%d dir=%d,%d,%d f28=%d,%d,%d f30=%d,%d,%d dqa=%d int=%d cam=%.3f,%.3f,%.3f\n",
                g_dbgFrame, Ld->pos[0], Ld->pos[1], Ld->pos[2],
                Ld->dir[0], Ld->dir[1], Ld->dir[2],
                Ld->field_28[0], Ld->field_28[1], Ld->field_28[2],
                Ld->field_30[0], Ld->field_30[1], Ld->field_30[2],
                Ld->dqa, Ld->intensity,
                cam->pos.x, cam->pos.y, cam->pos.z);
    }
    /* clear: engine fog background (WorldGfx_2dEffectsDraw full-screen
     * fogColor G4 at the farthest OT slot = the effective clear color)     */
    uint8_t cr = R->fogEnabled ? R->fog->fogColor[0] : 16;
    uint8_t cg = R->fogEnabled ? R->fog->fogColor[1] : 16;
    uint8_t cb = R->fogEnabled ? R->fog->fogColor[2] : 16;
    for (size_t i = 0; i < (size_t)fb->w * fb->h; i++) {
        fb->rgb[i * 3 + 0] = cr; fb->rgb[i * 3 + 1] = cg; fb->rgb[i * 3 + 2] = cb;
        fb->z[i] = 1e30f;
    }

    /* pipCam (camdat.html): fov = track fovDeg, aspect = fb, near .05, far 100 */
    float aspect = (float)fb->w / (float)fb->h;
    mat4 view = mat4_view_from_quat(cam->pos, cam->q);
    mat4 proj = mat4_perspective(cam->fovDeg, aspect, 0.05f, 100.0f);
    mat4 viewProj = mat4_mul(&proj, &view);

    if (R->fpDump) {
        uint32_t u;
        fprintf(R->fpDump, "cam pos %f %f %f q %f %f %f %f fov %f\n",
                cam->pos.x, cam->pos.y, cam->pos.z,
                cam->q.x, cam->q.y, cam->q.z, cam->q.w, cam->fovDeg);
        for (int k = 0; k < 16; k++) {
            memcpy(&u, &view.m[k], 4); fprintf(R->fpDump, "view%02d %08x\n", k, u);
            memcpy(&u, &proj.m[k], 4); fprintf(R->fpDump, "proj%02d %08x\n", k, u);
            memcpy(&u, &viewProj.m[k], 4); fprintf(R->fpDump, "vpc%02d %08x\n", k, u);
        }
    }

    /* transform all items once (v15: the per-mesh avg-depth array is gone —
     * dead since v14 replaced the per-mesh sort with the engine OT; xv is
     * CALLOC'd so the compiler can prove initialization — any vertex an
     * item did not cover reads z=0 and is near-culled, no semantic change) */
    int nItems = sc->itemCount;
    /* v27.2 (B-12): the anim tick + apply are the SANCTIONED mutation of
     * the heap-owned scene (the Renderer treats it const for render
     * purity; the driver state lives in sc->sh1x/items) — one documented
     * cast, replacing the scattered const-discards. */
    sh1x_anims_draw_apply((Scene *)sc);   /* v26.3: live driver rotations -> items */
    if (getenv("SH1X_ANIM_DEBUG")) {
        static int dbgN = 0;
        if (dbgN++ < 400) {
            for (int i = 0; i < sc->sh1x.nAnims; i++) {
                const Sh1xPropAnim *da = &sc->sh1x.anims[i];
                fprintf(stderr, "[animstate] t? cur=(%.2f,%.2f,%.2f) %s",
                        da->cur[0], da->cur[1], da->cur[2], da->object);
                if (da->driver == 1)   /* fanArray per-fan split state */
                    fprintf(stderr, " fanAng[0]=%d fanAng[6]=%d "
                            "fanAng[7]=%d fanAng[15]=%d (raw)",
                            da->fanAng[0], da->fanAng[6],
                            da->fanAng[7], da->fanAng[15]);
                if (da->driver == 14)  /* ferris pendulum state */
                    fprintf(stderr, " master=%d pend=(%d,%d,%d,%d) "
                            "vel=(%d,%d,%d,%d)",
                            da->mvMaster, da->mvPend[0], da->mvPend[1],
                            da->mvPend[2], da->mvPend[3],
                            da->mvPendVel[0], da->mvPendVel[1],
                            da->mvPendVel[2], da->mvPendVel[3]);
                if (da->driver == 4 || da->driver == 5 || da->driver == 8)
                    /* v32.2 debug: the raw swing-family live state */
                    fprintf(stderr, " rawVy=%d rawVel=%d",
                            da->rawVy, da->rawVel);
                fprintf(stderr, "\n");
            }
        }
        static int once = 0;
        if (!once) { once = 1;
            for (int i = 0; i < sc->itemCount; i++)
                if (sc->item[i].animIdx >= 0)
                    fprintf(stderr, "[animbind] item %d '%s' -> anim %d (%s)\n", i,
                            sc->item[i].name, sc->item[i].animIdx,
                            sc->sh1x.anims[sc->item[i].animIdx].object);
        }
    }
    RVert *xv = (RVert *)calloc((size_t)(sc->vertCount ? sc->vertCount : 1), sizeof(RVert));
    /* w77: the projection focal length in ENGINE pixels = the GTE's H
     * (ReadGeomScreen(); SCREEN_GEOM_DIST = gsScreenHeight = 224 at the game
     * fov) derived from the SAME perspective matrix the vertices project
     * through: focal = (fb_h/2) * proj[1][1] PoC px, / (fb_h/224) -> 112 *
     * proj[1][1] = 112 / tan(fov/2) engine px (224 at fov 53.1301). Feeds
     * Gfx_BillboardDraw's 1/OTZ sprite half-sizes (transform_item2).     */
    const float geomScreenH = 112.0f * proj.m[5];
    /* W80-c — the fixed-point world->view state for the GTE transform (the
     * game's GsWSMATRIX + SetGeomScreen registers, built by gte_build_view
     * in sh1_render.c — a pure writer of *G from view/camPos/geomScreenH,
     * sh1_render.c:391-412: no global state, no ps1-only dependency).
     * W219-D-1: the view is built UNCONDITIONALLY — the map7_s03 lightning
     * bridge at the overlay tail reads it directly in BOTH modes (the
     * static family's projection law IS the GTE law: the engine has no
     * float path — every family draw projects through the live GTE
     * registers, RotTransPers4 func_800D8D90 map7_s03_3.c:1790 /
     * RotTransPers func_800DADE0 :2764), so --modern must leave gteView
     * DEFINED, not uninitialized stack. THE CONSUMER GATE stays the
     * renderer's own PS1 flag (ON by default): gteViewP is NULL under
     * --modern, so every gteViewP consumer (transform_item2, the collect
     * hooks, the UFO/lens gates) keeps the legacy float raster path —
     * only the bridge's GTE-exact copy reads the modern build. */
    ShGteView gteView, *gteViewP = NULL;
    gte_build_view(&gteView, &view, &cam->pos, geomScreenH);
    if (R->opts.ps1) {
        gteViewP = &gteView;
    }
    for (int i = 0; i < nItems; i++) {
        /* W155: THE ANIM-FLAG DRAW GATE — the engine does not call
         * WorldGfx_CharaDraw at all when AnimFlag_Visible is clear
         * (game_sys_states.c:173-179 for the player, npc_main.c:362-365
         * for the NPCs). The cutscene drivers use it to hide a chara for
         * a shot (HALLWAY map7_s02_2.c:2145, SIP map6_s01_2.c:405/490).
         * The chara's verts live in the shared Scene array, so "not drawn"
         * is the item's span being skipped here. */
        if (sh1_anm_item_hidden(sc->item[i].vbase)) continue;
        transform_item2(R, &sc->item[i], &view, &viewProj,
                        xv + sc->item[i].vbase, NULL, geomScreenH, gteViewP);
        if (R->fpDump && i == 0) {
            const DrawItem *it = &sc->item[i];
            for (int k = 0; k < it->vcount && k < 6; k++) {
                const RVert *o = &xv[it->vbase + k];
                uint32_t u;
                fprintf(R->fpDump, "v%d sx %f sy %f z %f u %f v %f vc %d %d %d oc %d %d %d\n",
                        k, o->sx, o->sy, o->z, o->u, o->v,
                        o->vcol[0], o->vcol[1], o->vcol[2],
                        o->ocol[0], o->ocol[1], o->ocol[2]);
                memcpy(&u, &o->sx, 4); fprintf(R->fpDump, "v%dsx %08x\n", k, u);
                memcpy(&u, &o->sy, 4); fprintf(R->fpDump, "v%dsy %08x\n", k, u);
            }
        }
    }
    gte_cmp_report();   /* W80-a: the FOGPOC_GTECMP per-frame summary */

    /* Gfx_MeshDraw field_1C — the per-prim far cull limit (Q8):
     * fog enabled -> MIN(0x79C << (otShift+2), fog.farDistance); fog
     * disabled -> 0x79C << (otShift+2) only (room draws use otShift 0).
     * v4 omitted this cull (visually a no-op while the veil was applied
     * over opaque prims); with the engine-exact veil structure it is
     * REQUIRED (distant opaque prims fade via vcolor, then drop out).
     * v21 FIX (the missing v18-era claim, re-derived from the decomp):
     * the OUTDOOR world path is WorldGfx_Draw(1) — game_sys_states.c:186
     * calls it with otShift=1, and the value flows UNCHANGED down
     * WorldMap_ChunksDraw(1) -> WorldMap_Draw -> func_80057090 ->
     * func_80057344 -> Gfx_MeshDraw(otShift=1) (and Gfx_BillboardDraw
     * receives the same 1 from WorldMap_Draw, world_map.c:1383/1391).
     * The engine therefore culls at 0x79C << 3 = 15584 Q8 = 60.875 m in
     * fog-off modes (bodyprog_80056D8C.c:660-674, billboard_draw.c:124), NOT
     * the 0x79C << 2 = 30.4 m a room-draw (otShift 0) would use. The OT
     * bucket shift in this PoC was already >>3 (otShift 1 semantics) —
     * the cull now matches the SAME call. Fog modes are unaffected (the
     * MIN keeps fog.far, always the smaller).                          */
    int farCullQ8 = 0x79C << 3;                       /* 15584 = 60.9 m */
    if (R->fogEnabled && R->fog->isFogEnabled && R->fog->farQ8 < farCullQ8)
        farCullQ8 = R->fog->farQ8;

    /* v15 — pass 1 (the z-buffered OPAQUE pass in GLTF node order) is
     * REMOVED. The engine has NO separate opaque pass and NO depth buffer:
     * Gfx_MeshDraw addPrim's EVERY quad — STP or not, all fog/enum branches
     * — into the SAME per-quad OT bucket (bodyprog_80056D8C.c:854-873,
     * 991, 1163-1179, 1327, 1419: `addPrim(&tag[(MAX_SZ_Q8 >> otShift) >> 2],
     * ...)`), and GsDrawOt paints far bucket -> near bucket, LIFO within a
     * bucket. v15 collects ALL quads (opaque + MASK + BLEND) as OT entries
     * below and draws them in that single engine walk — the per-pixel float
     * depth comparison between overlapping quads (the Z-FIGHTING root
     * cause: the winner flipped frame-to-frame under the GTE vertex snap)
     * no longer exists. See the raster_tri v15 note + worklog v15-1.       */

    /* -------- pass 2: ALL prims + SNOW — the engine OT, verbatim ---------
     * v14: every transparent quad is ONE OT entry (engine Gfx_MeshDraw /
     * Gfx_BillboardDraw addPrim per quad), bucket = Q8 depth >> 3, drawn
     * far bucket -> near bucket with LIFO within a bucket (see PostEnt).
     * The v13 per-mesh average-depth sort is REPLACED — it was the root
     * cause of the FENCE/BUSH layering bug. Snow/rain flakes ride the SAME
     * OT (org[zHalf] — the same bucket space) and are added FIRST (the
     * engine's map-update-before-draw order), so on ties they draw last.
     * v15: the OPAQUE quads join the same OT (Gfx_MeshDraw's non-STP prims
     * ride the identical buckets — the engine never split them out).      */
    int nQuadMax = 0;
    for (int i = 0; i < nItems; i++) {
        if (R->dbgItem >= 0 && i != R->dbgItem) continue;
        if (sc->item[i].matIdx >= 0 && sc->item[i].matIdx < sc->matCount)
            nQuadMax += sc->item[i].icount / 3 + 1;
    }
    /* W87-k: the acid/smoke collect headroom — the acid's exact worst case
     * (each of the 250 slots a stream with all 18 globs x 2 passes = 36
     * quads; a spray slot emits 2) and the smoke's 300 single quads, added
     * ONLY while the family is enabled (the family-less rooms keep the
     * W77-era cap byte-for-byte). */
    int nAcidSmokeCap = 0;
    if (R->acid && R->acid->enabled)
        nAcidSmokeCap += ACID_COUNT_MAX * 36;
    if (R->smoke && R->smoke->enabled)
        nAcidSmokeCap += SMOKE_COUNT_MAX;
    /* W102 A1-F2: the drool headroom — each live slot emits at most ONE
     * quad (the droplet / the splat / the one-shot strand; the passive
     * Drool1 partner never draws), so the buffer count IS the bound
     * (500 = MAP1_S05's MAP_PARTICLE_COUNT_MAX, the larger of the two). */
    int nDroolCap = 0;
    if (R->drool && R->drool->enabled)
        nDroolCap += DROOL_COUNT_MAX_S05;
    /* W149: the UFO headroom — the family's exact worst case (each live
     * type-35 slot emits FOUR quads, ufo.c:99-153; the live slot count is
     * bounded by the emitter set — 15 on MAP6_S02, one live per saucer at
     * the engine's own steady state: the tick's head-free + the collect's
     * field_A = 0 keep it there) = 15 * 4 = 60. */
    int nUfoCap = 0;
    if (R->ufo && R->ufo->enabled)
        nUfoCap += 60;
    /* W181 (S6): the blood headroom — the family's realistic engine
     * worst case: the sprays (<= BLOOD_COUNT_MAX live, FOUR stacked
     * quads each, func_80060044:1337-1364) + the splats (<= the splat
     * buffer's 150, THREE quads each, func_800611C0:1731-1745) + the
     * pools (the corpus's own concurrent max is 3 — HP1F03's case-0
     * triple; 8 slots of headroom x the 16 lattice cells x 3 quads,
     * func_80062708:2008-2105). */
    int nBloodCap = 0;
    if (R->blood && R->blood->enabled) {
        nBloodCap += BLOOD_COUNT_MAX * 4 + BLOOD_SPLAT_COUNT * 3 + 8 * 48;
        /* W233 (families 4-6): the weapon families ride the SAME blood
         * buffer — the realistic worst case: 16 concurrent flash slots
         * x 6 sub-flash quads (func_80063A50's k loop) + 16 smoke
         * slots x the 2-quad lit pair (func_80064334 :2559-2589) + 8
         * one-frame rings = 136. */
        nBloodCap += 16 * 6 + 16 * 2 + 8;
    }
    /* V45 B2-F1 (AUDIT_V45_B2.md F1; VERIFY_V45_V1.md finding 1): the
     * glass + TV headroom the W77/W89 accounting missed. Glass emits
     * ONE entry per live shard (the kind-7 collect below, loop bound
     * only by the FULL cap) up to GLASS_COUNT_MAP0_S01=300 (the cafe
     * overlay; MAP7_S01 is 250 — reserve the max); the TV paint adds
     * up to 24 (tvq[24], sh_tvpaint_collect's maxTvq). Both previously
     * rode the OTHER families' unused reserves — glass consumed
     * nQuadMax's own headroom 1:1, leaving the mesh collect to write
     * past the malloc on a full-family scene; TV rode the +65 zone
     * slack. Added ONLY while the family is present, the acid/smoke
     * pattern above (the family-less rooms keep the cap byte-for-byte). */
    int nGlassTvCap = 0;
    if (R->glass && R->glass->enabled)
        nGlassTvCap += GLASS_COUNT_MAP0_S01;
    if (sc->sh1x.tvp.hasTv)
        nGlassTvCap += 24;              /* tvq[24] — TV_SCREENS x gated anims */
    /* W89 (item 3): +112 for the water-FX OT entries (40 kind-8 ripple
     * quads + 72 kind-9 sheet quads = the g_fxWater/g_fxSheet caps). */
    PostEnt *post = (PostEnt *)malloc(sizeof(PostEnt) *
                                      (size_t)(nQuadMax + WEATHER_PARTICLE_COUNT_MAX + FIRE_COUNT_MAX +
                                               nAcidSmokeCap + nDroolCap + nUfoCap +
                                               nBloodCap +
                                               nGlassTvCap + 65 + 112));
    int nPostCap = nQuadMax + WEATHER_PARTICLE_COUNT_MAX + FIRE_COUNT_MAX +
                   nAcidSmokeCap + nDroolCap + nUfoCap + nBloodCap +
                   nGlassTvCap + 65 + 112;
    int nPost = 0, seq = 0;
    int nFlake = 0;
    const Snow *S = R->snow;
    int snowScale = fb->w / 320; if (snowScale < 1) snowScale = 1;

    /* ---- v43 (E-16-2): the TV paint quads (func_800D88C8) — collected
     * FIRST, before the weather flakes and the mesh quads. The engine's
     * add order is the map update's TV prims — game_sys_states.c:153-156
     * runs g_MapOverlayHdr.func_44 (map4_s03/header.c:54 = func_800DA3E0
     * -> func_800D7718 at map4_s03.c:1782 -> func_800D88C8's AddPrims)
     * BEFORE the weather particle update (:168) and WorldGfx_Draw's mesh
     * quads (:186). On an OT bucket tie the LIFO walk draws first-added
     * LAST (on top), so the engine puts the TV paint OVER colliding
     * flakes. The v36 form collected the flakes first (seq order flakes
     * -> TV -> mesh), inverting the tie layering: a flake whose depth
     * landed in the same 1/8-Q8 bucket as a screen's max corner showed
     * as a bright blip ON the TV image — the engine hides it behind the
     * opaque quad. Seq order is now TV -> flakes -> mesh.             */
    TvQuad tvq[24];
    int nTvq = 0;
    if (R->dbgItem < 0) {
        sh_tvpaint_collect(gteViewP, &sc->sh1x, &viewProj, &view, fb, R,
                           post, &nPost, &seq, tvq, &nTvq, 24,
                           nQuadMax + WEATHER_PARTICLE_COUNT_MAX + 1);
    }

    /* W207 (ENDSNOW): the MAP7_S03 draw gate — the engine's weather draw
     * IS WeatherParticle_Update (particle.c:625/:1405-1410, called only
     * from the SystemUpdate default arm), and GameState_InGame_Update
     * skips the per-tick call on MapIdx_MAP7_S03 entirely (game_sys_
     * states.c:166-169): on the endings map NOTHING draws the seeded
     * bank until the END drivers' own pre-switch pair arms the window
     * (map7_s03_3.c:7258-7266/:7665-7673). sh1_weather_draw_on is that
     * law (the sync's tick gate + this draw gate — the frozen boot bank
     * must not render while the map is dormant). */
    if (S && S->enabled && sh1_weather_draw_on(S) &&
        R->dbgItem < 0) {
        for (int i = 0; i < S->addedCount &&
                        i < WEATHER_PARTICLE_COUNT_MAX; i++) {
            const SnowPart *p = &S->p[i];
            if (p->hide) continue;               /* engine: type_1F >= 240  */
            if (p->state == 0) continue;         /* Spawn state not drawn   */
            /* world pos: engine x/z are camera-relative to the box origin;
             * y is engine-absolute (y-down, 0 = room floor datum) -> glTF
             * y-up: glTF_y = datumM - engine_y (datum = the walkway the
             * camera track runs on — engine y=0, see AUDIT.md).
             * V44 (D-2 companion): snapped to the Q8 lattice FIRST — the
             * engine projects particlePosQ8 = Q12_TO_Q8(pos) (>>4), never
             * the raw Q12 (see sh_particle_pos_q8_snap)                    */
            float wx = sh_particle_pos_q8_snap((float)(S->boxX + p->pos[0])) * (1.0f / 4096.0f);
            float wy = S->datumM - sh_particle_pos_q8_snap((float)(p->pos[1])) * (1.0f / 4096.0f);
            float wz = sh_particle_pos_q8_snap((float)(S->boxZ + p->pos[2])) * (1.0f / 4096.0f);
            /* W80-a3: the flake center — the console's own rtps
             * (particle.c:2562-2588 — Particle_SnowDraw's GTE chain:
             * Q12_TO_Q8(pos), gte_ldv0, gte_rtps, gte_stsxy,
             * gte_stszotz; W142: re-pointed from 2024-2032, which is the
             * identical chain inside func_800CD8E8, the FIRE-family draw)
             * with the world view matrix
             * (particle.c:879-885): the integer SXY2 center-relative +
             * the Q8 SZ3; NO cw/depth guard (the engine has none — the
             * zHalf bucket cull below is its own test; a behind-camera
             * flake is SZ3 = 0 -> zHalf = 0 -> dropped there). The float
             * path keeps its guards + the ps1 snap. */
            float sx, sy, depth;
            if (gteViewP) {
                int32_t sx2, sy2, sz3;
                gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, wx, wy, wz);
                sx = (GTE_SCREEN_CX + (float)sx2) * R->enginePixScale;
                sy = (GTE_SCREEN_CY + (float)sy2) * R->enginePixScaleY;
                depth = (float)sz3 * (1.0f / 256.0f);
            } else {
            float cx = viewProj.m[0]*wx + viewProj.m[4]*wy + viewProj.m[8]*wz  + viewProj.m[12];
            float cy = viewProj.m[1]*wx + viewProj.m[5]*wy + viewProj.m[9]*wz  + viewProj.m[13];
            float cw = viewProj.m[3]*wx + viewProj.m[7]*wy + viewProj.m[11]*wz + viewProj.m[15];
            if (cw <= 1e-6f) continue;
            float vz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
            depth = -vz;
            if (depth <= 0.05f) continue;
            float ndcX = cx / cw, ndcY = cy / cw;
            sx = (ndcX + 1.0f) * 0.5f * (float)fb->w;
            sy = (1.0f - (ndcY + 1.0f) * 0.5f) * (float)fb->h;
            if (R->opts.ps1)
                gte_snap_screen(&sx, &sy, R->enginePixScale, R->enginePixScaleY);
            }

            /* GTE: SZ = Q8 view depth (256/m); OTZ (stszotz) = SZ>>2 = 64/m.
             * V44 (D-2): every step of the engine chain TRUNCATES —
             * Q12_TO_Q8 >>4 (fixed_point.h:399), PushSZ(z>>12) (swanstation
             * gte.cpp:659), gte_stszotz sra 2 (inline_o.h:883-889),
             * zScreenStart >>= 1 (particle.c:2601). The old +0.5 rounded
             * ~50% of flakes one otz step near (zHalf bucket ties vs mesh
             * quads, the fog term one step farther, the cull/tier/clut
             * edges flipping one step early).                             */
            int otz = (int)floorf(depth * 64.0f);
            /* The flake prim color — decomp particle.c:2590-2599, BOTH
             * branches: D_800C39A0 == 1||4 grades ONE channel (SnowColor.r
             * minus the fog term -> gray); every OTHER drawCase carries
             * the FULL WorldEnv SnowColor r/g/b — the COLORED path (e.g.
             * ER03FD {9,9} field_16=3 -> drawCase 3 -> {64,32,16} amber).
             * v4: SnowColor = func_8003EDB8 = field_1C[isFlashlightOn]
             * .field_21 (the slot by flashlight BOOLEAN — instant flip,
             * NOT blended).
             * Engine stores into u8 — the ==1||4 subtraction can wrap
             * past ~13.7m; exact u8 semantics kept (1px additive far
             * flakes — engine behaviour, see AUDIT.md).                    */
            int primR, primG, primB;
            if (S->drawCase == 1 || S->drawCase == 4) {
                int snowBase = R->env ? sh_env_snow_base(R->env)[0]
                                      : SNOW_PRIM_BASE;
                int prim = (int)((unsigned)(snowBase -
                              (engine_fog_80055A50(R->fog, otz) >> 2)) & 0xFFu);
                primG = primB = primR = prim;
            } else {
                /* particle.c:2594-2599 — the colored path verbatim: full
                 * SnowColor r/g/b, no fog term. SNOW_PRIM_BASE fallback =
                 * WORLD_ENV_PRESETS[1].snowColor {48,48,48} (all-equal —
                 * the no-env boot is gray either way).                    */
                const uint8_t *snowCol = R->env ? sh_env_snow_base(R->env)
                                               : NULL;
                primR = snowCol ? snowCol[0] : SNOW_PRIM_BASE;
                primG = snowCol ? snowCol[1] : SNOW_PRIM_BASE;
                primB = snowCol ? snowCol[2] : SNOW_PRIM_BASE;
            }
            int zHalf = otz >> 1;
            if (p->state >= 2) {
                if (p->state < 31) {
                    primR -= (primR * (int)p->state) >> 5;  /* resting fade  */
                    primG -= (primG * (int)p->state) >> 5;
                    primB -= (primB * (int)p->state) >> 5;
                    primR &= 0xFF; primG &= 0xFF; primB &= 0xFF; /* engine u8 */
                } else {
                    continue;              /* engine resets state and returns */
                }
            }
            if (!(zHalf > 32 && zHalf < 2047)) continue;
            int size, u0t, clutRow;
            if (zHalf < 64)        { size = 4; u0t = 3; clutRow = 96; }               /* near */
            else if (zHalf >= 256) { size = 1; u0t = 0; clutRow = 103; }              /* far  */
            else                   { size = 3; u0t = 0; clutRow = 96 + (zHalf >> 5); }/* mid  */
            PostEnt pe;
            pe.bucket = zHalf; pe.seq = seq++; pe.kind = 1; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
            pe.fd.sx = (int)sx; pe.fd.sy = (int)sy;
            pe.fd.sizePx = size * snowScale;
            pe.fd.u0t = u0t; pe.fd.clutRow = clutRow;
            pe.fd.primR = primR; pe.fd.primG = primG; pe.fd.primB = primB;
            pe.fd.depth = depth;
            post[nPost++] = pe; nFlake++;

            /* FOGPOC_SNOWDUMP: debug — flake world/screen/occlusion state */
            if (R->snowDump) {
                int px = (int)sx, py = (int)sy;
                int occ = (px < 0 || px >= fb->w || py < 0 || py >= fb->h)
                          ? -1 : (fd_depth_ge_z(depth, fb, px, py) ? 1 : 0);
                fprintf(R->snowDump,
                        "flake i=%d state=%d wx=%.3f wy=%.3f wz=%.3f sx=%d sy=%d "
                        "depth=%.3f otz=%d clut=%d prim=%d,%d,%d occ=%d\n",
                        i, p->state, wx, wy, wz, px, py, depth, otz, clutRow,
                        primR, primG, primB, occ);
            }
        }

        /* ---- v8: collect the visible RAIN (Particle_RainDraw, pure
         * render) — the pass-1 bank [addedCount, +addedCount1) ---- */
        for (int i = S->addedCount;
             i < S->addedCount + S->addedCount1 &&
             i < WEATHER_PARTICLE_COUNT_MAX; i++) {
            const SnowPart *p = &S->p[i];
            if (p->state == 0) continue;          /* Spawn state not drawn  */
            /* world positions — engine Q12, y-down; glTF y = datum - y.
             * pos = the streak HEAD (position0_0), pos1 = the TAIL.
             * V44 (D-2 companion): Q8 lattice snap first (the engine pro-
             * jects sp20/sp28 = Q12_TO_Q8(position1/position0), never the
             * raw Q12 — see sh_particle_pos_q8_snap)                        */
            float hx = sh_particle_pos_q8_snap((float)(S->boxX + p->pos[0])) * (1.0f / 4096.0f);
            float hy = S->datumM - sh_particle_pos_q8_snap((float)(p->pos[1])) * (1.0f / 4096.0f);
            float hz = sh_particle_pos_q8_snap((float)(S->boxZ + p->pos[2])) * (1.0f / 4096.0f);
            float tx = sh_particle_pos_q8_snap((float)(S->boxX + p->pos1[0])) * (1.0f / 4096.0f);
            float ty = S->datumM - sh_particle_pos_q8_snap((float)(p->pos1[1])) * (1.0f / 4096.0f);
            float tz = sh_particle_pos_q8_snap((float)(S->boxZ + p->pos1[2])) * (1.0f / 4096.0f);
            /* project the TAIL first (the engine's first rtps — its OTZ
             * becomes the depth), then the HEAD. W80-a3: with G both are
             * the console's own rtps pair (particle.c:2780-2795 — the
             * two gte_ldv0/gte_rtps/gte_stsxy of the streak; NO cw/
             * depth guard: the engine's own per-branch zHalf culls below
             * are the tests, SZ3 = 0 -> zHalf = 0 -> dropped). The float
             * path keeps its guards + the ps1 snap. */
            float tsx, tsy, hsx, hsy, tDepth, hDepth;
            if (gteViewP) {
                int32_t sx2, sy2, sz3;
                gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, tx, ty, tz);
                tsx = (GTE_SCREEN_CX + (float)sx2) * R->enginePixScale;
                tsy = (GTE_SCREEN_CY + (float)sy2) * R->enginePixScaleY;
                tDepth = (float)sz3 * (1.0f / 256.0f);
                gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, hx, hy, hz);
                hsx = (GTE_SCREEN_CX + (float)sx2) * R->enginePixScale;
                hsy = (GTE_SCREEN_CY + (float)sy2) * R->enginePixScaleY;
                hDepth = (float)sz3 * (1.0f / 256.0f);
            } else {
            float tcx = viewProj.m[0]*tx + viewProj.m[4]*ty + viewProj.m[8]*tz  + viewProj.m[12];
            float tcy = viewProj.m[1]*tx + viewProj.m[5]*ty + viewProj.m[9]*tz  + viewProj.m[13];
            float tcw = viewProj.m[3]*tx + viewProj.m[7]*ty + viewProj.m[11]*tz + viewProj.m[15];
            float hcx = viewProj.m[0]*hx + viewProj.m[4]*hy + viewProj.m[8]*hz  + viewProj.m[12];
            float hcy = viewProj.m[1]*hx + viewProj.m[5]*hy + viewProj.m[9]*hz  + viewProj.m[13];
            float hcw = viewProj.m[3]*hx + viewProj.m[7]*hy + viewProj.m[11]*hz + viewProj.m[15];
            if (tcw <= 1e-6f || hcw <= 1e-6f) continue;
            float tvz = view.m[2]*tx + view.m[6]*ty + view.m[10]*tz + view.m[14];
            float hvz = view.m[2]*hx + view.m[6]*hy + view.m[10]*hz + view.m[14];
            tDepth = -tvz; hDepth = -hvz;
            if (tDepth <= 0.05f || hDepth <= 0.05f) continue;
            tsx = ((tcx / tcw) + 1.0f) * 0.5f * (float)fb->w;
            tsy = (1.0f - ((tcy / tcw) + 1.0f) * 0.5f) * (float)fb->h;
            hsx = ((hcx / hcw) + 1.0f) * 0.5f * (float)fb->w;
            hsy = (1.0f - ((hcy / hcw) + 1.0f) * 0.5f) * (float)fb->h;
            if (R->opts.ps1)
                gte_snap_screen(&tsx, &tsy, R->enginePixScale, R->enginePixScaleY),
                gte_snap_screen(&hsx, &hsy, R->enginePixScale, R->enginePixScaleY);
            }
            /* GTE SZ = Q8 view depth; OTZ (stszotz) = SZ>>2 -> 64/m; the
             * engine's STREAK/DRIP depth comes from the FIRST projection
             * (the tail); the SPLASH overrides bucket/clut/depth with its
             * own corner-0 projection below (particle.c:2907-2932).
             * V44 (D-2): the chain truncates — no +0.5 (snow note above);
             * particle.c:2785 gte_stszotz then :2809 depth >>= 1.
             * v43 (E-11-3/E-16-3): the cull is PER-BRANCH on each branch's
             * OWN depth (engine :2813 streak / :2993 splash / :3084 drip) —
             * NOT a shared gate                        */
            int otz = (int)floorf(tDepth * 64.0f);
            int zHalf = otz >> 1;
            /* clut: far 0x1A30 (row 104) / mid rows 104+(depth>>5) */
            int clutRow = (zHalf > 63 && zHalf < 256)
                              ? 104 + (zHalf >> 5) : 104;
            PostEnt pe;
            memset(&pe, 0, sizeof(pe));
            pe.bucket = zHalf; pe.seq = seq++; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
            if (p->state == 1) {
                /* ---- falling streak (Particle_RainDraw state 1) ---- */
                /* engine :2813 — cull on the TAIL depth (first rtps)    */
                if (!(zHalf > 32 && zHalf < 2047)) continue;
                int r, g, b;
                if (S->drawCase == 1 || S->drawCase == 4) {
                    /* color = E325C.r - (func_80055A50(OTZ) >> 5), u8 wrap */
                    int base = R->env ? sh_env_rain_base(R->env)[0] : 14;
                    r = g = b = (int)((unsigned)(base -
                        (engine_fog_80055A50(R->fog, otz) >> 5)) & 0xFFu);
                } else {
                    /* particle.c:2796-2806 — the non-(1||4) drawCase carries
                     * the live RainColor r/g/b, EXCEPT the SEWER compiles:
                     * #if defined(MAP5_S00) || defined(MAP6_S03)
                     *     r = (g_WorldEnv_RainColor.r * 3) >> 1;   (per ch)
                     * — the 1.5x streak (u8 locals particle.c:2731-2733:
                     * int promotion, >>1, u8 store wrap & 0xFF). Runtime-
                     * gated by the SAME W132-C1/#962 sewer flag as the
                     * gravity/density/spawn/movement laws (S->sewerRain =
                     * the boot's envOverlay MAP5_S00/MAP6_S03 pair,
                     * sh1_main.c:7151-7153 the definition + :7178 the write). Generic compiles: the raw
                     * channel, byte-identical to the pre-fix form.        */
                    const uint8_t *base = R->env ? sh_env_rain_base(R->env)
                                                 : /* field_25 default */ NULL;
                    r = base ? base[0] : 14;
                    g = base ? base[1] : 14;
                    b = base ? base[2] : 30;
                    if (S->sewerRain) {  /* the (x*3)>>1 sewer variant */
                        r = ((r * 3) >> 1) & 0xFF;
                        g = ((g * 3) >> 1) & 0xFF;
                        b = ((b * 3) >> 1) & 0xFF;
                    }
                }
                pe.kind = 2;
                pe.rfd.x0 = (int)tsx; pe.rfd.y0 = (int)tsy;  /* tail */
                pe.rfd.x1 = (int)hsx; pe.rfd.y1 = (int)hsy;  /* head */
                pe.rfd.clutRow = clutRow;
                pe.rfd.primR = r; pe.rfd.primG = g; pe.rfd.primB = b;
                pe.rfd.depth = tDepth;
                post[nPost++] = pe; nFlake++;
            } else if (p->type == 2 || p->type == 242) {
                /* ---- landing splash (type 2/242, state 2..16) ---- */
                if (p->state >= 17) continue;
                /* sp64: the splash growth rate — the tier snapshotted at
                 * the HEAD of snow_tick (engine particle.c:839-854,
                 * PRE-ramp: tier of E32D0 after the previous tick's ramp,
                 * 1393-1394 — not the current post-ramp intensity)       */
                int sp64 = S->sp64;
                int c = p->state << sp64;         /* the Q12 corner radius */
                /* the 4 ground corners: (x-c,y,z-c) (x-c,y,z+c)
                 * (x+c,y,z-c) (x+c,y,z+c) — projected                    */
                int cx[4], cy[4];
                int ok = 1;
                float cDepth = 0.0f;   /* corner-0 view depth (1st rtps)  */
                static const int sgn[4][2] = { {-1,-1}, {-1,1}, {1,-1}, {1,1} };
                for (int k = 0; k < 4; k++) {
                    /* V44 (D-2 companion): the engine projects the corners
                     * as Q12_TO_Q8(position0.vx -/+ colorComp) etc.
                     * (particle.c:2907-2921) — snap the corner Q12 to the
                     * Q8 lattice first (see sh_particle_pos_q8_snap).
                     * W80-a3: with G each corner is the console's own
                     * rtps (the engine's 4 gte_ldv0/gte_rtps/gte_stsxy,
                     * particle.c:2907-2932) — NO per-corner cw guard (the
                     * engine's cull is the corner-0 zHalf test below);
                     * the float path keeps its guards + the ps1 snap. */
                    float wx = sh_particle_pos_q8_snap((float)(S->boxX + p->pos[0] + sgn[k][0] * c)) * (1.0f / 4096.0f);
                    float wy = hy;   /* the engine uses pos.vy for all 4 */
                    float wz = sh_particle_pos_q8_snap((float)(S->boxZ + p->pos[2] + sgn[k][1] * c)) * (1.0f / 4096.0f);
                    if (gteViewP) {
                        int32_t sx2, sy2, sz3;
                        gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, wx, wy, wz);
                        if (k == 0)
                            cDepth = (float)sz3 * (1.0f / 256.0f);
                        cx[k] = (int)((GTE_SCREEN_CX + (float)sx2)
                                      * R->enginePixScale);
                        cy[k] = (int)((GTE_SCREEN_CY + (float)sy2)
                                      * R->enginePixScaleY);
                        continue;
                    }
                    if (k == 0) {
                        /* v43 (E-11-3/E-16-3) engine :2911-2919 — corner 0
                         * is the splash's FIRST rtps; its stszotz is the
                         * splash's depth (NOT the streak tail). Computed
                         * from the Q8-SNAPPED corner (the engine's rtps
                         * input is Q12_TO_Q8(position0.vx - colorComp))    */
                        float cvz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
                        cDepth = -cvz;
                    }
                    float ccx = viewProj.m[0]*wx + viewProj.m[4]*wy + viewProj.m[8]*wz  + viewProj.m[12];
                    float ccy = viewProj.m[1]*wx + viewProj.m[5]*wy + viewProj.m[9]*wz  + viewProj.m[13];
                    float ccw = viewProj.m[3]*wx + viewProj.m[7]*wy + viewProj.m[11]*wz + viewProj.m[15];
                    if (ccw <= 1e-6f) { ok = 0; break; }
                    float psx2 = ((ccx / ccw) + 1.0f) * 0.5f * (float)fb->w;
                    float psy2 = (1.0f - ((ccy / ccw) + 1.0f) * 0.5f) * (float)fb->h;
                    if (R->opts.ps1)
                        gte_snap_screen(&psx2, &psy2, R->enginePixScale, R->enginePixScaleY);
                    cx[k] = (int)psx2;
                    cy[k] = (int)psy2;
                }
                if (!ok) continue;
                /* v43 (E-11-3/E-16-3): engine :2932/:2993/:2999-3005/:3042 —
                 * the splash's OT bucket, CLUT row and occlusion depth come
                 * from CORNER 0 (its own first rtps), never the streak tail;
                 * the quantization TRUNCATES (V44 D-2 — no +0.5 in the SZ
                 * chain) */
                otz = (int)floorf(cDepth * 64.0f);
                zHalf = otz >> 1;
                if (!(zHalf > 32 && zHalf < 2047)) continue;
                clutRow = (zHalf > 63 && zHalf < 256)
                              ? 104 + (zHalf >> 5) : 104;
                pe.bucket = zHalf;   /* engine :3042 — addPrim at corner-0 depth */
                /* color = 0x80 - (c >> (sp64-3)); drawCase 2/6 + flashlight
                 * -> r = color*2; then the state fade r -= r*state>>4    */
                int cc = c >> (sp64 - 3);
                int color = 0x80 - cc;
                int r = color, g = color, b = color;
                if (S->drawCase == 2 || S->drawCase == 6) {
                    if (R->env && R->env->isFlashlightOn) r = color * 2;
                }
                r -= (r * (int)p->state) >> 4;
                g -= (g * (int)p->state) >> 4;
                b -= (b * (int)p->state) >> 4;
                r &= 0xFF; g &= 0xFF; b &= 0xFF;   /* setRGB0 u8 semantics */
                pe.kind = 3;
                pe.rfd.x0 = cx[0]; pe.rfd.y0 = cy[0];
                pe.rfd.x1 = cx[1]; pe.rfd.y1 = cy[1];
                pe.rfd.x2 = cx[2]; pe.rfd.y2 = cy[2];
                pe.rfd.x3 = cx[3]; pe.rfd.y3 = cy[3];
                pe.rfd.clutRow = clutRow;
                pe.rfd.primR = r; pe.rfd.primG = g; pe.rfd.primB = b;
                pe.rfd.depth = cDepth;
                post[nPost++] = pe; nFlake++;
            } else {
                /* ---- type 3: the roof/puddle DRIP streak ---- */
                if (p->state >= 49) continue;
                /* engine :3084 — cull on the TAIL depth (first rtps)    */
                if (!(zHalf > 32 && zHalf < 2047)) continue;
                int cc = (p->state < 31) ? (int)p->state : 0x20;
                pe.kind = 4;
                pe.rfd.x0 = (int)tsx; pe.rfd.y0 = (int)tsy;  /* tail */
                pe.rfd.x1 = (int)hsx; pe.rfd.y1 = (int)hsy + 1; /* y1++ */
                pe.rfd.clutRow = clutRow;
                pe.rfd.primR = cc; pe.rfd.primG = cc; pe.rfd.primB = cc + 0x18;
                pe.rfd.depth = tDepth;
                post[nPost++] = pe; nFlake++;
            }
        }
        if (R->snowDump) fprintf(R->snowDump, "frame end nFlake=%d\n", nFlake);
    }

    /* W89 (item 3 of the W88 §9 list): the water-FX collect — the
     * engine adds this family in func_8005E89C (game_sys_states.c:184,
     * right after the weather update at :168): the map5_s00 waterRipple
     * rides the map-overlay func_90 slot (env_effects.c:639, case 32 ->
     * func_800CB25C), the school-water sheets + the waterfall droplets
     * ride the water.c drawers (water.c:439/:698) of the same dispatch
     * — so on an OT bucket tie the LIFO walk draws the LATER-AddPrim'd
     * weather/mesh prims FIRST (below) and the water fx LAST (on top),
     * exactly like the engine's AddPrim chain order (first-added draws
     * last = on top — postent_cmp's seq DESC, the TV comment above).
     * The v26 form painted this family AFTER the whole walk through
     * per-pixel fb->z gates; it now rides the walk at the engine's
     * biased water buckets (see fx_emit_water/fx_emit_sheet). Within
     * func_8005E89C the dispatch order is the room's effect-list order
     * (env_effects.c:560-653); no corpus room carries both water and
     * fire, so the water/fire interleave below never ties in practice. */
    if (R->dbgItem < 0) {
        sh1x_water_fx_collect(fb, R, cam, post, &nPost, &seq, nPostCap);
    }

    /* ---- W77: collect the FIRE family (fire.c func_64 / func_68, the
     * projection + size + OT half of the fused advance/draw). The engine
     * adds these prims in func_8005E89C AFTER the weather particle update
     * and BEFORE WorldGfx_Draw's mesh quads (game_sys_states.c:171, 184-189),
     * so the seq order is TV -> flakes -> water -> fire -> mesh. Projection: the
     * particle world Q12 snaps to the Q8 lattice first (the engine's
     * gte_ldv0 input is Q12_TO_Q8(sp12C) — sh_particle_pos_q8_snap), the
     * center snaps on the GTE integer grid (gte_snap_screen), SZ = stsz =
     * the Q8 view depth, OT bucket SZ>>3 (org[field_13C >> 3] — the mesh
     * bucket space), the culls verbatim: SZ <= 0, SZ>>3 >= ORDERING_TABLE_
     * SIZE, |sxy - center| > 200 / 160 (the engine's sXY is center-relative:
     * OFX=OFY=0 on the world path). ---- */
    int nFireCand = 0, nFireCull = 0;
    if (R->fire && R->fire->enabled && R->dbgItem < 0) {
        const Fire *F = R->fire;
        float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
        float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
        for (int i = 0; i < F->count && nPost < nPostCap; i++) {
            const FirePart *p = &F->p[i];
            if (p->drawSkip) continue;                 /* engine: return 0 */
            if (p->state < 8 || p->state > 11) continue;
            float wx = sh_particle_pos_q8_snap((float)p->wx) * (1.0f / 4096.0f);
            float wy = -sh_particle_pos_q8_snap((float)p->vy) * (1.0f / 4096.0f);
            float wz = -sh_particle_pos_q8_snap((float)p->wz) * (1.0f / 4096.0f);
            /* W80-a3: with G the center is the console's own rtps
             * (fire.c:280-284/:396-400 — gte_ldv0/gte_rtps/gte_stsxy/
             * gte_stsz, then the SZ<=0 / SZ>>3>=OT / |sxy|>200,160 culls
             * verbatim) — the integer SXY2 + the Q8 SZ3 feed the culls
             * directly (no cw/depth guard: SZ3 = 0 fails the SZ <= 0
             * cull itself); the float path keeps its guards + the ps1
             * snap. */
            float sx, sy, depth;
            int ex, ey, rx, ry, SZ;
            if (gteViewP) {
                int32_t sx2, sy2, sz3;
                gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, wx, wy, wz);
                ex = (int)GTE_SCREEN_CX + sx2;   /* absolute engine px  */
                ey = (int)GTE_SCREEN_CY + sy2;
                rx = sx2; ry = sy2;               /* center-relative    */
                sx = (float)ex * scaleX;
                sy = (float)ey * scaleY;
                SZ = sz3;
                depth = (float)sz3 * (1.0f / 256.0f);
            } else {
            float cx = viewProj.m[0]*wx + viewProj.m[4]*wy + viewProj.m[8]*wz  + viewProj.m[12];
            float cy = viewProj.m[1]*wx + viewProj.m[5]*wy + viewProj.m[9]*wz  + viewProj.m[13];
            float cw = viewProj.m[3]*wx + viewProj.m[7]*wy + viewProj.m[11]*wz + viewProj.m[15];
            if (cw <= 1e-6f) continue;
            float vz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
            depth = -vz;
            if (depth <= 0.05f) continue;
            sx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
            sy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
            if (R->opts.ps1)
                gte_snap_screen(&sx, &sy, R->enginePixScale, R->enginePixScaleY);
            /* the GTE integer sXY (absolute engine px) and its
             * center-relative form (the fire culls compare the latter) */
            ex = (int)floorf(sx / scaleX);
            ey = (int)floorf(sy / scaleY);
            rx = ex - 160; ry = ey - 112;
            SZ = (int)floorf(depth * 256.0f);     /* gte_stsz: Q8 depth */
            }
            nFireCand++;
            if (SZ <= 0 || (SZ >> 3) >= FIRE_OT_SIZE) { nFireCull++; continue; }
            if (rx > 200 || rx < -200 || ry > 160 || ry < -160) { nFireCull++; continue; }

            PostEnt pe;
            memset(&pe, 0, sizeof(pe));
            pe.bucket = SZ >> 3; pe.seq = seq++; pe.kind = 7; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
            FireDraw *fd = &pe.fdraw;
            fd->depth = depth;
            fd->primR = p->primR; fd->primG = p->primG; fd->primB = p->primB;
            if (p->kind == 0 || p->kind == 1) {
                /* ---- func_64 (states 8 / 10): the centered square ---- */
                int var_s1 = (p->kind == 0 && !p->smallSize)
                           ? (int)(F->sD8 / SZ)               /* field_D8 / SZ   */
                           : (int)((F->s2C * 4) / SZ);        /* field_2C*4 / SZ — the W233 live
                                                          * per-tick scratch (fire.c:292-295
                                                          * reads ptr->field_0.field_2C, the
                                                          * env_effects.c:410 geom screen) */
                if (var_s1 < 2) var_s1 = 2;                   /* MAX(var_s1, 2)  */
                int hc = (var_s1 + 1) >> 1;                  /* halfSizeCeil    */
                int hf = -(var_s1 >> 1);                      /* halfSizeFloor   */
                /* fire.c:309-312 packed-s32 corner additions: a low-16-bit
                 * vx carry/borrow propagates +/-1 into high-16-bit vy when
                 * rx + dx crosses 0 (func_68 uses separate setXY*Fast). */
                uint32_t base = (uint32_t)(uint16_t)rx | ((uint32_t)(uint16_t)ry << 16);
                uint32_t p0 = base + (uint32_t)hc + ((uint32_t)hc << 16);
                uint32_t p1 = base + (uint32_t)hf + ((uint32_t)hc << 16);
                uint32_t p2 = base + (uint32_t)hc + ((uint32_t)hf << 16);
                uint32_t p3 = base + (uint32_t)hf + ((uint32_t)hf << 16);
                int c0x = 160 + (int16_t)(p0 & 0xFFFFu), c0y = 112 + (int16_t)(p0 >> 16);
                int c1x = 160 + (int16_t)(p1 & 0xFFFFu), c1y = 112 + (int16_t)(p1 >> 16);
                int c2x = 160 + (int16_t)(p2 & 0xFFFFu), c2y = 112 + (int16_t)(p2 >> 16);
                int c3x = 160 + (int16_t)(p3 & 0xFFFFu), c3y = 112 + (int16_t)(p3 >> 16);
                fd->x0 = (int)floorf((float)c0x * scaleX); fd->y0 = (int)floorf((float)c0y * scaleY);
                fd->x1 = (int)floorf((float)c1x * scaleX); fd->y1 = (int)floorf((float)c1y * scaleY);
                fd->x2 = (int)floorf((float)c2x * scaleX); fd->y2 = (int)floorf((float)c2y * scaleY);
                fd->x3 = (int)floorf((float)c3x * scaleX); fd->y3 = (int)floorf((float)c3y * scaleY);
                if (p->kind == 1) {
                    /* state 10 puff: u 0..7 v 120..127, clut 0x24E (row 1),
                     * tpage 0x4D -> ABR-2 */
                    fd->u0 = 0;  fd->v0 = 0;  fd->u1 = 7;  fd->v1 = 0;
                    fd->u2 = 0;  fd->v2 = 7;  fd->u3 = 7;  fd->v3 = 7;
                    fd->clutRow = 1; fd->ablend = 2;
                } else {
                    /* the flame tiers: field_B < 2 -> u 0..63 v 128..191
                     * (tpage 0x6D); == 2 -> u 64..127 v 128..191 (0x6D);
                     * >= 3 -> tpage 0x6D u 64..127 v 192..255 = sheet
                     * u 64..127 v 72..135 (W76-a5: SAME column as flameB,
                     * one band lower — the u1 store's tpage word is 0x006D
                     * in both branches, fire.c:178-181; the sheet needs
                     * only 128 wide, the rest is dead space). clut 0x20E
                     * (row 0), ABR-3. */
                    int u0 = p->tier >= 1 ? 64 : 0;
                    int v0 = p->tier == 2 ? 72 : 8;
                    fd->u0 = u0;     fd->v0 = v0;
                    fd->u1 = u0 + 63; fd->v1 = v0;
                    fd->u2 = u0;     fd->v2 = v0 + 63;
                    fd->u3 = u0 + 63; fd->v3 = v0 + 63;
                    fd->clutRow = 0; fd->ablend = 3;
                }
            } else {
                /* ---- func_68 (states 9 / 11): the 2*var_s1 square or 1x1 ---- */
                /* fire.c:419: (field_144 * field_2C) / field_13C — the W233 live
                 * per-tick scratch (env_effects.c:410's gte_ReadGeomScreen),
                 * not the 224 constant */
                int var_s1 = (int)((int64_t)p->sizeNum * F->s2C / SZ);
                int ax = 160 + rx, ay = 112 + ry;
                int c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y;
                if (var_s1 != 0) {
                    c0x = ax - var_s1; c0y = ay - var_s1;
                    c1x = ax + var_s1; c1y = ay - var_s1;
                    c2x = ax - var_s1; c2y = ay + var_s1;
                    c3x = ax + var_s1; c3y = ay + var_s1;
                } else {
                    c0x = ax;     c0y = ay;
                    c1x = ax + 1; c1y = ay;
                    c2x = ax;     c2y = ay + 1;
                    c3x = ax + 1; c3y = ay + 1;
                }
                fd->x0 = (int)floorf((float)c0x * scaleX); fd->y0 = (int)floorf((float)c0y * scaleY);
                fd->x1 = (int)floorf((float)c1x * scaleX); fd->y1 = (int)floorf((float)c1y * scaleY);
                fd->x2 = (int)floorf((float)c2x * scaleX); fd->y2 = (int)floorf((float)c2y * scaleY);
                fd->x3 = (int)floorf((float)c3x * scaleX); fd->y3 = (int)floorf((float)c3y * scaleY);
                if (p->kind == 2) {
                    /* state 9 ember: u 0..63 v 192..255, clut 0x24E (row 1),
                     * tpage 0x4D -> ABR-2 */
                    fd->u0 = 0;  fd->v0 = 72; fd->u1 = 63; fd->v1 = 72;
                    fd->u2 = 0;  fd->v2 = 135; fd->u3 = 63; fd->v3 = 135;
                    fd->clutRow = 1; fd->ablend = 2;
                } else {
                    /* state 11 smoke: u 0..7 v 120..127, clut 0x20E (row 0),
                     * tpage 0x0D -> ABR-0 */
                    fd->u0 = 0;  fd->v0 = 0;  fd->u1 = 7;  fd->v1 = 0;
                    fd->u2 = 0;  fd->v2 = 7;  fd->u3 = 7;  fd->v3 = 7;
                    fd->clutRow = 0; fd->ablend = 0;
                }
            }
            post[nPost++] = pe; nFlake++;
            if (R->snowDump)
                fprintf(R->snowDump, "fire i=%d state=%d kind=%d tier=%d flags=%d age=%d age2=%d "
                        "vx=%d vz=%d angle=%d wx=%d wy=%d wz=%d sxy=(%d,%d) SZ=%d prim=%d,%d,%d abl=%d\n",
                        i, p->state, p->kind, p->tier, p->flags, p->age, p->age2,
                        p->vx, p->vz, p->angle, p->wx, p->vy, p->wz, rx, ry, SZ,
                        fd->primR, fd->primG, fd->primB, fd->ablend);
        }
        if (R->snowDump)
            fprintf(R->snowDump, "fire frame: live=%d candidates=%d culled=%d drawn=%d\n",
                    F->activeCount, nFireCand, nFireCull, nFireCand - nFireCull);
    }

    /* ---- W82: collect the GLASS family (glass.c sharedFunc_800CD1F8_0_s01,
     * the projection + cull + OT half of the fused advance/draw; the corners
     * were built by the tick — glass_draw_prep). The engine feeds the GTE
     * the Q12->Q8-snapped world corner (gte_ldv3c/rtpt + ldv0/rtps), takes
     * the depth as the MEAN of the four SZ (field_1C4), culls on SZ <= 0 /
     * SZ>>3 >= ORDERING_TABLE_SIZE / |corner-3 sxy| > 200 / 160 (only the
     * 4th corner — verbatim), buckets at max(SZ - 0x1800, 0) >> 3 and colors
     * the prim with func_80055A90's dpcl output (worldTintColor x fog ramp
     * at the mean depth, the 128<<5 light scale). Added AFTER the fire
     * (the same func_8005E89C slot loop, buffer order) and BEFORE the mesh
     * quads; the quad rides the fire blit with sheet 1 (GLASS.TIM, ABR-1). */
    int nGlassCand = 0, nGlassCull = 0;
    if (R->glass && R->glass->enabled && R->dbgItem < 0) {
        const Glass *Gl = R->glass;
        float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
        float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
        for (int i = 0; i < Gl->count && nPost < nPostCap; i++) {
            const GlassPart *p = &Gl->p[i];
            if (!p->draw) continue;
            int32_t sx2[4], sy2[4], sz3[4];
            int ok = 1;
            for (int c = 0; c < 4; c++) {
                /* the decomp-frame Q12 corner -> the Q8 lattice (Q12_TO_Q8,
                 * >> 4) -> the glTF point (x, -y, -z): exact multiples of
                 * 1/256, so gte_rtps_world's floorf(x * 256) recovers them */
                float gx = (float)(p->cx[c] >> 4) * (1.0f / 256.0f);
                float gy = -(float)(p->cy[c] >> 4) * (1.0f / 256.0f);
                float gz = -(float)(p->cz[c] >> 4) * (1.0f / 256.0f);
                if (gteViewP) {
                    gte_rtps_world(&sx2[c], &sy2[c], &sz3[c], gteViewP, gx, gy, gz);
                    continue;
                }
                float cx = viewProj.m[0]*gx + viewProj.m[4]*gy + viewProj.m[8]*gz  + viewProj.m[12];
                float cy = viewProj.m[1]*gx + viewProj.m[5]*gy + viewProj.m[9]*gz  + viewProj.m[13];
                float cw = viewProj.m[3]*gx + viewProj.m[7]*gy + viewProj.m[11]*gz + viewProj.m[15];
                if (cw <= 1e-6f) { ok = 0; break; }
                float vz = view.m[2]*gx + view.m[6]*gy + view.m[10]*gz + view.m[14];
                float depth = -vz;
                if (depth <= 0.05f) { ok = 0; break; }
                float sx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
                float sy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
                if (R->opts.ps1)
                    gte_snap_screen(&sx, &sy, R->enginePixScale, R->enginePixScaleY);
                sx2[c] = (int)floorf(sx / scaleX) - 160;   /* center-relative */
                sy2[c] = (int)floorf(sy / scaleY) - 112;
                sz3[c] = (int)floorf(depth * 256.0f);      /* gte_stsz: Q8     */
            }
            if (!ok) continue;
            nGlassCand++;
            int32_t szAvg = (sz3[0] + sz3[1] + sz3[2] + sz3[3]) >> 2;
            if (szAvg <= 0 || (szAvg >> 3) >= GLASS_OT_SIZE) { nGlassCull++; continue; }
            if (GLASS_ABS(sx2[3]) > 200 || GLASS_ABS(sy2[3]) > 160) { nGlassCull++; continue; }

            PostEnt pe;
            memset(&pe, 0, sizeof(pe));
            int32_t bucket = (szAvg - 0x1800) >= 0 ? (szAvg - 0x1800) >> 3 : 0;
            pe.bucket = (int)bucket; pe.seq = seq++; pe.kind = 7; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
            FireDraw *fd = &pe.fdraw;
            fd->sheet = 1;                                   /* the GLASS sheet    */
            fd->clutRow = 0;                                 /* clut 0x000E, row 0 */
            fd->ablend = 1;                                  /* tpage 0x2D ABR-1   */
            fd->depth = (float)szAvg * (1.0f / 256.0f);
            fd->x0 = (int)floorf((float)(160 + sx2[0]) * scaleX); fd->y0 = (int)floorf((float)(112 + sy2[0]) * scaleY);
            fd->x1 = (int)floorf((float)(160 + sx2[1]) * scaleX); fd->y1 = (int)floorf((float)(112 + sy2[1]) * scaleY);
            fd->x2 = (int)floorf((float)(160 + sx2[2]) * scaleX); fd->y2 = (int)floorf((float)(112 + sy2[2]) * scaleY);
            fd->x3 = (int)floorf((float)(160 + sx2[3]) * scaleX); fd->y3 = (int)floorf((float)(112 + sy2[3]) * scaleY);
            /* the 16x16 cell: column = r & 3, row = (r >> 2) & 3 */
            int gu = (p->flags & 3) * 16;
            int gv = ((p->flags >> 2) & 3) * 16;
            fd->u0 = gu;      fd->v0 = gv;
            fd->u1 = gu + 15; fd->v1 = gv;
            fd->u2 = gu;      fd->v2 = gv + 15;
            fd->u3 = gu + 15; fd->v3 = gv + 15;
            /* func_80055A90's SECOND (dpcl) color: worldTintColor modulated by
             * the fog ramp at the mean depth, light scale 128 << 5 */
            if (R->env && R->fog) {
                int ramp = engine_fog_vertex(R->fog, (int)szAvg) << 4;
                fd->primR = gte_dpcl_fc0(R->env->worldTintColor[0], 128 << 5, ramp);
                fd->primG = gte_dpcl_fc0(R->env->worldTintColor[1], 128 << 5, ramp);
                fd->primB = gte_dpcl_fc0(R->env->worldTintColor[2], 128 << 5, ramp);
            } else {
                fd->primR = fd->primG = fd->primB = 128;
            }
            post[nPost++] = pe; nFlake++;
            if (R->snowDump)
                fprintf(R->snowDump, "glass i=%d flags=%d size=%d pos=(%d,%d,%d) vel=(%d,%d,%d) rot=(%d,%d) "
                        "spin=%u corners=(%d,%d)(%d,%d)(%d,%d)(%d,%d) sz=%d bucket=%d uv=(%d,%d) prim=%d,%d,%d\n",
                        i, p->flags, p->sizeSq, p->x, p->y, p->z, p->vx, p->vy, p->vz, p->rotX, p->rotY,
                        p->timerSpin, sx2[0], sy2[0], sx2[1], sy2[1], sx2[2], sy2[2], sx2[3], sy2[3],
                        (int)szAvg, (int)bucket, gu, gv, fd->primR, fd->primG, fd->primB);
        }
        if (R->snowDump)
            fprintf(R->snowDump, "glass frame: live=%d candidates=%d culled=%d drawn=%d breaks=%d\n",
                    Gl->liveCount, nGlassCand, nGlassCull, nGlassCand - nGlassCull, Gl->breaksDone);
    }

    /* ---- W87-k: collect the ACID family (acid.c sharedFunc_800CB1B0_4_s03
     * (the stream, :70-160) + sharedFunc_800CC004_4_s03 (the spray, :288-367)
     * — the projection + size + light + OT half of the fused advance/draw;
     * the tick recorded the stream's PRE-advance head/timer/alpha and the
     * spray's POST-advance age at the same points the engine reads them).
     * VERBATIM per glob of the STREAM: the trail offset field_158 = (i *
     * field_A) / field_C along the REVERSED ray (heading + Q12(180deg),
     * pitched by -pitch — the stream trails back toward the thrower,
     * :72-90); the culls SZ <= 0 / SZ>>3 >= ORDERING_TABLE_SIZE / |sxy| >
     * 200 / 160 (:102-110); the size Q12_TO_Q8(((field_2*(field_C-temp_a3)
     * + field_4*temp_a3) / field_C * field_2C) / SZ) with temp_a3 = (i +
     * field_C) - globs — the globs shrink toward the tail (:112-115); the
     * color 128 - (temp_a3 << 7)/(field_C+1), * func_80055D78 >> 8, * the
     * timer fade in the last half of the 6 s life, * alpha (:124-132) —
     * c == 0 kills the slot AFTER the dying frame's globs are emitted
     * (:134-137 — the collect sets killNext, the next tick retires it);
     * TWO stacked POLY_FT4s per glob at org[(SZ - 0x20) >> 3]: pass 1 RGB
     * (c>>2)^3 clut 0x000E tpage 0x2D ABR-1, pass 2 RGB (c,c,c) clut
     * 0x004E tpage 0x4D ABR-2 (the addPrim pair — the LIFO walk paints
     * pass 2 BELOW pass 1); the sprite cell = the 2x2 grid of 64x64
     * texels, col = i & 1, row = i & 2 (:142-145). The SPRAY (the static
     * splat): the size (field_2C * Q12_MULT_PRECISE(scale, Q12(age >> 1) /
     * 5734 + 0x800) / SZ) >> 4 (:310-313); the brightness seed - seed *
     * (age - Q12(0.4f)) / Q12(1.0f) past 0.4 s else seed * age / Q12(0.4f)
     * * func_80055D78 >> 8 (:320-329); pass 1 RGB (b>>1)^3; the bucket
     * org[(SZ - (field_B ? 0x80 : 0x10)) >> 3] (:346-358); the sprite cell
     * col = !(seed & 1), row = !(seed & 2) (:334-344). A NEGATIVE bucket
     * (SZ < the bias — the camera inside the glob) writes org[-n] in the
     * engine: the prim chains OUTSIDE the walked table and never draws
     * (g_OtTags1[data.h:103] — the entry before the array is the other
     * buffer's dead list); the PoC drops it, the visible verdict.        */
    int nAcidCand = 0, nAcidCull = 0, nAcidDraw = 0;
    if (R->acid && R->acid->enabled && R->dbgItem < 0) {
        Acid *Ac = R->acid;          /* mutable: the c == 0 kill verdict    */
        const AcidCfg *cfg = &Ac->cfg;
        float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
        float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
        for (int i = 0; i < Ac->count && nPost < nPostCap; i++) {
            AcidPart *p = &Ac->p[i];
            if (!p->draw) continue;
            int32_t rx, ry, SZ;
            if (p->type == ACID_TYPE) {
                /* the stream's glob walk (acid.c:70-160) */
                int32_t sNegP = sh_sin_q12(-(int32_t)p->pitch);             /* field_148 (:72) */
                int32_t cNegP = sh_cos_q12(-(int32_t)p->pitch);             /* field_14A (:73) */
                int32_t sH180 = sh_sin_q12((int32_t)p->heading + ACID_Q12_ANGLE_180); /* :74 */
                int32_t cH180 = sh_cos_q12((int32_t)p->heading + ACID_Q12_ANGLE_180); /* :75 */
                for (int g = 0; g < (int)p->globs && nPost < nPostCap; g++) {
                    int32_t t = (g * (int32_t)cfg->field_A) / (int32_t)cfg->field_C; /* field_158 (:85) */
                    int32_t ts = ACID_Q12_MULT(t, cNegP);                   /* (:88) */
                    int32_t gx = p->dx + ACID_Q12_MULT(ts, sH180);          /* (:89) */
                    int32_t gy = (int32_t)p->dy + ACID_Q12_MULT(t, sNegP);  /* (:87) */
                    int32_t gz = p->dz + ACID_Q12_MULT(ts, cH180);          /* (:90) */
                    if (!sh_acidsmoke_project(R, &viewProj, &view, gteViewP,
                                               fb, gx, gy, gz, &rx, &ry, &SZ)) {
                        nAcidCull++; continue;
                    }
                    nAcidCand++;
                    if (SZ <= 0 || (SZ >> 3) >= ACID_OT_SIZE) { nAcidCull++; continue; }
                    if (ACID_ABS(rx) > 200 || ACID_ABS(ry) > 160) { nAcidCull++; continue; }
                    int32_t ta3 = (g + (int32_t)cfg->field_C) - (int32_t)p->globs;   /* (:112) */
                    int32_t a = ACID_Q12_TO_Q8((((int32_t)cfg->field_2 * ((int32_t)cfg->field_C - ta3) +
                                                  (int32_t)cfg->field_4 * ta3) /
                                                 (int32_t)cfg->field_C * ACID_GEOM_SCREEN) /
                                                SZ);                        /* (:113-115) */
                    int32_t c = 128 - ((ta3 << 7) / ((int32_t)cfg->field_C + 1));    /* (:124) */
                    c = (c * (R->env ? sh_light_query_pos(R->env, gx, gy, gz) : 255)) >> 8; /* (:125) */
                    if ((int32_t)p->dTimer < ((int32_t)cfg->field_8 >> 1))
                        c = (c * (int32_t)p->dTimer) / ((int32_t)cfg->field_8 >> 1); /* (:127-130) */
                    c = ACID_Q12_MULT_PRECISE(c, (int32_t)p->dAlpha);      /* (:132) */
                    if (c == 0) p->killNext = 1;  /* field_A = 0 AFTER the emission (:134-137) */
                    int32_t bk = (SZ - 0x20) >> 3;                          /* (:150) */
                    if (bk < 0) { nAcidCull++; continue; }   /* org[-n]: outside the walk */
                    int cu = (g & 1) << 6, cv = (g & 2) << 5;               /* (:142-145) */
                    const int xe[4] = { 160 + (int)rx - (int)a, 160 + (int)rx + (int)a,
                                        160 + (int)rx - (int)a, 160 + (int)rx + (int)a };
                    const int ye[4] = { 112 + (int)ry + (int)a, 112 + (int)ry + (int)a,
                                        112 + (int)ry - (int)a, 112 + (int)ry - (int)a };
                    const int uc[4] = { cu, cu + 63, cu, cu + 63 };
                    const int vc[4] = { cv, cv, cv + 63, cv + 63 };
                    /* pass 1 (:117-151): RGB (c>>2)^3, clut 0x000E (row 0),
                     * tpage 0x2D ABR-1 — added FIRST, so it paints ON TOP */
                    nPost = sh_acidsmoke_emit(post, nPost, nPostCap, &seq, (int)bk,
                                              2, 0, 1, (int)(c >> 2), (int)SZ,
                                              xe, ye, uc, vc, scaleX, scaleY);
                    /* pass 2 (:147-159): RGB (c,c,c), clut 0x004E (row 1),
                     * tpage 0x4D ABR-2 — the twin packet, drawn UNDER pass 1 */
                    nPost = sh_acidsmoke_emit(post, nPost, nPostCap, &seq, (int)bk,
                                              2, 1, 2, (int)c, (int)SZ,
                                              xe, ye, uc, vc, scaleX, scaleY);
                    nAcidDraw += 2;
                    if (R->snowDump)
                        fprintf(R->snowDump, "acid stream i=%d glob=%d/%d pos=(%d,%d,%d) "
                                "sxy=(%d,%d) SZ=%d a=%d c=%d bucket=%d uv=(%d,%d) landed=%d\n",
                                i, g, (int)p->globs, gx, gy, gz, (int)rx, (int)ry,
                                (int)SZ, (int)a, (int)c, (int)bk, cu, cv, (int)p->landed);
                }
            } else {
                /* the spray (acid.c:288-367) — the static splat, the
                 * POST-advance age (the += dt runs at :280 before the draw) */
                if (!sh_acidsmoke_project(R, &viewProj, &view, gteViewP,
                                          fb, p->vx, (int32_t)p->vy, p->vz,
                                          &rx, &ry, &SZ)) {
                    nAcidCull++; continue;
                }
                nAcidCand++;
                if (SZ <= 0 || (SZ >> 3) >= ACID_OT_SIZE) { nAcidCull++; continue; }
                if (ACID_ABS(rx) > 200 || ACID_ABS(ry) > 160) { nAcidCull++; continue; }
                int32_t a = (ACID_GEOM_SCREEN *
                             ACID_Q12_MULT_PRECISE((int32_t)p->scale,
                                 (((int32_t)p->age >> 1) * 4096) / 5734 + 0x800) /
                             SZ) >> 4;                                     /* (:310-313) */
                int32_t b;
                if ((int32_t)p->age > ACID_Q12F(0.4f))
                    b = (int32_t)p->seed -
                        ((int32_t)p->seed * ((int32_t)p->age - ACID_Q12F(0.4f))) /
                        ACID_Q12F(1.0f);                                   /* (:322) */
                else
                    b = ((int32_t)p->seed * (int32_t)p->age) / ACID_Q12F(0.4f); /* (:326) */
                b = (b * (R->env ? sh_light_query_pos(R->env, p->vx, (int32_t)p->vy, p->vz)
                                 : 255)) >> 8;                             /* (:329) */
                int32_t bk = (SZ - (p->landed ? 0x80 : 0x10)) >> 3;        /* (:346-353, :358) */
                if (bk < 0) { nAcidCull++; continue; }     /* org[-n]: outside the walk */
                int cu = (p->seed & 1) ? 0 : 64;      /* col = !(seed & 1) (:334-344) */
                int cv = (p->seed & 2) ? 0 : 64;      /* row = !(seed & 2) */
                const int xe[4] = { 160 + (int)rx - (int)a, 160 + (int)rx + (int)a,
                                    160 + (int)rx - (int)a, 160 + (int)rx + (int)a };
                const int ye[4] = { 112 + (int)ry + (int)a, 112 + (int)ry + (int)a,
                                    112 + (int)ry - (int)a, 112 + (int)ry - (int)a };
                const int uc[4] = { cu, cu + 63, cu, cu + 63 };
                const int vc[4] = { cv, cv, cv + 63, cv + 63 };
                /* pass 1 (:308-332): RGB (b>>1)^3, clut 0x000E, tpage 0x2D ABR-1 */
                nPost = sh_acidsmoke_emit(post, nPost, nPostCap, &seq, (int)bk,
                                          2, 0, 1, (int)(b >> 1), (int)SZ,
                                          xe, ye, uc, vc, scaleX, scaleY);
                /* pass 2 (:355-367): RGB (b,b,b), clut 0x004E, tpage 0x4D ABR-2 */
                nPost = sh_acidsmoke_emit(post, nPost, nPostCap, &seq, (int)bk,
                                          2, 1, 2, (int)b, (int)SZ,
                                          xe, ye, uc, vc, scaleX, scaleY);
                nAcidDraw += 2;
                if (R->snowDump)
                    fprintf(R->snowDump, "acid spray i=%d pos=(%d,%d,%d) sxy=(%d,%d) SZ=%d "
                            "a=%d b=%d bucket=%d uv=(%d,%d) seed=%d landed=%d\n",
                            i, p->vx, (int)p->vy, p->vz, (int)rx, (int)ry, (int)SZ,
                            (int)a, (int)b, (int)bk, cu, cv, (int)p->seed, (int)p->landed);
            }
        }
        if (R->snowDump)
            fprintf(R->snowDump, "acid frame: live=%d candidates=%d culled=%d quads=%d\n",
                    Ac->liveCount, nAcidCand, nAcidCull, nAcidDraw);
    }

    /* ---- W87-k: collect the SMOKE family (smoke.c sharedFunc_800CBB30_
     * _1_s01 :111-214, the fused draw's projection + size + OT half — the
     * tick recorded the PRE-advance age for the brightness (:116) and the
     * post-advance position/age). VERBATIM: the color bright = 0x40 -
     * (age >> 6) then Q12_MULT_PRECISE(bright, (0x400 - MIN(field_10 * 2,
     * 0x400)) * 4) else 0 — RGB (a,a,a), NO light query (the smoke is not
     * flashlight-lit, :111-126); the projection of (vx + field_14, vy,
     * vz + field_18) with the culls SZ <= 0 / SZ>>3 >= ORDERING_TABLE_
     * SIZE / |sx| > 200 / |sy| > 160 (:169-187); the size field_1 *
     * field_2C / SZ grown Q12_MULT_PRECISE(.., (age * 4) + 0x800) over the
     * first 0x200 of age (:189-195); the 2a x 2a square — a 1x1 at a == 0
     * (:197-210); the OT bucket (SZ - field_12) >> 3 (:212-213); the prim
     * u 224..255 / v 160 + 32*field_B .. +31, clut 0x0113 (ONE row), tpage
     * 0x002B ABR-1 4bpp (:111-114).                                         */
    int nSmokeCand = 0, nSmokeCull = 0, nSmokeDraw = 0;
    if (R->smoke && R->smoke->enabled && R->dbgItem < 0) {
        const Smoke *Sm = R->smoke;
        const SmokeCfg *cfg = &Sm->cfg;
        float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
        float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
        for (int i = 0; i < Sm->count && nPost < nPostCap; i++) {
            const SmokePart *p = &Sm->p[i];
            if (!p->draw) continue;
            int32_t rx, ry, SZ;
            if (!sh_acidsmoke_project(R, &viewProj, &view, gteViewP,
                                      fb, p->vx + cfg->field_14, (int32_t)p->vy,
                                      p->vz + cfg->field_18, &rx, &ry, &SZ)) {
                nSmokeCull++; continue;
            }
            nSmokeCand++;
            if (SZ <= 0 || (SZ >> 3) >= SMOKE_OT_SIZE) { nSmokeCull++; continue; }
            if (rx > 200 || rx < -200 || ry > 160 || ry < -160) { nSmokeCull++; continue; }
            /* the color (the PRE-advance age — the engine reads it at the
             * top of the fused draw, before the rise/drift advance) */
            int32_t bright = 0x40 - (p->preAge >> 6);                       /* (:116) */
            int32_t a = 0;
            if (bright >= 0)
                a = SMOKE_Q12_MULT_PRECISE(bright,
                        (0x400 - SMOKE_MIN((int32_t)cfg->field_10 * 2, 0x400)) * 4); /* (:119) */
            /* the size (the POST-advance age) */
            int32_t s = (int32_t)cfg->field_1 * SMOKE_GEOM_SCREEN / SZ;    /* (:190) */
            if (p->age < 0x200)
                s = SMOKE_Q12_MULT_PRECISE(s, (p->age * 4) + 0x800);       /* (:192-195) */
            int32_t bk = (SZ - (int32_t)cfg->field_12) >> 3;               /* (:212-213) */
            if (bk < 0) { nSmokeCull++; continue; }   /* unreachable on the shipped configs */
            int xe[4], ye[4];
            if (s != 0) {
                xe[0] = 160 + (int)rx - (int)s; ye[0] = 112 + (int)ry - (int)s;
                xe[1] = 160 + (int)rx + (int)s; ye[1] = 112 + (int)ry - (int)s;
                xe[2] = 160 + (int)rx - (int)s; ye[2] = 112 + (int)ry + (int)s;
                xe[3] = 160 + (int)rx + (int)s; ye[3] = 112 + (int)ry + (int)s;
            } else {
                xe[0] = 160 + (int)rx;     ye[0] = 112 + (int)ry;
                xe[1] = 160 + (int)rx + 1; ye[1] = 112 + (int)ry;
                xe[2] = 160 + (int)rx;     ye[2] = 112 + (int)ry + 1;
                xe[3] = 160 + (int)rx + 1; ye[3] = 112 + (int)ry + 1;
            }
            int sv = 160 + 32 * (int)p->sprite;        /* v = 160 + 32*field_B (:111-114) */
            /* the prim's u/v are PAGE-LOCAL (u 224..255, v 160..191 of the
             * tpage-11 BLD page at VRAM (704,0)); the compiled-in smoke
             * sheet is the 32x96 REGION at VRAM (928,160) — the blit's
             * sheet-local u/v = the prim's minus the region origin
             * (smoke_tim_data.h: g_smokeTimIdx[v][u] = the nibble at
             * (VRAM x - 928, VRAM y - 160)) */
            const int uc[4] = { 224 - 224, 255 - 224, 224 - 224, 255 - 224 };
            const int vc[4] = { sv - 160, sv - 160, sv + 31 - 160, sv + 31 - 160 };
            nPost = sh_acidsmoke_emit(post, nPost, nPostCap, &seq, (int)bk,
                                      3, 0, 1, (int)a, (int)SZ,
                                      xe, ye, uc, vc, scaleX, scaleY);
            nSmokeDraw++;
            if (R->snowDump)
                fprintf(R->snowDump, "smoke i=%d pos=(%d,%d,%d) sxy=(%d,%d) SZ=%d a=%d "
                        "size=%d bucket=%d sprite=%d preAge=%d age=%d\n",
                        i, p->vx + cfg->field_14, (int)p->vy, p->vz + cfg->field_18,
                        (int)rx, (int)ry, (int)SZ, (int)a, (int)s, (int)bk,
                        (int)p->sprite, p->preAge, p->age);
        }
        if (R->snowDump)
            fprintf(R->snowDump, "smoke frame: live=%d puffs=%d candidates=%d culled=%d quads=%d\n",
                    Sm->liveCount, Sm->puffCount, nSmokeCand, nSmokeCull, nSmokeDraw);
    }

    /* ---- W102 A1-F2: collect the DROOL family (drool.c's three draw
     * halves — the W84 module's render emit, THE REMAINS #2 wiring). The
     * engine dispatches the family in func_8005E89C's slot loop (the same
     * phase as the fire/glass/acid/smoke collects above, env_effects.c:559-
     * 654 — case 7 -> func_70 the droplet/splat, case 5 -> func_78 the
     * strand), so the seq order is TV -> flakes -> water -> fire -> glass
     * -> acid -> smoke -> drool -> mesh. W102 A1-F7 (the correction): the
     * earlier 'no corpus room carries two particle families' claim was
     * WRONG for THIS family's own room — MAP1_S05 compiles BOTH fire.c and
     * drool.c into one overlay (map1_s05.c:61/:63) and binds them in the
     * same header (the fire func_60/64/68 vs the drool func_6C/70/74/78,
     * map1_s05/header.c:56-63), so the two SHARE the particle buffer and
     * the slot loop interleaves them BY SLOT INDEX; the PoC's fixed
     * fire->drool collect order approximates that interleave on same-
     * bucket OT ties (the fire family's own documented deviation class —
     * both families are event-driven and never co-live in the staged
     * demos). */
    if (R->drool && R->drool->enabled && R->dbgItem < 0) {
        nPost = sh1x_drool_fx_collect(R, cam, &viewProj, &view, gteViewP,
                                      fb, post, nPost, nPostCap, &seq);
    }

    /* ---- W149: collect the UFO family (ufo.c sharedFunc_800CE688_1_s03,
     * the projection + cull + size + OT half of the fused draw). The engine
     * dispatches the family in func_8005E89C's slot loop for field_A 35
     * (env_effects.c:650-651, the map headers' func_B4 slot — added AFTER
     * the water/fire/glass/acid/smoke/drool families of the same loop), so
     * the seq order is TV -> flakes -> water -> fire -> glass -> acid ->
     * smoke -> drool -> ufo -> mesh. VERBATIM (ufo.c:63-153):
     *   the slot head KILLS the particle first — field_A = 0 (:65, the
     *   one-shot: the next frame's slot loop skips it);
     *   field_B & 1 latches the full-screen BEAM (:66-97 — the paint is
     *   the post-walk overlay pass below, the OT2.org[15] layer);
     *   then FOUR quads (:99-153): quad 0 the exact particle position,
     *   quads 1..3 jittered by Rng_SymmetricOffset(Rng_Rand16(),
     *   (u16)field_C.s_0.field_2) per axis (:109-111 — the draw order x,
     *   y, z) + polyV = (Rng_GenerateUInt(0,1) == 0) << 6 (:112 — the
     *   sheet's stacked 0/64 frame row); the projection through the view
     *   (the engine's worldToScreenMat at the PLAYER pos carries
     *   (player-camera), so the absolute world point is the true view
     *   position — the fire family's established equivalence); the culls
     *   z <= 0 / (z >> 3) >= 0x800 / |sx| > 200 / |sy| > 160 (:124-129)
     *   RETURN from the whole draw — the REMAINING quads die too (break);
     *   halfSize = ((u16)field_C.s_0.field_0 * field_2C / z) >> 4 (:132 —
     *   field_2C = gte_ReadGeomScreen, the LIVE H: gteViewP->h here, the
     *   world-path 224 fallback on the float path); the quad the (sx, sy)
     *   ± halfSize square (:136-139); the prim (0x40,0x40,0x40) HALF
     *   modulate + RECT_BLEND (:141-143); the UVs u 128..255 / v polyV..
     *   polyV+63 through the clut (768,128) and the tpage word 44 (4bpp
     *   page 12, ABR-1 additive — ufo.c:145-148) = the ENBAN sheet-local
     *   u 0..127 / the stacked frame row; the OT bucket z >> 3 (:150,
     *   the mesh bucket space). Emitted as fire-blit kind 7 sheet 6 (the
     *   ENBAN sheet, g_ufoTexIdx/g_ufoTexClut). */
    int nUfoCand = 0, nUfoCull = 0, nUfoDraw = 0;
    if (R->ufo && R->ufo->enabled && R->dbgItem < 0) {
        Ufo *U = R->ufo;
        U->beamThisFrame = 0;   /* the per-frame field_B & 1 latch (ufo.c:66
                                 * — the beam pass's RGB output is the
                                 * identity; the latch is carried state) */
        float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
        float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
        /* field_2C = gte_ReadGeomScreen — the LIVE projection distance
         * (ufo.c:132's divisor feed); the --modern float path has no GTE
         * register state, so it takes the world-path constant 224 (the
         * fire/drool collect's own documented stand-in). */
        int H = gteViewP ? (gteViewP->h > 0 ? gteViewP->h : UFO_GEOM_SCREEN)
                         : UFO_GEOM_SCREEN;
        for (int i = 0; i < U->count && nPost < nPostCap; i++) {
            UfoPart *p = &U->p[i];
            if (p->type != UFO_TYPE) continue;   /* the slot loop's field_A gate */
            p->type = 0;                          /* ufo.c:65 — field_A = 0 FIRST */
            if (p->flags & 1) U->beamThisFrame = 1; /* ufo.c:66 — the beam latch */
            nUfoCand++;
            for (int q = 0; q < 4; q++) {
                int jx = 0, jy = 0, jz = 0, polyV = 0;
                if (q != 0) {
                    jx = ufo_symmetric_offset(U, (uint16_t)p->jitterQ8); /* :109 */
                    jy = ufo_symmetric_offset(U, (uint16_t)p->jitterQ8); /* :110 */
                    jz = ufo_symmetric_offset(U, (uint16_t)p->jitterQ8); /* :111 */
                    polyV = (ufo_gen(U, 0, 1) == 0) << 6;                /* :112 */
                }
                /* the world point: the particle Q8 + the jitter, engine
                 * frame (x, y-down, z) -> glTF (x, -y, -z) metres          */
                float wx = (float)(p->x + jx) * (1.0f / 256.0f);
                float wy = (float)-(p->y + jy) * (1.0f / 256.0f);
                float wz = (float)-(p->z + jz) * (1.0f / 256.0f);
                float sx, sy, depth;
                int ex, ey, rx, ry, SZ;
                if (gteViewP) {
                    int32_t sx2, sy2, sz3;
                    gte_rtps_world(&sx2, &sy2, &sz3, gteViewP, wx, wy, wz);
                    ex = (int)GTE_SCREEN_CX + sx2;   /* absolute engine px  */
                    ey = (int)GTE_SCREEN_CY + sy2;
                    rx = sx2; ry = sy2;               /* center-relative    */
                    sx = (float)ex * scaleX;
                    sy = (float)ey * scaleY;
                    SZ = sz3;
                    depth = (float)sz3 * (1.0f / 256.0f);
                } else {
                    float cx = viewProj.m[0]*wx + viewProj.m[4]*wy + viewProj.m[8]*wz  + viewProj.m[12];
                    float cy = viewProj.m[1]*wx + viewProj.m[5]*wy + viewProj.m[9]*wz  + viewProj.m[13];
                    float cw = viewProj.m[3]*wx + viewProj.m[7]*wy + viewProj.m[11]*wz + viewProj.m[15];
                    if (cw <= 1e-6f) break;
                    float vz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
                    depth = -vz;
                    if (depth <= 0.05f) break;
                    sx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
                    sy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
                    if (R->opts.ps1)
                        gte_snap_screen(&sx, &sy, R->enginePixScale, R->enginePixScaleY);
                    ex = (int)floorf(sx / scaleX);
                    ey = (int)floorf(sy / scaleY);
                    rx = ex - 160; ry = ey - 112;
                    SZ = (int)floorf(depth * 256.0f);     /* gte_stsz: Q8 depth */
                }
                /* the culls verbatim (ufo.c:124-129) — a fail RETURNS from
                 * the whole draw: the REMAINING quads die (break)         */
                if (SZ <= 0 || (SZ >> 3) >= UFO_OT_SIZE) { nUfoCull++; break; }
                if (rx > 200 || rx < -200 || ry > 160 || ry < -160) { nUfoCull++; break; }
                /* halfSize = ((u16)field_C.s_0.field_0 * field_2C / z) >> 4
                 * (ufo.c:132) — the s16 size store re-cast (u16) as the
                 * engine's own store does                                           */
                int halfSize = (int)(((uint32_t)(uint16_t)p->sizeQ12 *
                                      (uint32_t)H) / (uint32_t)SZ) >> 4;
                /* NO clamp: ufo.c:132 has none — a 0 halfSize emits the
                 * engine's own degenerate zero-area quad (the GPU draws
                 * nothing; this PoC's raster drops it at area == 0) */
                int xe[4], ye[4];
                xe[0] = 160 + rx - halfSize; ye[0] = 112 + ry - halfSize;
                xe[1] = 160 + rx + halfSize; ye[1] = 112 + ry - halfSize;
                xe[2] = 160 + rx - halfSize; ye[2] = 112 + ry + halfSize;
                xe[3] = 160 + rx + halfSize; ye[3] = 112 + ry + halfSize;
                PostEnt pe;
                memset(&pe, 0, sizeof(pe));
                pe.bucket = SZ >> 3; pe.seq = seq++; pe.kind = 7;
                pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                FireDraw *fd = &pe.fdraw;
                fd->depth = depth;
                fd->primR = fd->primG = fd->primB = 0x40; /* :141 — (0x40,0x40,0x40) */
                fd->sheet = 6;                 /* the ENBAN sheet            */
                fd->clutRow = 0;                /* the ONE (768,128) row      */
                fd->ablend = 1;                 /* tpage 44's ABR-1 = B + F   */
                fd->x0 = (int)floorf((float)xe[0] * scaleX); fd->y0 = (int)floorf((float)ye[0] * scaleY);
                fd->x1 = (int)floorf((float)xe[1] * scaleX); fd->y1 = (int)floorf((float)ye[1] * scaleY);
                fd->x2 = (int)floorf((float)xe[2] * scaleX); fd->y2 = (int)floorf((float)ye[2] * scaleY);
                fd->x3 = (int)floorf((float)xe[3] * scaleX); fd->y3 = (int)floorf((float)ye[3] * scaleY);
                /* the UVs (ufo.c:145-148) — page-local u 128..255 = the
                 * sheet-local u 0..127; v = polyV..polyV+63 (the stacked
                 * frame row); the corner map u spans x0->x1, v spans y0->y2 */
                fd->u0 = 0;          fd->v0 = polyV;
                fd->u1 = 127;         fd->v1 = polyV;
                fd->u2 = 0;           fd->v2 = polyV + 63;
                fd->u3 = 127;         fd->v3 = polyV + 63;
                post[nPost++] = pe; nUfoDraw++;
                if (R->snowDump)
                    fprintf(R->snowDump, "ufo i=%d q=%d pos=(%d,%d,%d) j=(%d,%d,%d) "
                            "sxy=(%d,%d) SZ=%d half=%d polyV=%d bucket=%d\n",
                            i, q, p->x, p->y, p->z, jx, jy, jz, rx, ry, SZ,
                            halfSize, polyV, SZ >> 3);
            }
        }
        if (R->snowDump)
            fprintf(R->snowDump, "ufo frame: live=%d candidates=%d culled=%d quads=%d beam=%d\n",
                    U->liveCount, nUfoCand, nUfoCull, nUfoDraw, U->beamThisFrame);
    }



    /* ---- W181 (S6): collect the BLOOD family (env_effects.c — the SPRAY
     * func_80060044, the SPLAT func_800611C0, the POOL func_80062708; the
     * projection + size + light + OT half of the fused advance/draw; the
     * tick recorded the POST-advance world state and the PRE-advance ages
     * at the same points the engine reads them). VERBATIM per form:
     *   the SPRAY: the culls (SZ - bias) <= 0 / >> 3 >= OT / |sxy| >
     *   200/160 (:1156-1160), the screen half-size ((field_1*3 +
     *   agePre*2/327 + (field_0 < 3 ? field_1 : 0)) * 224 / SZ,
     *   :1163-1166), the 32x32 sheet cell u = ((field_0 & 7) + 2) << 5,
     *   v = MIN(agePre/327, 7) << 5 with the engine's own XOR corner
     *   flips (:1168-1265 — the p/q/r = bit0/bit1-flip forms), the lit
     *   FOUR stacked quads [0] tpage 43 ABR-1 / [1]+[2] tpage 75 ABR-2 /
     *   [3] tpage 43 ABR-1, the colors func_80055A90's two outputs
     *   (pass1 = the DPCS fog composite, pass2 = the DPCL brightness x
     *   worldTint x fogRamp, 0xFF - agePre*16/327, :1337-1364), the
     *   bucket (SZ - bias) >> 3.
     *   the SPLAT: the Q12(20) Manhattan camera cull (:1534-1548), the
     *   half-size MIN((agePre * field_1 * 16) / 816, field_1 << 5)
     *   (:1549-1557), the floor quad (±half in x/z at the floor y, the
     *   corner order (x-,z+) (x+,z+) (x-,z-) (x+,z-), :1559-1576), the
     *   merged SZ = the 4-corner mean, the corner-4 culls, the 2x8
     *   drying grid u = (!(field_0 & 8)) << 5, v = (field_B == 3 ? 224 :
     *   MIN(agePre/408, 7)) << 5 (:1595-1607), the brightness ramps
     *   (:1717-1728), the THREE quads [0] tpage 0x2B ABR-1 pass1 / [1]
     *   tpage 0x4B ABR-2 pass2 / [2] the [0] copy (:1731-1745), the
     *   bucket SZ >> 3.
     *   the POOL: the 5x5 world lattice (x - r + (r >> 1) * j, the
     *   floor y, z - r + (r >> 1) * i — :1997-2006), the 16 8x8-cell
     *   quads (u = 224 + j*8, v = sheetRow*32 + i*8, :2008-2063), the
     *   per-quad corner cull + the merged SZ, the brightness
     *   160 - ((age - Q12(5)) >> 10) min 32 (:2065-2080), the THREE quads
     *   [0] tpage 43 ABR-1 clut 147/(304,2) pass1 / [1] tpage 0x4B ABR-2
     *   clut (color << 6)|0x13 pass2 / [2] tpage 75 ABR-2 clut 147 pass1
     *   (:2082-2105), the bucket (SZ + var_s7) >> 3 (the OT shift
     *   0x100 for the type-4 pool, 0xC for the type-3 death spray,
     *   :1898-1910/:2100/:2111). The engine projects from the PLAYER's
     *   integer position; the PoC projects from the real camera (the
     *   fire family's documented deviation). */
    int nBloodCand = 0, nBloodCull = 0, nBloodDraw = 0;
    int nDbgPoolSkip = 0, nDbgPoolPrinted = 0;
    if (R->blood && R->blood->enabled && R->dbgItem < 0) {
        Blood *Bd = (Blood *)R->blood;  /* W183: mutable — the collect performs the engine's own drawer-side Manhattan-cull KILL (env_effects.c:1534-1537, the recycled-splat free), the port's own live buffer */
        float scaleX = R->enginePixScale > 1e-6f ? R->enginePixScale : 1.0f;
        float scaleY = R->enginePixScaleY > 1e-6f ? R->enginePixScaleY : 1.0f;
        /* the engine's own corner-flip table (the spray's field_0 >> 3 /
         * the splat's field_0 & 7): p = bit0 flipped, q = bit1 flipped,
         * r = p ^ q; the corner offsets (u0,v0..u3,v3) = the 0x1F/0
         * pattern of the XOR forms, env_effects.c:1186-1297/:1601-1716 */
        for (int i = 0; i < BLOOD_COUNT_MAX && nPost < nPostCap; i++) {
            BloodPart *p = &Bd->p[i];  /* W183: mutable — the Manhattan cull KILL writes cullKill (the engine's own drawer-side free, env_effects.c:1534-1537) */
            if (!p->draw) continue;
            int32_t sx, sy; float depth;
            int32_t rx, ry, SZ;
            {
                /* the decomp-frame Q12 -> the glTF point (x, -y, -z) */
                float gx = (float)(p->wx >> 4) * (1.0f / 256.0f);
                float gy = -(float)(p->y >> 4) * (1.0f / 256.0f);
                float gz = -(float)(p->wz >> 4) * (1.0f / 256.0f);
                if (gteViewP) {
                    /* W183 (R1): gte_rtps_world returns CENTER-RELATIVE
                     * sxy (OFX=OFY=0, sh1_render.c:328-339 — the
                     * fire-family law, sh1_water.c:3454-3460: ex = CX +
                     * sx2; rx = sx2). The float path below computes
                     * ABSOLUTE px, hence its -160/-112 — the old code
                     * subtracted on BOTH paths, displacing every GTE-path
                     * quad by (-160,-112) (the cull window with it). */
                    gte_rtps_world(&sx, &sy, &SZ, gteViewP, gx, gy, gz);
                    rx = sx; ry = sy;      /* already center-relative */
                } else {
                    float cx = viewProj.m[0]*gx + viewProj.m[4]*gy + viewProj.m[8]*gz  + viewProj.m[12];
                    float cy = viewProj.m[1]*gx + viewProj.m[5]*gy + viewProj.m[9]*gz  + viewProj.m[13];
                    float cw = viewProj.m[3]*gx + viewProj.m[7]*gy + viewProj.m[11]*gz + viewProj.m[15];
                    if (cw <= 1e-6f) { nBloodCull++; continue; }
                    float vz = view.m[2]*gx + view.m[6]*gy + view.m[10]*gz + view.m[14];
                    depth = -vz;
                    if (depth <= 0.05f) { nBloodCull++; continue; }
                    float fsx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
                    float fsy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
                    if (R->opts.ps1)
                        gte_snap_screen(&fsx, &fsy, R->enginePixScale, R->enginePixScaleY);
                    sx = (int32_t)floorf(fsx / scaleX);
                    sy = (int32_t)floorf(fsy / scaleY);
                    SZ = (int32_t)floorf(depth * 256.0f);      /* gte_stsz */
                    rx = sx - 160; ry = sy - 112;   /* absolute -> center */
                }
            }
            nBloodCand++;
            if (getenv("FOGPOC_ITDBG") && p->type == 1 && nDbgPoolPrinted < 8) {
                nDbgPoolPrinted++;
                fprintf(stderr, "ITDBG spray cand %d: wx=%d y=%d wz=%d "
                        "rx=%d ry=%d SZ=%d bias=%d draw=%d type=%d\n", i,
                        p->wx, p->y, p->wz, (int)rx, (int)ry, (int)SZ,
                        (int)p->c[3], p->draw, p->type);
            }
            (void)depth;
            int color = p->c[2];   /* the SPRAY's clut row (c[2] = the
                                   * func_8005F55C remap, the splash's
                                   * field_C.s_1.field_2) */
            if (p->type == 1) {
                /* ---- the SPRAY ---- */
                int bias = p->c[3];
                int agePre = (int)p->agePre;
                if ((SZ - bias) <= 0 || ((SZ - bias) >> 3) >= BLOOD_OT_SIZE ||
                    rx > 200 || rx < -200 || ry > 160 || ry < -160) {
                    nBloodCull++; continue;
                }
                int half = (((int)p->c[1] * 3) + (agePre * 2) / 327 +
                            ((int)p->c[0] < 3 ? (int)p->c[1] : 0)) *
                           BLOOD_GEOM_SCREEN / (int)SZ;
                /* W183: no half clamp — the engine's field_14C
                 * (env_effects.c:1163-1166) has NO minimum; small/far
                 * sprays emit degenerate 0/1-px quads exactly as
                 * computed (the accuracy law: no invented clamps). */
                /* the cell + the engine's XOR corner flips */
                int a = (int)p->c[0] >> 3;
                int qq = (a >> 1) ^ 1; qq &= 1;
                int pp = (a ^ 1) & 1;
                int rr = pp ^ qq;
                int b2 = (a & 4) != 0;
                int cond_r  = ((!b2 && !rr) || (b2 && rr));
                int cond_p  = ((!b2 && !pp) || (b2 && pp));
                int cond_q  = ((!b2 && !qq) || (b2 && qq));
                int ub = (((int)p->c[0] & 7) + 2) << 5;
                int vb = (agePre / 327 > 7 ? 7 : agePre / 327) << 5;
                /* W183 (the corner-0 law, env_effects.c:1174-1203 +
                 * :1300-1304): the engine's LIT spray puts field_168
                 * (the (a >= 4) bit-2 pattern) in U0 and field_154 (the
                 * cond_r XNOR pattern) in V0 — the port had them
                 * transposed (it had copied the SPLAT's own corner-0
                 * arrangement, :1758/:1789-1790, where the axes ARE
                 * u+=rr / v+=bit-2; the two drawers genuinely differ).
                 * Corners 1-3 match the engine exactly (verified). */
                int uc[4] = { (a >= 4) ? 0x1F : 0, cond_p ? 0 : 0x1F,
                              cond_p ? 0x1F : 0, cond_r ? 0x1F : 0 };
                int vc[4] = { cond_r ? 0 : 0x1F, cond_q ? 0x1F : 0,
                              cond_q ? 0 : 0x1F, (a < 4) ? 0x1F : 0 };
                int uvs[4][2];
                for (int k = 0; k < 4; k++) {
                    uvs[k][0] = (ub + uc[k]) - BLOOD_TIM_SPRAY_U;
                    uvs[k][1] = vb + vc[k];
                }
                /* the two func_80055A90 outputs */
                int bright = 0xFF - (agePre * 16) / 327;
                if (bright < 0) bright = 0;
                int p1[3], p2[3];
                blood_80055A90_colors(R, bright, SZ, p1, p2);
                int xe[4] = { 160 + rx - half, 160 + rx + half,
                              160 + rx - half, 160 + rx + half };
                int ye[4] = { 112 + ry - half, 112 + ry - half,
                              112 + ry + half, 112 + ry + half };
                int bucket = (SZ - bias) >> 3;
                /* the lit emission's addPrim order [0][1][2][3]: the OT
                 * LIFO paints [3] first (below) — [0] (ABR-1) on top.
                 * W183 (the clut-row law, env_effects.c:1317/:1352/:1355
                 * /:1359/:1364/:1367): the u0 word hardcodes clut
                 * 0x93 = 147 = row 2 on poly[0], the :1355 copy carries
                 * it to [2]/[3], and ONLY poly[1] gets the particle's
                 * color row ((field_2 << 6) | 0x13, :1364) — the old
                 * code put the color row on all four quads (the pool's
                 * own stack was already correct). */
                /* W237 (the DR_PRIO law, documented-not-emitted): the
                 * engine emits one SetPriority packet per quad pair
                 * (env_effects.c:1369-1371 — ptr->field_12C =
                 * &(*poly)[4]; SetPriority(&field_12C[0], 0, 0);
                 * SetPriority(&field_12C[1], 1, 1); addPrim'd
                 * interleaved with the quads) — draw-priority control
                 * prims with no software-framebuffer twin (the smoke
                 * site's twin note below, ~:4981; the lit-branch gate
                 * is the W104b veil hole-gate, sh1_raster.c:1228-1276). */
                struct { int abl; int clut; int prim; } passes[4] = {
                    { 1, 2, 0 }, { 2, color, 1 }, { 2, 2, 0 }, { 1, 2, 0 } };
                for (int k = 0; k < 4 && nPost < nPostCap; k++) {
                    PostEnt pe;
                    memset(&pe, 0, sizeof(pe));
                    pe.bucket = bucket; pe.seq = seq++; pe.kind = 7;
                    pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                    FireDraw *fd = &pe.fdraw;
                    fd->sheet = 7;
                    fd->clutRow = passes[k].clut;
                    fd->ablend = passes[k].abl;
                    const int *cc = passes[k].prim ? p2 : p1;
                    fd->primR = cc[0]; fd->primG = cc[1]; fd->primB = cc[2];
                    fd->depth = (float)SZ * (1.0f / 256.0f);
                    fd->x0 = (int)floorf((float)xe[0] * scaleX); fd->y0 = (int)floorf((float)ye[0] * scaleY);
                    fd->x1 = (int)floorf((float)xe[1] * scaleX); fd->y1 = (int)floorf((float)ye[1] * scaleY);
                    fd->x2 = (int)floorf((float)xe[2] * scaleX); fd->y2 = (int)floorf((float)ye[2] * scaleY);
                    fd->x3 = (int)floorf((float)xe[3] * scaleX); fd->y3 = (int)floorf((float)ye[3] * scaleY);
                    fd->u0 = uvs[0][0]; fd->v0 = uvs[0][1];
                    fd->u1 = uvs[1][0]; fd->v1 = uvs[1][1];
                    fd->u2 = uvs[2][0]; fd->v2 = uvs[2][1];
                    fd->u3 = uvs[3][0]; fd->v3 = uvs[3][1];
                    post[nPost++] = pe; nBloodDraw++;
                }
            } else if (p->type == 2) {
                /* ---- the SPLAT ---- */
                /* W183 (the falling-invisibility law, env_effects.c:1488):
                 * the FALLING branch (field_B & 3 == 0) returns BEFORE
                 * any packet is emitted — a splat is invisible until the
                 * tick AFTER it lands; the old code drew every live
                 * type-2 with the gravity accumulator read as an age. */
                if (!(p->flags & 3)) continue;
                /* W183 (the Q12(20) Manhattan camera cull,
                 * env_effects.c:1526-1537): beyond 20 m the engine
                 * draws nothing AND frees a RECYCLED (field_B==3)
                 * splat — the kill lands via cullKill at the next
                 * tick head (the fused order's own next-frame effect).
                 * The camera in the engine's Q12 world frame — the
                 * S5 block's own TU form (sh1_water.c:2724-2725). */
                {
                    int32_t camX = sh_f2i_sat(floorf(cam->pos.x * 4096.0f));
                    int32_t camZ = sh_f2i_sat(floorf(-cam->pos.z * 4096.0f));
                    int32_t dx = camX - p->wx; if (dx < 0) dx = -dx;
                    int32_t dz = camZ - p->wz; if (dz < 0) dz = -dz;
                    if (dx + dz > 20 * 4096) {
                        if (p->flags == 3) p->cullKill = 1;
                        nBloodCull++;
                        continue;
                    }
                }
                int32_t sxs[4], sys[4], szs[4];
                int agePre = (int)p->agePre;  /* W183: field_168's own read —
                                    * the PRE-advance snapshot
                                 * (env_effects.c:1491, the #814 law) */
                int half = (agePre * (int)p->c[1] * 16) / 816;
                if (half > ((int)p->c[1] << 5)) half = (int)p->c[1] << 5;
                if (p->flags == 3) half = (int)p->c[1] << 5;
                int32_t corners[4][3] = {
                    { p->wx - half, (int32_t)p->y, p->wz + half },
                    { p->wx + half, (int32_t)p->y, p->wz + half },
                    { p->wx - half, (int32_t)p->y, p->wz - half },
                    { p->wx + half, (int32_t)p->y, p->wz - half },
                };
                int ok = 1;
                for (int c = 0; c < 4; c++) {
                    float gx = (float)(corners[c][0] >> 4) * (1.0f / 256.0f);
                    float gy = -(float)(corners[c][1] >> 4) * (1.0f / 256.0f);
                    float gz = -(float)(corners[c][2] >> 4) * (1.0f / 256.0f);
                    if (gteViewP) {
                        /* W183 (R1): center-relative out — no -160/-112
                         * (the spray's law above, same fix) */
                        gte_rtps_world(&sxs[c], &sys[c], &szs[c], gteViewP, gx, gy, gz);
                        continue;
                    }
                    float cx = viewProj.m[0]*gx + viewProj.m[4]*gy + viewProj.m[8]*gz  + viewProj.m[12];
                    float cy = viewProj.m[1]*gx + viewProj.m[5]*gy + viewProj.m[9]*gz  + viewProj.m[13];
                    float cw = viewProj.m[3]*gx + viewProj.m[7]*gy + viewProj.m[11]*gz + viewProj.m[15];
                    if (cw <= 1e-6f) { ok = 0; break; }
                    float vz = view.m[2]*gx + view.m[6]*gy + view.m[10]*gz + view.m[14];
                    float d = -vz;
                    if (d <= 0.05f) { ok = 0; break; }
                    float fsx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
                    float fsy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
                    if (R->opts.ps1)
                        gte_snap_screen(&fsx, &fsy, R->enginePixScale, R->enginePixScaleY);
                    sxs[c] = (int32_t)floorf(fsx / scaleX) - 160;
                    sys[c] = (int32_t)floorf(fsy / scaleY) - 112;
                    szs[c] = (int32_t)floorf(d * 256.0f);
                }
                if (!ok) { nBloodCull++; continue; }
                int32_t szAvg = (szs[0] + szs[1] + szs[2] + szs[3]) >> 2;
                if ((szAvg - 8) <= 0 || ((szAvg - 8) >> 3) >= BLOOD_OT_SIZE ||
                    sxs[3] > 200 || sxs[3] < -200 || sys[3] > 160 || sys[3] < -160) {
                    nBloodCull++; continue;
                }
                /* the cell + the flips (the splat's a = field_0 & 7) */
                int a = (int)p->c[0] & 7;
                int qq = (a >> 1) ^ 1; qq &= 1;
                int pp = (a ^ 1) & 1;
                int rr = pp ^ qq;
                int b2 = (a & 4) != 0;
                int cond_r  = ((!b2 && !rr) || (b2 && rr));
                int cond_p  = ((!b2 && !pp) || (b2 && pp));
                int cond_q  = ((!b2 && !qq) || (b2 && qq));
                /* W183 (the u-base law, env_effects.c:1599): field_17C =
                 * (!(field_0 & 8)) << 5 — the RAW UNMASKED cell (the
                 * spawn's Rng(0,15)), so half the splats read the u
                 * 32..63 column; the old code masked `a` to 3 bits
                 * first (a & 8 always 0) AND inverted the ternary's
                 * polarity, pinning ub to 0 for every splat. */
                int ub = (!((int)p->c[0] & 8)) ? 32 : 0;
                int vb = (p->flags == 3) ? 224 :
                         ((agePre / 408 > 7 ? 7 : agePre / 408) << 5);
                int uc[4] = { cond_r ? 0 : 0x1F, cond_p ? 0 : 0x1F,
                              cond_p ? 0x1F : 0, cond_r ? 0x1F : 0 };
                int vc[4] = { b2 ? 0x1F : 0, cond_q ? 0x1F : 0,
                              cond_q ? 0 : 0x1F, (a < 4) ? 0x1F : 0 };
                int uvs[4][2];
                for (int k = 0; k < 4; k++) {
                    uvs[k][0] = (ub + uc[k]) - BLOOD_TIM_SPLAT_U;
                    uvs[k][1] = vb + vc[k];
                }
                /* the brightness (:1717-1728) */
                int bright;
                if (p->flags == 1) {
                    bright = 0xFF - (agePre * 0x10) / 204;
                    if (bright < 0x80) bright = 0x80;
                } else if (p->flags == 2) {
                    bright = (int)p->c[3];    /* the data_190-fade stand-in */
                } else {
                    bright = (int)p->c[3] - (agePre * 8) / 204;
                    if (bright < 0) bright = 0;
                }
                int p1[3], p2[3];
                blood_80055A90_colors(R, bright, szAvg, p1, p2);
                int bucket = (int)(szAvg >> 3);
                /* W183 (the lit-stack law, env_effects.c:1747/:1758/:1764/
                 * :1766/:1771): the u1 word puts tpage 0x4B (75, ABR-2)
                 * on poly[0]; the u0 word hardcodes clut 0x93 = 147 =
                 * row 2; the :1764 copy carries BOTH to [2] BEFORE the
                 * :1766 tpage=0x2B override — so [0] is tp43/ABR-1/
                 * clut 147, [1] is tp75/ABR-2/clut color (the :1771
                 * write), and [2] stays tp75/ABR-2/clut 147. The old
                 * code had [2] on ABR-1 with the color row on all
                 * three (the pool's own stack was already correct). */
                struct { int abl; int clut; int prim; } passes[3] = {
                    { 1, 2, 0 }, { 2, color, 1 }, { 2, 2, 0 } };
                for (int k = 0; k < 3 && nPost < nPostCap; k++) {
                    PostEnt pe;
                    memset(&pe, 0, sizeof(pe));
                    pe.bucket = bucket; pe.seq = seq++; pe.kind = 7;
                    pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                    FireDraw *fd = &pe.fdraw;
                    fd->sheet = 8;
                    fd->clutRow = passes[k].clut;
                    fd->ablend = passes[k].abl;
                    const int *cc = passes[k].prim ? p2 : p1;
                    fd->primR = cc[0]; fd->primG = cc[1]; fd->primB = cc[2];
                    fd->depth = (float)szAvg * (1.0f / 256.0f);
                    fd->x0 = (int)floorf((float)(160 + sxs[0]) * scaleX); fd->y0 = (int)floorf((float)(112 + sys[0]) * scaleY);
                    fd->x1 = (int)floorf((float)(160 + sxs[1]) * scaleX); fd->y1 = (int)floorf((float)(112 + sys[1]) * scaleY);
                    fd->x2 = (int)floorf((float)(160 + sxs[2]) * scaleX); fd->y2 = (int)floorf((float)(112 + sys[2]) * scaleY);
                    fd->x3 = (int)floorf((float)(160 + sxs[3]) * scaleX); fd->y3 = (int)floorf((float)(112 + sys[3]) * scaleY);
                    fd->u0 = uvs[0][0]; fd->v0 = uvs[0][1];
                    fd->u1 = uvs[1][0]; fd->v1 = uvs[1][1];
                    fd->u2 = uvs[2][0]; fd->v2 = uvs[2][1];
                    fd->u3 = uvs[3][0]; fd->v3 = uvs[3][1];
                    post[nPost++] = pe; nBloodDraw++;
                }
            } else if (p->type >= 15 && p->type <= 19) {
                /* ---- the MUZZLE FLASH (types 15-19, func_80063A50
                 * :2292-2470) — 6 sub-flash quads per particle per
                 * frame, one per phase k 0..5. W233 (family 5):
                 * Math_RotMatrixZxyNegGte REPLACES the matrix's
                 * rotation (libkmath.s:490-511: the ZxyNegGte tail
                 * STORES t0..t8 straight over the a1 matrix — it does
                 * NOT compose with the bone matrix the case head
                 * computed; the bone matrix is consumed by the muzzle
                 * point alone), so the quad orientation is the
                 * spawn's rotY/rotX + the per-k jitter in WORLD axes.
                 * The PoC's verbatim ZxyNeg twin (sh1_render.c,
                 * v27.2's register-exact port). */
                static const int wfxFlash[5][5] = {
                    /* type, 1DC, 1E0, 1E4, 1E8 (func_80063A50 :2299-2351) */
                    { 15, 0xCC, 0x333, 0xA3, 0x100 },
                    { 16, 0xCC, 0x28F, 0xCC, 0x180 },
                    { 17, 0xA3, 0x2E1, 0x51,  0xC0 },
                    { 18, 0x7A, 0x333, 0xA3, 0x100 },
                    { 19, 0xCC, 0x333, 0xA3, 0x100 },
                };
                int fr = -1;
                for (int k = 0; k < 5; k++)
                    if (wfxFlash[k][0] == (int)p->type) { fr = k; break; }
                if (fr < 0) continue;
                int abandoned = 0;
                for (int k = 0; k < 6 && !abandoned && nPost < nPostCap;
                     k++) {
                    /* field_1D0 = field_10.field_0 (the s32 = the
                     * Rng(0,1023) seed | 0<<16) + Q12(k)/6 (:2376) */
                    int32_t phase = blood_f10_s32(p) +
                                    (BLOOD_Q12(k) / 6);
                    /* the jittered angles (:2378-2381): the yaw is read
                     * UNSIGNED through the union ((u16)field_C.
                     * s_0.field_0), the pitch signed;
                     * Math_SetSVectorFastSum stores s16s (the wrap) */
                    int32_t yaw = (int32_t)(uint32_t)(
                        (uint32_t)p->c[0] | ((uint32_t)p->c[1] << 8));
                    int32_t yawJ = yaw + BLOOD_Q12_MULT(wfxFlash[fr][4],
                                sh_math_cos((int)phase)) - 1024;
                    int32_t pitJ = (int32_t)blood_fC_u16_2(p) +
                                BLOOD_Q12_MULT(wfxFlash[fr][4],
                                sh_math_sin((int)phase));
                    int rotIn[3] = {
                        (int)(int16_t)(uint16_t)(int32_t)yawJ,
                        (int)(int16_t)(uint16_t)(int32_t)pitJ,
                        (int)phase,
                    };
                    int m9[9];
                    sh1x_rot_matrix_zxy_neg(rotIn, m9);
                    /* the 4 corners (:2389-2398): x = +1E4 odd / -1E4
                     * even, y = 0, z = 1E0 for the first pair —
                     * rotated through M (gte rt sf=1: the Q12-matrix
                     * MACs >> 12, the s64 product discipline) */
                    int32_t sxs[4], sys[4], szs[4];
                    int ok = 1;
                    for (int c = 0; c < 4; c++) {
                        int32_t vx = (c & 1) ? wfxFlash[fr][3]
                                             : -wfxFlash[fr][3];
                        int32_t vz = (c < 2) ? wfxFlash[fr][2] : 0;
                        int32_t cxr = (int32_t)(((int64_t)m9[0] * vx +
                                                 (int64_t)m9[2] * vz) >> 12);
                        int32_t cyr = (int32_t)(((int64_t)m9[3] * vx +
                                                 (int64_t)m9[5] * vz) >> 12);
                        int32_t czr = (int32_t)(((int64_t)m9[6] * vx +
                                                 (int64_t)m9[8] * vz) >> 12);
                        /* the world corner (the engine: Q8_TO_Q4(pos +
                         * corner) - camQ4, the rtps/rtpt space — the
                         * PoC projects from the real camera, the fire
                         * family's documented deviation) */
                        float gx = (float)((int32_t)p->wx + cxr) *
                                   (1.0f / 256.0f);
                        float gy = -(float)((int32_t)p->y + cyr) *
                                   (1.0f / 256.0f);
                        float gz = -(float)((int32_t)p->wz + czr) *
                                   (1.0f / 256.0f);
                        if (gteViewP) {
                            gte_rtps_world(&sxs[c], &sys[c], &szs[c],
                                           gteViewP, gx, gy, gz);
                            continue;
                        }
                        float ccx = viewProj.m[0]*gx + viewProj.m[4]*gy +
                                    viewProj.m[8]*gz + viewProj.m[12];
                        float ccy = viewProj.m[1]*gx + viewProj.m[5]*gy +
                                    viewProj.m[9]*gz + viewProj.m[13];
                        float ccw = viewProj.m[3]*gx + viewProj.m[7]*gy +
                                    viewProj.m[11]*gz + viewProj.m[15];
                        if (ccw <= 1e-6f) { ok = 0; break; }
                        float vvz = view.m[2]*gx + view.m[6]*gy +
                                    view.m[10]*gz + view.m[14];
                        float d = -vvz;
                        if (d <= 0.05f) { ok = 0; break; }
                        float fsx = (ccx / ccw + 1.0f) * 0.5f * (float)fb->w;
                        float fsy = (1.0f - (ccy / ccw + 1.0f) * 0.5f) *
                                    (float)fb->h;
                        if (R->opts.ps1)
                            gte_snap_screen(&fsx, &fsy, R->enginePixScale,
                                            R->enginePixScaleY);
                        sxs[c] = (int32_t)floorf(fsx / scaleX) - 160;
                        sys[c] = (int32_t)floorf(fsy / scaleY) - 112;
                        szs[c] = (int32_t)floorf(d * 256.0f);
                    }
                    if (!ok) continue;
                    /* the merged SZ (:2416) + the corner-4 cull
                     * (:2418-2423 — reads ONLY the 4th corner's sxy;
                     * a RETURN abandons the whole particle's remaining
                     * sub-flashes, the engine's own mid-loop exit) */
                    int32_t szAvg = (szs[0] + szs[1] + szs[2] + szs[3]) >> 2;
                    if (szAvg <= 0 || (szAvg >> 3) >= BLOOD_OT_SIZE ||
                        sxs[3] > 200 || sxs[3] < -200 ||
                        sys[3] > 160 || sys[3] < -160) {
                        abandoned = 1;
                        break;
                    }
                    /* the color (:2445-2452) VERBATIM inverted-looking:
                     * !dark && !flashlightAllowed -> the DIM pair, else
                     * the BRIGHT pair (the code byte 0x2E = FT4 +
                     * SEMI_TRANS rides the r0 word) */
                    int pr, pg, pb;
                    if (!(R->env->cur.effectsInfo.flags[0] &
                          SHENV_FLAG_DARKENV) &&
                        !(R->env->cur.effectsInfo.flags[0] &
                          SHENV_FLAG_FLASHLIGHT)) {
                        pr = 0x30; pg = 0x30; pb = 0x10;
                    } else {
                        pr = 0x60; pg = 0x60; pb = 0x40;
                    }
                    /* the UV (:2457-2463) — the decoded packed words:
                     * field_B != 0 -> u 255/254/255/224; == 0 -> u
                     * 224/255/224/225; v 128/128/159/159 both — the
                     * 32x32 cell at u 224..255 v 128..159, LOCAL to
                     * the muzzle sheet (BLOOD_TIM_MUZZLE_U/_V_BASE) */
                    int uc[4], vc[4];
                    if (p->flags) {
                        uc[0] = 255; uc[1] = 254; uc[2] = 255; uc[3] = 224;
                    } else {
                        uc[0] = 224; uc[1] = 255; uc[2] = 224; uc[3] = 225;
                    }
                    vc[0] = 128; vc[1] = 128; vc[2] = 159; vc[3] = 159;
                    PostEnt pe;
                    memset(&pe, 0, sizeof(pe));
                    pe.bucket = (int)(szAvg >> 3); pe.seq = seq++;
                    pe.kind = 7; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                    FireDraw *fd = &pe.fdraw;
                    fd->sheet = 10;             /* the BLD muzzle cell */
                    fd->clutRow = 3;            /* clut 0x00D3 = (304,3) */
                    fd->ablend = 1;             /* tpage 43 ABR-1 */
                    fd->primR = pr; fd->primG = pg; fd->primB = pb;
                    fd->depth = (float)szAvg * (1.0f / 256.0f);
                    fd->x0 = (int)floorf((float)(160 + sxs[0]) * scaleX);
                    fd->y0 = (int)floorf((float)(112 + sys[0]) * scaleY);
                    fd->x1 = (int)floorf((float)(160 + sxs[1]) * scaleX);
                    fd->y1 = (int)floorf((float)(112 + sys[1]) * scaleY);
                    fd->x2 = (int)floorf((float)(160 + sxs[2]) * scaleX);
                    fd->y2 = (int)floorf((float)(112 + sys[2]) * scaleY);
                    fd->x3 = (int)floorf((float)(160 + sxs[3]) * scaleX);
                    fd->y3 = (int)floorf((float)(112 + sys[3]) * scaleY);
                    fd->u0 = uc[0] - BLOOD_TIM_MUZZLE_U;
                    fd->v0 = vc[0] - BLOOD_TIM_MUZZLE_V_BASE;
                    fd->u1 = uc[1] - BLOOD_TIM_MUZZLE_U;
                    fd->v1 = vc[1] - BLOOD_TIM_MUZZLE_V_BASE;
                    fd->u2 = uc[2] - BLOOD_TIM_MUZZLE_U;
                    fd->v2 = vc[2] - BLOOD_TIM_MUZZLE_V_BASE;
                    fd->u3 = uc[3] - BLOOD_TIM_MUZZLE_U;
                    fd->v3 = vc[3] - BLOOD_TIM_MUZZLE_V_BASE;
                    if (nPost < nPostCap) { post[nPost++] = pe; nBloodDraw++; }
                }
            } else if (p->type >= 20 && p->type <= 22) {
                /* ---- the SMOKE PUFF (types 20-22, func_80064334
                 * :2472-2627) — the center projection is the preamble
                 * above (the engine's rtps of the Q12_TO_Q8(pos) -
                 * cam triple, :2512-2527) */
                int rise, death;
                if (p->type == 22) { rise = BLOOD_Q12F(0.04f);
                                      death = BLOOD_Q12F(0.35f); }
                else               { rise = BLOOD_Q12F(0.05f);
                                      death = BLOOD_Q12F(0.4f); }
                if (SZ <= 0 || (SZ >> 3) >= BLOOD_OT_SIZE ||
                    rx > 200 || rx < -200 || ry > 160 || ry < -160) {
                    nBloodCull++;
                    continue;
                }
                /* the half-size (:2529): ((field_158 >> 6) + 16) * the
                 * projection distance 224 / SZ — field_158 = the
                 * PRE-advance AGE (the tick's fxAgePre record) */
                int half = ((int)(p->fxAgePre >> 6) + 16) *
                           BLOOD_GEOM_SCREEN / (int)SZ;
                /* the brightness (:2550-2557): field_15A = the
                 * PRE-advance RISE (the tick's agePre record) */
                int bright;
                if ((int)p->agePre < (death >> 3)) {
                    bright = (((int)p->agePre << 9) / death) + 48;
                    if (bright > 128) bright = 128;
                } else {
                    bright = 120 - ((int)p->agePre * 120) / death;
                    if (bright < 0) bright = 0;
                }
                /* the UV (:2539-2546) — the engine words: u 224/255/
                 * 224/255, v 160+s*32 / 191+s*32 (s = field_B 0..2),
                 * clut 0x0113 = (304,4), tpage 43 ABR-1 — LOCAL to the
                 * smoke sheet (the region's v base 160:
                 * g_smokeTexIdx's own 3-sprite stack) */
                int sRow = (int)p->flags;
                int uvs[4][2] = {
                    { 0,  sRow * 32 }, { 31, sRow * 32 },
                    { 0,  sRow * 32 + 31 }, { 31, sRow * 32 + 31 },
                };
                int xe[4] = { 160 + rx - half, 160 + rx + half,
                              160 + rx - half, 160 + rx + half };
                int ye[4] = { 112 + ry - half, 112 + ry - half,
                              112 + ry + half, 112 + ry + half };
                int bucket = (int)(SZ >> 3);
                if (!(R->env->cur.effectsInfo.flags[0] &
                      SHENV_FLAG_DARKENV) &&
                    !(R->env->cur.effectsInfo.flags[0] &
                      SHENV_FLAG_FLASHLIGHT)) {
                    /* the LIT pair (:2559-2589): func_80055A90's TWO
                     * outputs — poly[0] takes the SECOND (field_130,
                     * the DPCL pass2) with clut (304,4); poly[1] = the
                     * copy with clut OVERRIDDEN to 0x93 = (304,2) —
                     * the BLOOD row — taking the FIRST (field_134, the
                     * DPCS pass1). The addPrim order poly[0], prio[0],
                     * poly[1], prio[1] -> the OT LIFO paints poly[1]
                     * below (the seq-ascending emission reproduces
                     * it). The two DR_PRIO SetPriority packets are
                     * draw-priority control prims with no software-
                     * framebuffer twin (documented, not emitted). */
                    int p1[3], p2[3];
                    blood_80055A90_colors(R, bright, SZ, p1, p2);
                    struct { int sheet; int clut; const int *cc; } passes[2] = {
                        { 3,  4, p2 },   /* clut (304,4): sheet 3's own */
                        { 12, 2, p1 },   /* clut (304,2): the BLD smoke
                                          * region through the blood
                                          * clut rows — sheet 12 */
                    };
                    for (int q = 0; q < 2 && nPost < nPostCap; q++) {
                        PostEnt pe;
                        memset(&pe, 0, sizeof(pe));
                        pe.bucket = bucket; pe.seq = seq++;
                        pe.kind = 7; pe.item = -1; pe.tri0 = -1;
                        pe.ntri = 0;
                        FireDraw *fd = &pe.fdraw;
                        fd->sheet = passes[q].sheet;
                        fd->clutRow = passes[q].clut;
                        fd->ablend = 1;         /* tpage 43 ABR-1 */
                        fd->primR = passes[q].cc[0];
                        fd->primG = passes[q].cc[1];
                        fd->primB = passes[q].cc[2];
                        fd->depth = (float)SZ * (1.0f / 256.0f);
                        fd->x0 = (int)floorf((float)xe[0] * scaleX);
                        fd->y0 = (int)floorf((float)ye[0] * scaleY);
                        fd->x1 = (int)floorf((float)xe[1] * scaleX);
                        fd->y1 = (int)floorf((float)ye[1] * scaleY);
                        fd->x2 = (int)floorf((float)xe[2] * scaleX);
                        fd->y2 = (int)floorf((float)ye[2] * scaleY);
                        fd->x3 = (int)floorf((float)xe[3] * scaleX);
                        fd->y3 = (int)floorf((float)ye[3] * scaleY);
                        fd->u0 = uvs[0][0]; fd->v0 = uvs[0][1];
                        fd->u1 = uvs[1][0]; fd->v1 = uvs[1][1];
                        fd->u2 = uvs[2][0]; fd->v2 = uvs[2][1];
                        fd->u3 = uvs[3][0]; fd->v3 = uvs[3][1];
                        post[nPost++] = pe; nBloodDraw++;
                    }
                } else {
                    /* the UNLIT single quad (:2590-2598):
                     * func_80055E90 — the DPCS of the world tint at
                     * alpha = Q12(1) - fade*32 (bodyprog_80055028.c
                     * :112-128) */
                    int alpha = 4096 - bright * 32;
                    int c0 = R->env ? gte_dpcs_fc0(
                                 R->env->worldTintColor[0], alpha) : 128;
                    int c1 = R->env ? gte_dpcs_fc0(
                                 R->env->worldTintColor[1], alpha) : 128;
                    int c2 = R->env ? gte_dpcs_fc0(
                                 R->env->worldTintColor[2], alpha) : 128;
                    PostEnt pe;
                    memset(&pe, 0, sizeof(pe));
                    pe.bucket = bucket; pe.seq = seq++;
                    pe.kind = 7; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                    FireDraw *fd = &pe.fdraw;
                    fd->sheet = 3;      /* clut (304,4): sheet 3's own */
                    fd->clutRow = 4;
                    fd->ablend = 1;     /* tpage 43 ABR-1 */
                    fd->primR = c0; fd->primG = c1; fd->primB = c2;
                    fd->depth = (float)SZ * (1.0f / 256.0f);
                    fd->x0 = (int)floorf((float)xe[0] * scaleX);
                    fd->y0 = (int)floorf((float)ye[0] * scaleY);
                    fd->x1 = (int)floorf((float)xe[1] * scaleX);
                    fd->y1 = (int)floorf((float)ye[1] * scaleY);
                    fd->x2 = (int)floorf((float)xe[2] * scaleX);
                    fd->y2 = (int)floorf((float)ye[2] * scaleY);
                    fd->x3 = (int)floorf((float)xe[3] * scaleX);
                    fd->y3 = (int)floorf((float)ye[3] * scaleY);
                    fd->u0 = uvs[0][0]; fd->v0 = uvs[0][1];
                    fd->u1 = uvs[1][0]; fd->v1 = uvs[1][1];
                    fd->u2 = uvs[2][0]; fd->v2 = uvs[2][1];
                    fd->u3 = uvs[3][0]; fd->v3 = uvs[3][1];
                    if (nPost < nPostCap) { post[nPost++] = pe; nBloodDraw++; }
                }
                /* the DRIFT block (:2601-2623) — the engine mutates the
                 * position AFTER the emission (the fused order's own
                 * tail; the collect's drawer-side-mutation precedent,
                 * W183's cullKill). The condition: the type's rise
                 * constant < the PRE-advance age (field_158). */
                if (rise < (int)p->fxAgePre) {
                    int32_t h = (int32_t)blood_fC_s16_0(p);
                    int32_t ts = BLOOD_Q12_MULT_PRECISE(p->fxS4,
                                                        BLOOD_Q12F(0.1f));
                    p->x += BLOOD_Q12_MULT(ts, sh_math_sin((int)h));
                    p->z += BLOOD_Q12_MULT(ts, sh_math_cos((int)h));
                    /* the wind drift (:2612-2623) VERBATIM: *data_190
                     * -> >> 2; *data_18C -> >> 1; else (x*2)/3 —
                     * TIMESTEP_SCALE_30_FPS(s4, wind) = (wind*s4)/136.
                     * The corpus weapon rooms are INDOOR: the weather
                     * winds read 0, so every branch adds 0 (the
                     * structure is carried for the record; the module
                     * wind getter + the data_18C stand-in). */
                    int wx = 0, wz = 0;
                    sh1_weaponfx_wind_get(&wx, &wz);
                    int32_t dx = (int32_t)(((int64_t)wx * p->fxS4) /
                                           WEAPONFX_TS30);
                    int32_t dz = (int32_t)(((int64_t)wz * p->fxS4) /
                                           WEAPONFX_TS30);
                    if (sh1_blood_data190()) {
                        p->x += dx >> 2;
                        p->z += dz >> 2;
                    } else if (sh1_weaponfx_data18c()) {
                        p->x += dx >> 1;
                        p->z += dz >> 1;
                    } else {
                        p->x += (dx * 2) / 3;
                        p->z += (dz * 2) / 3;
                    }
                }
            } else if (p->type == 31) {
                /* ---- the FLARE RING (type 31, func_80064FC0
                 * :2644-2692) — the ONE-FRAME particle: freed at the
                 * draw head, BEFORE the projection (even a culled ring
                 * frees — the engine's own law, :2648) */
                p->type = 0;
                /* the cull: |sx| > 200 / |sy| > 160 ONLY (NO SZ cull,
                 * NO OT-range test — verbatim, :2657-2660) */
                if (rx > 200 || rx < -200 || ry > 160 || ry < -160) {
                    nBloodCull++;
                    continue;
                }
                /* the half-size (:2662): ((angle * the projection
                 * distance 224) / SZ) >> 4 — the DIV-BY-ZERO class:
                 * SZ == 0 is the MIPS UNPREDICTABLE divide (the
                 * worklog F1-adv precedent: guarded + documented, not
                 * invented) */
                if (SZ == 0) { nBloodCull++; continue; }
                int32_t half = ((int32_t)blood_fC_u16_2(p) *
                                BLOOD_GEOM_SCREEN / (int)SZ) >> 4;
                /* the quad (:2664-2673): +half on the 0/1 Y, -half on
                 * the 2/3 (the vertical mirror of the smoke's order) */
                int xe[4] = { 160 + rx - (int)half, 160 + rx + (int)half,
                              160 + rx - (int)half, 160 + rx + (int)half };
                int ye[4] = { 112 + ry + (int)half, 112 + ry + (int)half,
                              112 + ry - (int)half, 112 + ry - (int)half };
                PostEnt pe;
                memset(&pe, 0, sizeof(pe));
                /* the bucket (SZ - 32) >> 3 (:2688) — NEGATIVE for
                 * SZ < 32 (the engine's own org[] underflow class:
                 * addPrim writes below the OT base; the PoC's bucket-0
                 * clamp is the post sort's own floor) */
                int bucket = ((int)SZ - 32) >> 3;
                if (bucket < 0) bucket = 0;
                pe.bucket = bucket; pe.seq = seq++;
                pe.kind = 7; pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                FireDraw *fd = &pe.fdraw;
                fd->sheet = 11;         /* the FLARE CORE 64x64 sheet */
                fd->clutRow = 0;        /* kFlareClutCore (192,6) — one row */
                fd->ablend = 1;         /* tpage 0x2C = 44, ABR-1 */
                fd->primR = 0x20; fd->primG = 0x10; fd->primB = 16;
                fd->depth = (float)SZ * (1.0f / 256.0f);
                fd->x0 = (int)floorf((float)xe[0] * scaleX);
                fd->y0 = (int)floorf((float)ye[0] * scaleY);
                fd->x1 = (int)floorf((float)xe[1] * scaleX);
                fd->y1 = (int)floorf((float)ye[1] * scaleY);
                fd->x2 = (int)floorf((float)xe[2] * scaleX);
                fd->y2 = (int)floorf((float)ye[2] * scaleY);
                fd->x3 = (int)floorf((float)xe[3] * scaleX);
                fd->y3 = (int)floorf((float)ye[3] * scaleY);
                /* the UV (:2680-2686): u 0/63/0/63, v 0/0/63/63 — the
                 * flare core's own 64x64 window */
                fd->u0 = 0;  fd->v0 = 0;
                fd->u1 = 63; fd->v1 = 0;
                fd->u2 = 0;  fd->v2 = 63;
                fd->u3 = 63; fd->v3 = 63;
                if (nPost < nPostCap) { post[nPost++] = pe; nBloodDraw++; }
            } else {
                /* ---- the POOL (types 3/4 — the type-3 death-spray
                 * pools share the type-4 drawer with two deltas:
                 * var_s7 = 0xC and the advance-head NPC free, both in
                 * the tick; the collect's delta is the bucket bias
                 * below) ---- */
                /* W183 (the Q12(20) Manhattan camera cull,
                 * env_effects.c:1942-1948 — the pool draws nothing
                 * beyond 20 m; draw-only, no kill): the engine's own
                 * vwGetViewPosition test, the splat's TU form above. */
                {
                    int32_t camX = sh_f2i_sat(floorf(cam->pos.x * 4096.0f));
                    int32_t camZ = sh_f2i_sat(floorf(-cam->pos.z * 4096.0f));
                    int32_t dx = camX - p->wx; if (dx < 0) dx = -dx;
                    int32_t dz = camZ - p->wz; if (dz < 0) dz = -dz;
                    if (dx + dz > 20 * 4096) {
                        nBloodCull++;
                        continue;
                    }
                }
                /* W183 (#814, env_effects.c:1924): field_208 is the
                 * PRE-advance age snapshot — the ramps below read it
                 * (the old code read the post-advance age, decaying the
                 * drawn pool one tick early). */
                int age = (int)p->agePre;
                /* W187: the ramp branch's OWN per-frame RNG draw — the
                 * engine's fused drawer consumes ONE Rng_GenerateUInt
                 * (0, 1) every frame a DRAWN pool's pre-advance age is
                 * below Q12(5), BEFORE the 4-surface regrow probe
                 * (env_effects.c:1950-1967: the >= Q12(5) branch takes
                 * the full radius with NO draw; the ramp branch draws,
                 * then probes the cross or the corner surfaces per the
                 * drawn value — both pass on the flat-floor stand-in).
                 * Consumed HERE — after the Q12(20) cull's own return —
                 * the cullKill mutation's precedent (W183): the engine
                 * culls at :1942-1948 BEFORE the radius branch. */
                if (age < 4096 * 5)
                    sh1_blood_pool_regrow_draw(Bd);
                int radius = age >= 4096 * 5 ? (int)p->poolRadius :
                             (int)(((int64_t)age * p->poolRadius) /
                                    (4096 * 5));
                int bright;
                if (sh1_blood_data190() && age > 4096 * 5) {
                    /* the fade rides the data_190 branch ONLY
                     * (env_effects.c:1926-1939: indoor pools park at
                     * Q12(5) — the age never passes it, bright 160) */
                    bright = 160 - ((age - 4096 * 5) >> 10);
                    if (bright < 32) bright = 32;
                } else {
                    bright = 160;
                }
                /* W233 (family 3): the RAW field_B sheet row — the
                 * engine's field_210 = (field_B << 13) + 224 packs the
                 * RAW byte into v (func_80062708 :1995/:2042, v =
                 * field_B*32 + i*8), NOT field_B & 3. The two coincide
                 * on every reachable state (the type-4 spawn writes
                 * Rng(0,3); the type-3 death spray writes Rng(4,7)
                 * whose bit 2 is the 2.5 s shrink-timer flag — consumed
                 * invisibly BEFORE the first draw, :1912-1922, so the
                 * drawn rows are 0..3 — the decomp's own flow; the old
                 * session-spec's "rows 4..7 are drawn" reading was
                 * wrong), but the raw read is the verbatim law and the
                 * 256-tall pool sheet (blood_bld_data.h) covers every
                 * row the spawn law addresses. */
                int sheetRow = p->flags;
                /* the lattice is in the gte's OWN Q8 world space — the
                 * engine builds every corner as Q12_TO_Q8(pos) - camQ8
                 * - radius + (radius >> 1)*j (func_80062708 :1997-2006,
                 * Math_SetSVectorFastSum's args are ALREADY Q8: the
                 * subtraction rides AFTER the Q12_TO_Q8, so the radius
                 * (field_2DC = the spawn's raw u16, POOL1's 120 / HP1F03's
                 * 0x48) is Q8 — 120/256 m = 0.47 m. The splat's half is
                 * the OTHER form (Q12_TO_Q8(pos - half), :1559-1576 — the
                 * subtraction rides INSIDE, so ITS half is Q12). */
                int32_t lat[5][5][3];
                int32_t cx8 = p->wx >> 4, cy8 = (int32_t)p->y >> 4;
                int32_t cz8 = p->wz >> 4;
                for (int ii = 0; ii < 5; ii++)
                    for (int jj = 0; jj < 5; jj++) {
                        lat[ii][jj][0] = cx8 - radius + ((radius >> 1) * jj);
                        lat[ii][jj][1] = cy8;
                        lat[ii][jj][2] = cz8 - radius + ((radius >> 1) * ii);
                    }
                for (int ii = 0; ii < 4 && nPost < nPostCap; ii++) {
                    for (int jj = 0; jj < 4 && nPost < nPostCap; jj++) {
                        int32_t sxs[4], sys[4], szs[4];
                        int ok = 1;
                        int32_t *cs[4] = { lat[ii][jj], lat[ii][jj + 1],
                                           lat[ii + 1][jj], lat[ii + 1][jj + 1] };
                        for (int c = 0; c < 4; c++) {
                            /* the lattice is already Q8 (the engine's own
                             * gte space) — no further >>4 */
                            float gx = (float)cs[c][0] * (1.0f / 256.0f);
                            float gy = -(float)cs[c][1] * (1.0f / 256.0f);
                            float gz = -(float)cs[c][2] * (1.0f / 256.0f);
                            if (gteViewP) {
                                /* W183 (R1): center-relative out — no
                                 * -160/-112 (the spray's law above) */
                                gte_rtps_world(&sxs[c], &sys[c], &szs[c], gteViewP, gx, gy, gz);
                                continue;
                            }
                            float cx = viewProj.m[0]*gx + viewProj.m[4]*gy + viewProj.m[8]*gz  + viewProj.m[12];
                            float cy = viewProj.m[1]*gx + viewProj.m[5]*gy + viewProj.m[9]*gz  + viewProj.m[13];
                            float cw = viewProj.m[3]*gx + viewProj.m[7]*gy + viewProj.m[11]*gz + viewProj.m[15];
                            if (cw <= 1e-6f) { ok = 0; break; }
                            float vz = view.m[2]*gx + view.m[6]*gy + view.m[10]*gz + view.m[14];
                            float d = -vz;
                            if (d <= 0.05f) { ok = 0; break; }
                            float fsx = (cx / cw + 1.0f) * 0.5f * (float)fb->w;
                            float fsy = (1.0f - (cy / cw + 1.0f) * 0.5f) * (float)fb->h;
                            if (R->opts.ps1)
                                gte_snap_screen(&fsx, &fsy, R->enginePixScale, R->enginePixScaleY);
                            sxs[c] = (int32_t)floorf(fsx / scaleX) - 160;
                            sys[c] = (int32_t)floorf(fsy / scaleY) - 112;
                            szs[c] = (int32_t)floorf(d * 256.0f);
                        }
                        if (!ok) { if (getenv("FOGPOC_ITDBG")) nDbgPoolSkip++; continue; }
                        int32_t szAvg = (szs[0] + szs[1] + szs[2] + szs[3]) >> 2;
                        if (szAvg <= 0 || (szAvg >> 3) >= BLOOD_OT_SIZE ||
                            sxs[0] > 200 || sxs[0] < -200 ||
                            sys[0] > 160 || sys[0] < -160) {
                            if (getenv("FOGPOC_ITDBG")) nDbgPoolSkip++;
                            continue;
                        }
                        if (getenv("FOGPOC_ITDBG") && nDbgPoolPrinted < 6) {
                            nDbgPoolPrinted++;
                            fprintf(stderr, "ITDBG pool cell %d,%d: sx=%d..%d sy=%d..%d szAvg=%d\n",
                                    ii, jj, (int)sxs[0], (int)sxs[3], (int)sys[0], (int)sys[3], (int)szAvg);
                        }
                        int p1[3], p2[3];
                        blood_80055A90_colors(R, bright, szAvg, p1, p2);
                        int u = (224 + jj * 8) - BLOOD_TIM_POOL_U;
                        int v = sheetRow * 32 + ii * 8;
                        /* W233 (family 3): var_s7 — the OT bucket bias
                         * is 0x100 for the type-4 pool but 0xC for the
                         * type-3 death-spray pool (func_80062708
                         * :1898-1910's head, consumed at :2100/:2111:
                         * addPrim(OT[(field_20C + var_s7) >> 3])). */
                        int bucket = (int)((szAvg +
                                    (p->type == 3 ? 0xC : 0x100)) >> 3);
                        /* the POOL's own color row: c[1] (the spawn's
                         * field_C.s_1.field_1 = the func_8005F55C remap,
                         * func_800625F4 :1877) — NOT c[2], which for the
                         * pool is the RADIUS's low byte (field_C.s_0.
                         * field_2) */
                        int pcolor = p->c[1];
                        /* [0] ABR-1 clut 2 pass1 / [1] ABR-2 clut var
                         * pass2 / [2] ABR-2 clut 2 pass1 (:2082-2105) */
                        struct { int abl; int clut; int prim; } passes[3] = {
                            { 1, 2, 0 }, { 2, pcolor, 1 }, { 2, 2, 0 } };
                        for (int k = 0; k < 3 && nPost < nPostCap; k++) {
                            PostEnt pe;
                            memset(&pe, 0, sizeof(pe));
                            pe.bucket = bucket; pe.seq = seq++; pe.kind = 7;
                            pe.item = -1; pe.tri0 = -1; pe.ntri = 0;
                            FireDraw *fd = &pe.fdraw;
                            fd->sheet = 9;
                            fd->clutRow = passes[k].clut;
                            fd->ablend = passes[k].abl;
                            const int *cc = passes[k].prim ? p2 : p1;
                            fd->primR = cc[0]; fd->primG = cc[1]; fd->primB = cc[2];
                            if (getenv("FOGPOC_ITDBG") && ii == 0 && jj == 0)
                                fprintf(stderr, "ITDBG pool cell: bucket=%d szAvg=%d sx0=%d sy0=%d clut=%d abl=%d prim=%d,%d,%d u=%d v=%d\n",
                                        bucket, (int)szAvg, (int)sxs[0], (int)sys[0],
                                        passes[k].clut, passes[k].abl,
                                        fd->primR, fd->primG, fd->primB, u, v);
                            fd->depth = (float)szAvg * (1.0f / 256.0f);
                            fd->x0 = (int)floorf((float)(160 + sxs[0]) * scaleX); fd->y0 = (int)floorf((float)(112 + sys[0]) * scaleY);
                            fd->x1 = (int)floorf((float)(160 + sxs[1]) * scaleX); fd->y1 = (int)floorf((float)(112 + sys[1]) * scaleY);
                            fd->x2 = (int)floorf((float)(160 + sxs[2]) * scaleX); fd->y2 = (int)floorf((float)(112 + sys[2]) * scaleY);
                            fd->x3 = (int)floorf((float)(160 + sxs[3]) * scaleX); fd->y3 = (int)floorf((float)(112 + sys[3]) * scaleY);
                            fd->u0 = u;     fd->v0 = v;
                            fd->u1 = u + 7; fd->v1 = v;
                            fd->u2 = u;     fd->v2 = v + 7;
                            fd->u3 = u + 7; fd->v3 = v + 7;
                            post[nPost++] = pe; nBloodDraw++;
                        }
                    }
                }
            }
        }
        if (R->snowDump)
            fprintf(R->snowDump, "blood frame: live=%d candidates=%d culled=%d quads=%d (poolCellSkip=%d)\n",
                    Bd->liveCount, nBloodCand, nBloodCull, nBloodDraw, nDbgPoolSkip);
    }


    /* ---- v14/v15: collect the QUADS (ALL materials) as per-quad OT entries --
     * Walk the items in DrawItem (GLTF node) order and the index
     * stream in prim order — the engine's add order. The converter
     * (v10ipd2gltf.py) triangulates every IPD quad as (v0,v1,v2)+(v1,v3,v2),
     * so quad pairs are reconstructed by the pattern
     *   idx[k+3]==idx[k+1] && idx[k+5]==idx[k+2]
     * (a degenerate quad has v3==v2 and still matches; its 2nd triangle
     * rasterizes to zero area, exactly like the GT4 on real hardware).
     * Bucket rules per engine path:
     *  OPAQUE + BLEND (Gfx_MeshDraw — STP or not, all fog/enum branches):
     *    OTZ = MAX vertex SZ Q8, `<=0 -> no entry`, `<=32 -> 32`,
     *    `> field_1C -> the whole quad is skipped` (the engine per-QUAD far
     *    cull, bodyprog_80056D8C.c:729-731 — v15 now applies it at entry
     *    creation exactly like the engine; v13/v14 applied it per-triangle
     *    at raster time); bucket = (OTZ >> 1) >> 2 = OTZ >> 3.
     *  MASK (Gfx_BillboardDraw): CENTER depth (the RotTransPers of the quad
     *    anchor): cQ6 = Q8>>2, `<= 32 (0.5 m) -> no entry`; bucket = cQ6>>1
     *    (the billboard far cull `temp_a0 < sp494` also drops the quad —
     *    applied with the same farCullQ8).
     * v16 (TWO verbatim engine additions):
     *  1. MESH quads (OPAQUE+BLEND) bucket at it->otBase + (OTZ >> 3) —
     *     the per-model OT SECTION BASE of func_80057090/func_800571D0
     *     (base 2 for the standard layer, 0 for N-signs, 4 for 7203_xx_,
     *     33 for CHAIN1/2_2, 66 for 7222_1_B/DOOR1_BA, 99 for the B/
     *     chain-1 models — see IPD_MODEL_LAYERS). MASK/billboard quads
     *     and snow/rain flakes keep the base-0 section (Gfx_BillboardDraw
     *     and Particle_SnowDraw add at org[z>>3] with NO base).
     *  2. MESH quads pass the engine's gte_NormalClip BACKFACE CULL
     *     (Gfx_MeshDraw, bodyprog_80056D8C.c:734-748 and the identical
     *     923-939/1046-1062/1235-1251/1375-1391 blocks in EVERY branch):
     *     the quad is skipped when nclip(v0,v1,v2) <= 0 AND
     *     nclip(v3,v1,v2) >= 0 — the dual test accepts a quad whose
     *     SECOND triangle is front-facing while the first is degenerate,
     *     and culls fully-backfacing quads. v15's raster accepted BOTH
     *     windings, so backfacing copies of every wall/bush/fence quad
     *     painted over visible geometry (flicker + the wrong dark pileups
     *     in the night bush region). The nclip is computed on the SNAPPED
     *     screen coords (the GTE SXY FIFO stores), and NOT applied to
     *     MASK items (Gfx_BillboardDraw has no cull — the converter marks
     *     BILLBOARD_LEAF doubleSided for exactly this reason).           */
    /* ==================================================================
     * v24 — the WorldMap_Draw SUBCELL WINDOW (engine-verbatim).
     * world_map.c:1348-1447 WorldMap_Draw:
     *   curPosX/curPosZ = camera pos Q8 (this PoC: cam->pos*256)
     *   chunkEdgeX/Z    = ipdHdr->chunkX/Z * Q8(CHUNK_SIZE=40)  [10240 Q8]
     *   subchunkX = FLOOR_TO_STEP(curPosX-chunkEdgeX, Q8(8)) clamped [0,4]
     *   subchunkZ likewise;
     *   modelOrderIdxs = &textureCount + z*10 + x*2  -> (start, count)
     *   for i in [start, start+count): buffer = modelBuffers[modelOrder[i]]
     *     WorldMap_SubchunkVisibleCheck(buffer, curPosX-chunkEdgeX,
     *                                    curPosZ-chunkEdgeZ, edges)
     *       -> ranges: subchunkX > minX && < maxX && subchunkZ > minZ &&
     *                  < maxZ  (NOTE: the same Q8 value, NOT the floored
     *                  subchunk corner — verbatim)
     *          then AABB (minX, Q8(-8), minZ)-(maxX, Q8(4), maxZ) vs the
     *          Vw_AabbVisibleInFrustumCheck(modelMat @ chunk edge, near
     *          Q8(25), far SCREEN_GEOM_DIST=224 — the NTSC gsScreenHeight,
     *          data.h:17/47-49; the operative v40 form is the site below):
     *          8 corners -> visible iff
     *          NOT all outside near / all outside far / fully off-screen.
     *     instances in buffer order (modelInfo.modelHdr NULL -> skip;
     *       workm = rt,t; t += chunkEdge), then billboard anchors.
     * SH1X GLBs carry all of it; legacy GLBs (no SH1X) keep the old
     * all-items path (v11-v23 behaviour). The per-quad OT bucket math
     * below is UNCHANGED — the window only SELECTS which items add.    */
    int *sh1xItemMask = NULL;    /* 1 = this item is in the engine window */
    const Sh1x *sx = &sc->sh1x;
    if (sx->hasExtras && R->dbgItem < 0) {
        /* SH1X axes are ENGINE axes (converter: pos=(x+edge,-y,-(z+edge))/256
         * — glTF_z = -engine_z, glTF_y = -engine_y). WorldMap_Draw consumes
         * engine-space curPosX/curPosZ, so the camera's engine position is
         * (x, -z) of the glTF camera. Chunk edges/box Q7.8 values are in
         * engine units as stored.                                      */
        /* W167 — the camera's Q8 HERE must be the ENGINE's Q12_TO_Q8, which
         * is an ARITHMETIC SHIFT (a floor), never a round:
         *   fixed_point.h:399-400  #define Q12_TO_Q8(x) ((x) >> (Q12_SHIFT - Q8_SHIFT))
         * (Q12_SHIFT 12 / Q8_SHIFT 8 — constants.h:10-12 -> >>4), consumed by
         * WorldMap_Draw as
         *   map.c:1358-1359  curPosX = Q12_TO_Q8(posX); cutPosZ = Q12_TO_Q8(posZ);
         * The old form (floorf(pos*256.0f + 0.5f)) was ROUND-HALF-UP: it
         * returned curPosX+1 for every camera whose Q8 fraction is >= 0.5 —
         * 50.0% of the Q12 grid (tools/tests/campos_q8_floor_test.py check C).
         * So this window and the chunk-stream gate (sh1x_chunkstream_gate,
         * :4206) consumed a camera ONE Q8 unit (1/256 m) away from the camera
         * the SAME frame renders with: the GTE view matrix's own camQ8 already
         * takes this exact floor-then-shift form (sh1_render.c:389-391,
         * sh_f2i_sat(floorf(camPos->x * 4096.0f)) >> 4). One unit flips
         * FLOOR_TO_STEP(curPosX - chunkEdgeX, Q8(SUBCHUNK_SIZE)) on a subcell
         * boundary (map.c:1370-1379, arithmetic.h:113-114) and the STRICT
         * per-buffer range verdicts relX > minX && relX < maxX
         * (map.c:1450-1454) on any subchunkRange edge — i.e. WHICH model
         * buffers the frame draws. sh_f2i_sat keeps the hostile-input
         * saturation the reference site uses (value-identical in range).
         *
         * W181-S5 — the POINT ITSELF: the engine does not feed
         * WorldMap_Draw the free camera — WorldMap_ChunkInit stores the
         * projPos of WorldGfx_CloseRangeChunksInit (map.c:664-665), i.e.
         * the HERO-derived draw point (fog off: HERO + 1 m facing, draw.c:
         * 386-391; fog on: the camera-anchored/16 m-leashed point, :352-
         * 385; interiors align-clamped into the HERO cell, :393-417). The
         * pre-W181 port keyed the window on the DMS camera alone — during
         * cutscenes a wide/high camera (the crane shots) selected the
         * WRONG subcell's buffers. Now: a staged player (the cutscene
         * HERO) drives the window through sh1x_close_range_points; with
         * NO player chara staged (free-roam renders) the legacy camera
         * point stands, byte-identical. The gate's admission point (pos)
         * is the same helper's load point.                             */
        int32_t crPosX = 0, crPosZ = 0, crProjX = 0, crProjZ = 0;
        int havePlayer = sh1x_close_range_points(sc, R, cam, &view,
                                                 &crPosX, &crPosZ,
                                                 &crProjX, &crProjZ);
        /* the window point = projPos Q8 (map.c:664-665 store + :1358's
         * Q12_TO_Q8 floor shift — the SAME law in both branches: the player
         * branch's `>> 4` IS Q12_TO_Q8 on the helper's already-Q12 point
         * (campos_q8_floor_test.py check C proves q12>>4 == floor*4096>>4);
         * the no-player initializer keeps the legacy camera form verbatim) */
        int curPosX = sh_f2i_sat(floorf(cam->pos.x * 4096.0f)) >> 4;
        int curPosZ = sh_f2i_sat(floorf(-cam->pos.z * 4096.0f)) >> 4;
        if (havePlayer) {
            curPosX = (int)(crProjX >> 4);
            curPosZ = (int)(crProjZ >> 4);
        }
        /* w64-s2: the plain signed multiply is UB on a hostile out-of-s8
         * chunkX (300000*10240 > INT_MAX — UBSAN signed-integer-overflow,
         * reproduced on the chunkX GLB). The unsigned-multiply idiom (the
         * W62-B F1 R2_ANGNORM precedent) keeps the exact two's-complement
         * wrap the practical binary always produced. The IPD field is s8
         * (ipd.h chunkX @2) — every ripped GLB is far in-range; a hostile
         * JSON chunkX only selects a wrong-but-defined subcell window
         * (subX/subZ clamp [0,4] downstream; the corner-depth cast below
         * stays in range: |edge| < 2^31 Q8 -> |d| < 2^31/256 m).        */
        int chunkEdgeX = (int)((unsigned)sx->chunkX * 10240u); /* Q8(CHUNK_SIZE 40) */
        int chunkEdgeZ = (int)((unsigned)sx->chunkZ * 10240u);
        int subX = curPosX - chunkEdgeX, subZ = curPosZ - chunkEdgeZ;
        /* FLOOR_TO_STEP(x, 2048): x>=0 ? x/2048 : (x-2047)/2048 (int C
         * division truncates toward zero, matching the macro's intent) */
        subX = (subX >= 0) ? (subX / 2048) : ((subX - 2047) / 2048);
        subZ = (subZ >= 0) ? (subZ / 2048) : ((subZ - 2047) / 2048);
        if (subX < 0) subX = 0;
        if (subX > 4) subX = 4;
        if (subZ < 0) subZ = 0;
        if (subZ > 4) subZ = 4;
        int start = sx->subcell[subZ][subX][0];
        int count = sx->subcell[subZ][subX][1];
        if (getenv("FOGPOC_SH1X_DEBUG"))
            fprintf(stderr, "[sh1x] cam engine pos Q8 (%d,%d) chunk (%d,%d) edges (%d,%d) subcell (%d,%d) start=%d count=%d\n",
                    curPosX, curPosZ, sx->chunkX, sx->chunkZ, chunkEdgeX, chunkEdgeZ,
                    subX, subZ, start, count);
        if (start < 0 || count < 0) { start = 0; count = sx->modelOrderSize; }
        /* W189-K (F1 hostile-GLB memory safety): the window clamp is
         * OVERFLOW-SAFE — the old `start + count > modelOrderSize` SUMMED
         * BEFORE COMPARING, so a hostile subcellTable pair
         * [2000000000, 2000000000] (both finite, in int range — the parse
         * cast was defined; the pair now also domain-clamps at the parse,
         * sh1_scene.c's W189-K gate, but this clamp must stand alone)
         * made start+count = 4e9 wrap negative (signed overflow, UB; x86
         * wraps to -294967296), the `>` test went false, the clamp was
         * SKIPPED, and the loop below read modelOrder[2000000000] ~2 GB
         * past the calloc'd order array (ASAN SEGV HERE on main, UBSAN
         * flags the wrap at this line). The split compare cannot overflow:
         * start,count >= 0 here (the negative reset above); when
         * start > size the clamp makes count negative and the loop draws
         * nothing; otherwise size - start >= 0 so the count test is
         * exact. Identical verdicts for every well-formed pair:
         * start+count <= size  <=>  start <= size && count <= size-start
         * (the engine's own law: WorldMap_Draw iterates [start, start+
         * count) of the u8 order list, world_map.c:1349-1352).           */
        if (start > sx->modelOrderSize || count > sx->modelOrderSize - start)
            count = sx->modelOrderSize - start;
        sh1xItemMask = (int *)calloc((size_t)(nItems > 0 ? nItems : 1), sizeof(int));
        /* the visible buffers set (engine WorldMap_SubchunkVisibleCheck):
         * subchunkX/Z here are the UNfloored camera-relative Q8 values —
         * the engine passes curPosX-chunkEdgeX (Q8, not floored).      */
        int relX = curPosX - chunkEdgeX, relZ = curPosZ - chunkEdgeZ;
        unsigned char bufVis[256];
        memset(bufVis, 0, sizeof(bufVis));
        for (int i = 0; i < count; i++) {
            int b = sx->modelOrder[start + i];
            if (b < 0 || b >= sx->nBuffers || b >= 256) continue;
            if (bufVis[b]) continue;          /* already verdict-ed */
            bufVis[b] = 1;
            /* range test (verbatim: strict > and <) */
            int inRange = 0;
            for (int r = 0; r < sx->bufs[b].subchunkCount && !inRange; r++) {
                const int mnX = sx->bufs[b].subchunkRanges[r].minX;
                const int mxX = sx->bufs[b].subchunkRanges[r].maxX;
                const int mnZ = sx->bufs[b].subchunkRanges[r].minZ;
                const int mxZ = sx->bufs[b].subchunkRanges[r].maxZ;
                if (relX > mnX && relX < mxX && relZ > mnZ && relZ < mxZ)
                    inRange = 1;
            }
            /* AABB frustum check: Vw_AabbVisibleInFrustumCheck with
             * modelMat = translate(chunkEdgeX, 0, chunkEdgeZ), box corners
             * (minX,-2048,minZ)..(maxX,1024,maxZ) Q8, near Q8(25)=6400,
             * far SCREEN_GEOM_DIST=240 (a GTE-projection test: the box is
             * visible unless ALL 8 corners are behind near / beyond far /
             * off-screen on one side. Implemented in view space with the
             * PoC view matrix; a corner at view depth d has GTE SZ = d*256
             * (Q8) — near/far compare in those units).                */
            int visible = 0;
            if (inRange) {
                int nOutNear = 0, nOutFar = 0;
                for (int ci = 0; ci < 8; ci++) {
                    /* world-space AABB corner in the buffer's own frame +
                     * chunk edge offset (engine passes box coords as Q7.8
                     * SVECTORs transformed by the chunk-edge matrix).
                     * SH1X Q7.8 box values are ENGINE units; the PoC view
                     * matrix is glTF-space — convert (x,y,z)e -> (x,-y,-z)g
                     * (the converter's axis map) before projecting.       */
                    float ex = (float)((ci & 1) ? sx->bufs[b].maxX : sx->bufs[b].minX) / 256.0f
                              + (float)chunkEdgeX / 256.0f;
                    float ey = (ci & 2) ? (1024.0f / 256.0f) : (-2048.0f / 256.0f);
                    float ez = (float)((ci & 4) ? sx->bufs[b].maxZ : sx->bufs[b].minZ) / 256.0f
                              + (float)chunkEdgeZ / 256.0f;
                    float wx = ex, wy = -ey, wz = -ez;   /* engine -> glTF  */
                    float vx = view.m[0]*wx + view.m[4]*wy + view.m[8]*wz + view.m[12];
                    float vy = view.m[1]*wx + view.m[5]*wy + view.m[9]*wz + view.m[13];
                    float vz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
                    float d = -vz;                 /* PoC forward depth (m)  */
                    /* V44 (D-3): the engine corner depth is the GTE
                     * RotTransPers OTZ (integer, truncating — vw_calc.c:478
                     * uses it as screenDepth-1); no +0.5                   */
                    int szQ8 = sh_f2i_sat(floorf(d * 256.0f));  /* w64-s2: the defined saturated conversion — a hostile chunkX+subchunkRange corner reaches d*256 past INT_MAX (UBSAN, reproduced on the hostile-chunk GLB); saturated INT_MAX counts nOutNear (the PS1 PushSZ far verdict), the raw x86 INT_MIN counted nOutFar — either way the buffer is culled invisible */
                    /* Engine units (vw_calc.c:619-623, cross-calibrated with
                     * the sibling Vw_AabbVisibleInScreenCheck's 0x3FFE depth
                     * guard = 63 m at Q8): transformedZ = RotTransPers*4 =
                     * Q8 view depth (256/m). The WorldMap call passes
                     * nearPlane = Q8(25.0f) = 6400 (25 m — the TRUE far
                     * cull; all 8 corners beyond 25 m => invisible) and
                     * farPlane = SCREEN_GEOM_DIST = 224 (0.875 m — the
                     * near-plane guard: corners closer than 0.875 m or
                     * behind the camera get region-flagged for the
                     * near-plane span test instead; v40: NTSC 224 not the
                     * PAL 240).
                     * V45 audit (E-1): RotTransPers returns OTZ = SZ>>2
                     * (libgte smp_02.o: mfc2 $2,$19; sra $2,$2,2), so the
                     * engine's *4 re-quantizes to SZ & ~3 — the corner is
                     * outside-near iff 6400 < (SZ & ~3), i.e. SZ >= 6404:
                     * the raw SZ 6401-6403 window (1.17 cm at 25 m) was
                     * counted by the old `szQ8 > 6400` but NOT by the
                     * engine. Mirrors the MASK site's (cq8 & ~3) idiom
                     * (billboard.c:263-266). The far test is unaffected
                     * (224 is a multiple of 4: szQ8 < 224 iff (szQ8 & ~3)
                     * < 224 — both readings agree at every value).       */
                    if ((szQ8 & ~3) > 6400) nOutNear++;  /* all-beyond-25m cull */
                    if (szQ8 < 224) nOutFar++;     /* v40: farPlane = SCREEN_GEOM_DIST = 224 (map.c:1479) */
                    else {
                        /* on-screen region flags (screen center +/- 160/120
                         * px; the PoC screen grid = enginePixScale x 320) */
                        /* v24.1 FIX (audit #3): GTE projection bounds —
                         * v40: H = SCREEN_GEOM_DIST = gsScreenHeight = 224
                         * (NTSC; draw.c:35 + game_main.c:81), screen half
                         * 160/112 px => |vx| <= d*160/224, |vy| <= d*112/224
                         * (engine's OWN frustum; fov-independent). */
                        if (d > 0.05f) {
                            float bx = d * (160.0f / 224.0f);  /* v40: GTE H=224 */
                            float by = d * (112.0f / 224.0f);  /* v40: gsScreenHeight>>1=112 over H=224 (vw_calc.c:635-665) */
                            if (vx >= -bx && vx <= bx && vy >= -by && vy <= by)
                                visible = 1;
                        }
                    }
                }
                /* v24.1 FIX (audit #2): engine order — all-8 verdicts
                 * BEFORE the center flag (vw_calc.c:673-686). */
                if (nOutNear == 8) visible = 0;
                else if (nOutFar == 8) visible = 0;
                else if (visible) { /* center hit above */ }
                else {
                    /* span check (Vw_ScreenRegionSpanCheck + edge-flag
                     * verdicts): approximate the engine's 8-corner screen
                     * regions — a box whose projected corners span BOTH
                     * left-right or BOTH top-bottom is visible; corners
                     * behind the near plane count as off-screen on ALL
                     * sides (the GTE clips them to the screen edges)    */
                    int side[8][2];
                    int anySpan = 0;
                    for (int ci = 0; ci < 8; ci++) {
                        float ex = (float)((ci & 1) ? sx->bufs[b].maxX : sx->bufs[b].minX) / 256.0f
                                  + (float)chunkEdgeX / 256.0f;
                        float ey = (ci & 2) ? (1024.0f / 256.0f) : (-2048.0f / 256.0f);
                        float ez = (float)((ci & 4) ? sx->bufs[b].maxZ : sx->bufs[b].minZ) / 256.0f
                                  + (float)chunkEdgeZ / 256.0f;
                        float wx = ex, wy = -ey, wz = -ez;   /* engine -> glTF */
                        float vx = view.m[0]*wx + view.m[4]*wy + view.m[8]*wz + view.m[12];
                        float vy = view.m[1]*wx + view.m[5]*wy + view.m[9]*wz + view.m[13];
                        float vz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
                        float d = -vz;
                        if (d <= 0.05f) { side[ci][0] = -9; side[ci][1] = -9; continue; }
                        /* v24.1 (audit #3): same GTE bounds. */
                        float bx = d * (160.0f / 224.0f);      /* v40: GTE H=224 */
                        float by = d * (112.0f / 224.0f);      /* v40: gsScreenHeight>>1=112 over H=224 (vw_calc.c:635-665) */
                        side[ci][0] = (vx < -bx) ? 0 : (vx > bx ? 2 : 1);
                        side[ci][1] = (vy < -by) ? 0 : (vy > by ? 2 : 1);
                    }
                    int L = 0, Rr = 0, T = 0, B = 0, C = 0;
                    for (int ci = 0; ci < 8; ci++) {
                        if (side[ci][0] == 0 || side[ci][0] == -9) L++;
                        if (side[ci][0] == 2 || side[ci][0] == -9) Rr++;
                        if (side[ci][1] == 0 || side[ci][1] == -9) T++;
                        if (side[ci][1] == 2 || side[ci][1] == -9) B++;
                        if (side[ci][0] == 1 && side[ci][1] == 1) C = 1;
                    }
                    if (C) anySpan = 1;
                    else if (L && Rr) anySpan = 1;   /* spans left-right */
                    else if (T && B) anySpan = 1;     /* spans top-bottom  */
                    /* engine edge verdicts (flags0/flags1 exclusive-pair
                     * rules): all-corners-left / all-right / all-top /
                     * all-bottom with no center -> NOT visible          */
                    if (anySpan) visible = 1;
                }
            }
            bufVis[b] = (unsigned char)(visible ? 2 : 3);
            if (getenv("FOGPOC_SH1X_DEBUG"))
                fprintf(stderr, "[sh1x] buf %d inRange=%d visible=%d (minX %d maxX %d minZ %d maxZ %d)\n",
                        b, inRange, visible, sx->bufs[b].minX, sx->bufs[b].maxX,
                        sx->bufs[b].minZ, sx->bufs[b].maxZ);
        }
        /* mark items whose buffer is visible (engine draw order = the
         * modelOrder range; the PoC's item index order is already the
         * converter's buffer-ordered emission, so mask + keep order)   */
        for (int i = 0; i < nItems; i++) {
            const DrawItem *it = &sc->item[i];
            /* v27.2: cutsceneOnly posed nodes (map7_s02 beans) are NOT
             * drawn at engine-fresh — the engine adds them ONLY inside
             * the bag cutscene (WorldObjects_Add lives in case 14 of
             * the state machine; floorHitCount==16 ends it). Visible
             * only while the driver is UNGATED and the drop has fired. */
            if (it->cutsceneOnly) {
                const Sh1xPropAnim *ca =
                    (it->animIdx >= 0 && it->animIdx < sc->sh1x.nAnims)
                        ? &sc->sh1x.anims[it->animIdx] : NULL;
                int dropLive = ca && !ca->gated && ca->kickPhase >= 1;
                if (!dropLive) { sh1xItemMask[i] = 0; continue; }
            }
            /* v40: STATIC WorldObjects (driver 23) — the posed scenery
             * the game WorldObjects_Add's only when its gate is live
             * (chunk + event polarity). A GATED static = the add never
             * fired at this state -> NOT drawn (e.g. engine-fresh:
             * KEY_HIDE 113-set hidden, MAL6_28_ 327-set hidden while
             * MAL6_27_ 327-clear shows; --anims-demo opens all). */
            if (it->animIdx >= 0 && it->animIdx < sc->sh1x.nAnims) {
                const Sh1xPropAnim *ca = &sc->sh1x.anims[it->animIdx];
                if (ca->driver == 23 && ca->gated) {
                    sh1xItemMask[i] = 0; continue;
                }
            }
            /* v24.1 FIX (audit #4): billboard anchor meshes ('BILLBOARDS_g{g}_{j}',
             * extras {ot_base:0, billboard:true}, NO SH1X buffer tag) inherit
             * the PARENT buffer's verdict — engine draws a buffer's anchors
             * inside the same modelOrder range + visibility check
             * (map.c:1424-1446). */
            int parentBuf = it->buffer;
            /* v43 (E-03-1): a MERGED neighbor's BILLBOARDS_g{g}_{j} anchor
             * must NOT inherit the MAIN room's buffer g verdict — g restarts
             * at 0 per room (ipd2gltf.py:6423-6424), so the atoi resolves a
             * NEIGHBOR group against the MAIN map's subcell table + camera
             * (the trees pop with the main camera; g >= main nBuffers drops
             * outright). Merged anchors keep parentBuf -1 -> the always-drawn
             * branch below (the merge block's own contract).                */
            if (parentBuf < 0 && !it->nbMerged && it->isBillboard &&
                strncmp(it->name, "BILLBOARDS_g", 12) == 0)
                parentBuf = atoi(it->name + 12);
            if (parentBuf < 0) {
                /* untagged items (billboard meshes, unused, legacy):
                 * engine billboards are drawn per buffer AFTER instances
                 * — v24 marks a billboard item visible iff its PARENT
                 * buffer is visible (they are emitted under the same
                 * buffer's node group; the converter's BILLBOARDS_gN).  */
                sh1xItemMask[i] = 1;   /* untagged non-billboard: keep */
            } else if (parentBuf < sx->nBuffers && parentBuf < 256 &&
                       bufVis[parentBuf] == 2) {
                sh1xItemMask[i] = 1;
            }
        }
        /* FLEET-5 (W108-a) + W181-S5: the merged-neighbour CHUNK-STREAM
         * gate — the engine's own WorldMap_ChunkLoad law (map.c:740-807,
         * verbatim port in sh1_sh1x_ot.c:sh1x_chunkstream_gate) evaluated
         * PER FRAME at the ADMISSION point's engine Q8 position: the
         * player-keyed `pos` of WorldGfx_CloseRangeChunksInit (the same
         * helper the window point above used) when a player chara is
         * staged — the cutscene HERO, the engine's own load point — else
         * the legacy camera (the pre-W181 form; --cam / camdat / selfview
         * all feed this render_frame, so the gate follows whatever point
         * the frame uses). W181-S5 removed the `isExterior` short-
         * circuit: INTERIOR maps now run the same gate, with the engine's
         * interior law — the own-cell-only admission (map.c:774/:781) and
         * the projPos-cell draw match (map.c:1128-1129/:1136-1145) — so
         * the ~6 merged Nowhere cells of an endings room (ER03FD's
         * neighbour set) are masked out unless HERO actually stands in
         * them (the transition case: the neighbour IS the own cell then).
         * THE SAME SKIP the subcell window uses: the gated-out neighbour
         * items (their whole merged range, BILLBOARD anchors included —
         * the anchors are DrawItems in the range) get mask 0 and the
         * collect loop below skips them exactly like the
         * frustum/backface-gated items. No alloc churn — the merge stays
         * boot-static; only this mask toggles per frame. The exterior
         * admission/cap math is byte-identical to the pre-W181 form. */
        if (g_chunkStream && sc->nbChunkCount > 0) {
            unsigned char nbVis[8];
            int admX = havePlayer ? (int)(crPosX >> 4) : curPosX;
            int admZ = havePlayer ? (int)(crPosZ >> 4) : curPosZ;
            sh1x_chunkstream_gate(sc, admX, admZ, curPosX, curPosZ, nbVis);
            for (int n = 0; n < sc->nbChunkCount && n < 8; n++) {
                if (nbVis[n]) continue;
                int lo = sc->nbChunk[n].firstItem;
                int hi = lo + sc->nbChunk[n].itemCount;
                if (lo < 0) lo = 0;
                if (hi > nItems) hi = nItems;
                for (int i = lo; i < hi; i++) sh1xItemMask[i] = 0;
            }
            if (getenv("FOGPOC_SH1X_DEBUG")) {
                fprintf(stderr, "[sh1x] chunk-stream: %s Q8 (%d,%d) projPos Q8 (%d,%d)"
                        " activeChunks %d —",
                        havePlayer ? "HERO pos" : "cam",
                        admX, admZ, curPosX, curPosZ,
                        sc->sh1x.mapLink.activeChunks);
                for (int n = 0; n < sc->nbChunkCount && n < 8; n++) {
                    int d = sh_cs_dist_edge_q8(admX, admZ,
                                               sc->nbChunk[n].chunkX,
                                               sc->nbChunk[n].chunkZ);
                    fprintf(stderr, " cell(%d,%d) distQ8 %d (%.2f m)%s",
                            sc->nbChunk[n].chunkX, sc->nbChunk[n].chunkZ,
                            d, (double)d / 256.0, nbVis[n] ? " ACTIVE" : "");
                }
                fprintf(stderr, "\n");
            }
        }
    }
    int nMeshOtfDrop = 0;   /* V45 B2-F1: the guard's drop counter (below) */
    /* TEMP W117 DIAG: per-quad dump for merged-chara items (FOGPOC_BLISA_TRACE) */
    static int s_quadDiagOn = -1;
    if (s_quadDiagOn < 0) s_quadDiagOn = getenv("FOGPOC_QUADDIAG") ? 1 : 0;
    for (int i = 0; i < nItems; i++) {
        if (R->dbgItem >= 0 && i != R->dbgItem) continue;
        if (sh1xItemMask && !sh1xItemMask[i]) continue;   /* v24 window  */
        const DrawItem *it = &sc->item[i];
        /* W117 — the cutscene's NPC MODEL-CLEAR law (NURSE2 case 8,
         * map7_s01_2.c:474: Chara_ModelCharaIdClear(&NPC_CHARA(0), 0, 0)
         * — spawn.c:128-142 sets model.charaId = Chara_None; the draw law
         * is npc_main.c:251-260's `charaId == Chara_None -> continue`
         * skipping the whole record incl. the :362-365 WorldGfx_CharaDraw
         * — the same loop runs during the cutscene, game_sys_states.c:182-
         * 183). The chara this item skin-belongs to (its vert slice maps
         * to the chara instance) is skipped when the driver's own case
         * boundary has passed (sh1_dms_npc_model_cleared — the timer's
         * first tick PAST Q12(100.0), the door-slam tick). */
        if (sh1_cutscene_npc_cleared(it))
            continue;
        int dbgQ = 0;
        if (s_quadDiagOn) {
            for (int ci = 0; ci < g_anmInstCount && !dbgQ; ci++) {
                int lo = g_anmInsts[ci].sceneVertBase;
                int hi = lo + g_anmInsts[ci].c->vertCount;
                if (it->vbase < hi && it->vbase + it->vcount > lo) dbgQ = 1;
            }
            if (!dbgQ && strstr(it->name, "BLISA")) dbgQ = 1;
        }
        if (getenv("FOGPOC_ITDBG"))
            fprintf(stderr, "ITDBG i=%d name=%s mat=%d ic=%d vc=%d anim=%d modelT=(%.2f,%.2f,%.2f)\n",
                    i, it->name, it->matIdx, it->icount, it->vcount, it->animIdx,
                    it->model.m[12], it->model.m[13], it->model.m[14]);
        if (it->matIdx < 0 || it->matIdx >= sc->matCount) continue;
        const int ams = sc->mat[it->matIdx].alphaMode;
        for (int k = 0; k + 2 < it->icount;) {
            int isQuad = 0;
            if (k + 5 < it->icount) {
                uint32_t i1 = sc->idxs[it->ibase + k + 1];
                uint32_t i2 = sc->idxs[it->ibase + k + 2];
                uint32_t j0 = sc->idxs[it->ibase + k + 3];
                uint32_t j2 = sc->idxs[it->ibase + k + 5];
                if (j0 == i1 && j2 == i2) isQuad = 1;
            }
            int nv = isQuad ? 4 : 3;
            uint32_t vi[4];
            vi[0] = sc->idxs[it->ibase + k];
            vi[1] = sc->idxs[it->ibase + k + 1];
            vi[2] = sc->idxs[it->ibase + k + 2];
            vi[3] = isQuad ? sc->idxs[it->ibase + k + 4] : 0;
            int bad = 0;
            for (int q = 0; q < nv; q++)
                if (vi[q] >= (uint32_t)it->vcount) { bad = 1; break; }
            long dbgN1 = 0, dbgN2 = 0; int dbgMz = 0;
            static int s_nc = -1;
            if (s_nc < 0) { const char *e = getenv("FOGPOC_QNC"); s_nc = e ? atoi(e) : 0; }
            int skipCull = (s_nc == 1 && dbgQ);   /* EXP1: no nclip cull for her */
            /* v16 — engine gte_NormalClip backface cull (MESH quads only;
             * MASK/billboard quads are never nclip-culled by the engine).
             * The GTE NCLIP is the signed double area of (XY0,XY1,XY2) in
             * screen space (DuckStation gte.cpp:900-911 — SX0*(SY1-SY2) +
             * SX1*(SY2-SY0) + SX2*(SY0-SY1)), computed on the SNAPPED
             * integer SXY coords. Gfx_MeshDraw (all branches):
             *   nclip(v0,v1,v2) <= 0  ->  test nclip(v3,v1,v2);
             *   nclip(v3,v1,v2) >= 0  ->  SKIP the quad.
             * The converter REVERSED the winding ("glTF CCW = the void
             * side"); the v11 emission contract is GLB tris (v0,v2,v1)+
             * (v2,v3,v1) (ipd2gltf.py — Z-order corners, shared edge v1-v2
             * the diagonal), so the consumer's vi=(v0,v2,v1,v3) gives
             * A=idx[k](=v0), B=idx[k+1](=v2), C=idx[k+2](=v1), D=idx[k+4]
             * (=v3):  nclip_e(v0,v1,v2) = -cross(B-A,C-A) and
             * nclip_e(v3,v1,v2) = cross(C-D,B-D) (the engine anchors the
             * second nclip at v3 via gte_ldsxy0(xy[v3])). The cull becomes:
             * BOTH cross(B-A,C-A) >= 0 AND cross(C-D,B-D) >= 0 -> skip.
             * (For the degenerate triangle pack v3:=v2: D==B -> the second
             * cross is 0 -> cull iff the first cross >= 0 — matching the
             * plain front-face rule.)                          */
            if (!bad && ams != 1 && !skipCull) {
                const RVert *VA = xv + it->vbase + vi[0];
                const RVert *VB = xv + it->vbase + vi[1];
                const RVert *VC = xv + it->vbase + vi[2];
                /* w77: no behind-camera sentinel exists any more (the PS1
                 * stretch, transform_item2) — a behind corner carries its
                 * PushSXY-saturated SXY exactly like the GTE, and NCLIP reads
                 * the SXY FIFO (gte.cpp:900-911), so the cull below runs on
                 * the saturated coordinates verbatim: a stretched quad that
                 * winds backwards on screen is culled like the hardware's,
                 * one that winds forwards draws stretched. An ALL-behind quad
                 * (every corner saturated, OTZ 0) is dropped by the MAX-vertex
                 * bucket test below either way. The old `sx < -1e8f` pre-check
                 * dropped every quad with ONE behind corner — the near-plane
                 * clip the PS1 never does. */
                {
                    /* W106-a (the survey's NCLIP-f32 refinement): the
                     * engine's gte_nclip reads the i16 SXY FIFO — the
                     * INTEGER lattice cross (gte.cpp:900-911: SX0*(SY1-
                     * SY2)+SX1*(SY2-SY0)+SX2*(SY0-SY1) in ints). The
                     * float cross on the scaled sx/sy can flip sign on a
                     * near-degenerate quad (the border where the
                     * hardware culls and the float path draws — mostly
                     * at high res, where the scaled coords carry float
                     * dust). Recover the packet ints with lrintf of the
                     * snap's own sx/scale (the snap stored ex*scaleX
                     * exactly, so lrintf(sx/scale) == ex up to float
                     * dust < 0.5 — never a wrong lattice) and cross
                     * THOSE: the verdict is bit-exact with the SXY
                     * FIFO at every render resolution. Guard: an
                     * invalid scale (the snap's own 1e-6 law) keeps
                     * the float form. */
                    int useInt = (R->enginePixScale > 1e-6f &&
                                  R->enginePixScaleY > 1e-6f);
                    long n1;
                    if (useInt) {
                        long ax = lrintf(VA->sx / R->enginePixScale);
                        long ay = lrintf(VA->sy / R->enginePixScaleY);
                        long bx = lrintf(VB->sx / R->enginePixScale);
                        long by = lrintf(VB->sy / R->enginePixScaleY);
                        long cx = lrintf(VC->sx / R->enginePixScale);
                        long cy = lrintf(VC->sy / R->enginePixScaleY);
                        n1 = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
                    } else {
                        n1 = (long)((VB->sx - VA->sx) * (VC->sy - VA->sy) -
                                    (VC->sx - VA->sx) * (VB->sy - VA->sy));
                    }
                    if (n1 >= 0) {
                        const RVert *VD = xv + it->vbase + vi[3];
                        /* engine: gte_ldsxy0(xy[v3]) then nclip ->
                         * NCLIP(v3,v1,v2) = cross(v1-v3, v2-v3), anchored
                         * at v3 (=D). With the v11 emission
                         * vi=(v0,v2,v1,v3): B=v2, C=v1, D=v3. */
                        long n2;
                        if (useInt) {
                            long dx = lrintf(VD->sx / R->enginePixScale);
                            long dy = lrintf(VD->sy / R->enginePixScaleY);
                            long bx = lrintf(VB->sx / R->enginePixScale);
                            long by = lrintf(VB->sy / R->enginePixScaleY);
                            long cx = lrintf(VC->sx / R->enginePixScale);
                            long cy = lrintf(VC->sy / R->enginePixScaleY);
                            n2 = (cx - dx) * (by - dy) - (bx - dx) * (cy - dy);
                        } else {
                            n2 = (long)((VC->sx - VD->sx) * (VB->sy - VD->sy) -
                                        (VB->sx - VD->sx) * (VC->sy - VD->sy));
                        }
                        if (n2 >= 0) bad = 1;   /* engine: quad skipped */
                        dbgN1 = n1; dbgN2 = n2;
                    }
                    else dbgN1 = n1;
                }

            }
            /* W167b DIAG (env-gated, no logic change): dump every collected
             * mesh quad's SNAPPED screen coords + the cull verdicts so an
             * offline pass can measure two adjoining items' shared edge to
             * the last float bit. FOGPOC_QDUMP=<n> dumps frame n only. */
            static int s_qdOn = -1;
            if (s_qdOn < 0) s_qdOn = getenv("FOGPOC_QDUMP") ? 1 : 0;
            if (s_qdOn) {
                fprintf(stderr, "QD i=%d mat=%d k=%d nv=%d bad=%d n1=%ld n2=%ld",
                        i, it->matIdx, k, nv, bad, dbgN1, dbgN2);
                for (int q = 0; q < nv; q++) {
                    const RVert *V = xv + it->vbase + vi[q];
                    fprintf(stderr, " [%u %.4f %.4f %.4f]", vi[q], V->sx, V->sy, V->z);
                }
                fprintf(stderr, "\n");
            }
            int bucket = -1;
            int slabQ8 = 0;   /* W128-D (D3-F2): the quad's flat OTZ slab  */
            if (!bad) {
                if (ams == 1) {
                    /* MASK: engine Gfx_BillboardDraw — ANCHOR-depth bucket.
                     * V41 C-4: the engine far cull is STRICT '<' on the
                     * Q8 depth with the low 2 bits CLEARED — billboard.c:
                     *   263:  temp_v0_2 = RotTransPers(...);   // OTZ = SZ>>2
                     *   264:  temp_a0   = temp_v0_2 << 2;     // = SZ & ~3
                     *   266:  if (temp_v0_2 > 32 && temp_a0 < sp494)
                     * sp494 = farCullQ8 (MIN(0x79C<<3, fog far)). The old
                     * `cq8 <= farCullQ8` kept a quad whose center sits
                     * EXACTLY on the far-cull plane (equality passes) and,
                     * because farCullQ8 is always a multiple of 4 in
                     * practice (0x79C<<3; fog far = Q12>>4), the & ~3 is
                     * exact: (cq8 & ~3) < farCullQ8 is verbatim.
                     *
                     * w77 — THE ROTTRANSPERS INPUT IS THE ANCHOR, NOT A
                     * CENTER. billboard.c:263 projects ONE point per quad,
                     * `curBillboardInfo->position` = the ring offset +
                     * height relative to the cluster (billboard.c:81-84,
                     * Gfx_BillboardInfosInit) — the diamond's BOTTOM vertex
                     * (setXY4's x3,y3 = sxy, :301), the same point whose
                     * depth sizes the sprite (:274). The engine never
                     * averages corners: the sprite corners do not even
                     * exist until after the bucket is taken. The old PoC
                     * bucketed on the MEAN of the four static corners'
                     * depths — for a canopy quad that mean sits up to
                     * half the diamond height (1.5 m) BEHIND the anchor
                     * (the top corner is 2*half_h up and, with any camera
                     * pitch, farther), so leaves layered a bucket or more
                     * too far back against the fence/wall they overlap.
                     * The anchor is the quad's corner-3 vertex (the
                     * converter's [top,right,left,bottom] emission,
                     * ipd2gltf.py build_billboard_meshes; the same vertex
                     * transform_item2 sizes the sprite from). A behind-
                     * camera anchor carries SZ3 = 0 (the PS1 stretch) ->
                     * OTZ 0 -> the `> 32' test drops the quad, exactly the
                     * engine's RotTransPers verdict. Non-cluster MASK quads
                     * (no 48/20-vertex leaf layout — and 48/20 quads whose
                     * indices never yield a (vi&3)==3 corner: cluster
                     * layouts without the converter's per-quad
                     * [top,right,left,bottom] emission, e.g. the
                     * tree-canopy clusters)
                     * are not Gfx_BillboardDraw packets; W89 (item 4 of the
                     * W88 §9 list) buckets them on the MAX vertex SZ —
                     * the engine's STP mesh path, Gfx_MeshDraw
                     * bodyprog_80056D8C.c:707-734 (per-quad MAX(SZ_0..3)
                     * over field_18C[], `<= 0 -> continue', `<= 32 -> 32',
                     * `> field_1C -> continue') — replacing the v11 corner
                     * MEAN (the mean sat under the MAX corner, layering
                     * these quads too near against the geometry they
                     * overlap). The OPAQUE branch below uses the same
                     * MAX rule since v15. */
                    float cz = 0.0f;
                    int bbAnchor = -1;
                    if (it->vcount == 48 || it->vcount == 20) {
                        for (int q = 0; q < nv; q++)
                            if ((vi[q] & 3) == 3) { bbAnchor = (int)vi[q]; break; }
                    }
                    if (bbAnchor >= 0) {
                        /* W93-A evidence toggle (FOGPOC_BBOLD, A/B proof only
                         * — default OFF = the engine anchor rule verbatim):
                         * value >= 1 reverts the bucket depth to the PRE-w77
                         * corner-MEAN rule (the mean of this quad's four
                         * static-corner view depths, behind corners counted
                         * as 1e9 like the v11 depthAvg convention) so the
                         * anchor-vs-mean layering can be rendered side by
                         * side. The engine (billboard.c:263-266) NEVER does
                         * this — the mean sits up to half a diamond height
                         * BEHIND the anchor (a canopy top corner is 2*half_h
                         * above it), mis-layering leaves against the
                         * fence/wall they overlap.                        */
                        const char *bbold = getenv("FOGPOC_BBOLD");
                        if (bbold && atoi(bbold) >= 1) {
                            float zsum = 0.0f;
                            for (int q = 0; q < nv; q++) {
                                float zq = xv[it->vbase + vi[q]].z;
                                zsum += zq > 0.0f ? zq : 1e9f;
                            }
                            cz = zsum / (float)nv;
                        } else {
                            cz = xv[it->vbase + bbAnchor].z;
                        }
                    } else {
                        /* W89 (item 4): the MAX vertex SZ — Gfx_MeshDraw's
                         * per-quad rule (bodyprog_80056D8C.c:707-718:
                         * field_18 = field_18C[idx0..3] with the three
                         * keep-the-max ifs). A behind corner carries
                         * SZ3 = 0 (the w77 stretch) and never wins the
                         * MAX — exactly the engine's gte_stsz3 FIFO. */
                        for (int q = 0; q < nv; q++) {
                            float zq = xv[it->vbase + vi[q]].z;
                            if (zq > cz) cz = zq;
                        }
                    }
                    int cq8 = sh_f2i_sat(floorf(cz * 256.0f));  /* V44 D-3: RotTransPers OTZ<<2 truncates (billboard.c:263-266); v6 (W63): the defined saturated conversion. w77: a behind anchor is the SZ3 = 0 saturation (z = 0, transform_item2), no sentinel is left to overflow */
                    int cq6 = cq8 >> 2;                 /* Q8 -> Q6 (Q6>>1 == Q8>>3) */
                    if (cq6 > 32 && (cq8 & ~3) < farCullQ8) { /* engine: >32, STRICT far cull */
                        bucket = cq6 >> 1;
                        slabQ8 = cq8;   /* W128-D (D3-F2): the flat slab = the
                                          anchor SZ the bucket came from */
                    }
                } else if (sh1_anm_item_is_chara(it->vbase, it->vcount)) {
                    /* W234 (BUG 1 of evidence/w220-cutscene-audit/culling.md):
                     * THE CHARA PER-QUAD DEPTH LAW — the engine's chara draw
                     * path (func_80057090 :155-163 -> func_8005A21C ->
                     * func_8005AC50) computes the MEAN-of-4 vertex SZ, with a
                     * STRICT far cull and NO 32-clamp:
                     *   GT3  temp_t4 = (Z[f0]+Z[f1]+Z[f2]+Z[f2]) >> 2   (:1935-1936 — the f2 term DOUBLED)
                     *   GT4  temp_t4 = (Z[f0]+Z[f1]+Z[f2]+Z[f3]) >> 2   (:1981-1982)
                     *   cull if (temp_t4 <= 0 || var_t9 < temp_t4)      (:1938-1941/:1984-1987 — STRICT '<')
                     *   var_t9 = MIN(0x79C<<(otShift+2), fog.far)       (:1925-1926; otShift=1 at every chara caller)
                     *   bucket ot[(temp_t4 >> otShift) >> 2]             (:1976/:2036 — NO 32-clamp anywhere)
                     * Chara identity = the item's [vbase, +vcount) overlapping any
                     * anm instance's sceneVertBase slice (the same test as
                     * sh1_anm_item_transparent / :2828-2834). The v11 emission
                     * order vi=(v0,v2,v1,v3) maps engine f1 -> vi[1] (the GT3
                     * doubled term is the MIDDLE index here). */
                    int zq[4];
                    for (int q = 0; q < nv; q++) {
                        zq[q] = sh_f2i_sat(floorf(xv[it->vbase + vi[q]].z * 256.0f));
                    }
                    int cq8 = (nv == 4)
                        ? ((zq[0] + zq[1] + zq[2] + zq[3]) >> 2)      /* GT4 mean-of-4      */
                        : ((zq[0] + zq[2] + 2 * zq[1]) >> 2);         /* GT3 (z0+z1+2*z2)>>2 */
                    dbgMz = cq8;
                    if (cq8 > 0 && farCullQ8 >= cq8) {   /* engine :1938/:1984 — keep iff cq8>0 && far>=cq8 (STRICT) */
                        slabQ8 = cq8;   /* W128-D (D3-F2): the flat slab = the mean OTZ (no 32-clamp — func_8005AC50 has none) */
                        if (sc->mat[it->matIdx].waterLive) {
                            bucket = 640;
                        } else {
                            bucket = it->otBase + (cq8 >> 3);/* base + (Q8>>1)>>2, otShift 1 (:1976/:2036) */
                        }
                    }
                } else {
                    /* OPAQUE + BLEND: engine Gfx_MeshDraw — OTZ = MAX vertex
                     * SZ (Q8); the engine far cull drops the WHOLE quad. */
                    int mz = 0;
                    for (int q = 0; q < nv; q++) {
                        /* V44 (D-3): per-vertex SZ = gte_stsz3 raw FIFO
                         * (Q8, truncating — bodyprog_80056D8C.c:526-537,
                         * consumed at :706-730 as the MAX-vertex cull)     */
                        int q8 = sh_f2i_sat(floorf(xv[it->vbase + vi[q]].z * 256.0f));
                        /* v6 (W63): defined saturated conversion — the
                         * 4th corner's sx is never checked (only VA/VB/VC
                         * above), so a behind-camera VD used to feed its
                         * -1e9 sentinel here (SU0203 t=5.5 fired UBSAN on
                         * the raw cast); the saturated INT_MIN kept the
                         * practical drop it always had. w77: a behind corner
                         * now carries the GTE's own SZ3 = 0 saturation
                         * (PushSZ, gte.cpp:382-399) — it simply never wins
                         * the MAX, exactly the engine's gte_stsz3 FIFO; the
                         * quad keeps its front corners' bucket and stretches
                         * (an ALL-behind quad has mz 0 -> skipped, the
                         * engine's `OTZ <= 0 -> skip'). */
                        if (q8 > mz) mz = q8;
                    }
                    dbgMz = mz;
                    if (mz > 0 && mz <= farCullQ8) {    /* engine: <=0 skip; >field_1C skip */
                        if (mz < 32) mz = 32;           /* engine: <=32 -> 32 */
                        slabQ8 = mz;   /* W128-D (D3-F2): the clamped
                                         MAX-vertex OTZ — the integer the
                                         bucket below is computed from
                                         (the waterLive 640 fixed slot
                                         excepted: its prims are semi-
                                         trans, no depth write anyway)
                                         (bodyprog_80056D8C.c:706-738) */
                        if (sc->mat[it->matIdx].waterLive) {
                            bucket = 640;
                        } else {
                            bucket = it->otBase + (mz >> 3);/* base + (Q8>>1)>>2, otShift 1 */
                        }
                    }
                }
            }
            if (dbgQ)
                fprintf(stderr, "[QD] i=%d '%s' k=%d vi=(%u,%u,%u,%u) bad=%d "
                        "n1=%ld n2=%ld mz=%d far=%d otBase=%d bucket=%d\n",
                        i, it->name, k, vi[0], vi[1], vi[2], vi[3], bad,
                        dbgN1, dbgN2, dbgMz, farCullQ8, it->otBase, bucket);
            if (bucket >= 0) {
                /* V45 B2-F1 (AUDIT_V45_B2.md F1; VERIFY_V45_V1.md finding
                 * 1): THE capacity guard this write was missing — it was
                 * the ONE unguarded post[] writer (every sibling guards:
                 * TV collect, water-fx fx_emit_water/fx_emit_sheet, the
                 * fire loop, the glass loop, the acid/smoke emit
                 * sh_acidsmoke_emit). The guard drops the quad and
                 * counts it (ITDBG summary below), mirroring the fire/
                 * glass loops' own full-cap drop discipline; with the
                 * glass/TV reserves added to nPostCap it can only fire on
                 * a schema change that decouples the overlay binding or a
                 * hostile GLB — the shipped one-string overlay binding
                 * makes every reachable family combo fit (verifier: glass
                 * rooms margin 241, fire rooms 41). The engine itself can
                 * never drop a mesh quad (its OT is a linked list).     */
                if (nPost >= nPostCap) {
                    nMeshOtfDrop++;
                } else {
                    PostEnt pe;
                    memset(&pe, 0, sizeof(pe));
                    pe.bucket = bucket; pe.seq = seq++;
                    pe.slabQ8 = slabQ8;   /* W128-D (D3-F2) */
                    pe.kind = 0; pe.item = i;
                    pe.tri0 = k; pe.ntri = isQuad ? 2 : 1;
                    post[nPost++] = pe;
                }
            }
            k += isQuad ? 6 : 3;
        }
    }
    if (nMeshOtfDrop && getenv("FOGPOC_ITDBG"))
        fprintf(stderr, "ITDBG mesh OT overflow: dropped %d quads "
                "(nPostCap=%d)\n", nMeshOtfDrop, nPostCap);

    /* v43: the engine's WorldGfx_Draw order (draw.c:431-446): objects ->
     * chunks -> 2dEffects — shLensFlareExec's compute half (the light
     * screen info + the flare target rate) and the water shimmer prims
     * (the caustic ring + the glint at OT buckets 641/639) join the OT
     * AFTER the mesh quads and BEFORE the GPU walk. The painter walk then
     * layers the ring/glint UNDER the nearer water-floor quads exactly
     * like the engine's far->near OT walk — the v42 bug painted them
     * AFTER the walk = ON TOP of the water floor (the octagonal blob
     * 'lens effect above the water'). */
    fx_lens_exec(fb, R, cam);
    fx_water_zone_collect(fb, R, cam, post, &nPost, &seq, nPostCap);

    /* OT walk: bucket DESC (far -> near), LIFO within a bucket (seq DESC) */
    qsort(post, (size_t)nPost, sizeof(PostEnt), postent_cmp);

    for (int bi = 0; bi < nPost; bi++) {
        /* W79: the particle blitters take the render's quantize/dither pair
         * (the same gates the mesh raster uses): quantize = the ps1/15-bit
         * framebuffer mode, dither = the DTE flag (default ON — the
         * engine's SetDrawMode(...,dtd=1,...) keeps it on everywhere;
         * gpu_types.h:88-102 IsDitheringEnabled makes every textured
         * non-raw polygon dither). The GPU has no depth buffer — the
         * blitters are ordered by THIS walk (the OT) alone.            */
        if (post[bi].kind == 7) {           /* W77: the fire quad */
            fire_blit_quad(fb, &post[bi].fdraw, R->opts.ps1, R->dither,
                           R->enginePixScale, R->enginePixScaleY);
            continue;
        }
        if (post[bi].kind == 1) {
            snow_blit_flake(fb, &post[bi].fd, R->opts.ps1, R->dither);
            continue;
        }
        if (post[bi].kind == 2) {           /* v8: rain falling streak */
            rain_blit_streak(fb, &post[bi].rfd, R->opts.ps1, R->dither);
            continue;
        }
        if (post[bi].kind == 3) {           /* v8: rain landing splash */
            rain_blit_splash(fb, &post[bi].rfd, R->opts.ps1, R->dither);
            continue;
        }
        if (post[bi].kind == 4) {           /* v8: rain drip streak    */
            rain_blit_streak(fb, &post[bi].rfd, R->opts.ps1, R->dither);
            continue;
        }
        if (post[bi].kind == 5) {           /* v36: the TV paint quad   */
            if (post[bi].tri0 >= 0 && post[bi].tri0 < nTvq)
                sh_tvpaint_draw_quad(fb, R, &tvq[post[bi].tri0]);
            continue;
        }
        if (post[bi].kind == 6) {           /* v43: the water ring/glint */
            if (getenv("FOGPOC_KIND6DBG")) {
                static int k6 = 0;
                const FxPrim *fp0 = &g_fxPrims[post[bi].tri0];
                if (k6 < 6)
                    fprintf(stderr, "[k6] idx=%d kind=%d bucket=%d xy=(%d,%d)(%d,%d) rgb=(%d,%d,%d)\n",
                            post[bi].tri0, fp0->kind, post[bi].bucket,
                            fp0->x[0], fp0->y[0], fp0->x[1], fp0->y[1],
                            fp0->c[0][0], fp0->c[0][1], fp0->c[0][2]);
                k6++;
            }
            if (post[bi].tri0 >= 0 && post[bi].tri0 < g_nFxPrims) {
                const FxPrim *fp = &g_fxPrims[post[bi].tri0];
                if (fp->kind == 2)
                    fx_water_glint_blit(fb, fp->x[0], fp->y[0],
                                        fp->c[0][0], fp->c[1][0],
                                        fp->c[2][0], R->opts.ps1, R->dither);
                else
                    fx_blit_gouraud_tri(fb, fp->x[0], fp->y[0], fp->c[0],
                                       fp->x[1], fp->y[1], fp->c[1],
                                       fp->x[2], fp->y[2], fp->c[2],
                                       fp->kind, R->opts.ps1, R->dither);
            }
            continue;
        }
        if (post[bi].kind == 8) {  /* W89: the DR ripple mesh/sprite quad */
            if (post[bi].tri0 >= 0 && post[bi].tri0 < g_nFxWater) {
                const FxWaterQuad *w = &g_fxWater[post[bi].tri0];
                unsigned short tile[32][32];
                fx_water_static_tile(w->sel, w->mesh, tile);
                fx_blit_water_quad(fb, w->sx, w->sy, tile,
                                   w->u0, w->v0, w->u1, w->v1,
                                   w->r, w->g, w->b, w->abr,
                                   R->opts.ps1, R->dither);
            }
            continue;
        }
        if (post[bi].kind == 9) {  /* W89: the school water sheet quad */
            if (post[bi].tri0 >= 0 && post[bi].tri0 < g_nFxSheet) {
                const FxSheetQuad *w = &g_fxSheet[post[bi].tri0];
                fx_blit_wsheet_q4(fb, w->sx, w->sy, w->clutRow,
                                  w->u0, w->v0, w->u1, w->v1,
                                  w->cr, w->cg, w->cb,
                                  R->opts.ps1, R->dither);
            }
            continue;
        }
        /* kind 0: one OT quad — draw ITS triangles (the v13 per-tri guards:
         * the near-plane discard — now the --modern pipeline's only; the PS1
         * stretch path submits stretched triangles, w77 — the far cull,
         * redundant for the per-quad far cull at entry creation and kept as
         * a defensive guard, and the index guards). The ORDER (this loop's
         * sequence) is the engine's OT walk. v15: the raster pass follows
         * the MATERIAL —
         * OPAQUE quads write the flake-occlusion depth reference (the
         * engine's non-STP prims); MASK/BLEND quads keep the per-texel
         * 0x0000 hole rule and write no depth (the engine STP prim pair). */
        const DrawItem *it = &sc->item[post[bi].item];
        const MaterialInfo *m = &sc->mat[it->matIdx];
        if (getenv("FOGPOC_RASDBG") && strstr(it->name, "BLISA")) {
            static int rc = 0;
            if (rc < 400)
                fprintf(stderr, "RASDBG[%d] item=%d '%s' mat=%d texIdx=%d texCount=%d bucket=%d ntri=%d\n",
                        rc++, post[bi].item, it->name, it->matIdx, m->texIdx,
                        sc->texCount, post[bi].bucket, post[bi].ntri);
        }
        /* TEMP EXP2: per-tri dump for BLISA quads */
        int dbgTri = getenv("FOGPOC_TRIDBG") && strstr(it->name, "BLISA");
        if (m->texIdx < 0 || m->texIdx >= sc->texCount) continue;
        const TexInfo *t = &sc->tex[m->texIdx];
        if (t->w <= 0) continue;
        const uint8_t *tex = sc->texBlob + t->off;
        int tw = t->w, th = t->h;
        int waterLiveEngine = 0;
        int waterAddEngine = 0;
        if (m->waterLive) {
            /* v33 (S20): the LIVE DR_WAVE tile — the engine's material
             * redirect (func_8008E4EC rewrites the DWAVE material to
             * tpage 13 x=832 at every chunk load) makes the water-floor
             * prims sample the region func_8008E5B4 rewrites per frame
             * (the 32x32 two-quad composite at (832,224)).
             * V44 (the VIN water-CLUT research): the ENGINE consumption is
             * 15-bit DIRECT COLOR — the MIZ water-floor models are
             * field_B=0x10 -> func_80059D50(1) -> func_80059E34(1), whose
             * packet generator FORCES the tpage to (prim->u1 & 0x1FFFFF) |
             * (0x140<<16) = 0x14D (bodyprog_80056D8C.c:1547): bits 7-8 = 2
             * = 15-bit DIRECT COLOR, bits 5-6 = 2 = ABR-2 B-F
             * SUBTRACTIVE, a FLAT code-0x2E POLY_FT4 (swanstation
             * gpu_types.h: quad + textured + flat + semi-trans +
             * modulated) with color (56,56,56) (packedColor 0x2E383838,
             * :1465) at the FIXED OT bucket org[640] (:1456) — the quads
             * read the live 32x32 tile DIRECTLY as RGB555, NO CLUT, and
             * SUBTRACT the flat-modulated dapple from the background
             * (the dark murky water: the far walls / the fog color minus
             * the grayscale dapple). The v37 nibble interpretation was
             * func_80059E34's arg0==2 variant (var_a2=0x20, 4bpp), which
             * NO shipped DR room uses (every MIZ model in
             * DR0100/DR01FE/DR01FF/DRFD00/DRFDFE/DRU0000/DRU0100/DRU0200
             * is field_B=0x10 — byte-verified); the SH1X.waterFloor
             * extras stay record-only. The glTF UVs are normalized by the
             * DR_WAVE image's 128x64 (u_norm = u_prim/128 with u_prim
             * 0..31, v_norm = v_prim/64 with v_prim 224..255); the tile's
             * own 32x32 texel coords are u' = u_norm*4 and v' = v_norm*2-7
             * (both exactly 0..1). */
            fx_water_live_rgba();
            tex = g_waterLiveRGBA;
            tw = th = 32;
            waterLiveEngine = 1;
        }
        if (!waterLiveEngine && m->waterAdd) {
            /* v46-2/W71: the field_B_4==2 additive class — see the
             * g_waterLiveRGBA waterAdd contract comment above. The UVs
             * are the STANDARD sheet normalization (u/tim_w, v/tim_h —
             * floor.uvUnits), used AS-IS (no un-mangle); the flat UNITY
             * modulate + the zero veil are applied at the call site
             * below. */
            waterAddEngine = 1;
            if (getenv("FOGPOC_WADDDBG")) {
                static int wacnt = 0;
                const RVert *pv = xv + it->vbase;
                fprintf(stderr, "WADDDBG[%d] item=%d name=%s tex=%dx%d ntri=%d "
                        "v0(sx=%.1f sy=%.1f u=%.3f v=%.3f) "
                        "v1(sx=%.1f sy=%.1f) v2(sx=%.1f sy=%.1f)\n",
                        wacnt, post[bi].item, it->name, tw, th,
                        post[bi].ntri,
                        pv[0].sx, pv[0].sy, pv[0].u, pv[0].v,
                        pv[1].sx, pv[1].sy, pv[2].sx, pv[2].sy);
                wacnt++;
            }
        }
        /* V44: waterLive (the DR/DRU MIZ floor quads) = the forced
         * func_80059E34(1) packet path: 15-bit direct color + ABR-2
         * SUBTRACTIVE + flat (56,56,56) + fixed bucket 640 — RP_SUB_TEX.
         * Everything else follows the ripper's alphaMode exactly as
         * before.
         * V41 C-5: MASK (alphaMode 1) gets its OWN pass value so the
         * raster can write fb->z for its ta>0 texels (the engine's leaf
         * GT4s are opaque ST-clear punch-through — see raster_tri);
         * BLEND (alphaMode 2) stays RP_BLEND_TEX (no depth write).
         * W179: THE CHARA SEMI-TRANSPARENCY — the engine's chara draw
         * path is func_8005AC50's ST-bit code word (((prim->bits1.flags
         * >> 15) * 2) | 0x34, bodyprog_80056D8C.c:1968/:2027 — the
         * isTransparent prim bit becomes the GPU ABE bit), and the
         * TransparentSet(true) CLUT rewrite makes every non-0x0000
         * texel the blend class (draw.c:1054-1065). The pass select:
         *   transparent item -> the ABR pass by the chara's blend mode
         *     (the MaterialSet override first, else the CHARA_FILE_INFOS
         *     sh1xBlendMode extra of the GLB — draw.c:1238's %4): 1 ->
         *     RP_ADD_TEX_STP (additive, all texels blend), 0 ->
         *     RP_AVG_TEX_STP (average), 2 -> RP_SUB_TEX;
         *   a never-touched item whose MATERIAL carries the baked ILM
         *     STP bit (sh1xStp — the file-shipped ghost class,
         *     GhostChildAlessa's 467/467 AB-flagged prims) -> the
         *     per-texel-gated ABR pass (the raster's ta>=128 STP rule —
         *     the CLUT entries the file left STP-CLEAR still draw
         *     opaque, exactly like the hardware);
         *   TransparentSet(false) -> the standing chain (the prims' AB
         *     bit AND the CLUT STP bits were cleared — the punch-
         *     through opaque RP_BLEND_TEX form IS that draw).
         * The water families keep precedence for the room materials
         * (a chara GLB never carries waterLive/waterAdd extras). */
        PassMode quadPass;
        int charaT = sh1_anm_item_transparent(it->vbase);
        if (charaT > 0) {
            int abr = sh1_anm_item_abr_override(it->vbase);
            if (abr < 0) abr = m->charaAbr;
            quadPass = (abr == 0) ? RP_AVG_TEX_STP
                     : (abr == 2) ? RP_SUB_TEX
                     : RP_ADD_TEX_STP;   /* ABR-1: every TransparentSet
                                          * target's CHARA_FILE_INFOS
                                          * default is Additive */
        } else if (charaT < 0 && m->charaStp && m->charaAbr >= 0) {
            /* the file-shipped STP-baked ghost class (TAR/BAR/MAR/BOS's
             * stp=1 materials — the converter's alpha-127 texture
             * decode + the CHARA_FILE_INFOS blend mode) */
            quadPass = (m->charaAbr == 0) ? RP_AVG_TEX
                     : (m->charaAbr == 2) ? RP_SUB_TEX
                     : RP_ADD_TEX;
        } else {
            quadPass = m->waterLive ? RP_SUB_TEX
                : m->waterAdd ? RP_ADD_TEX
                : ((m->alphaMode == 0) ? RP_OPAQUE
                   : ((m->alphaMode == 1) ? RP_MASK_TEX : RP_BLEND_TEX));
        }
        /* W128-D (D3-F2): the entry's flat per-quad OTZ slab (the clamped
         * MAX-vertex SZ the entry's OT bucket came from at creation —
         * Gfx_MeshDraw's own ONE depth per quad, bodyprog_80056D8C.c:706-
         * 738) — the whole quad's fb->z reference paints at it, never a
         * per-pixel gradient. slabQ8 == 0 (the 2D fx classes) keeps the
         * legacy per-pixel reference. */
        const float quadSlab = post[bi].slabQ8 > 0
            ? (float)post[bi].slabQ8 * (1.0f / 256.0f) : -1.0f;
        for (int ti = 0; ti < post[bi].ntri && post[bi].tri0 + ti * 3 + 2 < it->icount; ti++) {
            int k = post[bi].tri0 + ti * 3;
            uint32_t ia = sc->idxs[it->ibase + k], ib = sc->idxs[it->ibase + k + 1],
                     ic = sc->idxs[it->ibase + k + 2];
            if (ia >= (uint32_t)it->vcount || ib >= (uint32_t)it->vcount ||
                ic >= (uint32_t)it->vcount) continue;
            RVert *a = xv + it->vbase + ia, *b = xv + it->vbase + ib, *c = xv + it->vbase + ic;
            /* W182 (#823): the emission-contract quad's shared diagonal —
             * THIS triangle's own half-rule.  The v11 contract emits every
             * engine quad as tri1 = (v0,v2,v1) + tri2 = (v2,v3,v1); the
             * consumer's reconstruction pattern (the cull loop above)
             * idx[k+3]==idx[k+1] && idx[k+5]==idx[k+2] identifies tri1 at
             * k; viewed from tri2 at k, tri1 was at k-3: idx[k]==idx[k-2]
             * && idx[k+2]==idx[k-1].  tri1 carries the INCLUSIVE diagonal
             * (opposite its packet-A vertex v0), tri2 the EXCLUSIVE one
             * (opposite its packet-B vertex v3) — exactly one half draws
             * each on-diagonal pixel, the single-primitive GT4 law.     */
            int diagRule = DIAG_OFF;
            if (k + 5 < it->icount) {
                uint32_t d1 = sc->idxs[it->ibase + k + 1];
                uint32_t d2 = sc->idxs[it->ibase + k + 2];
                if (sc->idxs[it->ibase + k + 3] == d1 &&
                    sc->idxs[it->ibase + k + 5] == d2)
                    diagRule = DIAG_A_INCL;   /* tri1 of a quad */
            }
            if (diagRule == DIAG_OFF && k >= 3 &&
                sc->idxs[it->ibase + k] == sc->idxs[it->ibase + k - 2] &&
                sc->idxs[it->ibase + k + 2] == sc->idxs[it->ibase + k - 1])
                diagRule = DIAG_B_EXCL;       /* tri2 of a quad */
            if (getenv("FOGPOC_COVDBG")) {
                float x0 = fminf(a->sx, fminf(b->sx, c->sx));
                float x1 = fmaxf(a->sx, fmaxf(b->sx, c->sx));
                float y0 = fminf(a->sy, fminf(b->sy, c->sy));
                float y1 = fmaxf(a->sy, fmaxf(b->sy, c->sy));
                if (x1 >= 158 && x0 <= 189 && y1 >= 57 && y0 <= 162) {
                    static int cc = 0;
                    if (cc < 600)
                        fprintf(stderr, "COVDBG[%d] bi=%d item=%d '%s' bucket=%d "
                                "box=(%.0f..%.0f, %.0f..%.0f) z=(%.2f,%.2f,%.2f)\n",
                                cc++, bi, post[bi].item, it->name, post[bi].bucket,
                                x0, x1, y0, y1, a->z, b->z, c->z);
                }
            }
            if (dbgTri) {
                static int tc = 0;
                if (tc < 400)
                    fprintf(stderr, "TRIDBG[%d] item=%d k=%d i=(%u,%u,%u) "
                            "xy=(%.1f,%.1f)(%.1f,%.1f)(%.1f,%.1f) z=(%.2f,%.2f,%.2f) "
                            "uv=(%.3f,%.3f)(%.3f,%.3f)(%.3f,%.3f)\n",
                            tc++, post[bi].item, k, ia, ib, ic,
                            a->sx, a->sy, b->sx, b->sy, c->sx, c->sy,
                            a->z, b->z, c->z, a->u, a->v, b->u, b->v, c->u, c->v);
            }
            /* w77 — THE PS1 HAS NO NEAR PLANE. In ps1 mode a triangle is
             * submitted with whatever SXY its corners carry: a behind-camera
             * corner sits at the PushSXY saturation edge with SZ3 = 0
             * (transform_item2; gte.cpp:382-399/416-420/353-380) and the
             * triangle STRETCHES to it — the GPU draws it (both windings, no
             * cull) unless it is degenerate (area 0) or exceeds the 1024x512
             * primitive size limit, both decided in raster_tri exactly like
             * swanstation's software GPU. The quad-level OT cull at entry
             * creation already carries the ENGINE's verdicts: an all-behind
             * quad has MAX-vertex OTZ 0 (`mz > 0' / the billboard anchor's
             * `> 32') and never reaches this loop; a partially-behind quad
             * is bucketed on its front corners and drawn stretched. The old
             * `z <= 0.05' per-triangle discard was the near-plane CLIP the
             * hardware never does (it also dropped vertices the engine
             * draws: anything nearer than 5 cm). The --modern pipeline keeps
             * the discard: its perspective-correct 1/z interpolation divides
             * by the corner depth, which a saturated SZ3 = 0 corner zeroes. */
            if (!R->opts.ps1 && (a->z <= 0.05f || b->z <= 0.05f || c->z <= 0.05f))
                continue;
            {   /* engine far cull: max vertex SZ (Q8) > field_1C -> drop
                 * (per-quad at entry creation since v15; this per-tri guard
                 * is redundant for the OPAQUE/BLEND entries — their creation
                 * test is the SAME max-vertex conversion — and kept only as
                 * a defensive guard for the MASK/billboard entries, whose
                 * creation test is the CENTER depth (billboard.c:263-266).
                 * V45 audit (E-4): the GTE SZ chain TRUNCATES (RTPS
                 * PushSZ(z>>12), swanstation gte.cpp:659) — the +0.5 round
                 * here diverged from the entry-creation site the moment PR
                 * #149 (D-2/D-3) lands its truncation there: a quad whose
                 * farthest vertex sits in the [trunc==farCullQ8, frac>=0.5]
                 * band (~1.95 mm at the fog far plane) PASSED creation but
                 * had its triangles dropped here — a hole the engine cannot
                 * make (one SZ integer feeds both the cull and the bucket,
                 * bodyprog_80056D8C.c:712-733 + :855-874). Truncate here
                 * too, keeping the guard consistent with the family.      */
                float zm = fmaxf(a->z, fmaxf(b->z, c->z));
                /* w64-s2: the defined saturated conversion — a MASK quad
                 * whose entry passed the CENTER-depth far cull with
                 * cancelling far-front/-sentinel corner depths reaches
                 * this guard with zm*256 past INT_MAX (UBSAN, reproduced
                 * on the mask-cancel GLB); saturated INT_MAX > farCullQ8
                 * drops the tri — exactly the PS1 SZ3-saturation verdict
                 * (PushSZ clamps [0,0xFFFF] -> OTZ 0x3FFF -> far-cull
                 * drop).                                              */
                if (sh_f2i_sat(floorf(zm * 256.0f)) > farCullQ8) continue;
            }
            /* STP textured prim: per-texel 0x0000 holes only (v14); fogged
             * with the SAME engine formula as opaque prims (see raster_tri)
             * + the additive fog veil ON TOP (engine semi-trans G4 after the
             * textured quad in draw order). Holes stay truly transparent. */
            if (waterLiveEngine) {
                /* V44: the flat (56,56,56) modulation + NO fog veil — the
                 * engine's func_80059E34 writes packedColor 0x2E383838
                 * (r0=g0=b0=56) for every vertex and adds NO veil G4 (the
                 * fog veil is Gfx_MeshDraw's STP-branch companion; the
                 * alternate path replaces that draw entirely); the depth
                 * fade is the far cull alone (var_t9 =
                 * MIN(Q8(7.61)<<3, fog.far) — the same farCullQ8 above).
                 * V45 UV forms: the v45 GLBs carry TILE-relative TEXCOORD_0
                 * (u/32, (v-224)/32 — the extras' floor.uvUnits) used
                 * AS-IS; the v33..v44 GLBs carry the sheet-normalized form
                 * (u/128, v/64) whose un-mangle (u*4, v*2-7) recovers the
                 * tile coords 0..0.9688. All live-tile texels are STP-set
                 * (every DR_WAVE CLUT entry >= 0x8000) -> every texel
                 * blends (SUBTRACTS — ABR-2, see the RP_SUB_TEX raster
                 * branch); the 0x0000-hole rule never fires on the direct
                 * view. */
                if (getenv("FOGPOC_WFLDBG")) {
                    static int cnt = 0;
                    fprintf(stderr, "WFLDBG[%d] item=%d name=%s buf=%d vcol=(%d,%d,%d) z=%.2f uv=(%.4f,%.4f)(%.4f,%.4f) uvTile=%d\n",
                            cnt, post[bi].item, it->name, it->buffer,
                            a->vcol[0], a->vcol[1], a->vcol[2], a->z,
                            a->u, a->v, b->u, b->v, m->waterLiveUvTile);
                    cnt++;
                }
                RVert ra = *a, rb = *b, rc = *c;
                if (!m->waterLiveUvTile) {
                    /* the legacy (v33..v44) sheet-normalized form */
                    ra.u = a->u * 4.0f;  ra.v = a->v * 2.0f - 7.0f;
                    rb.u = b->u * 4.0f;  rb.v = b->v * 2.0f - 7.0f;
                    rc.u = c->u * 4.0f;  rc.v = c->v * 2.0f - 7.0f;
                }
                ra.vcol[0] = ra.vcol[1] = ra.vcol[2] = 56;
                rb.vcol[0] = rb.vcol[1] = rb.vcol[2] = 56;
                rc.vcol[0] = rc.vcol[1] = rc.vcol[2] = 56;
                ra.ocol[0] = ra.ocol[1] = ra.ocol[2] = 0;
                rb.ocol[0] = rb.ocol[1] = rb.ocol[2] = 0;
                rc.ocol[0] = rc.ocol[1] = rc.ocol[2] = 0;
                raster_tri(fb, &ra, &rb, &rc, tex, tw, th, NULL, quadPass,
                           &R->opts, R->opts.ps1, R->dither,
                           R->enginePixScale, R->enginePixScaleY, quadSlab,
                           diagRule);
            } else if (waterAddEngine) {
                /* v46-2/W71: the func_80059E34 case-2 packet — flat
                 * (128,128,128) UNITY modulate (packedColor 0x2E808080:
                 * the LUT-index form (T5*128)>>4 reproduces T5 exactly)
                 * and NO fog veil (the alternate draw replaces
                 * Gfx_MeshDraw's STP-branch veil entirely). The z-sorted
                 * bucket is the standard OT this loop already walks (the
                 * arg0==2/3 shared branch, :1552-1559); the per-texel
                 * STP gate + the ABR-1 B+F saturating add are the
                 * RP_ADD_TEX raster branches. */
                RVert ra = *a, rb = *b, rc = *c;
                ra.vcol[0] = ra.vcol[1] = ra.vcol[2] = 128;
                rb.vcol[0] = rb.vcol[1] = rb.vcol[2] = 128;
                rc.vcol[0] = rc.vcol[1] = rc.vcol[2] = 128;
                ra.ocol[0] = ra.ocol[1] = ra.ocol[2] = 0;
                rb.ocol[0] = rb.ocol[1] = rb.ocol[2] = 0;
                rc.ocol[0] = rc.ocol[1] = rc.ocol[2] = 0;
                raster_tri(fb, &ra, &rb, &rc, tex, tw, th, NULL, quadPass,
                           &R->opts, R->opts.ps1, R->dither,
                           R->enginePixScale, R->enginePixScaleY, quadSlab,
                           diagRule);
            } else {
                /* W103: the material's raw payload — the GPU's own texel
                 * pipeline (the LIVE CLUT lookup + the TWIN mask law,
                 * raster_tri's rt branch); NULL for the materials without
                 * the payload (the legacy GLBs, the leaf billboards, the
                 * waterLive/waterAdd families above — the RGBA8 blob
                 * fallback, byte-identical to the pre-W103 render). */
                const RawTexInfo *rt = m->hasRawTex ? &m->rawTex : NULL;
                raster_tri(fb, a, b, c, tex, tw, th, rt, quadPass,
                           &R->opts, R->opts.ps1, R->dither,
                           R->enginePixScale, R->enginePixScaleY, quadSlab,
                           diagRule);
            }
        }
    }

    free(xv); free(post);

    /* W134-W2b (the W219-D-2 reorder): THE LIGHTNING/STATIC FAMILY'S
     * RENDER BRIDGE — the engine's func_800E9874 fx hook (the map7_s03
     * overlay's func_44, header.c:63) runs on the game frame at
     * game_sys_states.c:153-156, BEFORE WorldGfx_Draw (:186), and every
     * family draw adds to the WORLD OT g_OrderingTable0 at a DEPTH
     * bucket — the rotating sprites addPrim(g_OrderingTable0[buf].
     * org[OTZ>>1]) (func_800D8D90, map7_s03_3.c:1816-1821; func_800D8954
     * :1697-1702; the static-on-Harry sprites func_800DADE0 :2817-2822)
     * and the full-screen static grids org[depth>>1] (func_800D77E4
     * :1024-1034 — (field_490>>1)+250 clamped at 2036; the smaller grids
     * func_800D625C :262-264 / func_800D6C0C :626-628). The two-table
     * draw law (game_main.c:300-301): the world OT walks FIRST, HIGH
     * bucket down to 0 (GsDrawOt = DrawOTag(ot->tag) with tag =
     * &org[2^length-1] — the retail libgs gs_111.o/gs_113.o; ClearOTagR
     * chains org[i] -> org[i-1]), so the family paints UNDER the
     * front-OT layers — the lens-flare sprites (org[1], game_main.c:222
     * shLensFlareDraw), the light rings/edges (org[1], light_overlap.c
     * :365/:382), the brightness G4 (org[0], bodyprog_80055028.c:129)
     * and the light fans (org[0], light_overlap.c:361 — the bucket-0
     * TAIL of the walk, on top of the whole world table) — and then the
     * UI table g_OrderingTable2 (g_OtTags0[2][16], data.c:6/:61-64)
     * walks AFTER at :301 (text [6] text_draw.c:688 -> fade [5]
     * fade.c:148 -> border [4] cutscene_border.c:174): the bolts ride
     * UNDER the fade tile/border/text. The PoC paints the family HERE —
     * FIRST in the overlay tail, before the flare/rings/brightness/fans
     * and the whole UI tail — which preserves every layering the tail
     * can represent; the one approximation (documented): the engine
     * depth-sorts the family's prims INTO the world OT (near geometry
     * below a prim's own bucket covers it), the PoC's single post-walk
     * paint puts them over the whole scene.
     * The bridge is a NO-OP unless the walk armed the family
     * (sh1_lightning_active, map7_s03-only) — every other room pays one
     * branch. The ctx: the gte view registers (the same G the per-item
     * compose uses), the live actor positions (the god NPC4 / Dahlia
     * NPC1 — the AnmChara inst list by e_CharaId), and Harry's 18 bone
     * worlds (the static family's node walk). */
    if (sh1_lightning_active()) {
        Sh1LightningCtx lnCtx;
        static int32_t lnPos[8][3];       /* the inst list's Q12 worlds */
        static int32_t lnHero[18][3];     /* HarryBone_Count == 18 */
        int lnIds[8];
        int lnN = sh1_chara_inst_list(8, lnPos, lnIds);
        const int32_t (*god)[3] = NULL, (*dah)[3] = NULL;
        for (int i = 0; i < lnN; i++) {
            /* e_CharaId (chara.h:98-117): Incubator=36 / MonsterIncubator=23
             * (the god — NPC_CHARA(4)'s spawned row) and EndingDahlia=31
             * (NPC_CHARA(1)) */
            if (!god && (lnIds[i] == 36 || lnIds[i] == 23)) god = &lnPos[i];
            if (!dah && lnIds[i] == 31) dah = &lnPos[i];
        }
        int32_t heroR[9], heroT[3];
        for (int b = 0; b < 18; b++)
            if (sh1_anm_player_bone_world(b, heroR, heroT))
                memcpy(lnHero[b], heroT, sizeof(heroT));
        memset(&lnCtx, 0, sizeof(lnCtx));
        lnCtx.rgb = fb->rgb;  lnCtx.w = fb->w;  lnCtx.h = fb->h;
        memcpy(lnCtx.rt, gteView.rt, sizeof(lnCtx.rt));
        memcpy(lnCtx.camQ8, gteView.camQ8, sizeof(lnCtx.camQ8));
        lnCtx.viewH = gteView.h;
        lnCtx.dither = R->dither;
        lnCtx.ps1 = R->opts.ps1;
        lnCtx.godPos = god;
        lnCtx.dahliaPos = dah;
        lnCtx.heroBones = (const int (*)[3])lnHero;
        sh1_lightning_tick(0.0f, &lnCtx);   /* dt: the walk's stored clock */
    }

    /* ---- v26 SH1X v3: LENS FLARE + WATER SHIMMER pass --------------------
     * Engine order: shLensFlareExec runs INSIDE WorldGfx_2dEffectsDraw
     * (before the GPU walk) computing the target rate + the occlusion
     * seed; shLensFlareDraw runs BEFORE DrawSync (game_main.c:222-223 —
     * `shLensFlareDraw(); DrawSync(SyncMode_Wait);` — the GsDrawOt GPU
     * walk is later still, game_main.c:300), adding
     * the sprites at the FRONT OT slots (org[1], depth_ot+7). In the PoC
     * the whole flare paint happens here — after the mesh OT walk, before
     * the brightness overlay — which preserves the engine's LAYERING
     * (flare sprites paint OVER the scene).
     * W89 (item 3 of the W88 §9 list): the WATER half no longer paints
     * here. The caustic ring/glint ride the walk at their fixed buckets
     * 641/639 (kind 6, v43) and the ripple/sheet prims at their biased
     * water buckets (kinds 8/9, collected in the func_8005E89C phase) —
     * ordered against the meshes by the engine's whole-prim OT rule, no
     * per-pixel fb->z gates. Only the FLARE sprites remain a post-walk
     * paint = the engine's front slot (org[1] chain, lens_flare.c:328).
     * All gated by the GLB's SH1X v3 fields (absent = off).            */
    fx_pass(fb, R, cam);
    /* W87-B: the LIGHT OVERLAY under stage — the 48 subtractive G4
     * rings + the 16 F4 border edges (engine org[1], light_overlap.c:
     * 368-387 under the tpages[0] SUBTRACTIVE DR) — painted OVER the
     * flare's front-OT sprites and the water fx (the engine's bucket-1
     * chain draws them after the sprites), UNDER the brightness G4
     * and the additive fans (bucket 0). */
    fx_light_overlap_under(fb, R, cam);
    if (getenv("FOGPOC_FXDBG"))
        fprintf(stderr, "[fx] field_0=%d lensFlareInt=%d lightModeGate=%d "
                "fi=%d spotInt=%d nowRate=%d tgt=%d sync=%d angZ=%d scrL=(%d,%d,%d)\n",
                R->env->field_0, R->env->cur.flashlightLensFlareIntensity,
                (R->env->field_0 == SHENUM_1) &&
                (R->env->cur.flashlightLensFlareIntensity != 0),
                R->env->flashlightIntensity, R->env->light.intensity,
                g_flaresys.nowEffRate, g_flaresys.tgtEffRate,
                g_flaresys.syncDrawExecF, g_flaresys.scrLAngZ,
                g_flaresys.scrLPos[0], g_flaresys.scrLPos[1], g_flaresys.scrLPos[2]);

    /* ---- v4: WorldGfx_2dEffectsDraw screen-brightness overlay -------------
     * Full-screen additive semi-trans G4 at the FRONT of the OT (drawn last,
     * over everything incl. snow), color = screenBrightness u8 per channel.
     * PSX ABR=1 additive blends in 15-bit space: dst5 = min(31, dst5 + br5).
     * Active when the env has EnableBrightness (night presets) — the day
     * preset yields brightness 0 -> no overlay (byte-identical v3 output).  */
    if (R->env && R->env->screenBrightness > 0) {
        int br5 = R->env->screenBrightness >> 3;
        uint8_t *rgb = fb->rgb;
        for (size_t i = 0; i < (size_t)fb->w * fb->h; i++) {
            int r = (rgb[i * 3] >> 3) + br5;
            int g = (rgb[i * 3 + 1] >> 3) + br5;
            int b = (rgb[i * 3 + 2] >> 3) + br5;
            if (r > 31) r = 31;
            if (g > 31) g = 31;
            if (b > 31) b = 31;
            rgb[i * 3]     = (uint8_t)((r << 3) | (r >> 2));
            rgb[i * 3 + 1] = (uint8_t)((g << 3) | (g >> 2));
            rgb[i * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
        }
    }
    /* W87-B: the LIGHT OVERLAY fan stage — the 16 additive G3 fans
     * (engine org[0] under the tpages[1] ADDITIVE DR — the bucket-0
     * TAIL of the OT walk: painted LAST, over everything incl. the
     * brightness G4, light_overlap.c:351-360). */
    fx_light_overlap_fans(fb, R, cam);
    /* ---- W90b: the CUTSCENE UI layer (CutsceneBorder + ScreenFade) -----
     * The engine's UI ordering table (g_OrderingTable2 over the 16-entry
     * g_OtTags0, data.c:6/:61-64) draws AFTER the whole 3D OT (GsDrawOt
     * world then UI, game_main.c:300-301) and walks HIGH bucket first,
     * so its stack is text [6] UNDER fade [5] UNDER border [4]: the
     * border G4s at g_OtTags0[4] (cutscene_border.c:174-177) paint over
     * the fade TILE at [5] (fade.c:148-150), which washes the bucket-6
     * mapmsg text (text_draw.c:688 — sh1_cutscene_ui_draw draws all
     * three in that order, sh1_raster.c:2280-2315). The PoC's own HUD
     * overlay (live_draw_overlay, sh1_main.c — after render_frame
     * returns) is a PoC-only top layer, not the engine's text bucket.
     * Both are no-ops unless a --cutscene run armed them (the state
     * machines stay None).                                          */
    sh1_perf_enter(SH1_PERF_CUT_UI);   /* W128-F: border + fade + mapmsg */
    sh1_cutscene_ui_draw(fb, R->dither);   /* B7-1: the border's DTE gate; the fade TILE never dithers */
    sh1_perf_exit();
    /* ---- W80 (MapDataRun): the SH1X.mapData debug overlay ----------------
     * ON TOP of everything (a debug layer — the trigger rects / speed
     * zones / map points / spawn instances at the decomp world positions;
     * --map-data-debug gates it, src/sh1_mapdata.c). */
    sh1_mapdata_debug_draw(fb, R, cam, &viewProj);

    g_dbgFrame++;                    /* v18 diagnostics (light dump) */
    free(sh1xItemMask);              /* v24 window mask (NULL when off) */
}

