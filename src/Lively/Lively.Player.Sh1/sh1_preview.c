/* ==================================================================== */
/* REALTIME PREVIEW — live window, engine renderer driven by wall clock  */
/*                                                                      */
/*  Windows : native Win32 window + GDI StretchDIBits upscale.          */
/*           Links user32/gdi32 — both ship with every Windows, so      */
/*           the exe still has ZERO extra DLL dependencies.             */
/*  Linux   : SDL2 via dlopen if installed, else raw X11 via dlopen.    */
/*           Neither is a build-time dependency.                        */
/* ==================================================================== */
typedef struct {
    const Scene *sc;
    const Camdat *cd;
    const CamTrack *track;
    const EngineFog *fog;
    Renderer R;              /* mutable: F/M/B/P/N keys (see live_action) */
    Snow snow;               /* engine snow state (30Hz ticks)           */
    Fire fire;               /* W77: the fire particle family (30Hz ticks) */
    Glass glass;             /* W82: the glass particle family (30Hz ticks) */
    Acid acid;               /* W83: the acid particle family (30Hz ticks) */
    Smoke smoke;             /* W83: the smoke particle family (30Hz ticks) */
    Drool drool;             /* W102 A1-F2: the drool family (drool.c, 30Hz
                              * ticks — the Split Head's drool, MAP1_S05/S06) */
    Ufo ufo;                 /* W149: the UFO family (ufo.c, 30Hz ticks — the
                              * ENBAN saucers of the five Channeling-Stone
                              * cutscene overlays MAP1_S03/M4S05/M5S01/
                              * M6S01/M6S02) */
    Blood blood;             /* W181 (S6): the BLOOD family (env_effects.c —
                              * the splash/pool of the cutscene rows, 30Hz
                              * ticks; the buffer is GLOBAL in the engine,
                              * no per-map binding) */
    ShEnv env;               /* v4: night/flashlight env (30Hz ticks)    */
    Frame fb;
    uint32_t *argb;          /* fb.w*fb.h; DIB / ZPixmap pixel layout    */
    Playback play;
    double tickPending;      /* v20: wall/output time owed to the 30Hz tick
                              * grid — whole ticks only, engine lockstep  */
    double duration;         /* <=0: run until the user quits            */
    double maxFps;           /* present-rate cap; 0 = unlimited          */
    char saveFinal[512];     /* PNG written when the loop ends           */
    CamOverrideFixed ovr;    /* --cam override (useFixed=0 -> track)     */
    char title[600];
    /* ---- v9: world-mode selection state (UI chrome only — the env math
     * below is the UNTOUCHED v8 verbatim port). modeCursor = the preset
     * the [ ] keys browse (MAP_EFFECTS_INFOS index); pairCursor = the
     * authentic-pair list entry the , . keys browse; menuOpen/menuSel/
     * menuScroll drive the Tab browser; hudOn gates the status overlay. */
    int modeCursor;          /* 0..20 preset browse cursor               */
    int pairCursor;          /* 0..SH_PAIR_COUNT-1 pair browse cursor    */
    int menuOpen, menuSel, menuScroll;
    int hudOn;               /* on-screen HUD (H toggles; --no-hud off)  */
    R2View r2;               /* v23: the engine SELF_VIEW (R2 view)      */
    int nativeHud;           /* v23: compact 40-column layout at native  */
    int animsPrimed;         /* v38: the boot-frame SH1X gate-state call */
    Sh1Vcam *vcam;           /* W82: the per-tick camera runtime (--vcam;
                              * NULL = off, the track/R2 camera paths are
                              * bit-identical to the pre-W82 engine)    */
    int vcamFlareFollow;     /* W82: neither CLI nor camdat authored a lens
                              * flare -> the per-tick road read owns it   */
    int zoneFlareFollow;     /* W94-E: neither CLI nor camdat nor a booted
                              * game camera authored a flare and no --vcam
                              * -> the per-tick ZONE read (the verbatim
                              * near-road scan at the camera position)
                              * owns it — the zone-driven default        */
    /* ---- W95-P4b: the CUTSCENE MODE state (the Z key + the Tab browser's
     * CUTSCENES rows + --cutscene-mode). cutDmsNames/cutDmsPaths: the .DMS
     * files found in the --cutscene search paths (input/anim, input, the
     * booted GLB's own dir — the ANM sibling's candidate set, sh1_anm.c),
     * enumerated once at the live boot, deduped by name, sorted. The armed
     * state itself is NOT here: it is A->ovr.cut (== &g_cutPlayer when
     * armed) — the runtime toggle flips that pointer, exactly the field
     * the --cutscene boot sets. */
    char cutDmsNames[64][24];   /* "OPEN.DMS" (the file NAME only) — W97:
                                 * 64 (the staged 44-file DMS corpus fits;
                                 * the old 32 cap TRUNCATED the list at
                                 * NURSE1 and silently moved the Z default
                                 * off OPEN.DMS) */
    char cutDmsPaths[64][600];  /* the resolved path (the arm's input)      */
    int  cutDmsCount;           /* <= 64 (the staged corpus: 44)            */
    int  cutDmsSel;            /* the Z-key/browser selection within the
                                 * list (default 0 — OPEN.DMS, the boot
                                 * cutscene)                               */
} LiveApp;

/* W82 (camsys): the per-tick camera runtime (sh1_vcam.c, included after
 * this file in the unity TU). vcam_held re-issues the LAST tick's camera
 * pose — the between-tick frames hold it exactly like the engine holds a
 * game frame for 2 VBlanks (the v20 lockstep contract); vcam_tick runs
 * vcExecCamera once with Harry resolved from the track pose / the static
 * --vcam-harry spot and returns the new pose.                      */
int vcam_held(Sh1Vcam *V, CamPose *cp);
CamPose vcam_tick(Sh1Vcam *V, const CamTrack *track, double t, double stepSec);
Sh1Vcam *vcam_global(void);
int vcam_lens_flare(Sh1Vcam *V);   /* Vc_LensFlareTypeGet() of the last tick */

/* W130: the per-tick trajectory dump (--vcam-trace FILE) — one line per
 * vcExecCamera tick (the eye/watch/target in the engine's raw q19.12) for
 * tools/tests/camera_pertick_gate.py's decomp-integrated reference.     */
int  vcam_trace_open(Sh1Vcam *V, const char *path);
void vcam_trace_close(Sh1Vcam *V);

/* W94-E: the zone-driven lens flare read for the default playback — the
 * verbatim zone resolve (vcSetNearRoadAryByCharaPos + vcSetCurNearRoad-
 * InVC_WORK + Vc_LensFlareTypeGet, vc_main.c:965-1046 / 1066-1185 / 108-
 * 111) at the playback subject position (GLB metres), on a scratch
 * workspace (the --vcam runtime's vc_work is untouched). Declared here
 * like the trio above: sh1_vcam.c compiles after this file in the unity
 * TU (VcRoadData comes with sh1_scene.c's sh1_vcam.h include).         */
int vcam_zone_flare_follow(const VcRoadData *roads, v3 posGlb);

typedef enum {
    K_NONE = 0, K_ESC, K_QUIT, K_SPACE, K_R, K_F, K_P, K_S, K_N,
    K_LEFT, K_RIGHT, K_PLUS, K_MINUS, K_M, K_B,
    K_W, K_L,     /* v8: W = weather cycle (snow/rain/off), L = lightning */
    K_D,          /* v15: D = ordered dither toggle (default ON — hardware) */
    /* v9: the world-mode selection set (ALL 21 presets + authentic pairs) */
    K_TAB, K_UP, K_DOWN, K_ENTER, K_LBRK, K_RBRK, K_COMMA, K_PERIOD,
    K_H, K_D0, K_D1, K_D2, K_D3, K_D4, K_D5, K_D6, K_D7, K_D8, K_D9,
    /* v23: the R2 (self) view — the view button + the feature toggle */
    K_VIEW, K_R2TOGGLE,
    /* v49 (task 3): the runtime USER LIGHT — camera-like movement + aim */
    K_LFWD, K_LBACK, K_LLEFT, K_LRIGHT, K_LUP, K_LDOWN,
    K_LPITUP, K_LPITDN, K_LYAWL, K_LYAWR,
    K_X,          /* W95: the ambient bed audio mute toggle */
    K_Z           /* W95-P4b: the cutscene mode toggle (Z arms/disarms the
                   * DMS cutscene player on the current room — the same arm
                   * path as --cutscene; C is taken by K_LDOWN) */
} LiveKey;

/* v20 — THE ENGINE 30 Hz TICK LOCKSTEP (the night+flashlight FLICKER fix).
 *
 * ROOT CAUSE (measured, see worklog Task 3): the v4-v19 render paths
 * advanced the camera every 60 fps output frame (playback_step dt=1/60)
 * while the env/light pose and snow tick on the 30 Hz grid. The odd
 * frames rendered an interpolated camera against the STALE tick light
 * pose — a light-camera offset oscillating by up to 1/60s of camera
 * motion — which made the per-cluster billboard colors and the per-vertex
 * mesh light oscillate at 15-30 Hz (bush block-mean changes of ~2.4/12.0
 * median/p90 per 16.7 ms: as large as FULL 33ms tick changes = pure
 * oscillation, not motion crawl).
 *
 * THE ENGINE NEVER DOES THIS. The in-game MainLoop iteration is ONE game
 * tick: GameState_InGame_Update (game_sys_states.c:90) sets
 * g_IntervalVBlanks = 2 -> the loop waits 2 VBlanks per tick (30 fps
 * in-game; menus use the screen/data.c:67 default of 1 = 60 fps), and
 * per iteration the state update (vcMoveAndSetCamera -> camera,
 * WorldEnv_Update -> Gfx_FlashlightPositionUpdate -> light pose,
 * g_MapOverlayHdr.weatherParticleSystemUpdate -> snow) and the OT build +
 * GsDrawOt ALL run once,
 * in lockstep, on the same tick state. There are NO intermediate camera
 * positions to render — a 30 fps game frame displays for 2 VBlank
 * periods.
 * (W228 note: the ENGINE's own order is camera (:151) -> WorldEnv_Update
 * (:164) -> weather particles (:168) -> NPC (:183) -> families
 * (func_8005E89C, :184); live_advance dispatches snow + the particle
 * families BEFORE the env sync — order-independent by construction: all
 * the syncs are pure functions of (t, camera pose) with no cross-reads,
 * so the frames are identical either way.)
 *
 * THE FIX (verbatim engine update model, no rendering math touched):
 * the playback session advances ONLY on whole 30 Hz tick boundaries
 * (playback_step dt=1/30 — the session-clock grid, exactly 30.00 Hz;
 * the Q12-consuming laws take the engine's truncated 136 Q12 per tick —
 * 1/30 s = 136.53 Q12, the engine's own 0.4% under-run is not modeled on
 * the session clock, the documented hybrid; turn filter included);
 * every output frame rendered before the next boundary re-renders the
 * LAST tick state (byte-identical duplication at 60 fps: F(2k)==F(2k+1)),
 * exactly the real game's 30 fps content on a 60 Hz display. The pending
 * accumulator is capped at 2 ticks (the engine's V_BLANKS_MAX = 4
 * catch-up clamp, game_main.c:284 — the define is :136).
 * v22: the DEFAULT presentation is now the authentic 30 fps cadence
 * (maxFps=30 — one present per tick, the engine's own rate); --fps 60
 * selects the 60 Hz display-duplicate model described above.             */
static CamPose playback_current_pose(const Playback *P, const CamTrack *tr,
                                      const CamOverrideFixed *ovr) {
    /* the held tick pose: the track evaluated at the CURRENT phase with
     * the turn filter's CURRENT orientation — bit-identical to the pose
     * the last playback_step produced (cam_update_track sets cp.pos =
     * ev.pos, cp.q = tf->q), so the duplicated frames are byte-exact.
     * After a scrub (play.t moved by live_action) this re-evaluates at
     * the new phase WITHOUT advancing the filter — orientation keeps
     * continuity until the next tick, the same wrap behavior the v10
     * session-clock fix established ("the camera is authentic across
     * the wrap").                                                     */
    CamPose cp;
    memset(&cp, 0, sizeof(cp));
    if (ovr && ovr->useFixed) {
        cp.pos = ovr->eye;
        /* V51 C-F1: the engine's own chain (was the float quat_from_lookat) */
        cp.q = clk_engine_lookat_quat(ovr->eye, ovr->target);
        cp.fovDeg = ovr->fovDeg;
        /* W134-A6/D1 — THE RENDER PATH'S PROJECTION SOURCE: a cutscene's
         * fov comes from the LIVE vc_work.geom_screen_dist (the value the
         * tick's DMS lerp wrote and the border's no-flag 224->377 zoom
         * override — cutscene_border.c:179-182 — may have replaced), the
         * same carrier the engine's SetGeomScreen(vcWork.geom_screen_dist)
         * renders with (vc_main.c:314). ovr->fovDeg is the last tick's
         * compose; this read makes the pose/fov source THE CARRIER itself
         * (held between ticks exactly like the engine holds the GTE
         * projection between ticks). --cam/--fixcam (no cut pointer) keep
         * the override's own fovDeg untouched. */
        if (ovr->cut)
            cp.fovDeg = sh1_vcam_cutscene_projection_fov();
    } else {
        TrackEv ev = camtrack_eval(tr, P->t);
        cp.ev = ev;
        cp.pos = ev.pos;
        cp.fovDeg = ev.fovDeg;
        cp.q = P->turn.hasQ ? P->turn.q
                            : cam_ev_target_quat(&ev, ev.pos);
    }
    /* W82: --vcam holds the last game-tick camera between ticks          */
    if (vcam_held(vcam_global(), &cp)) return cp;
    v3 X, Y, Z;
    quat_axes(cp.q, &X, &Y, &Z);
    cp.forward = v3_scale(Z, -1.0f);
    return cp;
}

static CamPose live_current_pose(const LiveApp *A) {
    /* render the CURRENT playing-session frame WITHOUT advancing the turn
     * filter — the held tick pose. Used by live_save_final so `--save-final`
     * stays bit-identical to the live/benchmark frames (v20: those are now
     * the tick-lockstep frames), and by live_advance for the duplicated
     * between-tick output frames.                                        */
    return playback_current_pose(&A->play, A->track, &A->ovr);
}

/* advance the live/benchmark session by `dt` seconds of OUTPUT time on
 * the engine's whole-tick grid; returns the pose to render this frame  */
static CamPose live_advance(LiveApp *A, double dt) {
    /* W155/W181: THE CUTSCENE TICK DOMAIN — the engine's real cutscene
     * path is InGame + SysState_EventCallback (game_sys_states.c:805-813:
     * the g_DeltaTime restore + the mapEventFuncs dispatch), a
     * NON-Gameplay sysState, so the MainLoop present waits ONE VSync
     * per iteration (game_main.c:258-263) — the nominal tick is ONE
     * vblank: 263 hblanks -> g_DeltaTime = Q12_MULT(263, 1063)>>12 =
     * 68 Q12 @ 60 nominal ticks/s (TRUNCATED — the engine's own Q12
     * law, never the float 1/60; 60x68/4096 = 0.99609 s per wall
     * second, the engine's own under-run). (The W155 form cited
     * GameState_MapEvent_Update's g_IntervalVBlanks=1 write — the
     * DEAD state: no Game_StateSetNext(GameState_MapEvent) site
     * exists in the decomp src/, the write is unreachable; the
     * reachable law is the one-VSync-per-iteration present, the same
     * 1-vblank minimum.) Gameplay (SysState_Gameplay,
     * game_sys_states.c:90) keeps interval=2 -> 526 hblanks -> 136
     * Q12 @ 30 Hz — the map sessions stay on the 136 grid
     * BYTE-IDENTICAL to the pre-W155 law. The V_BLANKS_MAX cap
     * (game_main.c:136) is 4 VBLANKS on both grids: 2 map ticks, 4
     * cutscene ticks. W181: the LIVE window keeps this k-ladder law
     * (the port machine's real frame time = the engine's vCount law
     * ON THIS MACHINE); the profile-driven "engine on the PS1" model
     * is the DUMP/SHOT walks' own (sh1_dms_cutscene_step_dt). */
    const int csDomain = sh1_dms_cutscene_domain(A->ovr.cut);
    const double tickDt = csDomain ? sh1_dms_cutscene_tick_nominal()
                                   : (1.0 / 30.0);
    const double tickCap = (csDomain ? 4.0 : 2.0) * tickDt;
    if (!A->play.paused) {
        A->tickPending += dt;
        if (A->tickPending > tickCap)      /* V_BLANKS_MAX mirror (4 vblanks) */
            A->tickPending = tickCap;
    }
    CamPose cp = live_current_pose(A);          /* the held tick state */
    int fired = 0;
    while (!A->play.paused && A->tickPending >= tickDt - 1e-9) {
        int stall;
        double stepT;
        int csConsume = 0;    /* the cutscene ladder's own k-tick consume */
        if (csDomain) {
            /* W155: the engine NEVER fires two cutscene updates in one
             * frame — ONE MainLoop iteration per presented frame
             * (game_main.c:173-305): k elapsed vblanks -> ONE update of
             * the ladder dt Q12_MULT(MIN(k,4)*263, 1063)>>12 (k=1 -> 68,
             * 2 -> 136, 3 -> 204, >=4 -> 273, the V_BLANKS_MAX=4 vblank
             * cap), while the vblank COUNT consumes the full k ticks
             * (g_PrevVBlanks tracks the elapsed total — the tick grid
             * advances, the dt is the capped one-update ladder). The
             * per-tick families below (snow/env/water/vcam/R2) all read
             * stepT = the engine's own single g_DeltaTime for the frame. */
            int k = (int)((A->tickPending + 1e-9) / tickDt);
            if (k < 1) k = 1;
            stepT = sh1_dms_cutscene_tick_dt(k);
            csConsume = k;
            stall = 0;   /* the ladder IS the step — no separate stall form */
        } else {
        /* v43 (E-09-4): a >= 2-tick catch-up in one output frame is the
         * engine's V_BLANKS_MAX stall frame (game_main.c:133-136, 284-292):
         * ONE update with g_DeltaTime = Q12_MULT(1052, 1063) = 273 — the
         * snow drift draw, spawn gate, stateStep, weatherTick and the
         * water pair advance ONCE, while the camera/sample and playback
         * advance the full 2 tick-times (the clamp bound above). The old
         * code fired two 1x ticks here: 2x the RNG stream position, 2x
         * the rest ages (stateStep), 2x the D_800AFDAC water phase and
         * 2x the ripple-RNG draws — diverging from the engine's stall
         * model AND the port's own deterministic --shot path.
         * GATE RESOLUTION vs V42 D-2 (the PR's naive form predated it):
         * the duration boundary is checked against the full stepT — a
         * stall step that would cross it degrades to the whole tick
         * that still fits (not a stall frame, stall = 0), and the
         * boundary hold still fires NOTHING.                         */
        stall = (A->tickPending >= 2.0 * tickDt - 1e-9);
        stepT = stall ? 2.0 * tickDt : tickDt;
        }
        /* V42 D-2 (PR #67, gate RE-DERIVED — the branch's own form hung
         * the window: clamping the FRAME dt to a boundary epsilon left
         * dt > 0 with no tick able to fire, and live_done's exact >=
         * never terminated — D=3/4/5/6 spun forever, SIGKILL-only). The
         * gate's root-cause trace: 180 whole ticks accumulate
         * sessionT = 5.9999999999999885 < 6.0 — one EXTRA tick fired
         * past the requested duration (window != --shot t=D).
         * V2b audit F1: the boundary tick fires only when it lands
         * WHOLE — the shot terminator's own law (sh1_main.c:8272-8273
         * "partial tick: engine never renders it"). The V42 form fired
         * the off-grid REMAINING dt as a partial step: --duration 6.016
         * advanced the camera/R2/vcam fractionally while the snow/env
         * and the particle families held on their floor(t*30) grids —
         * an engine-impossible mixed state — and the save-final frame
         * was NOT bit-identical to `--shot t=DURATION` (the documented
         * parity, sh1_main.c:2093-2094, :3089-3090). An off-grid remainder now
         * HOLDS at the last whole tick (exactly what --shot renders for
         * every D); the float-epsilon landing (<= 1e-12 s past the
         * boundary) still fires the whole tick, and the boundary-aware
         * live_done below ends the run. All three window loops
         * (win32/sdl/x11) run through HERE.
         * V2b audit F2: the boundary math is speed-scaled exactly the
         * way playback_step advances the session clock
         * (sh1_playback_selfview.c:605-606, `dt * P->speed`): the old
         * unscaled test overshot the requested duration at speed 2
         * (stepT = D - sessionT, then sessionT += stepT*2 > D — "never
         * past" violated) and crawled in ever-shrinking partials at
         * speed 0.5. A 2-tick stall step that would overshoot degrades
         * to the whole tick that still fits (stall = 0 — a degraded
         * step is not the 2-tick stall frame, the v43 E-09-4 gate).   */
        if (A->duration > 0 &&
            A->play.sessionT + stepT * A->play.speed > A->duration + 1e-12) {
            if (A->play.sessionT + tickDt * A->play.speed
                > A->duration + 1e-12)
                break;   /* partial tick: the engine never renders it */
            stepT = tickDt;   /* the 2-tick stall step degrades to the
                                 whole tick that fits inside the duration */
            stall = 0;
        }
        fired = 1;
        if (csConsume)
            /* W155: the cutscene ladder consumes the FULL k-tick vblank
             * count (g_PrevVBlanks tracks the elapsed total) while the
             * update itself runs once with the capped ladder dt. */
            A->tickPending -= csConsume * tickDt;
        else
            A->tickPending -= stepT;
        if (A->tickPending < 0) A->tickPending = 0;
        /* v45 (N1-F1): this output frame actually advanced a game tick —
         * arm the flare-rate easing gate (the engine eases once per
         * MainLoop iteration, game_main.c:222; fx_pass consumes and
         * clears the flag, so a 2-tick stall frame eases ONCE like the
         * engine's single stall iteration, and a between-tick render
         * at --fps 60 / live_render's save-final paint holds the rate). */
        g_fxEasePending = 1;
        sh1_perf_enter(SH1_PERF_PB_STEP);   /* W128-F: the cutscene tick chain */
        cp = playback_step(&A->play, A->track, stepT,
                           A->sc->bounds.diag, &A->ovr);
        sh1_perf_exit();
        /* v23: the engine SELF_VIEW tick (vcExecCamera discipline — one
         * camera update per game tick, on the same tick as the env/light
         * and snow). While active/returning the RENDERED pose becomes the
         * self-view camera; the env light + snow then anchor to it exactly
         * like the engine (the light follows the active camera). The
         * non-active path is untouched — bit-identical to v22. */
        A->r2.roads = A->sc->sh1x.camZones;   /* W194 (P2-1): the LIM_UP
         * clamp's road table — re-read per tick (the R-reload can swap
         * the scene; NULL when the GLB carries no SH1X.cameras.zones —
         * the clamp stays disarmed, the pre-W194 behavior) */
        r2view_tick(&A->r2, &cp, DMS_DT_Q12(stepT));
        if (A->r2.active || A->r2.returning)
            cp = r2view_pose(&A->r2, &cp);
        /* W82: --vcam — ONE vcExecCamera per game tick (the engine's
         * vcMoveAndSetCamera discipline), Harry = this tick's body pose;
         * the env light + snow then anchor to the game camera exactly
         * like the engine (WorldEnv_Update reads the active view). The
         * off path is untouched — bit-identical to the pre-W82 engine. */
        if (A->vcam) {
            /* W103-C: stepT is THIS tick's step — the nominal whole tick or
             * the 2-tick stall frame — feeding the engine's own g_DeltaTime
             * law (vcam_set_step_dt): the stall frame's camera runs dt 273
             * exactly like the particle path (the v43 E-09-4 discipline)  */
            cp = vcam_tick(A->vcam, A->track, A->play.t, stepT);
            if (A->vcamFlareFollow) A->env.lensFlareType = vcam_lens_flare(A->vcam);
        } else if (A->zoneFlareFollow) {
            /* W94-E: the zone-driven default — the verbatim zone resolve
             * at this tick's authored camera (the game reads the zone at
             * the character every frame, WorldEnv_Update effects.c:477)  */
            A->env.lensFlareType = vcam_zone_flare_follow(A->sc->sh1x.camZones, cp.pos);
        }
        if (A->snow.enabled) {
            if (stall) {
                /* ONE dt=273 particle update (the engine's stall frame) */
                if (A->ovr.useFixed)
                    snow_sync_live_stall(&A->snow, A->play.t, A->ovr.eye,
                                         v3_norm(v3_sub(A->ovr.target, A->ovr.eye)));
                else
                    snow_sync_live_stall(&A->snow, A->play.t, cp.pos, cp.forward);
            } else if (A->ovr.useFixed)
                snow_sync_live(&A->snow, A->play.t, A->ovr.eye,
                               v3_norm(v3_sub(A->ovr.target, A->ovr.eye)),
                               A->track, &A->ovr);
            else
                snow_sync_live(&A->snow, A->play.t, cp.pos, cp.forward,
                               A->track, NULL);
        }
        A->R.snow = A->snow.enabled ? &A->snow : NULL;
        /* W77: the fire family ticks on the same whole-tick grid (the
         * engine's func_8005E89C runs once per game frame alongside the
         * weather particle update, game_sys_states.c:168/184) */
        if (A->fire.enabled) {
            if (stall) fire_sync_live_stall(&A->fire, A->play.t);
            else       fire_sync_live(&A->fire, A->play.t);
        }
        A->R.fire = A->fire.enabled ? &A->fire : NULL;
        /* W82: the glass family ticks on the same whole-tick grid (the same
         * func_8005E89C slot loop as the fire; the break event is the
         * debug trigger at the --glass-break tick) */
        if (A->glass.enabled) {
            if (stall) glass_sync_live_stall(&A->glass, A->play.t);
            else       glass_sync_live(&A->glass, A->play.t);
        }
        A->R.glass = A->glass.enabled ? &A->glass : NULL;
        /* W83: the acid + smoke families tick on the same whole-tick grid */
        if (A->acid.enabled) {
            if (stall) acid_sync_live_stall(&A->acid, A->play.t);
            else       acid_sync_live(&A->acid, A->play.t);
        }
        A->R.acid = A->acid.enabled ? &A->acid : NULL;
        if (A->smoke.enabled) {
            if (stall) smoke_sync_live_stall(&A->smoke, A->play.t);
            else       smoke_sync_live(&A->smoke, A->play.t);
        }
        A->R.smoke = A->smoke.enabled ? &A->smoke : NULL;
        /* W102 A1-F2: the drool family ticks on the same whole-tick grid
         * (the same func_8005E89C slot loop as the fire/glass/acid/smoke;
         * the stall frame is the module's own drool_sync_live_stall) */
        if (A->drool.enabled) {
            if (stall) drool_sync_live_stall(&A->drool, A->play.t);
            else       drool_sync_live(&A->drool, A->play.t);
        }
        A->R.drool = A->drool.enabled ? &A->drool : NULL;
        /* W149: the UFO family ticks on the same whole-tick grid (the same
         * func_8005E89C slot loop as the fire/glass/acid/smoke/drool; the
         * emitter cadence is the cutscene's per-frame spawn — the module's
         * POST-event stand-in fires it every tick) */
        if (A->ufo.enabled) {
            if (stall) ufo_sync_live_stall(&A->ufo, A->play.t);
            else       ufo_sync_live(&A->ufo, A->play.t);
        }
        A->R.ufo = A->ufo.enabled ? &A->ufo : NULL;
        /* W181 (S6): the blood family ticks on the same whole-tick grid
         * (the same func_8005E89C slot loop as the families above; the
         * cutscene rows' pending requests are consumed at the sync head) */
        if (A->blood.enabled) {
            if (stall) blood_sync_live_stall(&A->blood, A->play.t);
            else       blood_sync_live(&A->blood, A->play.t);
        }
        A->R.blood = A->blood.enabled ? &A->blood : NULL;
        /* W233 (family 5): the muzzle flash's func_8003EDA8 side effect
         * (func_80063A50 :2354-2357 — a flash's FIRST frame fires the
         * env one-shot). The weaponfx advances armed the hook during
         * the blood tick above; consume it HERE and arm the env's
         * flashEffect — the v8 K_L precedent (sh1_main.c:1931). */
        if (sh1_weaponfx_env_flash_take())
            A->env.flashEffect = 1;
        sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
        /* W136: the env family's stall variant — ONE WorldEnv_Update with
         * g_DeltaTime = 273 on the 2-tick catch-up frame (the same v43
         * E-09-4 discipline as the families above; sh1_billboard.c's
         * sh_env_sync_live_stall), instead of sh_env_sync_live's two 136
         * ticks (easing 2x544 = 1088 vs the engine's 1092, the preset
         * blend + flashEffect one-shot running twice)                    */
        if (stall)
            sh_env_sync_live_stall(&A->env, A->play.t, cp.pos, cp.q);
        else
            sh_env_sync_live(&A->env, A->play.t, cp.pos, cp.q, 0);
        /* v38 FIX (the RUN_SU0203.bat 'no fan spin' root cause): the
         * realtime window / benchmark loops render_frame()d directly and
         * NEVER ticked the SH1X propAnim drivers / water FX — only the
         * --shot/--r2shot deterministic paths did (the static-cam proofs
         * that 'verified' v33 animations all ran the shot path). The
         * engine's own discipline (one Map_WorldObjectsUpdate + the
         * LensFlare/water pass per game tick) is now mirrored per FIRED
         * tick, in the same order as the shot path's fast-forward. */
        sh1x_anims_sync((Sh1x *)&A->R.sc->sh1x, A->play.sessionT, &cp.pos);
        fx_water_scroll_sync(&A->R.sc->sh1x, &A->env, &cp); /* v34: scroll */
        sh1x_water_ripple_tick((Sh1x *)&A->R.sc->sh1x, &A->env, &cp); /* v37 */
        sh1x_waterfall_tick((Sh1x *)&A->R.sc->sh1x, &cp,
                            A->play.sessionT); /* v39: the school water */
    }
    /* between ticks (and while paused): hold the tick state — the engine
     * renders nothing in between. The env sync still runs each frame for
     * its boot-frame pose call (ticksDone==0) and the scrub/wrap guards
     * (backward-jump carry-over); with the held phase no tick fires.
     * V2b audit F3: while PAUSED the sync runs at the env's own held
     * tick time (lastTickT) — the engine's not-paused block placement
     * verbatim (WorldEnv_Update runs only inside it,
     * game_sys_states.c:147-148 -> :164): a paused scrub (K_RIGHT,
     * play.t += 1.0) used to fire the env's floor(t*30) catch-up (~30
     * ticks per scrub) while the snow/families held (their syncs run
     * only in the !paused tick loop above) — an engine-impossible
     * mixed state, and a violation of this very contract. At the held
     * time the grid cannot cross (target == ticksDone): no tick fires,
     * the boot-pose tail and the backward-jump guard keep their exact
     * behavior, and the scrub's catch-up/guard applies on the first
     * unpause frame exactly like an unpaused scrub.
     * v23: a between-tick frame while the R2 view is engaged must HOLD the
     * self-view pose (the held state), not flip back to the track pose.  */
    if (!fired && (A->r2.active || A->r2.returning))
        cp = r2view_pose(&A->r2, &cp);
    A->R.snow = A->snow.enabled ? &A->snow : NULL;
    sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
    sh_env_sync_live(&A->env,
                     A->play.paused ? A->env.lastTickT : A->play.t,
                     cp.pos, cp.q, 0);
    /* v38: the boot-frame pose call (the shot path's post-loop sync): the
     * very first presented frame owes < 1/30 s to the tick grid, so no
     * tick has fired yet — compute the drivers' GATE state once (dt=0,
     * state holds at the parse-fresh pose) so event-gated drivers are
     * already hidden on frame 1. (v38-audit-A2: the WATER pair is NOT
     * called here — fx_water_scroll_sync advances the D_800AFDAC counter
     * and sh1x_water_ripple_tick draws the shared RNG, both PER-TICK-only
     * systems with no gate state to prime; calling them here desynced the
     * live water/RNG streams by one step vs the shot path.) */
    if (!A->animsPrimed) {
        A->animsPrimed = 1;
        sh1x_anims_sync((Sh1x *)&A->R.sc->sh1x, A->play.sessionT, &cp.pos);
    }
    return cp;
}

static void live_render(LiveApp *A) {
    CamPose cp = live_current_pose(A);
    /* V45 audit (E-3): hold the R2 (self) view pose, mirroring live_advance's
     * between-tick discipline (`if (!fired && (A->r2.active || A->r2.returning))
     * cp = r2view_pose(...)`): the session's last presented frame was the
     * SELF-VIEW camera (the engine renders from the ACTIVE camera every tick
     * — vcSetDataToVwSystem sets the view matrix from the self-view camera
     * while VC_MV_SELF_VIEW, 0x80085884), so the final PNG must be that pose
     * too — with the env light + snow anchored to it (WorldEnv_Update uses
     * the same tick's camera), not re-anchored to the track pose. Without
     * this, `--r2ctrl reverse --save-final` wrote the TRACK pose with a
     * track-anchored light: neither the last presented frame nor the last
     * benchmark frame — breaking the documented "bit-identical to the
     * live/benchmark frames" contract for the R2 feature. r2view_pose is a
     * pure function of the held R2 state + the held tick body pose, so this
     * reproduces exactly the last tick's rendered pose (no tick advanced).  */
    if (A->r2.active || A->r2.returning)
        cp = r2view_pose(&A->r2, &cp);
    /* advance the 30Hz snow simulation to the current track time (the
     * engine ticks Particle_Update alongside the game camera); the env
     * (WorldEnv_Update) uses the same 30Hz tick discipline           */
    A->R.snow = A->snow.enabled ? &A->snow : NULL;
    A->R.fire = A->fire.enabled ? &A->fire : NULL;
    if (A->snow.enabled)
        snow_sync_live(&A->snow, A->play.t, cp.pos, cp.forward,
                       A->track, A->ovr.useFixed ? &A->ovr : NULL);
    sh_pose_lookat_set(&cp.ev);   /* V53: the frame's look-at */
    sh_env_sync_live(&A->env, A->play.t, cp.pos, cp.q, 0);
    sh1x_anims_sync((Sh1x *)&A->R.sc->sh1x, A->play.sessionT, &cp.pos); /* v38: session clock —
     * dt=0 at the held sessionT: a no-op state hold (same discipline as the
     * live_advance boot prime) */
    /* v40 audit (C-F3): the WATER pair is NOT called here. live_render's
     * only caller is live_save_final, which runs AFTER the loop's last
     * fired tick already ran fx_water_scroll_sync + sh1x_water_ripple_tick
     * at this exact session time — the v38-audit-A2 rule (fog_poc.c
     * live_advance, the boot-prime comment): calling them again here
     * double-advanced the D_800AFDAC scroll counter and the ripple RNG
     * walk, so `--benchmark --save-final` was NOT bit-identical to
     * `--shot t=DURATION` on water-zone rooms (the documented contract;
     * V-c repro: a crafted waterLive GLB differed on 33.35% of pixels).
     * The waterfall tick stays: it is sessionT-gated (dt=0 = no-op). */
    sh1x_waterfall_tick((Sh1x *)&A->R.sc->sh1x, &cp,
                        A->play.sessionT); /* v39: the school water per tick */
    render_frame(&A->fb, &A->R, &cp);
}

/* same 32bpp pixel packing works for Win32 32-bpp top-down DIBs,        */
/* SDL2 ARGB8888 textures and X11 24/32-bit ZPixmap images (all LSB)     */
static void fb_to_argb(const Frame *fb, uint32_t *argb) {
    for (size_t i = 0; i < (size_t)fb->w * fb->h; i++)
        argb[i] = 0xFF000000u | ((uint32_t)fb->rgb[i * 3 + 0] << 16) |
                  ((uint32_t)fb->rgb[i * 3 + 1] << 8) | fb->rgb[i * 3 + 2];
}

static void live_title(LiveApp *A) {
    snprintf(A->title, sizeof(A->title),
        "Silent Hill PoC (GLTF) v23 |  t=%7.2fs  x%-5.3g %s  %5.1f fps  %dx%d%s%s%s%s%s%s%s%s  |  "
        "ESC quit  SPACE pause  R restart  +/- speed  L/R scrub  N night/nightmare  F flashlight  "
        "M fog  B snow  P PSX-wobble  D dither  W weather  L lightning  S shot  |  v9+: Tab mode-browser  "
        "[ ] preset  , . pair  H hud  |  v23: %c R2 self-view (Y toggle, arrows pan)  "
        "|  Z cutscene: %s",
        A->play.t, A->play.speed, A->play.paused ? "PAUSED" : "play  ",
        A->play.fps, A->fb.w, A->fb.h,
        A->r2.active ? "  [R2 VIEW]" :
        (A->r2.returning ? "  [R2 RET]" : ""),
        A->env.night == 1 ? "  [NIGHT {6,3}]" :
        A->env.night == 2 ? "  [NIGHTMARE {7,4}]" : "",
        (A->env.isFlashlightOn || A->env.flashlightIntensity > 0) ? "  [FLASHLIGHT]" : "",
        A->R.fogEnabled ? "" : "  [NOFOG]",
        A->snow.enabled ? "" : "  [NOSNOW]",
        A->R.opts.ps1 ? "  [PSX-WOBBLE]" : "  [MODERN]",
        A->R.dither ? "  [DITHER]" : "",
        (A->snow.rainEnable && A->snow.addedCount1 > 0) ? "  [RAIN]" :
        (A->snow.snowEnable && A->snow.addedCount > 0) ? "  [SNOW]" : "",
        A->r2.viewKey,
        /* W97: the cutscene-mode discoverability hint (the user's "no way
         * of launching this" — the Z key was undocumented in the title) */
        A->ovr.cut ? "ON (Z again = off)" :
        (A->cutDmsCount > 0 ? "Z arms the staged list" : "none staged"));
    /* v22 diagnostics: FOGPOC_FPSDBG prints the true presentation-rate
     * meter to stderr (proof the 30 fps lock reports ~30.0, not the old
     * busy-throughput "111"). No effect when unset.                     */
    if (getenv("FOGPOC_FPSDBG"))
        fprintf(stderr, "FPSDBG t=%.3f presented=%.1f fps (cap %g)\n",
                A->play.t, A->play.fps, A->maxFps);
}

