/* ==================================================================== */
/* v26+ fx_pass — the POST-WALK FLARE paint only (the exec half + the   */
/* water-shimmer collect live in fx_lens_exec/fx_water_zone_collect,   */
/* sh1_tvnoise.c; the prop anim drivers in sh1_render.c).               */
/* Engine references (VERBATIM, silent-hill-decomp):
 *  shLensFlareExec/Draw/SetLightSeed/Effect_Draw/LightCenterIsVisible/
 *  MakeEffectTargetRate/SpriteXYSet/GreySet + func_8008E5B4/E794/EA68 +
 *  LensFlare_WaterZoneGet — src/bodyprog/gfx/lens_flare.c.
 *  WorldEnvRender_LightScreenInfoGet/AngleGet/PositionGet — src/bodyprog/
 *  world/light_overlap.c:178-273 (InfoGet :178 / AngleGet :209 /
 *  PositionGet :240). Prop drivers — map overlay scripts (see
 *  docs/SH1X_EXTRAS_V3_FX.md). Screen geometry: engine 320x224 NTSC.
 *  W184: the occluded core quads' three-way OT law (lens_flare.c:329/
 *  :343-354/:369-380) — fx_flare_quad_paint/fx_core_quads_12 below.    */
/* -------------------------------------------------------------------- */
/* W184: THE OCCLUDED CORE QUADS' DEPTH-BUCKET TARGET. The engine's     */
/* shLensFlareEffect_Draw AddPrims quads 1-2 at front_ot = org[1] ONLY  */
/* when the light center is visible; the occluded branch rides the      */
/* light's OWN depth bucket (lens_flare.c:329/:343-354, the identical   */
/* chain for quad 2 at :369-380):                                        */
/*   depth_ot = &g_OrderingTable0[g_ActiveBufferIdx]                    */
/*                  .org[scr_l_pos->vz >> 3];              (:329)       */
/*   if (center_visible_f)              AddPrim(front_ot,  poly);       */
/*   else if (scr_l_ang_z > Q12_ANGLE(90.0f))                            */
/*                                       AddPrim(depth_ot, poly);(:347)  */
/*   else                               AddPrim(depth_ot + 7, poly);    */
/*                                                       (:351-353;       */
/*   Q12_ANGLE(90.0f) = (90/360)*4096 = 1024 — fx_q12_angle(90.0f))      */
/* PAINTER MODEL (the port's fb->z): org[] index = depth bucket = Q8      */
/* view depth >> 3 — the SAME bucket space the mesh quads ride          */
/* (Gfx_MeshDraw's tag[(OTZ >> otShift) >> 2] at otShift=1 = Q8>>3;      */
/* the port's W128-D fb->z stores that very slab, slabQ8/256 m —         */
/* the write sh1_raster.c:1320, the slab form sh1_water.c:5563-5564);     */
/* bigger index = farther = drawn EARLIER;                               */
/* AddPrim PREPENDS (the newest packet draws FIRST within its bucket =   */
/* UNDER everything added earlier there), and the 2d-effect quads are    */
/* collected LAST (WorldGfx_Draw: objects -> chunks -> 2dEffects,        */
/* draw.c:432-447; shLensFlareDraw then runs at game_main.c:222) — so    */
/* SAME-BUCKET mesh covers the flare quads. The equivalent per-pixel     */
/* law: paint ONLY where fb->z is STRICTLY FARTHER than the quad's       */
/* bucket-far-edge z — a same-bucket occluder's slab sits strictly       */
/* nearer than the far edge (loses), a nearer bucket likewise; an       */
/* occluder in bucket B'+1 or beyond clears the far edge (the quad,      */
/* drawn later, paints over it). The far edge of the quad's bucket B'    */
/* (vz>>3, or +7 while ang_z <= Q12(90)) is 8*(B'+1) Q8 -> /256 m —       */
/* the same unit form as the probe's own gateDepth (V43 E-14-4 above).   */
/* Boundary residue, the probe's own documented class (its Uncertain #1   */
/* note): an occluder slab landing EXACTLY on the far edge 8*(B'+1) Q8    */
/* is the first member of bucket B'+1 — the engine draws it BEFORE        */
/* bucket B' and the quad covers it; the strict per-pixel test drops     */
/* that one slab (the mandated classes: farther paints, nearer-or-equal  */
/* does not).                                                            */
/* -------------------------------------------------------------------- */
static void fx_flare_quad_paint(Frame *fb, int x0, int y0, int x1, int y1,
                                int x2, int y2, int x3, int y3,
                                const unsigned char *idx_plane, int sw,
                                int sh, const unsigned short clut[16],
                                int primR, int primG, int primB, int sprAbr,
                                int quantize, int dither, float quadZ) {
    if (quadZ < 0.0f) {
        /* front_ot (org[1]): the pre-W184 behavior verbatim — no       */
        /* per-pixel depth (the PS1 GPU has none; fx_pass's post-walk    */
        /* position IS the front slot, drawn last over everything).      */
        fx_blit_sprite_quad(fb, x0, y0, x1, y1, x2, y2, x3, y3,
                            idx_plane, sw, sh, clut, primR, primG, primB,
                            sprAbr, quantize, dither);
        return;
    }
    /* the depth-bucket paint: blit through the SAME shared helper      */
    /* (identical colors — in the engine only the AddPrim TARGET differs  */
    /* between the branches), then revert every pixel the bucket law      */
    /* does not own: fb->z nearer-or-equal quadZ = the same-bucket and    */
    /* nearer classes the OT draws over the quad. The save bbox is the   */
    /* blit's own clipped quad bbox (fx_blit_sprite_quad's min/max       */
    /* clip over the SAME corner args), so every byte the blit can write  */
    /* is covered by the restore.                                          */
    int xs[4] = { x0, x1, x2, x3 }, ys[4] = { y0, y1, y2, y3 };
    int minX = x0, maxX = x0, minY = y0, maxY = y0;
    for (int i = 1; i < 4; i++) {
        if (xs[i] < minX) minX = xs[i];
        if (xs[i] > maxX) maxX = xs[i];
        if (ys[i] < minY) minY = ys[i];
        if (ys[i] > maxY) maxY = ys[i];
    }
    if (maxX < 0 || minX >= (int)fb->w || maxY < 0 || minY >= (int)fb->h)
        return;                 /* fully off-screen: the blit draws 0    */
    if (minX < 0) minX = 0;
    if (minY < 0) minY = 0;
    if (maxX >= (int)fb->w) maxX = (int)fb->w - 1;
    if (maxY >= (int)fb->h) maxY = (int)fb->h - 1;
    int bw = maxX - minX + 1, bh = maxY - minY + 1;
    uint8_t *save = (uint8_t *)malloc((size_t)bw * bh * 3);
    if (!save) return;   /* no snapshot -> the gate cannot run; the      */
                          /* ungated blit would bleed through geometry   */
                          /* (paint NOTHING — the depth law wins)       */
    for (int yy = 0; yy < bh; yy++)
        memcpy(save + (size_t)yy * bw * 3,
               fb->rgb + ((size_t)(minY + yy) * fb->w + minX) * 3,
               (size_t)bw * 3);
    fx_blit_sprite_quad(fb, x0, y0, x1, y1, x2, y2, x3, y3,
                        idx_plane, sw, sh, clut, primR, primG, primB,
                        sprAbr, quantize, dither);
    for (int yy = 0; yy < bh; yy++) {
        uint8_t *dst = fb->rgb + ((size_t)(minY + yy) * fb->w + minX) * 3;
        const uint8_t *src = save + (size_t)yy * bw * 3;
        const float *zrow = fb->z + (size_t)(minY + yy) * fb->w + minX;
        for (int xx = 0; xx < bw; xx++)
            if (!(zrow[xx] > quadZ)) {  /* strictly farther paints;      */
                dst[xx * 3 + 0] = src[xx * 3 + 0];  /* nearer-or-equal:  */
                dst[xx * 3 + 1] = src[xx * 3 + 1];  /* same-bucket loses */
                dst[xx * 3 + 2] = src[xx * 3 + 2];
            }
    }
    free(save);
}

/* W184: quads 1-2 of shLensFlareEffect_Draw — the ONE paint body both  */
/* OT branches share (lens_flare.c:331-341 builds quad 1 — grey         */
/* Q12_MULT(((now+Q12(3.0f))>>2), 40), half Q12_MULT(((now+Q12(3.0f))>>2),*/
/* 30), pos (vx + Q12_MULT(hensin_rate_x,5), vy + Q12_MULT(hensin_rate_y,*/
/* 5)); :358-367 builds quad 2 — RGB 0x10, half 11 at (vx,vy); both      */
/* tpage 44 / clut getClut(192,6) / UV 0..63 / setSemiTrans(1) — the     */
/* three-way law :343-354/:369-380 only picks the AddPrim TARGET).       */
/* quadZ < 0 = front_ot (the pre-W184 behavior); quadZ >= 0 = the        */
/* depth-bucket z (the per-pixel gate of fx_flare_quad_paint).          */
static void fx_core_quads_12(Frame *fb, const Renderer *R, int scale,
                             float scaleYQ, int scrX, int scrY,
                             int hensinX, int hensinY, int nowRate,
                             float quadZ) {
    /* the exact FX_TO_PX/FX_TO_PY pair fx_pass paints through (the      */
    /* probe's own A-3 trunc law) — same text, this scope.               */
#define FX12_PX(v) ((int)((v) * scale) + (int)(fb->w / 2))
#define FX12_PY(v) ((int)((v) * scaleYQ) + (int)(fb->h / 2))
    /* core quad 1 (lens_flare.c:331-354): grey ((rate+3)>>2)*40, half-  */
    /* size ((rate+3)>>2)*30, offset hensin*5; UV 0..63 clut+6           */
    {
        int rate3 = (nowRate + 3 * 4096) >> 2;
        int prim = fx_q12_mul(rate3, 40);
        int half = fx_q12_mul(rate3, 30);
        int ox = fx_q12_mul(hensinX, 5), oy = fx_q12_mul(hensinY, 5);
        fx_flare_quad_paint(fb,
            FX12_PX(scrX + ox - half), FX12_PY(scrY + oy - half),
            FX12_PX(scrX + ox + half), FX12_PY(scrY + oy - half),
            FX12_PX(scrX + ox - half), FX12_PY(scrY + oy + half),
            FX12_PX(scrX + ox + half), FX12_PY(scrY + oy + half),
            (const unsigned char *)kFlareCore, 64, 64, kFlareClutCore,
            prim, prim, prim, 1, R->opts.ps1, R->dither, quadZ);
    }
    /* core quad 2: fixed color 0x10, half-size 11 (lens_flare.c:358-380) */
    fx_flare_quad_paint(fb,
        FX12_PX(scrX - 11), FX12_PY(scrY - 11),
        FX12_PX(scrX + 11), FX12_PY(scrY - 11),
        FX12_PX(scrX - 11), FX12_PY(scrY + 11),
        FX12_PX(scrX + 11), FX12_PY(scrY + 11),
        (const unsigned char *)kFlareCore, 64, 64, kFlareClutCore,
        0x10, 0x10, 0x10, 1, R->opts.ps1, R->dither, quadZ);
#undef FX12_PX
#undef FX12_PY
}
/* -------------------------------------------------------------------- */
static void fx_pass(Frame *fb, const Renderer *R, const CamPose *cam) {
    const ShEnv *env = R->env;
    (void)R->sc;
    if (!env) return;

    /* v43: the exec half (the light anchor + the screen projection +
     * Gate 2 + the target rate + the water shimmer prim collect) moved
     * to fx_lens_exec/fx_water_zone_collect — called BEFORE the OT walk
     * exactly like the engine (shLensFlareExec runs INSIDE WorldGfx_
     * 2dEffectsDraw, world/draw.c:432-447, before the GPU walk). fx_pass now
     * paints only the POST-WALK half: the fb->z occlusion probe (the
     * engine's VRAM readback model — the ONE fb->z read that remains;
     * the per-pixel DRAW gates are retired, W89 item 3 of the W88 §9
     * list), the rate easing and shLensFlareDraw's sprites (the FRONT
     * OT slots — drawn LAST over everything, the engine's org[1]
     * chain, lens_flare.c:328). */
    const int scale = fb->w / 320 > 0 ? fb->w / 320 : 1;
    /* V43 E-14-3: the vertical factor is fb->h/224 — the flare-sprite
     * screen Ys are ENGINE 224-row px (shLensFlareEffect_Draw's
     * scr_l_pos->vy ± r; the glint's scaleY), NOT 320-column px. The
     * old FX_TO_PY scaled Y by fb->w/320: ×1.244 too tall at 640x360,
     * ×0.933 at 640x480; exact only when fb->w/320 == fb->h/224
     * (320x224, 640x448, 960x672...). X keeps `scale' (fb->w/320).   */
    const float scaleYQ = (float)fb->h / 224.0f;
    /* ---- shLensFlareDraw (lens_flare.c:169-207) ---------------------- */
    /* W130 (the lens-flare law gate): FOGPOC_FLAREDBG prints the frame's
     * resolved flare state — the W94-E zone consumption (Vc_LensFlare-
     * TypeGet -> func_8003F4DC presets) reaches fx_lens_exec's gates and
     * this draw half; the zone-default containment that EXISTS is
     * tools/tests/w94e_zone_flare_audit.mjs — the FULL law gate (the
     * 75deg ang_z seed + Gate 2 vz > 112 Q8 + the rate easing) is the
     * WORKLOG-REMAINS planned w130_lens_flare_gate.py artifact. The
     * print sits AFTER the probe/ease/kill (the painted state, not the
     * pre-ease one); the exec=0 case prints the engine's own no-exec
     * verdict — the exec half's THREE producers: the call gate
     * (lightMode != Spot or lensFlareIntensity == 0, bodyprog_80055028.
     * c:102-106), the inhibit flag (lens_flare.c:63), and Gate 2's vz
     * <= proj/2 return (lens_flare.c:69-79). The stderr string keeps
     * the first-producer wording (behavioral surface — see the W145
     * report; the full attribution lives here).                      */
    int flareExecF = g_flaresys.syncDrawExecF;
    if (getenv("FOGPOC_FLAREDBG") && !flareExecF) {
        fprintf(stderr, "[flaredbg] exec=0 (lightMode!=Spot or "
                "lensFlareIntensity==0; bodyprog_80055028.c:102-106)\n");
    }
    if (!flareExecF) return;
    g_flaresys.syncDrawExecF = 0;
    if (g_flaresys.flareInhibit) return;

    /* occlusion probe: the engine reads back the 1x1 white TILE pixel at
     * the light's screen center (pixels[0] & 0x7FFF) == 0x7FFF) — but
     * with a ONE-FRAME LAG: the exec parks buffer N's readback block at
     * VRAM 784+8N (SetDrawMove, lens_flare.c:165), while shLensFlareDraw
     * (game_main.c:222 — after the state collect at :199, before the OT
     * walk — GsDrawOt, game_main.c:300) reads the OTHER buffer's block
     * (rectX = buf==0 ? 792 : 784, lens_flare.c:215) = the block the
     * PREVIOUS frame's exec parked — structurally one frame stale; the
     * PoC probes the CURRENT frame's fb->z. PoC:
     * probe the depth buffer — visible iff NO opaque geometry closer
     * than the light depth at that pixel (fb->z < light depth = covered).
     *
     * V41 C-5: the engine draws the white TILE only when
     * check_screen_bounds passes (lens_flare.c:104-109):
     *   return ... && scr_l_pos->vz >= 0 &&
     *          scr_l_ang_z >= Q12_ANGLE(75.0f);
     * ang_z < 75deg -> NO tile is drawn -> the DR_MOVE at org[5] copies
     * STALE VRAM scratch (rect 784,113, lens_flare.c:156-160) -> the
     * readback is not 0x7FFF -> shLensFlareLightCenterIsVisible (:209-
     * 228) reports NOT visible -> add_rate = -now -> the rate decays to
     * 0 -> NO flare, at any distance/occlusion. The engine's vz >= 0
     * term is subsumed by Gate 2 (vz > 112 Q8). MODELED: the PoC gate
     * additionally requires scrLAngZ >= Q12_ANGLE(75deg) — the SAME
     * bound shLensFlareMakeEffectTargetRate's ang_z_rate table starts at
     * (Q12(75deg) = 853, fx_q12_angle truncation = the engine's
     * Q12_ANGLE). Combined with C-1's view-space ang_z this makes the
     * shipped sewer/TV ahead-light (engine-true 27.07deg < 75deg) show
     * NO flare — engine-true (the tile is never drawn there).      */
    {
        /* V42 A-3 (PR #54, gate re-derived): the probe must sample the
         * pixel the light-center sprite actually paints — the FX_TO_PX/
         * FX_TO_PY map (engine px * scale + center), not the raw engine
         * coordinate. The unscaled form read a DIFFERENT pixel at every
         * --res != 320x224 (at 640x448 the same scene reported nowRate
         * 0 vs 275: a phantom occlusion flip). scale == 1 at 320x224:
         * bit-identical. W145: the probe is the EXACT FX_TO_PY form —
         * C trunc-toward-zero BEFORE the +center sum, like the macro
         * the sprites paint through. The old trunc-AFTER-sum form read
         * 1 row ABOVE the FX_TO_PY pixel for scrY < 0 at non-integral
         * scaleYQ = fb->h/224 (640x360 scrY=-12: probe 160 vs the
         * sprite's 161 — the same phantom occlusion-flip class A-3
         * closed; 640x480 too; identical at integral 320x224/640x448).
         * X stays the int-math FX_TO_PX form (identical either way). */
        int px = g_flaresys.scrLPos[0] * scale + (int)(fb->w / 2);
        int py = (int)(g_flaresys.scrLPos[1] * scaleYQ) + (int)(fb->h / 2);
        int visible = 0;
        if (px >= 0 && px < (int)fb->w && py >= 0 && py < (int)fb->h) {
            /* V43 E-14-4: the engine OT-sorts the 1x1 white TILE at
             * bucket B = (scr_l_pos->vz + 2) >> 3 (lens_flare.c:122) and
             * it is covered by ANY opaque mesh in a NEARER bucket AND by
             * same-bucket meshes (AddPrim'd before it, drawn after it —
             * draw.c order objects -> chunks -> 2dEffects). Engine-true
             * visible <=> the nearest opaque occluder at that pixel is
             * at depth >= the bucket's FAR EDGE 8*(B+1) Q8 — the same
             * principle merged #35 (V41 C-3) applied to the fixed
             * 641/639 water gates (20.0625 = 642*8/256 below). The old
             * raw-light-depth gate accepted occluders in [vz, 8*(B+1)) —
             * a window of up to 10 Q8 (3.9 cm; vz in [8B-2, 8B+6) =>
             * window (2,10]) in which the engine decays the flare but
             * the PoC brightened it. (Residual: per-pixel fb->z cannot
             * model the per-quad MAX-corner OT rule — finder Uncertain
             * #1; this closes only the looser direction.)              */
            float gateDepth =
                (float)((((g_flaresys.scrLPos[2] + 2) >> 3) + 1) * 8) / 256.0f;
            visible = fb->z[(size_t)py * fb->w + px] >= gateDepth &&
                      g_flaresys.scrLAngZ >= fx_q12_angle(75.0f);
        }
        g_flaresys.centerVisible = visible;
        /* rate easing (lens_flare.c:187-197): now += (tgt-now)/2 or ->0.
         * v45 (N1-F1): ONCE PER GAME TICK, not per rendered frame — the
         * engine's shLensFlareDraw runs once per 30 Hz MainLoop iteration
         * (game_main.c:222). The flag is armed by live_advance when a tick
         * actually fired; the deterministic shot paths ease via the W60
         * walk twin instead, so their final paint holds the rate (N eases
         * for N ticks — the engine's tick-N state, no halving-step-ahead).
         * A --fps 60 duplicate render and live_render's save-final paint
         * now hold the eased rate (F(2k)==F(2k+1) byte-identity). */
        if (g_fxEasePending) {
            int add = visible ? g_flaresys.tgtEffRate - g_flaresys.nowEffRate
                              : -g_flaresys.nowEffRate;
            g_flaresys.nowEffRate += fx_div_fast(add, 2);
            g_fxEasePending = 0;
        }
        /* W102 A2: the shLensFlareDraw chase-kill (lens_flare.c:199-203) —
         * `if (vcRetCamMvSmoothF() == VC_MV_CHASE) { now = 0;
         * center_visible_f = false; }` AFTER the ease (the engine order:
         * readback -> ease -> kill). vcRetCamMvSmoothF is the per-frame
         * CAMERA MOTION verdict (vcRetSmoothCamMvF, vc_main.c:398-445: the
         * Q8 length of the per-tick camera jump > Q12(0.0125)/the 20/30-deg
         * rotation snaps -> CHASE) — in-game it kills the flare during
         * camera WARPS/zone cuts (the first road-camera settle jump, door
         * rails) while settled tracking keeps it. Modeled in --vcam (the
         * one mode that runs the engine's own road cameras — the live
         * per-paint read) and carried by the W60 walk twin's chaseKill
         * flag (the deterministic shot paths paint only at the end); the
         * authored-camera playback (the W94-E zone tier) has no engine
         * road camera, so the kill stays N/A there — the pre-W102 note's
         * claim was wrong only for --vcam. */
        {
            int chaseKill = vcam_flare_chase_kill() | g_flaresys.chaseKill;
            g_flaresys.chaseKill = 0;
            if (chaseKill) {
                g_flaresys.nowEffRate = 0;
                g_flaresys.centerVisible = 0;
            }
        }
        /* W130: the painted-state trace (the probe/ease/kill verdicts
         * already applied — the exact values this frame's sprite paint
         * uses). The quad count is the draw law's own (lens_flare.c:
         * 272-500): core 1+2 ALWAYS (the visible branch :326-382 at
         * front_ot; the occluded branch at the light's depth bucket,
         * W184 — lens_flare.c:343-354/:369-380), core 3 always
         * (rate-scaled, :384-399), the 16 streaks + 3 ghosts only
         * while nowRate != 0 (:402-496) — after the super-cull below.  */
        if (getenv("FOGPOC_FLAREDBG")) {
            int nr = g_flaresys.nowEffRate;
            fprintf(stderr, "[flaredbg] exec=1 vis=%d angZ=%d(%.2fdeg) "
                    "vz=%d scr=(%d,%d) now=%d tgt=%d chase=%d quads=%d\n",
                    g_flaresys.centerVisible, g_flaresys.scrLAngZ,
                    (double)g_flaresys.scrLAngZ * 360.0 / 4096.0,
                    g_flaresys.scrLPos[2], g_flaresys.scrLPos[0],
                    g_flaresys.scrLPos[1], nr, g_flaresys.tgtEffRate,
                    vcam_flare_chase_kill(),
                    2 + 1 + (nr != 0 ? 19 : 0));
        }
    }

    /* ---- shLensFlareEffect_Draw (lens_flare.c:272-500) — sprites ----- */
    int nowRate = g_flaresys.nowEffRate;
    int scrX = g_flaresys.scrLPos[0];
    int scrY = g_flaresys.scrLPos[1];
    int angXY = g_flaresys.scrLAngXY;
    int angZ = g_flaresys.scrLAngZ;
    int visF = g_flaresys.centerVisible;

    /* super-cull (lens_flare.c:317-321): ±512 engine px beyond screen  */
    if (scrX < -160 - 512 || scrX > 160 + 512 ||
        scrY < -112 - 512 || scrY > 112 + 512) return;

    int hensinX = fx_q12_mul(sh_math_sin(angZ), sh_math_cos(angXY));
    int hensinY = fx_q12_mul(sh_math_sin(angZ), sh_math_sin(angXY));

    /* V53 (the always-on flare-ball fix), EXTENDED at W184: the engine
     * draws core quads 1-2 in BOTH visibility branches — the three-way OT
     * law (lens_flare.c:343-354 for quad 1, :369-380 for quad 2):
     *   center_visible_f  -> AddPrim(front_ot, poly)          (:343-345)
     *   scr_l_ang_z > 1024 -> AddPrim(depth_ot, poly)           (:347-349)
     *   else              -> AddPrim(depth_ot + 7, poly)       (:351-353)
     * WHO REACHES THE OCCLUDED BRANCH in the PoC: the camera-anchored
     * models (g_userLightMode 0/2) DO reach !visF — MEASURED on the
     * default THRF9FD shot (flaredbg: vis=0 angZ=169 vz=256): the mode-0
     * light is the V53 look-at stand-in ~1 m ahead of the eye (not the
     * at-the-eye anchor the V53 note assumed), and the probe's own ang_z
     * seed gate (lens_flare.c:104-109, the 75deg term) reports not
     * visible at ~15deg beam incidence. The engine would draw the dim
     * quads there too — but for the emulated object (Harry's flashlight:
     * Game_FlashlightAttribsSet world/effects.c:211-219 pins the light
     * INSIDE Harry's model) the occluded quads land BEHIND HARRY'S OWN
     * FRONT SURFACES, in-game always covered — the V53 NO-OP is the
     * faithful mapping of that in-game VISIBLE behavior for every
     * camera-anchored carrier stand-in, and those models keep it (the
     * default-path E2E A/B is md5-identical pre/post). The authored
     * WORLD light (the SH1X userLight extras / the camdat follow:world
     * pos lights / the line lights — g_userLightMode == 1, the port's
     * own light-model surface, the same mode fx_light_anchor's Q8-grid
     * store branches on) has NO carrier body and CAN be occluded by
     * scene geometry: the engine then draws these two dim quads INTO
     * THE LIGHT'S DEPTH BUCKET so they bleed around pillar edges — the
     * W184 audit finding: the component REQUIRED for the world-light
     * feature's correct operation, ported below. The quads are the SAME
     * two POLY_FT4s as the visible branch (colors/sizes/UVs/clut/
     * semi-trans unchanged — fx_core_quads_12, parameterized by the OT
     * target only); the depth-bucket paint's per-pixel law at
     * fx_flare_quad_paint (z-strictly-farther at the bucket's far edge —
     * same-bucket loses, the AddPrim-head semantics; the derivation
     * block above). Quad 3 + the ghosts + streaks are NOT gated on
     * center_visible_f (always front_ot, lens_flare.c:399/:447/:464/
     * :479/:494) — rate-scaled, 0 through the decay window.            */
    /* sprite blits in PoC px (engine px * scale, screen-centered)      */
    #define FX_TO_PX(v) ((int)((v) * scale) + (int)(fb->w / 2))
    #define FX_TO_PY(v) ((int)((v) * scaleYQ) + (int)(fb->h / 2))

    /* ---- core quads 1-2: the three-way OT law (:343-354/:369-380) --- */
    if (!visF && g_userLightMode == 1) {
        /* the occluded branch, the world-light model only: the light's
         * depth bucket, +7 buckets while ang_z <= Q12_ANGLE(90)
         * (lens_flare.c:329/:347/:351-353). Painted BEFORE ghost3 — the
         * engine's own order: the depth buckets draw before the whole
         * org[1] chain, so ghost3's ABR-2 subtract (W138-C's
         * order-sensitive class) lands ON TOP of the quads' add, exactly
         * like the hardware.                                            */
        int bkt = g_flaresys.scrLPos[2] >> 3;        /* vz Q8 -> bucket   */
        if (angZ <= fx_q12_angle(90.0f)) bkt += 7;  /* Q12_ANGLE(90)=1024 */
        float quadZ = (float)((bkt + 1) * 8) / 256.0f; /* far edge (m)  */
        fx_core_quads_12(fb, R, scale, scaleYQ, scrX, scrY, hensinX,
                         hensinY, nowRate, quadZ);
    }

    /* W138-C: the ABR-2 ghost3 must paint BEFORE the additive stack.
     * AddPrim is a head insert and the org[1] chain draws in REVERSE
     * insertion order (ghost3 first, then ghost2/ghost1/streaks/core3/
     * core2/core1 — lens_flare.c:494/:479/:464/:447/:399/:371/:345).
     * The ABR-1 additive sprites are commutative (saturating
     * min31(a+b)); only ghost3's subtractive B-F is order-sensitive.
     * The engine draws it first, so the subtract lands on the scene
     * BEFORE the additive stack saturates; the old insertion-order paint
     * subtracted from the already-saturated sum (a saturated centre stayed
     * (173,231,140) instead of the engine's white (255,255,255)). */
    if (nowRate != 0) {
        unsigned urate = (unsigned)nowRate;
        int r = (int)(urate >> 6);
        int g = fx_q12_mul(nowRate, 24);
        int b = (int)((urate * 47) >> 11);
        fx_blit_sprite_quad(fb,
            FX_TO_PX(scrX - 10), FX_TO_PY(scrY - 10),
            FX_TO_PX(scrX + 10), FX_TO_PY(scrY - 10),
            FX_TO_PX(scrX - 10), FX_TO_PY(scrY + 10),
            FX_TO_PX(scrX + 10), FX_TO_PY(scrY + 10),
            (const unsigned char *)kFlareGhost3, 64, 64, kFlareClutCore,
            r, g, b, 2, R->opts.ps1, R->dither);
    }

    if (visF) {
        /* the visible branch: front_ot = org[1] (lens_flare.c:343-345/
         * :369-371) — the pre-W184 behavior unchanged (no depth test;
         * painted after ghost3, the org[1] chain's own reverse-insert
         * draw order — W138-C).                                        */
        fx_core_quads_12(fb, R, scale, scaleYQ, scrX, scrY, hensinX,
                         hensinY, nowRate, -1.0f);
    }
    /* core quad 3 (lens_flare.c:384-399): grey min(rate*2,1)*48, offset
     * engine FP_MULTIPLY(hensin, 9, Q12_SHIFT-1) = (h*9)>>11 = h*9/2048
     * int units (18*h real engine px, h Q12 — FP_MULTIPLY(a,b,shift) is
     * ((a)*(b))>>shift, fixed_point.h:85; NOT h*9/2)                   */
    {
        int r2 = nowRate * 2; if (r2 > 4096) r2 = 4096;
        int prim = fx_q12_mul(r2, 48);
        int half = fx_q12_mul((nowRate + 3 * 4096) >> 2, 48);
        int ox = (int)(((int64_t)hensinX * 9) >> (FX_Q12_SHIFT - 1));
        int oy = (int)(((int64_t)hensinY * 9) >> (FX_Q12_SHIFT - 1));
        fx_blit_sprite_quad(fb,
            FX_TO_PX(scrX + ox - half), FX_TO_PY(scrY + oy - half),
            FX_TO_PX(scrX + ox + half), FX_TO_PY(scrY + oy - half),
            FX_TO_PX(scrX + ox - half), FX_TO_PY(scrY + oy + half),
            FX_TO_PX(scrX + ox + half), FX_TO_PY(scrY + oy + half),
            (const unsigned char *)kFlareCore, 64, 64, kFlareClutCore,
            prim, prim, prim, 1, R->opts.ps1, R->dither);
    }

    if (nowRate != 0) {
        /* 16 streaks (lens_flare.c:408-449) — VERBATIM angles + rate    */
        static const int ang_dat[16] = {
            -175, -168, -130, -115, -60, -50, -15, -2,
            5, 35, 40, 60, 110, 142, 147, 155
        };                                   /* degrees -> Q12 below     */
        /* streak quad corners (DVECTOR pos[]), rotated per angle        */
        const int posx[4] = { -4, 43, 43, 90 };
        const int posy[4] = { 0, -47, 47, 0 };
        int addFlareAng = ((-angZ >> 1) + ((scrX + scrY) * 4)) +
                          fx_q12_angle(60.0f);
        int addMaskAng = (g_flaresys.scrLPos[2] * 4) + ((scrX + scrY) * 16);
        for (int i = 0; i < 16; i++) {
            int ang = fx_q12_angle((float)ang_dat[i]) + addFlareAng;
            /* C4: Q12(1.7f) = 6963 (lens_flare.c:418 — the v30 constant
             * 1741 = Q12(0.425) made the streaks ~4x too dim AND the
             * factor went NEGATIVE for cos < -0.425 where the engine is
             * always >= +2867 — negative prims fed garbage colors).    */
            int rate16 = fx_q12_mul(
                (sh_math_cos(ang - angXY) + 6963 /* Q12(1.7f) */),
                (sh_math_cos((ang * 12) + addMaskAng) + 4096) >> 1);
            if (rate16 > 6144) rate16 = 6144;          /* MIN 1.5       */
            int prim = (int)(((int64_t)nowRate * rate16) >> 18);
            int sv = sh_math_sin(ang), cv = sh_math_cos(ang);
            /* rotated corners: (x*cos - y*sin, x*sin + y*cos) in Q12->px */
            int cxp[4], cyp[4];
            for (int k = 0; k < 4; k++) {
                /* engine FP_FROM(pos*cos - pos*sin, 12): fixed->int px  */
                int rx = (int)(((int64_t)posx[k] * cv -
                                (int64_t)posy[k] * sv) >> 12);
                int ry = (int)(((int64_t)posx[k] * sv +
                                (int64_t)posy[k] * cv) >> 12);
                cxp[k] = FX_TO_PX(scrX + rx);
                cyp[k] = FX_TO_PY(scrY + ry);
            }
            fx_blit_sprite_quad(fb, cxp[0], cyp[0], cxp[1], cyp[1],
                                cxp[2], cyp[2], cxp[3], cyp[3],
                                (const unsigned char *)kFlareStreak, 32, 32,
                                kFlareClutStreak, prim, prim, prim, 1,
                                R->opts.ps1, R->dither);
        }

        /* ghost 1 (lens_flare.c:452-465): RGB Q12_MULT(now,32/48/32) —
         * M1: the v30 code had an extra >>4 on ALL THREE channels
         * (max 3 vs the engine's max 48/72/48 = 16x too dark).         */
        {
            int half = fx_q12_mul((nowRate + 3 * 4096) >> 2, 16);
            int px = fx_q12_mul(scrX, 819 /* Q12(0.2) */);
            int py = fx_q12_mul(scrY, 819);
            fx_blit_sprite_quad(fb,
                FX_TO_PX(px - half), FX_TO_PY(py - half),
                FX_TO_PX(px + half), FX_TO_PY(py - half),
                FX_TO_PX(px - half), FX_TO_PY(py + half),
                FX_TO_PX(px + half), FX_TO_PY(py + half),
                (const unsigned char *)kFlareGhost, 64, 64, kFlareClutGhost,
                fx_q12_mul(nowRate, 32), fx_q12_mul(nowRate, 48),
                fx_q12_mul(nowRate, 32), 1, R->opts.ps1, R->dither);
        }
        /* ghost 2 (lens_flare.c:467-480): RGB ((u32)now*7)>>9,
         * ((u32)now*19)>>11, Q12_MULT(now,24) — M1: the v30 blue had the
         * extra >>4; scale -Q12(0.3f) = -1228 (0.3f*4096 = 1228.8
         * truncates — the v30 -1229 rounded), half ((rate+3)>>2)*28     */
        {
            int half = fx_q12_mul((nowRate + 3 * 4096) >> 2, 28);
            int px = fx_q12_mul(scrX, -1228 /* -Q12(0.3f) */);
            int py = fx_q12_mul(scrY, -1228);
            unsigned urate = (unsigned)nowRate;
            int r = (int)((urate * 7) >> 9);
            int g = (int)((urate * 19) >> 11);
            int b = fx_q12_mul(nowRate, 24);
            fx_blit_sprite_quad(fb,
                FX_TO_PX(px - half), FX_TO_PY(py - half),
                FX_TO_PX(px + half), FX_TO_PY(py - half),
                FX_TO_PX(px - half), FX_TO_PY(py + half),
                FX_TO_PX(px + half), FX_TO_PY(py + half),
                (const unsigned char *)kFlareGhost, 64, 64, kFlareClutGhost,
                r, g, b, 1, R->opts.ps1, R->dither);
        }
    }
    /* W89 (item 3) + W184: visF decides only the OT TARGET of quads 1-2
     * (front_ot / the light's depth bucket — the engine's three-way
     * law); quad 3 + the ghosts + streaks are always front_ot. The
     * depth-bucket paint is the one per-pixel fb->z READ left in the
     * flare chain (the OT bucket law's painter form — see the W184
     * derivation block at fx_flare_quad_paint); no gate exists on any
     * front_ot sprite. */
    #undef FX_TO_PX
    #undef FX_TO_PY
}

