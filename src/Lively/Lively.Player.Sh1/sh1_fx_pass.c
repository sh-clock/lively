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
 *  docs/SH1X_EXTRAS_V3_FX.md). Screen geometry: engine 320x224 NTSC.    */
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
     * c:102-105), the inhibit flag (lens_flare.c:63), and Gate 2's vz
     * <= proj/2 return (lens_flare.c:69-79). The stderr string keeps
     * the first-producer wording (behavioral surface — see the W145
     * report; the full attribution lives here).                      */
    int flareExecF = g_flaresys.syncDrawExecF;
    if (getenv("FOGPOC_FLAREDBG") && !flareExecF) {
        fprintf(stderr, "[flaredbg] exec=0 (lightMode!=Spot or "
                "lensFlareIntensity==0; bodyprog_80055028.c:101-105)\n");
    }
    if (!flareExecF) return;
    g_flaresys.syncDrawExecF = 0;
    if (g_flaresys.flareInhibit) return;

    /* occlusion probe: the engine reads back the 1x1 white TILE pixel at
     * the light's screen center (pixels[0] & 0x7FFF) == 0x7FFF). PoC:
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
         * uses). The quad count is the V53-mapped draw law's own
         * (lens_flare.c:272-500): core 1+2 in the visible branch
         * (:326-382), core 3 always (rate-scaled, :384-399), the 16
         * streaks + 3 ghosts only while nowRate != 0 (:402-496) — after
         * the super-cull below.                                       */
        if (getenv("FOGPOC_FLAREDBG")) {
            int nr = g_flaresys.nowEffRate;
            fprintf(stderr, "[flaredbg] exec=1 vis=%d angZ=%d(%.2fdeg) "
                    "vz=%d scr=(%d,%d) now=%d tgt=%d chase=%d quads=%d\n",
                    g_flaresys.centerVisible, g_flaresys.scrLAngZ,
                    (double)g_flaresys.scrLAngZ * 360.0 / 4096.0,
                    g_flaresys.scrLPos[2], g_flaresys.scrLPos[0],
                    g_flaresys.scrLPos[1], nr, g_flaresys.tgtEffRate,
                    vcam_flare_chase_kill(),
                    (g_flaresys.centerVisible ? 2 : 0) + 1 +
                    (nr != 0 ? 19 : 0));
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

    /* V53 (the always-on flare-ball fix): core quads 1-2 draw ONLY in
     * the visible branch. The engine's occluded branch (V42 C-2: the
     * quads AddPrim'd at depth_ot = org[vz>>3], or +7 buckets for
     * ang_z <= 90deg, lens_flare.c:343-354/369-380) exists to keep the
     * dim glow BEHIND THE LIGHT'S OWN CARRIER: Game_FlashlightAttribsSet
     * (world/effects.c:211-219) pins the light at playerBoneCoords[HarryBone_
     * Torso] + (-0.08, -0.28, 0.12) — INSIDE Harry's model — so in-game
     * the occluded quads land behind Harry's own front surfaces and are
     * NEVER visible when the light faces away (the owner's rule: the
     * flare happens only when a light FACES the camera). The PoC's
     * light (the user light / the camdat light) has NO carrier body:
     * the V42 form left the dim quads (grey 30, 45px + 0x10, 22px)
     * floating unoccluded in open air — the "ball in the camera's face
     * at all times" report. The branch maps to a NO-OP: the engine's
     * own in-game behavior for the emulated object (Harry's flashlight:
     * the flare only when center_visible — the >=75deg seed +
     * readback chain) is preserved exactly. Quad 3 + the ghosts +
     * streaks are rate-scaled (0 when not visible) — unaffected.
     * W89 (item 3): with the per-pixel gates retired, ALL the flare
     * sprites paint at the front slot (the engine's org[1] chain,
     * lens_flare.c:328 — the PoC's post-walk fx_pass position, the
     * same layering over the OT-walked scene). */
    /* sprite blits in PoC px (engine px * scale, screen-centered)      */
    #define FX_TO_PX(v) ((int)((v) * scale) + (int)(fb->w / 2))
    #define FX_TO_PY(v) ((int)((v) * scaleYQ) + (int)(fb->h / 2))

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

    if (!visF) {
        /* V53: the occluded branch does not draw (see above); quad 3 +
         * the ghosts/streaks below stay rate-scaled (front_ot through
         * the decay window, lens_flare.c:399/447/464/479/494) — the
         * engine's fade-out is preserved.                            */
    } else {

    /* core quad 1 (lens_flare.c:331-354): grey ((rate+3)>>2)*40, half-
     * size ((rate+3)>>2)*30, offset hensin*5; UV 0..63 clut+6          */
    {
        int rate3 = (nowRate + 3 * 4096) >> 2;
        int prim = fx_q12_mul(rate3, 40);
        int half = fx_q12_mul(rate3, 30);
        int ox = fx_q12_mul(hensinX, 5), oy = fx_q12_mul(hensinY, 5);
        fx_blit_sprite_quad(fb,
            FX_TO_PX(scrX + ox - half), FX_TO_PY(scrY + oy - half),
            FX_TO_PX(scrX + ox + half), FX_TO_PY(scrY + oy - half),
            FX_TO_PX(scrX + ox - half), FX_TO_PY(scrY + oy + half),
            FX_TO_PX(scrX + ox + half), FX_TO_PY(scrY + oy + half),
            (const unsigned char *)kFlareCore, 64, 64, kFlareClutCore,
            prim, prim, prim, 1, R->opts.ps1, R->dither);
    }
    /* core quad 2: fixed color 0x10, half-size 11 (lens_flare.c:358-380) */
    fx_blit_sprite_quad(fb,
        FX_TO_PX(scrX - 11), FX_TO_PY(scrY - 11),
        FX_TO_PX(scrX + 11), FX_TO_PY(scrY - 11),
        FX_TO_PX(scrX - 11), FX_TO_PY(scrY + 11),
        FX_TO_PX(scrX + 11), FX_TO_PY(scrY + 11),
        (const unsigned char *)kFlareCore, 64, 64, kFlareClutCore,
        0x10, 0x10, 0x10, 1, R->opts.ps1, R->dither);
    }   /* V53: end of the visible-branch core quads                   */
    /* core quad 3 (lens_flare.c:384-399): grey min(rate*2,1)*48, offset
     * hensin*9/2? engine FP_MULTIPLY(hensin, 9, Q12_SHIFT-1) = h*9/2   */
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
    /* W89 (item 3): visF decides only WHICH sprites the engine draws
     * (the V53 carrier-body model); no depth gate exists anywhere in
     * the flare chain any more. */
    #undef FX_TO_PX
    #undef FX_TO_PY
}

